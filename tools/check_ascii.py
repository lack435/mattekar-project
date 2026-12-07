#!/usr/bin/env python3
"""ASCII-only guard for code and docs.

The repo policy is: source files and documentation contain ASCII bytes only
(0x00-0x7F). No em-dashes, smart quotes, arrows, box-drawing, or emoji. This
keeps diffs, grep, terminals, and the 32-bit/64-bit toolchains free of
encoding surprises. See CLAUDE.md "Working conventions".

This one script backs all three enforcement points:
  * CI               python tools/check_ascii.py            (whole tree, untracked too)
  * git pre-commit   python tools/check_ascii.py --staged   (staged blobs)
  * ad hoc / hooks   python tools/check_ascii.py <paths...>

Exit status is 0 when clean, 1 when any non-ASCII byte is found (or on a bad
git invocation). Offences are printed as  path:line:col  U+XXXX  NAME.

Scope is code + docs only: a file is in scope when its extension is in
IN_SCOPE_EXTS and its path is not under a vendored 'third_party' directory or
a verbatim licence legal code ('legalcode.txt' or '<licence>-LEGALCODE.txt').
Binary assets, third-party code and upstream licence texts are intentionally exempt.
"""
from __future__ import annotations

import os
import subprocess
import sys
import unicodedata

# Code + documentation extensions we police. Everything else (binaries,
# vendored blobs, generated assets) is out of scope.
IN_SCOPE_EXTS = {
    ".c", ".cpp", ".h", ".hpp", ".cs", ".py", ".ps1", ".js", ".ts",
    ".md", ".txt", ".yml", ".yaml", ".json", ".ini", ".vcxproj",
    ".uproject", ".uplugin", ".csproj", ".java", ".bat", ".cmd",
    ".toml", ".cfg",
}

# Path segments that exclude a file even when the extension is in scope.
EXCLUDE_SEGMENTS = ("third_party",)
# A licence's verbatim upstream legal code, kept canonical and never edited: Creative Commons
# names it legalcode.txt, or <licence>-LEGALCODE.txt as the art-lab audio bank vendors it
# (CC-BY-4.0-LEGALCODE.txt) beside its samples. Matched on the whole file name, nothing looser.
LEGAL_CODE_NAME = "legalcode.txt"


def is_legal_code(name: str) -> bool:
    name = name.lower()
    return name == LEGAL_CODE_NAME or name.endswith("-" + LEGAL_CODE_NAME)


def in_scope(path: str) -> bool:
    norm = path.replace("\\", "/")
    if any(("/" + seg + "/") in ("/" + norm + "/") for seg in EXCLUDE_SEGMENTS):
        return False
    if is_legal_code(norm.rsplit("/", 1)[-1]):
        return False
    return os.path.splitext(norm)[1].lower() in IN_SCOPE_EXTS


def git(*args: str) -> str:
    return subprocess.check_output(["git", *args], text=True)


def working_tree_files() -> list[str]:
    # Tracked files plus untracked ones git does not ignore: a new file is checked before it
    # is added, which matters in a checkout with no pre-commit hook (the art-lab companion).
    return [f for f in git("ls-files", "--cached", "--others", "--exclude-standard").splitlines()
            if f]


def staged_files() -> list[str]:
    # Added/Copied/Modified/Renamed staged entries; skip deletions (D).
    out = git("diff", "--cached", "--name-only", "--diff-filter=ACMR")
    return [f for f in out.splitlines() if f]


def scan_text(name: str, text: str) -> list[str]:
    """Return formatted offence lines for one file's text.

    Scans the raw character stream and treats only '\\n' as a line boundary.
    We deliberately avoid str.splitlines(), which also splits on Unicode line
    separators (U+0085 NEL, U+2028, U+2029) and would consume those non-ASCII
    codepoints as terminators -- letting them slip past the check.
    """
    # Clean files need no per-character location tracking. Keep the detailed scan
    # for violations, including non-ASCII line separators and control characters.
    if text.isascii():
        return []
    offences = []
    lineno, col = 1, 0
    for ch in text:
        if ch == "\n":
            lineno += 1
            col = 0
            continue
        col += 1
        if ord(ch) > 0x7F:
            title = unicodedata.name(ch, "?")
            offences.append(f"{name}:{lineno}:{col}  U+{ord(ch):04X}  {title}")
    return offences


# Reader return: ("ok", text) | ("nonutf8", None) | ("missing", None).
def read_working(path: str) -> tuple[str, str | None]:
    try:
        with open(path, "rb") as fh:
            raw = fh.read()
    except FileNotFoundError:
        return ("missing", None)
    try:
        return ("ok", raw.decode("utf-8"))
    except UnicodeDecodeError:
        return ("nonutf8", None)


def read_staged(path: str) -> tuple[str, str | None]:
    try:
        raw = subprocess.check_output(["git", "show", f":{path}"])
    except subprocess.CalledProcessError:
        return ("missing", None)
    try:
        return ("ok", raw.decode("utf-8"))
    except UnicodeDecodeError:
        return ("nonutf8", None)


def main(argv: list[str]) -> int:
    args = argv[1:]
    staged = "--staged" in args
    explicit = [a for a in args if not a.startswith("-")]

    if staged:
        candidates = [f for f in staged_files() if in_scope(f)]
        reader = read_staged
        where = "staged"
    elif explicit:
        candidates = [f for f in explicit if in_scope(f)]
        reader = read_working
        where = "working tree"
    else:
        candidates = [f for f in working_tree_files() if in_scope(f)]
        reader = read_working
        where = "working tree"

    offences: list[str] = []
    for f in candidates:
        status, text = reader(f)
        if status == "nonutf8":
            # Non-UTF-8 bytes are by definition non-ASCII. Report in every mode
            # (working tree and --staged) so CI and the pre-commit hook agree.
            offences.append(f"{f}:1:1  ??????  non-UTF-8 bytes (not ASCII)")
            continue
        if status == "missing" or text is None:
            continue
        offences.extend(scan_text(f, text))

    if offences:
        print(f"ASCII-only check FAILED ({where}): non-ASCII found in code/docs.")
        print("Policy: source and docs must be ASCII (0x00-0x7F) only. "
              "See CLAUDE.md 'Working conventions'.")
        print("")
        for line in offences:
            print("  " + line)
        print("")
        print(f"{len(offences)} offending character(s) in "
              f"{len({o.split(':',1)[0] for o in offences})} file(s).")
        return 1

    print(f"ASCII-only check passed ({where}): "
          f"{len(candidates)} file(s) scanned, all ASCII.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
