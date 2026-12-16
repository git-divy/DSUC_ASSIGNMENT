/*
 * AI-GENERATED SECTION (ChatGPT Codex): the complete program below was
 * generated from the student's recorded prompt. Review, understand, and edit
 * it before submission; see final_chat_history.md for the disclosure record.
 *
 * DSUC Assignment 1 - one program, three roles.
 * Build: gcc -Wall -Wextra -O2 -o common common.c
 *
 * Server-1: ./common server-1 5001
 * Server-2: ./common server-2 5002
 * Master:   ./common master 5000 <server1-ip> 5001 <server2-ip> 5002
 *
 * The protocol intentionally uses one short text command per TCP line so that
 * client.py can be run unchanged from Windows.
 */

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define LINE 4096

typedef struct Node {
    int item;
    struct Node *next;
} Node;

static Node *start = NULL, *last = NULL, *newNode = NULL;
static char server1Host[256], server1Port[16], server2Host[256], server2Port[16];
static const char *roleName;

/* Required linked-list functions from the question. */
void createLinkedListNode(int item) {
    newNode = malloc(sizeof(*newNode));
    if (newNode == NULL) { perror("malloc"); exit(1); }
    newNode->item = item;
    newNode->next = NULL;
}

int checkStartNode(void) { return start != NULL; }

int insertLinkedListNode(void) {
    if (newNode == NULL) return -1;
    if (!checkStartNode()) start = newNode;
    else last->next = newNode;
    last = newNode;
    newNode = NULL;
    return 0;
}

void displayLinkedList(void) {
    Node *p;
    if (start == NULL) printf("(empty)");
    for (p = start; p != NULL; p = p->next) printf("%d ", p->item);
    printf("\n");
}

static void printState(const char *action) {
    printf("[%s] %s | values: ", roleName, action);
    displayLinkedList();
    fflush(stdout);
}

static void sendAll(int fd, const char *text) {
    size_t remaining = strlen(text);
    while (remaining) {
        ssize_t n = send(fd, text, remaining, 0);
        if (n <= 0) return;
        text += n;
        remaining -= (size_t)n;
    }
}

static int readLine(int fd, char *out, size_t size) {
    size_t used = 0;
    while (used + 1 < size) {
        char c;
        ssize_t n = recv(fd, &c, 1, 0);
        if (n <= 0) return 0;
        if (c == '\n') break;
        if (c != '\r') out[used++] = c;
    }
    out[used] = '\0';
    return 1;
}

static int listenOn(const char *port) {
    struct addrinfo hints, *result, *p;
    int fd = -1, yes = 1;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;
    if (getaddrinfo(NULL, port, &hints, &result) != 0) return -1;
    for (p = result; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        if (bind(fd, p->ai_addr, p->ai_addrlen) == 0 && listen(fd, 8) == 0) break;
        close(fd); fd = -1;
    }
    freeaddrinfo(result);
    if (fd >= 0) {
        struct timeval timeout = {2, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    }
    return fd;
}

static int connectTo(const char *host, const char *port) {
    struct addrinfo hints, *result, *p;
    int fd = -1;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &result) != 0) return -1;
    for (p = result; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd >= 0 && connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        if (fd >= 0) close(fd);
        fd = -1;
    }
    freeaddrinfo(result);
    return fd;
}

/* Send one command to a data server and receive its one-line reply. */
static int askServer(int which, const char *command, char *reply, size_t size) {
    const char *host = which == 1 ? server1Host : server2Host;
    const char *port = which == 1 ? server1Port : server2Port;
    int fd = connectTo(host, port);
    if (fd < 0) return 0;
    sendAll(fd, command);
    int ok = readLine(fd, reply, size);
    close(fd);
    return ok;
}

/* Server command LIST returns: VALUES <items>; TAKE returns then clears list. */
static void listToText(char *out, size_t size, int clearAfter) {
    Node *p = start;
    size_t used = (size_t)snprintf(out, size, "VALUES");
    while (p != NULL && used + 32 < size) {
        used += (size_t)snprintf(out + used, size - used, " %d", p->item);
        p = p->next;
    }
    snprintf(out + used, size - used, "\n");
    if (clearAfter) {
        while (start != NULL) {
            Node *old = start;
            start = start->next;
            free(old);
        }
        last = NULL;
    }
}

static void runDataServer(int client) {
    char line[LINE], reply[LINE], action[64];
    int item;
    /* Master opens one connection per command; reply, then close it. */
    if (!readLine(client, line, sizeof(line))) return;
    if (sscanf(line, "ADD %d", &item) == 1) {
        createLinkedListNode(item);
        insertLinkedListNode();
        snprintf(action, sizeof(action), "stored %d", item);
        printState(action);
        sendAll(client, "OK\n");
    } else if (strcmp(line, "LIST") == 0) {
        printState("view requested");
        listToText(reply, sizeof(reply), 0);
        sendAll(client, reply);
    } else if (strcmp(line, "TAKE") == 0) {
        listToText(reply, sizeof(reply), 1);
        printState("items moved out");
        sendAll(client, reply);
    } else {
        sendAll(client, "ERROR unknown server command\n");
    }
}

/* Master has its own arrival history, so VIEW ALL still works after migration. */
static Node *arrivalStart = NULL, *arrivalLast = NULL;
static void rememberArrival(int item) {
    Node *n = malloc(sizeof(*n));
    if (n == NULL) { perror("malloc"); exit(1); }
    n->item = item; n->next = NULL;
    if (arrivalStart == NULL) arrivalStart = n; else arrivalLast->next = n;
    arrivalLast = n;
}
static void arrivalToText(char *out, size_t size) {
    Node *p = arrivalStart;
    size_t used = (size_t)snprintf(out, size, "VALUES");
    while (p != NULL && used + 32 < size) {
        used += (size_t)snprintf(out + used, size - used, " %d", p->item);
        p = p->next;
    }
    snprintf(out + used, size - used, "\n");
}

static void printMaster(const char *action) {
    printf("[master] %s\n", action);
    fflush(stdout);
}

/* Required migration function. The Master moves every item, in source order. */
void migrateLinkedList(int x, int y) {
    char reply[LINE], command[64];
    char *token;
    if (!askServer(x, "TAKE\n", reply, sizeof(reply))) return;
    token = strtok(reply, " ");              /* VALUES */
    while ((token = strtok(NULL, " ")) != NULL) {
        snprintf(command, sizeof(command), "ADD %d\n", atoi(token));
        if (!askServer(y, command, reply, sizeof(reply))) return;
    }
}

static void runMaster(int client) {
    char line[LINE], reply[LINE], command[64];
    while (readLine(client, line, sizeof(line))) {
        int item, a, b, target;
        if (sscanf(line, "PUT %d", &item) == 1) {
            target = (item % 2 == 0) ? 1 : 2;
            snprintf(command, sizeof(command), "ADD %d\n", item);
            if (askServer(target, command, reply, sizeof(reply)) && strcmp(reply, "OK") == 0) {
                rememberArrival(item);
                snprintf(command, sizeof(command), "PUT %d -> Server-%d", item, target);
                printMaster(command);
                snprintf(reply, sizeof(reply), "OK stored on Server-%d\n", target);
            } else snprintf(reply, sizeof(reply), "ERROR Server-%d is unavailable\n", target);
            sendAll(client, reply);
        } else if (sscanf(line, "VIEW %d", &a) == 1 && (a == 1 || a == 2)) {
            snprintf(command, sizeof(command), "VIEW Server-%d", a);
            printMaster(command);
            if (askServer(a, "LIST\n", reply, sizeof(reply))) sendAll(client, reply);
            else sendAll(client, "ERROR data server is unavailable\n");
        } else if (strcmp(line, "VIEW ALL") == 0) {
            printMaster("VIEW ALL (arrival order)");
            arrivalToText(reply, sizeof(reply));
            sendAll(client, reply);
        } else if (sscanf(line, "MOVE %d %d", &a, &b) == 2 &&
                   (a == 1 || a == 2) && (b == 1 || b == 2) && a != b) {
            migrateLinkedList(a, b);
            snprintf(command, sizeof(command), "MOVE Server-%d -> Server-%d", a, b);
            printMaster(command);
            snprintf(reply, sizeof(reply), "OK moved Server-%d to Server-%d\n", a, b);
            sendAll(client, reply);
        } else if (strcmp(line, "HELP") == 0) {
            sendAll(client, "Commands: PUT <integer> | VIEW 1 | VIEW 2 | VIEW ALL | MOVE 1 2 | MOVE 2 1 | QUIT\n");
        } else if (strcmp(line, "QUIT") == 0) {
            sendAll(client, "BYE\n");
            return;
        } else sendAll(client, "ERROR unknown command; send HELP\n");
    }
}

int main(int argc, char **argv) {
    int listener;
    if (argc < 3) {
        fprintf(stderr, "Usage: %s server-1|server-2 <port>\n       %s master <port> <server1-ip> <server1-port> <server2-ip> <server2-port>\n", argv[0], argv[0]);
        return 1;
    }
    if (strcmp(argv[1], "master") == 0) {
        if (argc != 7) { fprintf(stderr, "Master needs both server IPs and ports.\n"); return 1; }
        snprintf(server1Host, sizeof(server1Host), "%s", argv[3]);
        snprintf(server1Port, sizeof(server1Port), "%s", argv[4]);
        snprintf(server2Host, sizeof(server2Host), "%s", argv[5]);
        snprintf(server2Port, sizeof(server2Port), "%s", argv[6]);
    } else if (strcmp(argv[1], "server-1") != 0 && strcmp(argv[1], "server-2") != 0) {
        fprintf(stderr, "Role must be server-1, server-2, or master.\n"); return 1;
    }
    listener = listenOn(argv[2]);
    if (listener < 0) { perror("listen"); return 1; }
    roleName = argv[1];
    printf("%s listening on port %s\n", argv[1], argv[2]);
    if (strcmp(roleName, "master") != 0) printState("ready");
    while (1) {
        int client = accept(listener, NULL, NULL);
        if (client < 0) continue;
        if (strcmp(argv[1], "master") == 0) runMaster(client); else runDataServer(client);
        close(client);
    }
}
