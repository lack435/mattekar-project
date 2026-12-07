"""Produce an ASCII cvdump dump from a PDB (ADR 0009 port of dump_pdb.ps1).

cvdump emits ASCII; we capture stdout as bytes and write them verbatim (valid UTF-8, no
BOM, half the size of PowerShell's UTF-16 `>` redirection and easy to parse). cvdump
defaults to the in-repo, opt-in tool at re-tools/cvdump.exe (setup.bat --with-re).

  py re/tools/dump_pdb.py "C:\\Turbine\\Asheron's Call\\acclient.pdb" -o pdb-types.txt
"""

import argparse
import os
import subprocess
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import _provision as p  # noqa: E402


def dump(pdb, out="pdb-types.txt", cvdump=None, flags="-t"):
    cvdump = cvdump or os.path.join(p.RE_TOOLS, "cvdump.exe")
    if not os.path.exists(cvdump):
        p.die(f"cvdump.exe not found at {cvdump}\n"
              "    Provision it first: py re/tools/fetch_tools.py (or setup.bat --with-re).")
    if not os.path.exists(pdb):
        p.die(f"PDB not found at {pdb}")
    # Capture stdout as bytes (ASCII) and write verbatim. flags may be multi-token (e.g. "-t").
    proc = subprocess.run([cvdump, *flags.split(), pdb], stdout=subprocess.PIPE)
    with open(out, "wb") as f:
        f.write(proc.stdout)
    if proc.returncode != 0:
        p.warn(f"cvdump exited {proc.returncode}; {out} may be empty/partial "
               f"({len(proc.stdout)} bytes) -- is the PDB valid?")
    else:
        p.log(f"wrote {len(proc.stdout) / (1024*1024):.1f} MB to {out}")
    return proc.returncode


def main():
    ap = argparse.ArgumentParser(description="cvdump a PDB to an ASCII text dump (ADR 0009).")
    ap.add_argument("pdb", help="path to the .pdb file")
    ap.add_argument("-o", "--out", default="pdb-types.txt", help="output file (default pdb-types.txt)")
    ap.add_argument("--cvdump", default=None, help="cvdump.exe (default re-tools/cvdump.exe)")
    ap.add_argument("--flags", default="-t", help="cvdump flags: -t types, -s symbols, -l lines (default -t)")
    args = ap.parse_args()
    sys.exit(dump(args.pdb, args.out, args.cvdump, args.flags))


if __name__ == "__main__":
    main()
