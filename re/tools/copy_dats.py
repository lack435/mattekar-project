"""Cache the AC client .dat files outside the locked live install (ADR 0009 port of
copy-dats.ps1).

A running acclient.exe holds client_*.dat open, so datpipe cannot read the live install
while a character is in-world. The dats never change (the game is abandoned), so we keep
ONE permanent copy under the repo (<repo>/dat, gitignored) and point datpipe at it with
`--dat <cache>`. Idempotent: a file already cached at the same byte size is skipped.

  py re/tools/copy_dats.py                    # populate the cache
  datpipe <cmd> --dat <repo>/dat              # then point datpipe at it

Override via env: AC_DAT_SRC (live install), AC_DAT_CACHE (destination).
"""

import argparse
import os
import shutil
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import _provision as p  # noqa: E402

# The production pipeline also reads client-authored pre-world art/lore from the language DAT.
DATS = ["client_portal.dat", "client_highres.dat", "client_cell_1.dat",
        "client_local_English.dat"]


def copy_dats(src=None, cache=None):
    src = src or os.environ.get("AC_DAT_SRC", p.DAT_RETAIL)
    cache = cache or os.environ.get("AC_DAT_CACHE", p.DAT_CACHE)
    os.makedirs(cache, exist_ok=True)
    missing_src = []
    for name in DATS:
        s = os.path.join(src, name)
        d = os.path.join(cache, name)
        if not os.path.exists(s):
            p.warn(f"missing source: {s} (skipping)")
            missing_src.append(name)
            continue
        ssize = os.path.getsize(s)
        if os.path.exists(d) and os.path.getsize(d) == ssize:
            p.log(f"cached (up to date): {name}")
            continue
        p.log(f"copying {name} ({ssize / (1024*1024):.0f} MB)...")
        shutil.copy2(s, d)
    p.log(f"dat cache ready: {cache}")
    return missing_src


def main():
    ap = argparse.ArgumentParser(description="Cache AC .dat files under <repo>/dat.")
    ap.add_argument("--src", default=None, help=f"live install (default {p.DAT_RETAIL})")
    ap.add_argument("--cache", default=None, help=f"destination (default {p.DAT_CACHE})")
    args = ap.parse_args()
    # Missing sources are reported (warn) but non-fatal here -- bootstrap decides.
    copy_dats(args.src, args.cache)
    sys.exit(0)


if __name__ == "__main__":
    main()
