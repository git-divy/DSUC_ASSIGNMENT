#define _POSIX_C_SOURCE 200809L

/*
 * distributed.c
 * Distributed Linked List System - Client, Master, Server-1 and Server-2
 *
 * Build on ALL four Tiny Core Linux VMs:
 *     gcc -Wall -Wextra -O2 distributed.c -o distributed
 *
 * Run one role on each VM:
 *   Server-1: ./distributed server1 5001
 *   Server-2: ./distributed server2 5002
 *   Master:   ./distributed master 5000 192.168.10.30 5001 192.168.10.40 5002
 *   Client:   ./distributed client 192.168.10.20 5000
 *
 * Each request uses one TCP connection and one newline-terminated message.
 * The Master is the only machine the Client communicates with.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define MAX_LINE       8192
#define MAX_NODES      300
#define DEFAULT_BACKLOG 10

typedef struct Node {
    int item;
    unsigned long long seq;
    struct Node *next;
} Node;

typedef struct {
    unsigned long long seq;
    int item;
} Record;

/* Linked-list state used by either storage server. */
static Node *head = NULL;
static Node *tail = NULL;
static Node *pendingNode = NULL;
static unsigned long long pendingSequence = 0;

/* Master configuration, initialized when the master role starts. */
static char server1IP[64];
static char server2IP[64];
static int server1Port = 5001;
static int server2Port = 5002;
static unsigned long long nextSequence = 1;

/* Required assignment functions. */
void createLinkedListNode(int item)
{
    if (pendingNode != NULL) {
        free(pendingNode);
        pendingNode = NULL;
    }

    pendingNode = (Node *)malloc(sizeof(Node));
    if (pendingNode == NULL) {
        perror("malloc");
        return;
    }

    pendingNode->item = item;
    pendingNode->seq = pendingSequence;
    pendingNode->next = NULL;
}

int checkStartNode(void)
{
    return (head == NULL) ? 0 : 1;
}

int insertLinkedListNode(void)
{
    if (pendingNode == NULL)
        return 0;

    if (head == NULL)
        head = pendingNode;
    else
        tail->next = pendingNode;

    tail = pendingNode;
    pendingNode = NULL;
    return 1;
}

void displayLinkedList(void)
{
    Node *current = head;

    printf("{");
    while (current != NULL) {
        printf("%d", current->item);
        if (current->next != NULL)
            printf(", ");
        current = current->next;
    }
    printf("}\n");
}

static void freeList(void)
{
    Node *current = head;

    while (current != NULL) {
        Node *next = current->next;
        free(current);
        current = next;
    }

    head = NULL;
    tail = NULL;

    if (pendingNode != NULL) {
        free(pendingNode);
        pendingNode = NULL;
    }
}

static int findSequence(unsigned long long seq, int *sameItem)
{
    Node *current = head;

    while (current != NULL) {
        if (current->seq == seq) {
            if (sameItem != NULL)
                *sameItem = (current->item == pendingNode->item);
            return 1;
        }
        current = current->next;
    }

    return 0;
}

/* Reliable send of the complete message. */
static int sendAll(int sock, const char *buffer, size_t length)
{
    size_t sent = 0;

    while (sent < length) {
        ssize_t n = send(sock, buffer + sent, length - sent, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (n == 0)
            return 0;
        sent += (size_t)n;
    }

    return 1;
}

/* Read one newline-terminated message. */
static int readLine(int sock, char *buffer, size_t size)
{
    size_t used = 0;

    if (size < 2)
        return 0;

    while (used < size - 1) {
        char ch;
        ssize_t n = recv(sock, &ch, 1, 0);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (n == 0)
            break;
        if (ch == '\n')
            break;

        buffer[used++] = ch;
    }

    buffer[used] = '\0';
    return used > 0;
}

static int sendLine(int sock, const char *message)
{
    char line[MAX_LINE];
    int n = snprintf(line, sizeof(line), "%s\n", message);

    if (n < 0 || (size_t)n >= sizeof(line))
        return 0;

    return sendAll(sock, line, (size_t)n);
}

static int parsePort(const char *text, int *port)
{
    char *end = NULL;
    long value;

    errno = 0;
    value = strtol(text, &end, 10);

    if (errno != 0 || end == text || *end != '\0' ||
        value < 1 || value > 65535)
        return 0;

    *port = (int)value;
    return 1;
}

static int createListener(int port)
{
    int sock;
    int yes = 1;
    struct sockaddr_in address;

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("socket");
        return -1;
    }

    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons((unsigned short)port);

    if (bind(sock, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("bind");
        close(sock);
        return -1;
    }

    if (listen(sock, DEFAULT_BACKLOG) < 0) {
        perror("listen");
        close(sock);
        return -1;
    }

    return sock;
}

static int connectTo(const char *ip, int port)
{
    int sock;
    struct sockaddr_in address;

    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return -1;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)port);

    if (inet_pton(AF_INET, ip, &address.sin_addr) != 1) {
        close(sock);
        return -1;
    }

    if (connect(sock, (struct sockaddr *)&address, sizeof(address)) < 0) {
        close(sock);
        return -1;
    }

    return sock;
}

/* One request/one response. Returns 1 only if the network exchange succeeds. */
static int requestServer(const char *ip, int port, const char *request,
                         char *response, size_t responseSize)
{
    int sock = connectTo(ip, port);
    int ok;

    if (sock < 0)
        return 0;

    ok = sendLine(sock, request);
    if (ok)
        ok = readLine(sock, response, responseSize);

    close(sock);
    return ok;
}

/* Server-side command handler. */
static void handleServerCommand(const char *request, char *response,
                                size_t responseSize)
{
    if (strncmp(request, "ADD ", 4) == 0) {
        unsigned long long seq;
        int item;
        int same = 0;
        char extra;

        if (sscanf(request + 4, "%llu %d %c", &seq, &item, &extra) != 2) {
            snprintf(response, responseSize, "ERR Invalid ADD syntax");
            return;
        }

        /* Sequence numbers make retries safe and prevent duplicate records. */
        pendingSequence = seq;
        createLinkedListNode(item);
        if (pendingNode == NULL) {
            snprintf(response, responseSize, "ERR Memory allocation failed");
            return;
        }

        if (findSequence(seq, &same)) {
            free(pendingNode);
            pendingNode = NULL;
            if (same)
                snprintf(response, responseSize, "OK Already present");
            else
                snprintf(response, responseSize, "ERR Sequence conflict");
            return;
        }

        {
            Node *current = head;
            int nodeCount = 0;
            while (current != NULL) {
                nodeCount++;
                current = current->next;
            }
            if (nodeCount >= MAX_NODES) {
                free(pendingNode);
                pendingNode = NULL;
                snprintf(response, responseSize,
                         "ERR Server capacity reached (%d nodes)", MAX_NODES);
                return;
            }
        }

        if (!insertLinkedListNode()) {
            snprintf(response, responseSize, "ERR Insert failed");
            return;
        }

        snprintf(response, responseSize, "OK Added");
        return;
    }

    if (strcmp(request, "LIST") == 0) {
        Node *current = head;
        size_t used;
        int count = 0;

        snprintf(response, responseSize, "OK 0");
        used = strlen(response);

        while (current != NULL) {
            int n = snprintf(response + used, responseSize - used,
                             " %llu %d",
                             current->seq, current->item);
            if (n < 0 || (size_t)n >= responseSize - used) {
                snprintf(response, responseSize, "ERR List too large");
                return;
            }
            used += (size_t)n;
            count++;
            current = current->next;
        }

        /* Replace the initial zero with the actual count. */
        snprintf(response, responseSize, "OK %d", count);
        used = strlen(response);
        current = head;

        while (current != NULL) {
            int n = snprintf(response + used, responseSize - used,
                             " %llu %d",
                             current->seq, current->item);
            if (n < 0 || (size_t)n >= responseSize - used) {
                snprintf(response, responseSize, "ERR List too large");
                return;
            }
            used += (size_t)n;
            current = current->next;
        }
        return;
    }

    if (strcmp(request, "CLEAR") == 0) {
        freeList();
        snprintf(response, responseSize, "OK Cleared");
        return;
    }

    snprintf(response, responseSize, "ERR Unknown server command");
}

static void runServer(int port, const char *label)
{
    int listener = createListener(port);

    if (listener < 0)
        exit(EXIT_FAILURE);

    printf("%s listening on port %d\n", label, port);
    fflush(stdout);

    for (;;) {
        int client = accept(listener, NULL, NULL);
        char request[MAX_LINE];
        char response[MAX_LINE];

        if (client < 0) {
            if (errno == EINTR)
                continue;
            perror("accept");
            continue;
        }

        if (readLine(client, request, sizeof(request))) {
            handleServerCommand(request, response, sizeof(response));
            sendLine(client, response);
        }

        close(client);
    }
}

static int fetchServerList(const char *ip, int port,
                           Record records[], int *count)
{
    char response[MAX_LINE];
    char *token;
    char *save = NULL;
    int expected;
    int i;

    *count = 0;

    if (!requestServer(ip, port, "LIST", response, sizeof(response)))
        return 0;

    if (strncmp(response, "OK ", 3) != 0)
        return 0;

    token = strtok_r(response + 3, " ", &save);
    if (token == NULL)
        return 0;

    expected = atoi(token);
    if (expected < 0 || expected > MAX_NODES)
        return 0;

    for (i = 0; i < expected; i++) {
        char *seqText = strtok_r(NULL, " ", &save);
        char *itemText = strtok_r(NULL, " ", &save);
        char *end1 = NULL;
        char *end2 = NULL;
        unsigned long long seq;
        long item;

        if (seqText == NULL || itemText == NULL)
            return 0;

        errno = 0;
        seq = strtoull(seqText, &end1, 10);
        if (errno != 0 || end1 == seqText || *end1 != '\0')
            return 0;

        errno = 0;
        item = strtol(itemText, &end2, 10);
        if (errno != 0 || end2 == itemText || *end2 != '\0' ||
            item < INT_MIN || item > INT_MAX)
            return 0;

        records[i].seq = seq;
        records[i].item = (int)item;
    }

    *count = expected;
    return 1;
}

static int compareRecords(const void *a, const void *b)
{
    const Record *ra = (const Record *)a;
    const Record *rb = (const Record *)b;

    if (ra->seq < rb->seq)
        return -1;
    if (ra->seq > rb->seq)
        return 1;
    return 0;
}

static int getBothLists(Record one[], int *countOne,
                        Record two[], int *countTwo)
{
    return fetchServerList(server1IP, server1Port, one, countOne) &&
           fetchServerList(server2IP, server2Port, two, countTwo);
}

static int sendToServer(int server, unsigned long long seq, int item)
{
    char request[MAX_LINE];
    char response[MAX_LINE];
    const char *ip = (server == 1) ? server1IP : server2IP;
    int port = (server == 1) ? server1Port : server2Port;

    snprintf(request, sizeof(request), "ADD %llu %d", seq, item);

    if (!requestServer(ip, port, request, response, sizeof(response)))
        return 0;

    return strncmp(response, "OK", 2) == 0;
}

/* Required migration function. It copies first, then clears the source.
 * If any destination insert fails, the source is left untouched.
 */
void migrateLinkedList(int x, int y)
{
    Record source[MAX_NODES];
    int count = 0;
    int i;
    const char *sourceIP;
    int sourcePort;
    char response[MAX_LINE];

    if (!((x == 1 && y == 2) || (x == 2 && y == 1))) {
        printf("Invalid migration direction.\n");
        return;
    }

    sourceIP = (x == 1) ? server1IP : server2IP;
    sourcePort = (x == 1) ? server1Port : server2Port;

    if (!fetchServerList(sourceIP, sourcePort, source, &count)) {
        printf("Migration failed: cannot read source server.\n");
        return;
    }

    for (i = 0; i < count; i++) {
        if (!sendToServer(y, source[i].seq, source[i].item)) {
            printf("Migration paused: destination rejected record %d. "
                   "Source data was kept; retry the migration.\n",
                   source[i].item);
            return;
        }
    }

    if (!requestServer(sourceIP, sourcePort, "CLEAR",
                       response, sizeof(response)) ||
        strncmp(response, "OK", 2) != 0) {
        printf("Destination received the records, but source could not be "
               "cleared. VIEW ALL removes duplicate sequence numbers.\n");
        return;
    }

    printf("Migration complete: %d record(s) moved from Server-%d "
           "to Server-%d.\n", count, x, y);
}

static int initializeSequence(void)
{
    Record one[MAX_NODES], two[MAX_NODES];
    int countOne, countTwo, i;
    unsigned long long maxSeq = 0;

    if (!getBothLists(one, &countOne, two, &countTwo))
        return 0;

    for (i = 0; i < countOne; i++)
        if (one[i].seq > maxSeq)
            maxSeq = one[i].seq;

    for (i = 0; i < countTwo; i++)
        if (two[i].seq > maxSeq)
            maxSeq = two[i].seq;

    nextSequence = maxSeq + 1;
    if (nextSequence == 0)
        nextSequence = 1;

    return 1;
}

static void handleMasterCommand(const char *request, char *response,
                                size_t responseSize)
{
    int item;
    char extra;

    if (sscanf(request, "ADD %d %c", &item, &extra) == 1) {
        int destination = (item % 2 == 0) ? 1 : 2;

        if (nextSequence == ULLONG_MAX) {
            snprintf(response, responseSize, "ERR Sequence limit reached");
            return;
        }

        if (!sendToServer(destination, nextSequence, item)) {
            snprintf(response, responseSize,
                     "ERR Could not store data on Server-%d", destination);
            return;
        }

        snprintf(response, responseSize,
                 "OK Stored %d on Server-%d (sequence %llu)",
                 item, destination, nextSequence);
        nextSequence++;
        return;
    }

    if (strcmp(request, "VIEW 1") == 0 ||
        strcmp(request, "VIEW 2") == 0) {
        int server = (request[5] == '1') ? 1 : 2;
        Record records[MAX_NODES];
        int count = 0;
        const char *ip = (server == 1) ? server1IP : server2IP;
        int port = (server == 1) ? server1Port : server2Port;

        if (!fetchServerList(ip, port, records, &count)) {
            snprintf(response, responseSize,
                     "ERR Cannot contact Server-%d", server);
            return;
        }

        {
            size_t used = (size_t)snprintf(response, responseSize,
                                           "Server-%d {", server);
            int i;
            for (i = 0; i < count; i++) {
                int n = snprintf(response + used, responseSize - used,
                                 "%s%d", (i == 0) ? "" : ", ",
                                 records[i].item);
                if (n < 0 || (size_t)n >= responseSize - used) {
                    snprintf(response, responseSize, "ERR Response too large");
                    return;
                }
                used += (size_t)n;
            }
            snprintf(response + used, responseSize - used, "}");
        }
        return;
    }

    if (strcmp(request, "VIEW ALL") == 0) {
        Record one[MAX_NODES], two[MAX_NODES], all[MAX_NODES * 2];
        int countOne, countTwo, count = 0, i;
        size_t used;

        if (!getBothLists(one, &countOne, two, &countTwo)) {
            snprintf(response, responseSize,
                     "ERR Cannot contact one or both servers");
            return;
        }

        for (i = 0; i < countOne; i++)
            all[count++] = one[i];
        for (i = 0; i < countTwo; i++)
            all[count++] = two[i];

        qsort(all, (size_t)count, sizeof(Record), compareRecords);

        used = (size_t)snprintf(response, responseSize, "All data {");
        for (i = 0; i < count; i++) {
            /* A sequence can exist on both servers after an interrupted
               migration. Print it only once. */
            if (i > 0 && all[i].seq == all[i - 1].seq)
                continue;

            {
                int n = snprintf(response + used, responseSize - used,
                                 "%s%d", (used > strlen("All data {")) ?
                                 ", " : "", all[i].item);
                if (n < 0 || (size_t)n >= responseSize - used) {
                    snprintf(response, responseSize, "ERR Response too large");
                    return;
                }
                used += (size_t)n;
            }
        }
        snprintf(response + used, responseSize - used, "}");
        return;
    }

    if (strcmp(request, "MOVE 1 2") == 0 ||
        strcmp(request, "MOVE 2 1") == 0) {
        int x = (request[5] == '1') ? 1 : 2;
        int y = (x == 1) ? 2 : 1;
        /* migrateLinkedList prints status; return a clear CLI response too. */
        {
            Record records[MAX_NODES];
            int count;
            const char *ip = (x == 1) ? server1IP : server2IP;
            int port = (x == 1) ? server1Port : server2Port;

            if (!fetchServerList(ip, port, records, &count)) {
                snprintf(response, responseSize,
                         "ERR Cannot contact source server");
                return;
            }

            migrateLinkedList(x, y);
            if (!fetchServerList(ip, port, records, &count)) {
                snprintf(response, responseSize,
                         "ERR Could not verify migration");
                return;
            }
            if (count == 0)
                snprintf(response, responseSize,
                         "OK Migration request completed (source is empty)");
            else
                snprintf(response, responseSize,
                         "ERR Migration incomplete; source still has %d record(s)",
                         count);
        }
        return;
    }

    if (strcmp(request, "HELP") == 0) {
        snprintf(response, responseSize,
                 "Commands: ADD <integer> | VIEW 1 | VIEW 2 | VIEW ALL | "
                 "MOVE 1 2 | MOVE 2 1 | HELP | QUIT");
        return;
    }

    if (strcmp(request, "QUIT") == 0) {
        snprintf(response, responseSize, "OK Goodbye");
        return;
    }

    snprintf(response, responseSize, "ERR Unknown command. Type HELP.");
}

static void runMaster(int port, const char *ip1, int port1,
                      const char *ip2, int port2)
{
    int listener;

    snprintf(server1IP, sizeof(server1IP), "%s", ip1);
    snprintf(server2IP, sizeof(server2IP), "%s", ip2);
    server1Port = port1;
    server2Port = port2;

    if (!initializeSequence()) {
        fprintf(stderr, "Cannot contact both storage servers. "
                        "Start Server-1 and Server-2 first.\n");
        exit(EXIT_FAILURE);
    }

    listener = createListener(port);
    if (listener < 0)
        exit(EXIT_FAILURE);

    printf("Master listening on port %d\n", port);
    printf("Server-1: %s:%d | Server-2: %s:%d\n",
           server1IP, server1Port, server2IP, server2Port);
    fflush(stdout);

    for (;;) {
        int client = accept(listener, NULL, NULL);
        char request[MAX_LINE];
        char response[MAX_LINE];

        if (client < 0) {
            if (errno == EINTR)
                continue;
            perror("accept");
            continue;
        }

        if (readLine(client, request, sizeof(request))) {
            handleMasterCommand(request, response, sizeof(response));
            sendLine(client, response);
        }

        close(client);
    }
}

static void runClient(const char *masterIP, int masterPort)
{
    char input[MAX_LINE];
    char response[MAX_LINE];

    printf("Connected through Master at %s:%d\n", masterIP, masterPort);
    printf("Type HELP to see commands.\n");

    for (;;) {
        int sock;

        printf("\nDSUC> ");
        fflush(stdout);

        if (fgets(input, sizeof(input), stdin) == NULL)
            break;

        input[strcspn(input, "\r\n")] = '\0';
        if (input[0] == '\0')
            continue;

        sock = connectTo(masterIP, masterPort);
        if (sock < 0) {
            printf("Cannot connect to Master. Check that Master is running "
                   "and the IP/port are correct.\n");
            continue;
        }

        if (!sendLine(sock, input) ||
            !readLine(sock, response, sizeof(response))) {
            printf("No valid response from Master.\n");
            close(sock);
            continue;
        }

        printf("%s\n", response);
        close(sock);

        if (strcmp(input, "QUIT") == 0)
            break;
    }
}

static void printUsage(const char *program)
{
    printf("Usage:\n");
    printf("  %s server1 <port>\n", program);
    printf("  %s server2 <port>\n", program);
    printf("  %s master <port> <server1-ip> <server1-port> "
           "<server2-ip> <server2-port>\n", program);
    printf("  %s client <master-ip> <master-port>\n", program);
}

int main(int argc, char *argv[])
{
    int port, port1, port2;

    if (argc < 2) {
        printUsage(argv[0]);
        return EXIT_FAILURE;
    }

    if (strcmp(argv[1], "server1") == 0 ||
        strcmp(argv[1], "server2") == 0) {
        if (argc != 3 || !parsePort(argv[2], &port)) {
            printUsage(argv[0]);
            return EXIT_FAILURE;
        }

        runServer(port, (strcmp(argv[1], "server1") == 0) ?
                  "Server-1" : "Server-2");
        return EXIT_SUCCESS;
    }

    if (strcmp(argv[1], "master") == 0) {
        if (argc != 7 ||
            !parsePort(argv[2], &port) ||
            !parsePort(argv[4], &port1) ||
            !parsePort(argv[6], &port2)) {
            printUsage(argv[0]);
            return EXIT_FAILURE;
        }

        runMaster(port, argv[3], port1, argv[5], port2);
        return EXIT_SUCCESS;
    }

    if (strcmp(argv[1], "client") == 0) {
        if (argc != 4 || !parsePort(argv[3], &port)) {
            printUsage(argv[0]);
            return EXIT_FAILURE;
        }

        runClient(argv[2], port);
        return EXIT_SUCCESS;
    }

    printUsage(argv[0]);
    return EXIT_FAILURE;
}