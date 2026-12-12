# DSUC Assignment 1: Distributed Linked List

## Project purpose

This project implements the assignment's distributed linked-list system using three Tiny Core Linux virtual machines and one Windows client machine.

The machines and their responsibilities are:

| Machine | Program role | Responsibility |
| --- | --- | --- |
| Server-1 VM | `server-1` | Stores even integers in a linked list. |
| Server-2 VM | `server-2` | Stores odd integers in a linked list. |
| Master VM | `master` | The only machine contacted by the client. It routes inserts, serves queries, and coordinates migrations. |
| Windows host | `client.py` | Command-line client. It sends requests only to Master. |

This meets the professor's required architecture: the client is unaware of Server-1 and Server-2, while Master communicates with both servers.

## Professor requirements and implementation

| Requirement | Implementation |
| --- | --- |
| Linked-list node creation | `createLinkedListNode(int item)` allocates a node. |
| Check whether list starts | `checkStartNode()` returns `0` for an empty list and non-zero otherwise. |
| Insert into linked list | `insertLinkedListNode()` appends the prepared node. |
| Display linked list | `displayLinkedList()` prints a list in its insertion order. |
| Migration function | `migrateLinkedList(int x, int y)` asks source server `x` for all values and appends them to destination server `y` in source-list order. |
| Even-number storage | Master sends even integers to Server-1. |
| Odd-number storage | Master sends odd integers to Server-2. |
| Client communicates only with Master | `client.py` takes only Master address/port. It has no Server-1 or Server-2 address. |
| View Server-1 | Client command `view 1`; Master asks Server-1 for its current list. |
| View Server-2 | Client command `view 2`; Master asks Server-2 for its current list. |
| View all in arrival order | `view all`; Master retains an arrival-history linked list. |
| Server-1 to Server-2 migration | `move 1 2`. |
| Server-2 to Server-1 migration | `move 2 1`. |

## Files submitted

| File | Purpose |
| --- | --- |
| `common.c` | One C source file used unchanged on all three VMs. Its startup role decides whether it is Server-1, Server-2, or Master. |
| `client.py` | Interactive Python CLI run from Windows. |
| `final_readme.md` | Complete technical and setup documentation. |
| `final_chat_history.md` | Recorded development conversation, AI disclosure, decisions, and troubleshooting chronology. |

## How `common.c` works

### One source file, three roles

Compile the same source on every VM. The role is selected when the program starts:

```sh
# Server-1 VM
./common server-1 5001

# Server-2 VM
./common server-2 5002

# Master VM
./common master 5000 <SERVER1_ENDPOINT> 5001 <SERVER2_ENDPOINT> 5002
```

Each role opens a TCP listening socket. The C socket code uses IPv4 and `AI_PASSIVE`, which binds the listening program to all local network interfaces (`0.0.0.0`). Thus, no source-code change is necessary to expose a server to its network; routing and VMware port-forwarding determine whether another machine can reach it.

### Data-server commands

Master uses small internal TCP messages to communicate with the data servers:

| Internal command | Server action |
| --- | --- |
| `ADD <integer>` | Append the value to that server's linked list and reply `OK`. |
| `LIST` | Reply with `VALUES` followed by the list items in order. |
| `TAKE` | Reply with list values and then clear the list. Used during migration. |

Each Master-to-data-server connection processes one command, sends a one-line reply, and closes. The connection has a two-second send/receive timeout. This prevents a `view 1` or `view 2` request from blocking forever when a data-server route is wrong or unreachable.

### Master routing and arrival order

For `PUT <integer>`, Master tests whether the number is divisible by two:

- even number: sends `ADD` to Server-1;
- odd number: sends `ADD` to Server-2.

After successful storage, Master also appends the integer to its own arrival-history linked list. This is why `view all` reports original client order even after items have been migrated between servers.

For example, after inserting:

```text
2, 4, 1, 3, 5, 6, 9, 10, 67
```

the state is:

```text
Server-1: 2 4 6 10
Server-2: 1 3 5 9 67
All:      2 4 1 3 5 6 9 10 67
```

If `move 1 2` is run, Server-1 becomes empty and its values are appended to the current Server-2 list:

```text
Server-1: (empty)
Server-2: 1 3 5 9 67 2 4 6 10
All:      2 4 1 3 5 6 9 10 67
```

## How `client.py` works

Run the Python client on the Windows host:

```powershell
python client.py <MASTER_ADDRESS>
```

For a port other than `5000`:

```powershell
python client.py <MASTER_ADDRESS> --port <MASTER_PORT>
```

The client opens a TCP connection to Master for each entered command, prints the one-line response, and closes the connection. It validates basic command syntax locally but does not implement storage rules; Master remains responsible for routing and processing.

Available client commands:

| Command | Result |
| --- | --- |
| `put <integer>` | Insert an integer through Master. |
| `view 1` | Show current Server-1 values through Master. |
| `view 2` | Show current Server-2 values through Master. |
| `view all` | Show values in original client arrival order. |
| `move 1 2` | Move all Server-1 values to Server-2. |
| `move 2 1` | Move all Server-2 values to Server-1. |
| `help` | Show protocol commands. |
| `quit` | End the client program. |

## Setup and compilation on Tiny Core Linux

### 1. Determine addresses

On every VM, run:

```sh
ifconfig
```

Record the actual VM IP addresses. Do not use `127.0.0.1` for another VM. `127.0.0.1` always means the machine where the command is run.

### 2. Obtain the source file on each VM

Copy-and-paste of `common.c` from the Windows host to the VMs did not work reliably in this setup. Therefore, after installing the necessary `wget` certificate support, the identical C source was downloaded on each VM from this project URL:

[https://uptac.onrender.com/static/common.c](https://uptac.onrender.com/static/common.c)

The exact package/command may depend on the Tiny Core version. The important requirement is that `wget` trusts the HTTPS certificate before downloading. A typical sequence is:

```sh
tce-load -wi wget
tce-load -wi ca-certificates
wget -O common.c https://uptac.onrender.com/static/common.c
```

If the local Tiny Core repository uses a different certificate-extension name, install its CA-certificate package first, then repeat `wget`. Confirm the download before compiling:

```sh
ls -l common.c
head -n 5 common.c
```

### 3. Install GCC when required

Check whether GCC is already installed:

```sh
gcc --version
```

If `gcc` is unavailable, install Tiny Core's compilation extension:

```sh
tce-load -wi compiletc
```

If the terminal still cannot find `gcc`, reopen the terminal or load the environment:

```sh
source /usr/local/etc/profile.d/compiletc
```

### 4. Compile on all three VMs

On Server-1, Server-2, and Master, run:

```sh
gcc -Wall -Wextra -O2 -o common common.c
```

Successful compilation normally has no output. Verify that the executable exists:

```sh
ls -l common
```

Whenever `common.c` is updated, repeat the download/copy and compile command on every VM, stop the old process with `Ctrl+C`, and start the new executable. This is especially important for the one-command connection and two-second timeout correction described above.

## Networking and port forwarding

### Important distinction: bind address versus connection address

`0.0.0.0` means “listen on every local interface.” It is correct for a server to bind to it. It is not a remote machine address and must never be used as a destination in Master or `client.py`.

Wrong:

```sh
./common master 5000 0.0.0.0 5001 0.0.0.0 5002
```

Correct concept:

```sh
./common master 5000 <REACHABLE_SERVER1_ADDRESS> 5001 <REACHABLE_SERVER2_ADDRESS> 5002
```

The two server addresses must be routes Master can actually reach. They may be private VM addresses on the same virtual network, or a Windows-host address plus appropriate forwarded ports if the VMware configuration permits that route.

### Why port forwarding was used

In this setup, direct connections to the VMs were not available from the required machines. Attempting to connect to `0.0.0.0` did not work because it is not a routable destination. Port forwarding was configured for the required VM service ports so the Windows host/client can reach the Master service and the VMs can be reached through their configured forwarded routes.

Use one unique host-to-guest mapping for each service:

| Service | Guest port | Example host-forwarded port |
| --- | ---: | ---: |
| Master | 5000 | 5000 |
| Server-1 | 5001 | 5001 |
| Server-2 | 5002 | 5002 |

The exact forwarding configuration is done in VMware's virtual-network/NAT settings. Map each host port to the corresponding VM and guest port. Do not assign one host port to two VMs.

### Start commands for a port-forwarded setup

First start the data servers:

```sh
# On Server-1
./common server-1 5001

# On Server-2
./common server-2 5002
```

Then start Master using endpoints that Master itself can reach. Prefer direct VM addresses if Master can reach them:

```sh
./common master 5000 <SERVER1_VM_IP> 5001 <SERVER2_VM_IP> 5002
```

If the only working path from Master to the data VMs is through host forwarding, use the Windows host's reachable IP address and the forwarded data-server ports:

```sh
./common master 5000 <WINDOWS_HOST_IP> 5001 <WINDOWS_HOST_IP> 5002
```

This second command is valid only if the Master VM can reach the Windows host's forwarded ports. Use the addresses and ports that were confirmed by testing from the Master VM.

Finally, run the Windows client against the forwarded Master port:

```powershell
python client.py 127.0.0.1 --port 5000
```

Use `127.0.0.1` in this Windows command only when VMware forwards Windows host port `5000` to Master guest port `5000`. If the Master VM has a directly reachable IP, use that IP instead.

### Connectivity checks

On each server VM, confirm that the role is listening:

```sh
netstat -ltn | grep 5001   # Server-1
netstat -ltn | grep 5002   # Server-2
netstat -ltn | grep 5000   # Master
```

The listener should show `0.0.0.0:<port>` or an equivalent all-interface entry.

From Master, check each data-server path before using `view 1` or `view 2`:

```sh
printf "LIST\n" | nc -w 3 <SERVER1_ENDPOINT> 5001
printf "LIST\n" | nc -w 3 <SERVER2_ENDPOINT> 5002
```

Expected response:

```text
VALUES
```

or, after inserts:

```text
VALUES 2 4 6 10
```

If `nc` is unavailable on Tiny Core, install it or use `telnet <endpoint> <port>` and manually type `LIST` followed by Enter. A timeout proves the Master-to-server address, port forwarding, firewall, or service startup is incorrect; it is not a `client.py` issue.

From Windows, test the client-to-Master path:

```powershell
Test-NetConnection 127.0.0.1 -Port 5000
```

Replace `127.0.0.1` if a directly reachable Master VM address is used.

## Demonstration procedure

Start Server-1, Server-2, and Master in that order. Then run the Windows client and enter:

```text
put 2
put 4
put 1
put 3
put 5
put 6
put 9
put 10
put 67
view 1
view 2
view all
move 1 2
view 1
view 2
view all
move 2 1
view 1
view 2
quit
```

Before migration, expected output is:

```text
view 1   -> VALUES 2 4 6 10
view 2   -> VALUES 1 3 5 9 67
view all -> VALUES 2 4 1 3 5 6 9 10 67
```

After `move 1 2`, expected output is:

```text
view 1   -> VALUES
view 2   -> VALUES 1 3 5 9 67 2 4 6 10
view all -> VALUES 2 4 1 3 5 6 9 10 67
```

## Troubleshooting reference

| Symptom | Likely cause | Resolution |
| --- | --- | --- |
| Windows client cannot connect to Master | Master not running, wrong host port, missing forwarding rule, or wrong Windows address. | Confirm Master listener, VMware port-forward rule, then run `Test-NetConnection`. |
| `view all` works but `view 1`/`view 2` times out | Windows can reach Master, but Master cannot reach a data server. | Test `LIST` from Master with `nc`; correct Master startup endpoints, data-server process, or forwarding rule. Recompile/restart all VMs with the current source. |
| Master was started with `0.0.0.0` for Server-1/2 | `0.0.0.0` is not a destination address. | Restart Master using the reachable Server-1 and Server-2 endpoints. |
| `ERROR Server-1 is unavailable` or `ERROR Server-2 is unavailable` | Data server process stopped or Master route is invalid. | Start the named data server and test Master-to-server connectivity. |
| `Connection refused` | No listener at the requested address/port. | Start the correct role and verify `netstat -ltn`. |
| `wget` fails with a certificate error | Tiny Core lacks trusted CA certificates. | Install the CA-certificate extension, then download again. |
| Compiler not found | GCC extension is missing. | Run `tce-load -wi compiletc`, reopen shell, and rerun `gcc --version`. |

## Development chronology and issues resolved

1. The project requirements were reviewed: three VMs, linked-list storage split by parity, Master-only client communication, individual/all views, and bidirectional migration.
2. A single role-based C program and a separate Windows Python client were created. The source uses `server-1`, `server-2`, and `master` command-line roles.
3. Setup and client-usage notes were prepared, including the required AI-use disclosure and a prescribed demonstration sequence.
4. Source transfer by normal copy/paste from host to Tiny Core VMs was unreliable. The C source was instead made available from [the project download URL](https://uptac.onrender.com/static/common.c) and downloaded with `wget` after installing the required HTTPS certificate support.
5. Direct VM connectivity to the required ports was not available. `0.0.0.0` was initially considered as an address, but it was clarified that it is only a bind address. VMware port forwarding was configured for Master, Server-1, and Server-2 service ports.
6. `put` and `view all` worked through Master, proving the client-to-Master path and Master arrival history. `view 1` and `view 2` timed out, isolating the problem to Master-to-data-server connectivity and request handling.
7. The program was hardened so that a data-server connection handles one command and then closes, while Master-to-server I/O has a two-second timeout. The required operational correction is to compile this current `common.c` on all VMs, restart the roles, and verify both data-server endpoints from Master before the final demo.

## AI-use disclosure

AI tool used: ChatGPT Codex (OpenAI), on 12 December 2026.

Initial prompt:

> write a common common.c script which i can give to Server-1, Server-2 and Master with a role parameter and also write a client.py cli in python, keep code minimal and easy to understand and stick to professor requirements. i have created 3 vms Server-1, Server-2 and Master all are running on the same host machine in vmware oracle (tiny core linux), python client will be run on the host machine (windows).

AI-generated portions are marked at the top of `common.c` and `client.py`. The generated result included the role-based C implementation, Windows Python client, setup instructions, troubleshooting documentation, and this consolidated record. Before submission, add every group member's name, roll number, actual VM test result, and any manual changes below.

| Student/group members | Manual changes after review | Final VM test result and date |
| --- | --- | --- |
| [add names and roll numbers] | [add changes, or write None] | [add result and date] |
