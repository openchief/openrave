#!/usr/bin/env python3
"""Control a running OpenRave built with the hooks feature (src/app/DevHooks.h).

    python3 scripts/hooks.py state "key=Down" "click=favoritesButton" "shot=/tmp/a.png"
    python3 scripts/hooks.py            # no commands: read them from stdin, one per line

Finds the app through <home>/hooks.json (OPENRAVE_HOME, else ~/.openrave), which the app writes while it runs:
the local socket's name and a token. Sends the token, then each command; prints each answer ("ok ..." or "error ...").
Exits 1 if any command answered "error".
"""
import json
import os
import socket
import sys


def connect(path):
    if os.name == "nt":  # a named pipe: \\.\pipe\openrave-hooks-<pid>
        pipe = open(path, "r+b", buffering=0)
        return pipe.write, lambda: pipe.readline().decode()
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(path)
    reader = s.makefile("r", encoding="utf-8")
    return s.sendall, reader.readline


def main(commands):
    home = os.environ.get("OPENRAVE_HOME") or os.path.join(os.path.expanduser("~"), ".openrave")
    try:
        with open(os.path.join(home, "hooks.json"), encoding="utf-8") as f:
            info = json.load(f)
    except OSError:
        sys.exit(f"no app to control for {home} (no hooks.json): run a build with FEATURES=hooks, with Allow hooks on in its Settings")
    try:
        send, read = connect(info["socket"])
    except OSError:  # the app was killed rather than quit, so it couldn't remove hooks.json
        sys.exit(f"the app isn't running any more (stale {os.path.join(home, 'hooks.json')})")
    send((info["token"] + "\n").encode())
    if not read().startswith("ok"):
        sys.exit("the app refused the token (a stale hooks.json?)")
    failed = False
    for command in commands if commands else (line.strip() for line in sys.stdin):
        if not command:
            continue
        send((command + "\n").encode())
        answer = read().rstrip("\n")
        if not answer:
            sys.exit("the app closed the connection")
        print(answer, flush=True)
        failed |= answer.startswith("error")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main(sys.argv[1:])
