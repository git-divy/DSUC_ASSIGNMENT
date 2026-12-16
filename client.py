"""AI-GENERATED SECTION (ChatGPT Codex); see AI_USAGE.md.

Windows CLI client for the DSUC distributed linked-list assignment.
"""

import argparse
import socket


def request(host, port, message):
    """Send exactly one command to Master and return its one-line response."""
    with socket.create_connection((host, port), timeout=5) as sock:
        sock.sendall((message + "\n").encode())
        data = b""
        while not data.endswith(b"\n"):
            part = sock.recv(4096)
            if not part:
                break
            data += part
    return data.decode().strip()


def to_master_command(text):
    words = text.strip().split()
    if not words:
        return None
    if words[0].lower() == "put" and len(words) == 2:
        int(words[1])                         # validate before sending
        return f"PUT {words[1]}"
    if [w.lower() for w in words] in (["view", "1"], ["view", "2"], ["view", "all"]):
        return "VIEW " + words[1].upper()
    if len(words) == 3 and words[0].lower() == "move" and words[1:] in (["1", "2"], ["2", "1"]):
        return "MOVE " + words[1] + " " + words[2]
    if words[0].lower() in ("help", "quit", "exit") and len(words) == 1:
        return "QUIT" if words[0].lower() == "exit" else words[0].upper()
    raise ValueError("Use: put <integer>, view 1, view 2, view all, move 1 2, move 2 1, help, quit")


def show_response(command, response):
    if command.startswith("VIEW ") and response.startswith("VALUES"):
        return "VALUES {" + ", ".join(response.split()[1:]) + "}"
    return response


def main():
    parser = argparse.ArgumentParser(description="Client that talks only to Master")
    parser.add_argument("master_ip", help="IP address of the Master VM")
    parser.add_argument("--port", type=int, default=5000, help="Master port (default: 5000)")
    args = parser.parse_args()

    print(f"Connected commands will be sent only to Master at {args.master_ip}:{args.port}")
    print("Type 'help' for commands.")
    while True:
        try:
            command = to_master_command(input("dsuc> "))
            if command is None:
                continue
            print(show_response(command, request(args.master_ip, args.port, command)))
            if command == "QUIT":
                break
        except ValueError as error:
            print(error)
        except (OSError, socket.timeout) as error:
            print(f"Network error: {error}")


if __name__ == "__main__":
    main()
