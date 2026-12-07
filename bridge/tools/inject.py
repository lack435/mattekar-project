#!/usr/bin/env python3
"""Inject acbridge.dll into the running 32-bit acclient.exe.

Thin wrapper over the native injector `acinject.exe` (ADR 0006 P0). The native
tool is 32-bit like the target, so same-arch CreateRemoteThread + LoadLibraryW
works directly -- no Frida (and no 64-bit->32-bit WOW64 dance) needed. Frida is
no longer a dependency of the inject path; this script just locates and runs the
built injector so the documented command keeps working.

Usage:
    python inject.py                 # default DLL = bridge/Release/acbridge.dll
    python inject.py --dll <path> --process acclient.exe
    python inject.py --pid <n>
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_DLL = os.path.normpath(os.path.join(HERE, "..", "Release", "acbridge.dll"))
INJECTOR = os.path.normpath(os.path.join(HERE, "..", "Release", "acinject.exe"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dll", default=DEFAULT_DLL)
    ap.add_argument("--process", default="acclient.exe")
    ap.add_argument("--pid", type=int, default=None)
    args = ap.parse_args()

    if not os.path.exists(INJECTOR):
        sys.exit(f"injector not found: {INJECTOR}\nbuild it: msbuild "
                 f"bridge\\acinject.vcxproj /p:Configuration=Release /p:Platform=Win32")

    cmd = [INJECTOR, "--dll", os.path.abspath(args.dll)]
    if args.pid is not None:
        cmd += ["--pid", str(args.pid)]
    else:
        cmd += ["--process", args.process]
    return subprocess.call(cmd)


if __name__ == "__main__":
    sys.exit(main())
