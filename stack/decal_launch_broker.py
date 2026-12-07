#!/usr/bin/env python3
"""One-shot pid-verified broker for Decal launches outside the Codex job."""

import argparse
import ctypes
import json
import os
import subprocess
import threading
from ctypes import wintypes
from multiprocessing.connection import Listener


_kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
_kernel32.GetNamedPipeClientProcessId.restype = wintypes.BOOL
_kernel32.GetNamedPipeClientProcessId.argtypes = (
    wintypes.HANDLE, ctypes.POINTER(wintypes.ULONG))


def _text(value):
    if value is None:
        return ""
    return value if isinstance(value, str) else value.decode("utf-8", errors="replace")


def run_request(request):
    cmd = request["cmd"]
    cwd = request["cwd"]
    timeout = float(request["timeout"])
    output_limit = int(request["output_limit"])
    env = {**os.environ, **request.get("env", {})}
    for key in request.get("unset", []):
        env.pop(key, None)
    try:
        result = subprocess.run(
            cmd, stdin=subprocess.DEVNULL, capture_output=True, text=True,
            errors="replace", timeout=timeout, cwd=cwd, env=env,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
        )
    except subprocess.TimeoutExpired as exc:
        output = _text(exc.stdout) + _text(exc.stderr)
        return {
            "returncode": None,
            "output": output[-output_limit:] + f"\n<timed out after {timeout:g}s>",
        }
    except OSError as exc:
        return {"returncode": None, "output": f"broker could not run ac_login: {exc}"}
    output = (result.stdout or "") + (result.stderr or "")
    return {"returncode": result.returncode, "output": output[-output_limit:]}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--pipe", required=True)
    parser.add_argument("--parent-pid", required=True, type=int)
    args = parser.parse_args()
    watchdog = threading.Timer(20, lambda: os._exit(3))
    watchdog.daemon = True
    watchdog.start()
    try:
        with Listener(args.pipe, family="AF_PIPE", authkey=None) as listener:
            connection = listener.accept()
        watchdog.cancel()
        with connection:
            client_pid = wintypes.ULONG()
            if not _kernel32.GetNamedPipeClientProcessId(
                    connection.fileno(), ctypes.byref(client_pid)):
                return 2
            if client_pid.value != args.parent_pid:
                return 2
            request = json.loads(
                connection.recv_bytes(1024 * 1024).decode("utf-8"))
            if not isinstance(request, dict):
                connection.send_bytes(json.dumps({
                    "returncode": None, "output": "invalid broker request"}).encode("utf-8"))
                return 2
            connection.send_bytes(
                json.dumps(run_request(request)).encode("utf-8"))
    except (OSError, EOFError, UnicodeError, json.JSONDecodeError):
        return 1
    finally:
        watchdog.cancel()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
