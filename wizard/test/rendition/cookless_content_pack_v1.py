r"""Fast stub for the wizard's default cookless processor selection.

It mirrors only the stable [ACPACK] marker and exit-code contract; no content work runs.
"""

import argparse
import os
import sys
import time


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--dat", required=True)
    parser.add_argument("--in-place", action="store_true")
    parser.add_argument("--cache")
    parser.add_argument("--source-slot", action="store_true")
    parser.add_argument("--dat-overlay")
    args, _ = parser.parse_known_args()
    print(f"[stub] in-place={args.in_place} cache={args.cache}", flush=True)
    print(f"[ACPACK] input_fingerprint {'a' * 64}:{'b' * 64}", flush=True)
    if args.source_slot:
        print(f"[stub] overlay root={args.dat_overlay}", flush=True)
        print(f"[cookless] Local DAT source: 2072-982-994-{'a' * 64}", flush=True)

    fail_at = "validate" if os.environ.get("AC_STUB_BADINPUT") == "1" else (
        "export" if os.environ.get("AC_STUB_FAIL") == "1" else None)
    steps = ("validate", "base", "export", "place")
    for phase, step in enumerate(steps, 1):
        print(f"[ACPACK] phase={phase}/{len(steps)} step={step} status=start elapsed=0",
              flush=True)
        time.sleep(0.2)
        status = "fail" if step == fail_at else "ok"
        print(f"[ACPACK] phase={phase}/{len(steps)} step={step} status={status} elapsed=0",
              flush=True)
        if status == "fail":
            return 2 if step == "validate" else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
