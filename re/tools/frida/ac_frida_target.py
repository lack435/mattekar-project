"""Attach Frida to THIS checkout's client, by pid (#4718).

`frida.attach("acclient.exe")` picks an arbitrary process when two checkouts each run a client on
the machine, so a probe could hook the other checkout's live session. Every script here attaches
through this module instead:

    import ac_frida_target
    session = ac_frida_target.attach()

It asks the stack (stack/stack_process.client_pids: other checkouts' clients are left out, and a
client that could be another checkout's starting one makes the answer unknown) and attaches to the
one client that is this checkout's. No client raises frida.ProcessNotFoundError, as attaching by
name did; an unknown or ambiguous answer refuses rather than guessing. A process name other than
acclient.exe (a script's --process override) is attached to by name, as before.

Only this module and mcp/frida_actions.py call frida.attach (the source-hygiene guard, rule 12).
"""
from __future__ import annotations

import os
import sys

CLIENT_IMAGE = "acclient.exe"
_STACK = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "stack"))


class AmbiguousClient(RuntimeError):
    """Which client is this checkout's cannot be told; nothing was attached."""


def client_pid() -> int | None:
    """This checkout's one running client, or None when it has none. Raises AmbiguousClient when
    ownership is unknown or this checkout has more than one client."""
    if _STACK not in sys.path:
        sys.path.insert(0, _STACK)
    import stack_process
    try:
        pids = stack_process.client_pids()
    except OSError as exc:
        raise AmbiguousClient(f"cannot tell which {CLIENT_IMAGE} is this checkout's ({exc})") from exc
    if not pids:
        return None
    if len(pids) > 1:
        raise AmbiguousClient(f"{len(pids)} {CLIENT_IMAGE} processes are this checkout's ({pids}); "
                              "close the extra one first")
    return pids[0]


def main() -> int:
    """`python ac_frida_target.py` prints this checkout's client pid, for the frida CLI:
    `frida -p <pid> -l ac_inspect.js`. Exit 1 when it has none, 2 when it cannot be told."""
    try:
        pid = client_pid()
    except AmbiguousClient as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    if pid is None:
        print(f"error: {CLIENT_IMAGE} is not running", file=sys.stderr)
        return 1
    print(pid)
    return 0


def attach_with_pid():
    """(session, pid): attach to this checkout's client and say which pid that was."""
    import frida
    pid = client_pid()
    if pid is None:
        raise frida.ProcessNotFoundError(f"{CLIENT_IMAGE} is not running")
    return frida.attach(pid), pid


def attach(process: str = CLIENT_IMAGE):
    """frida.attach() to this checkout's client (or, for another image name, to that process)."""
    if process.lower() != CLIENT_IMAGE:
        import frida
        return frida.attach(process)
    return attach_with_pid()[0]


if __name__ == "__main__":
    sys.exit(main())
