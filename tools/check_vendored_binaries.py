#!/usr/bin/env python3
"""Integrity guard for the third-party binaries vendored into this repo.

A handful of upstream executables are committed here (tilth, cross-review, codex-imagegen),
excepted from the blanket `*.exe` rule by negations in .gitignore. Their
SHA-256 used to live only in prose in a neighbouring README, which nothing
verified: swapping a binary without editing its README -- or editing the
README without swapping the binary -- drifted silently and no gate caught it.

tools/vendored-binaries.json is now the single source of truth, and this
script is what makes it true. It checks two directions:

  1. Every manifest entry matches the committed bytes (size, then SHA-256).
  2. Every tracked executable is registered in the manifest, so a new vendored
     binary cannot be smuggled in unverified alongside its .gitignore negation.
     Executables and archives alike are recognised by their leading bytes, never
     by their extension: a name allowlist misses `tool.com`, `libfoo.so.1`, and
     a `.zip` renamed to anything at all, which is exactly the kind of thing
     this direction of the check exists to catch.

tools/test_check_vendored_binaries.py covers both directions against throwaway
git repos, and runs in the same CI job that runs this script.

Enforcement points, both off this one script:
  * CI               python tools/check_vendored_binaries.py           (tree)
  * git pre-commit   python tools/check_vendored_binaries.py --staged  (index)

There is no Claude/Codex PreToolUse guard, unlike the ASCII check: agents edit
text, and a vendored binary only ever arrives via a deliberate human download.

Other modes:
  --list             print the manifest, so nobody has to eyeball raw JSON
  --update <path>..  rehash the named binaries from the working tree and
                     rewrite the manifest -- step 4 of every update procedure,
                     and the reason the hash is typed in exactly zero places

Exit status is 0 when clean, 1 when anything fails to verify (or on a bad git
invocation or malformed manifest), 2 on bad arguments.
"""
from __future__ import annotations

import hashlib
import json
import os
import subprocess
import sys
import threading

MANIFEST = "tools/vendored-binaries.json"

# What makes a tracked file an executable is its CONTENT, not its name. An
# extension allowlist is the obvious shape and the wrong one: `tool.com`,
# `tool.scr`, and a versioned `libfoo.so.1` all sail past it, and the point of
# the sweep is precisely to catch a binary nobody declared. So we sniff the
# leading bytes instead. Data assets (.png, .bin, .glb, ...) carry none of this
# magic and stay out of scope, the same exemption the ASCII check gives them.
EXECUTABLE_MAGIC = (
    (b"MZ", "DOS/PE executable"),
    (b"\x7fELF", "ELF executable"),
    (b"\xfe\xed\xfa\xce", "Mach-O executable"),
    (b"\xfe\xed\xfa\xcf", "Mach-O executable"),
    (b"\xce\xfa\xed\xfe", "Mach-O executable"),
    (b"\xcf\xfa\xed\xfe", "Mach-O executable"),
    # All four fat/universal headers, 32- and 64-bit in both byte orders. Only
    # recognising FAT_MAGIC would let a universal binary through unregistered.
    (b"\xca\xfe\xba\xbe", "Mach-O universal binary or Java class"),
    (b"\xbe\xba\xfe\xca", "Mach-O universal binary"),
    (b"\xca\xfe\xba\xbf", "Mach-O universal binary"),
    (b"\xbf\xba\xfe\xca", "Mach-O universal binary"),
    (b"\x00asm", "WebAssembly module"),
)

# Archives are in scope because they carry executables that this gate would
# otherwise never see. They are matched by signature like everything else: a
# name check would wave through `tool.tgz`, `tool.rar`, or a `.zip` renamed to
# anything at all -- the same bypass the original extension allowlist had.
ARCHIVE_MAGIC = (
    (b"PK\x03\x04", "archive (zip family)"),
    (b"PK\x05\x06", "archive (empty zip)"),
    (b"\x1f\x8b", "archive (gzip)"),
    (b"BZh", "archive (bzip2)"),
    (b"\xfd7zXZ\x00", "archive (xz)"),
    (b"7z\xbc\xaf\x27\x1c", "archive (7z)"),
    (b"Rar!\x1a\x07", "archive (rar)"),
    (b"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1", "archive (MSI/OLE compound file)"),
    (b"MSCF", "archive (cab)"),
    (b"\x04\x22\x4d\x18", "archive (lz4)"),
    (b"\x28\xb5\x2f\xfd", "archive (zstd)"),
    # ar/COFF archives: every static and import library (.lib, .a) starts with this. The
    # vendored-plugin work (ADR 0042) made these the binaries that must never reach history
    # (NVIDIA's NGX import libs, AMD's loader lib), and a name allowlist would miss them.
    (b"!<arch>\n", "static/import library (ar archive)"),
)

# tar is the one format with nothing at offset 0 -- its "ustar" marker sits
# inside the first header block, which is why the sweep reads a 512-byte prefix
# rather than the handful of bytes every other signature needs.
TAR_MARKER = b"ustar"
TAR_MARKER_OFFSET = 257
PREFIX_BYTES = 512

REQUIRED_FIELDS = ("path", "version", "upstream", "asset", "sha256", "size")

# Manifest fields that must be present AND a non-empty string. The READMEs now
# delegate these to the manifest, so an entry that leaves one blank would make
# the manifest authoritative for nothing.
TEXT_FIELDS = ("version", "upstream", "asset")

# The optional 'provisioned' section pins inputs that are NOT committed (ADR 0042):
# a tree vendored from an upstream package, a zip fetched at bootstrap, a set of files
# fetched one by one from their upstream's own host, or a licence-gated package each
# developer supplies. Only its SHAPE is checked here; tools/third_party_plugins.py
# verifies the bytes when it installs them.
PROVISIONED_REQUIRED = ("id", "kind", "version", "upstream", "asset", "sha256",
                        "size", "install_dir")
PROVISIONED_KINDS = ("vendored-source", "fetched", "fetched-files", "developer-supplied")


def file_pins_digest(files: list[dict]) -> str:
    """The identity of a 'fetched-files' pin list: sha256 over its sorted
    `name sha256 size` lines. It is the entry's own 'sha256', so an install stamp keyed on
    that one value still changes whenever any single file's pin does."""
    lines = "".join(f"{f['name']} {f['sha256']} {f['size']}\n"
                    for f in sorted(files, key=lambda f: f["name"]))
    return hashlib.sha256(lines.encode("ascii")).hexdigest()


def _validate_file_pins(entry: dict, where: str) -> list[str]:
    problems: list[str] = []
    base = entry.get("base_url")
    if not isinstance(base, str) or not base.startswith("https://") or not base.endswith("/"):
        problems.append(f"{where}: a 'fetched-files' entry needs an https 'base_url' ending in '/'")
    files = entry.get("files")
    if not isinstance(files, list) or not files:
        return problems + [f"{where}: a 'fetched-files' entry needs a non-empty 'files' list"]
    names: set[str] = set()
    for j, pin in enumerate(files):
        pw = f"{where}.files[{j}]"
        if not isinstance(pin, dict) or not {"name", "sha256", "size"} <= set(pin):
            problems.append(f"{pw}: must be an object with name, sha256 and size")
            continue
        name = pin["name"]
        if not isinstance(name, str) or not name or "/" in name or "\\" in name or name in (".", ".."):
            problems.append(f"{pw}: 'name' must be a plain file name")
        elif name in names:
            problems.append(f"{pw}: duplicate file {name!r}")
        else:
            names.add(name)
        problems.extend(_check_digest_and_size(pin, pw))
    if problems:
        return problems
    if entry["sha256"] != file_pins_digest(files):
        problems.append(f"{where}: 'sha256' must be the digest of its 'files' pins "
                        f"({file_pins_digest(files)})")
    if entry["size"] != sum(pin["size"] for pin in files):
        problems.append(f"{where}: 'size' must be the total of its 'files' sizes")
    return problems


def git(*args: str) -> str:
    return subprocess.check_output(["git", *args], text=True)


def git_bytes(*args: str, quiet: bool = False) -> bytes:
    # quiet=True drops stderr for the callers that probe a path which may
    # legitimately not be in the index, where git's "fatal: ... not in the
    # index" would bury the message we print ourselves.
    return subprocess.check_output(
        ["git", *args], stderr=subprocess.DEVNULL if quiet else None
    )


def plural(n: int, one: str, many: str) -> str:
    return f"{n} {one if n == 1 else many}"


def repo_root() -> str:
    return git("rev-parse", "--show-toplevel").strip()


def dirty_paths() -> set[str]:
    """Tracked paths whose working tree no longer matches the index.

    This is the discriminator the coverage sweep needs in --staged mode, and it
    is `git diff` (working tree vs index), NOT `git diff --cached` (index vs
    HEAD). Where it reports nothing, reading the file off disk stands in for
    reading the index -- which is what lets the sweep cost one subprocess
    instead of one per tracked file.

    "Stands in for", not "is byte-identical to": git compares content after
    filters, so an eol-converted checkout can differ from its blob. That is
    harmless for this sweep, which only looks at leading bytes, and eol
    conversion cannot change those unless a file begins with CR or LF -- which
    no executable or archive signature does. It is NOT a complete signal on its
    own, though: see tracked_blobs() for the index flags that suppress the
    comparison entirely.
    """
    out = git_bytes("diff", "--name-only", "-z").decode("utf-8", "surrogateescape")
    return {p for p in out.split("\0") if p}


def tracked_blobs() -> list[tuple[str, str, bool]]:
    """Tracked regular files as (path, index blob id, stat_check_suppressed).

    `-s` gives the mode, so we can keep only regular files (100644/100755).
    Submodule gitlinks (160000) are directories we cannot read, and a symlink
    (120000) named `foo.exe` would otherwise be followed to whatever it points
    at -- possibly a real binary outside the repo -- and reported as an
    unregistered executable.

    `-v` gives a status tag, which is how we spot the two flags that make git
    lie to us: a lowercase tag means assume-unchanged and 'S' means
    skip-worktree. Both suppress the working-tree stat check, so `git diff`
    calls the path clean whatever is on disk -- or whether anything is on disk
    at all. Without this, one `git update-index --assume-unchanged` would be
    enough to walk an unregistered binary straight past the pre-commit hook.

    `-z` because git quotes and escapes unusual path names in its default
    output; NUL-separated records come through verbatim. The blob id is what
    read_index_prefixes reads an index entry by.
    """
    out = git_bytes("ls-files", "-s", "-v", "-z").decode("utf-8", "surrogateescape")
    blobs = []
    for record in out.split("\0"):
        if not record:
            continue
        meta, _, path = record.partition("\t")
        fields = meta.split(" ")
        if len(fields) < 2 or not path:
            continue
        if len(fields) < 3:
            continue
        tag, mode, oid = fields[0], fields[1], fields[2]
        if mode not in ("100644", "100755"):
            continue
        blobs.append((path, oid, tag.islower() or tag.upper() == "S"))
    return blobs


def tracked_paths() -> set[str]:
    """Every index path, of any mode (symlinks and gitlinks included) -- what
    absent_tool_entries needs to decide whether a tool directory exists at all."""
    out = git_bytes("ls-files", "-z").decode("utf-8", "surrogateescape")
    return {p for p in out.split("\0") if p}


# Reader return: ("ok", data) | ("missing", None).
def read_working(root: str, path: str) -> tuple[str, bytes | None]:
    # Catch OSError, not just FileNotFoundError: a manifest path that names a
    # directory raises IsADirectoryError on Linux but PermissionError on
    # Windows, and either way the entry is unusable rather than crash-worthy.
    try:
        with open(os.path.join(root, path), "rb") as fh:
            return ("ok", fh.read())
    except OSError:
        return ("missing", None)


def read_working_prefix(root: str, path: str, n: int) -> tuple[str, bytes | None]:
    """Like read_working but stops after n bytes -- used by the coverage sweep,
    which only needs file magic and must not slurp every tracked file."""
    try:
        with open(os.path.join(root, path), "rb") as fh:
            return ("ok", fh.read(n))
    except OSError:
        return ("missing", None)


def read_staged(root: str, path: str) -> tuple[str, bytes | None]:
    # `git show :path` reads the index, which holds an entry for every tracked
    # file whether or not it was touched -- so this sees exactly the bytes the
    # commit will contain, not a mix of index and working tree.
    try:
        return ("ok", git_bytes("show", f":{path}", quiet=True))
    except subprocess.CalledProcessError:
        return ("missing", None)


def read_index_prefixes(oids: list[str], n: int) -> dict[str, bytes]:
    """The first n bytes of each index blob, by blob id, from ONE `git cat-file
    --batch` -- not one `git show` per path, which in a sparse checkout (every path
    outside its cone is skip-worktree) was a subprocess per tracked file and took
    some 15 minutes (#4893). The whole blob still streams through, but only its
    first n bytes are kept, so memory stays one read buffer whatever the tree holds.

    A blob id the object store lacks is left out, as a path git cannot show was.
    """
    unique = list(dict.fromkeys(oids))
    if not unique:
        return {}
    proc = subprocess.Popen(["git", "cat-file", "--batch"],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    # Feed the ids from a thread: git answers as it reads, so writing them all
    # before reading any answer would deadlock once both pipes fill.
    def feed() -> None:
        try:
            proc.stdin.write("".join(oid + "\n" for oid in unique).encode("ascii"))
        finally:
            proc.stdin.close()
    writer = threading.Thread(target=feed, daemon=True)
    writer.start()
    prefixes: dict[str, bytes] = {}
    out = proc.stdout
    for oid in unique:
        header = out.readline().decode("ascii", "replace").split()
        if len(header) < 3:
            # "<oid> missing" (or a truncated stream): no content follows.
            continue
        size = int(header[2])
        head = out.read(min(size, n))
        remaining = size - len(head)
        while remaining > 0:
            chunk = out.read(min(remaining, 1 << 20))
            if not chunk:
                break
            remaining -= len(chunk)
        out.read(1)  # the LF that ends each object
        prefixes[oid] = head
    writer.join()
    out.close()
    if proc.wait() != 0:
        raise subprocess.CalledProcessError(proc.returncode, "git cat-file --batch")
    return prefixes


def load_manifest(root: str, staged: bool) -> dict:
    reader = read_staged if staged else read_working
    status, raw = reader(root, MANIFEST)
    if status != "ok" or raw is None:
        raise SystemExit(f"{MANIFEST}: not found (expected at the repo root)")
    try:
        parsed = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, ValueError) as exc:
        raise SystemExit(f"{MANIFEST}: not valid UTF-8 JSON: {exc}")
    if not isinstance(parsed, dict):
        raise SystemExit(f"{MANIFEST}: top level must be a JSON object")
    return parsed


def validate_schema(manifest: dict) -> list[str]:
    """Return problems with the manifest's own shape (not with the binaries)."""
    problems: list[str] = []
    entries = manifest.get("binaries")
    if not isinstance(entries, list):
        return [f"{MANIFEST}: top-level 'binaries' must be a list"]

    seen: set[str] = set()
    for i, entry in enumerate(entries):
        where = f"{MANIFEST}: binaries[{i}]"
        if not isinstance(entry, dict):
            problems.append(f"{where}: must be an object")
            continue
        missing = [f for f in REQUIRED_FIELDS if f not in entry]
        if missing:
            problems.append(f"{where}: missing field(s) {', '.join(missing)}")
            continue

        path = entry["path"]
        if not isinstance(path, str) or not path or path.startswith("/"):
            problems.append(f"{where}: 'path' must be a non-empty repo-relative path")
        elif "\\" in path:
            problems.append(f"{where}: 'path' must use forward slashes, got {path!r}")
        elif not is_repo_relative_path(path):
            problems.append(f"{where}: 'path' must stay inside the repo with no '', '.', "
                            f"'..' or drive segments, got {path!r}")
        elif path in seen:
            problems.append(f"{where}: duplicate entry for {path}")
        else:
            seen.add(path)

        for field in TEXT_FIELDS:
            value = entry[field]
            if not isinstance(value, str) or not value.strip():
                problems.append(
                    f"{where}: '{field}' must be a non-empty string"
                )

        digest = entry["sha256"]
        if (not isinstance(digest, str) or len(digest) != 64
                or not set(digest.lower()) <= set("0123456789abcdef")):
            problems.append(f"{where}: 'sha256' must be 64 lowercase hex chars")
        elif digest != digest.lower():
            problems.append(f"{where}: 'sha256' must be lowercase, got {digest}")

        size = entry["size"]
        # bool is an int subclass; reject it so `"size": true` cannot pass.
        if isinstance(size, bool) or not isinstance(size, int) or size < 0:
            problems.append(f"{where}: 'size' must be a non-negative integer")

    problems.extend(validate_provisioned(manifest))
    return problems


def is_repo_relative_path(path: str) -> bool:
    """A forward-slash path that stays inside the repo: non-empty, no backslash, not
    absolute or UNC, not drive-qualified (C:/x or C:x), and no '', '.' or '..' segment."""
    if not path or "\\" in path or path.startswith("/"):
        return False
    if len(path) > 1 and path[1] == ":" and path[0].isalpha():
        return False
    return all(seg not in ("", ".", "..") for seg in path.split("/"))


def _check_digest_and_size(entry: dict, where: str) -> list[str]:
    problems: list[str] = []
    digest = entry["sha256"]
    if (not isinstance(digest, str) or len(digest) != 64
            or not set(digest.lower()) <= set("0123456789abcdef")):
        problems.append(f"{where}: 'sha256' must be 64 lowercase hex chars")
    elif digest != digest.lower():
        problems.append(f"{where}: 'sha256' must be lowercase, got {digest}")
    size = entry["size"]
    if isinstance(size, bool) or not isinstance(size, int) or size < 0:
        problems.append(f"{where}: 'size' must be a non-negative integer")
    return problems


def validate_provisioned(manifest: dict) -> list[str]:
    """Shape-check the optional 'provisioned' list (absent is fine)."""
    if "provisioned" not in manifest:
        return []
    entries = manifest["provisioned"]
    if not isinstance(entries, list):
        return [f"{MANIFEST}: top-level 'provisioned' must be a list"]
    problems: list[str] = []
    seen: set[str] = set()
    for i, entry in enumerate(entries):
        where = f"{MANIFEST}: provisioned[{i}]"
        if not isinstance(entry, dict):
            problems.append(f"{where}: must be an object")
            continue
        missing = [f for f in PROVISIONED_REQUIRED if f not in entry]
        if missing:
            problems.append(f"{where}: missing field(s) {', '.join(missing)}")
            continue
        for field in ("id", "version", "upstream", "asset", "install_dir"):
            value = entry[field]
            if not isinstance(value, str) or not value.strip():
                problems.append(f"{where}: '{field}' must be a non-empty string")
        entry_id = entry["id"]
        if isinstance(entry_id, str):
            if entry_id in seen:
                problems.append(f"{where}: duplicate id {entry_id!r}")
            seen.add(entry_id)
        if entry["kind"] not in PROVISIONED_KINDS:
            problems.append(f"{where}: 'kind' must be one of {', '.join(PROVISIONED_KINDS)}")
        elif entry["kind"] == "fetched":
            url = entry.get("url")
            if not isinstance(url, str) or not url.startswith("https://"):
                problems.append(f"{where}: a 'fetched' entry needs an https 'url'")
        elif entry["kind"] == "fetched-files":
            problems.extend(_validate_file_pins(entry, where))
        install_dir = entry["install_dir"]
        if isinstance(install_dir, str) and not is_repo_relative_path(install_dir):
            problems.append(f"{where}: 'install_dir' must be a forward-slash repo-relative "
                            f"path with no '.', '..', drive or empty segments")
        problems.extend(_check_digest_and_size(entry, where))
    return problems


def absent_tool_entries(entries: list[dict], tracked: set[str]) -> list[dict]:
    """Entries whose whole tool directory is absent from this checkout.

    The public mirror exports this manifest byte-for-byte but not the private
    agent tools it pins (tools/tilth/, tools/cross-review/, tools/codex-imagegen/). An entry counts as
    absent only when its binary is untracked AND nothing else under its
    directory is tracked, so deleting just the binary (while its README and
    friends remain) still fails as 'not present'."""
    absent = []
    for entry in entries:
        path = entry["path"]
        folder = path.rsplit("/", 1)[0] + "/" if "/" in path else ""
        if not folder or path in tracked:
            continue
        if not any(t.startswith(folder) for t in tracked):
            absent.append(entry)
    return absent


def verify_entries(root: str, entries: list[dict], staged: bool) -> list[str]:
    reader = read_staged if staged else read_working
    problems: list[str] = []
    for entry in entries:
        path = entry["path"]
        status, data = reader(root, path)
        if status != "ok" or data is None:
            problems.append(
                f"{path}: listed in the manifest but not present or unreadable"
            )
            continue
        # Size first: it is free, and a size mismatch names the likelier fault
        # (wrong build, truncated download) more usefully than a hash mismatch.
        if len(data) != entry["size"]:
            problems.append(
                f"{path}: size mismatch -- manifest says {entry['size']} bytes, "
                f"found {len(data)}"
            )
            continue
        digest = hashlib.sha256(data).hexdigest()
        if digest != entry["sha256"]:
            problems.append(
                f"{path}: SHA-256 mismatch\n"
                f"      manifest {entry['sha256']}\n"
                f"      actual   {digest}"
            )
    return problems


def classify(data: bytes) -> str | None:
    """Name what kind of executable or archive these leading bytes are, if any."""
    for magic, kind in EXECUTABLE_MAGIC:
        if data.startswith(magic):
            return kind
    for magic, kind in ARCHIVE_MAGIC:
        if data.startswith(magic):
            return kind
    if data[TAR_MARKER_OFFSET:TAR_MARKER_OFFSET + len(TAR_MARKER)] == TAR_MARKER:
        return "archive (tar)"
    return None


def verify_coverage(root: str, manifest_paths: set[str], staged: bool) -> list[str]:
    """Flag any tracked executable or archive that has no manifest entry.

    In --staged mode the subject is the index, so a path is read from its index
    blob whenever the working copy is not a faithful stand-in for it: when it
    has drifted (including when it has been deleted), and when an index flag has
    told git to stop checking. Those blobs are read together in one process
    (read_index_prefixes), and everything else straight off disk, so the sweep
    costs a few subprocesses however many paths need the index -- every one
    outside the cone of a sparse checkout.
    """
    needs_index = dirty_paths() if staged else set()
    blobs = [(f, oid, suppressed) for f, oid, suppressed in tracked_blobs()
             if f not in manifest_paths]
    from_index = [(f, oid) for f, oid, suppressed in blobs
                  if staged and (suppressed or f in needs_index)]
    index_prefixes = read_index_prefixes([oid for _, oid in from_index], PREFIX_BYTES)
    index_paths = {f for f, _ in from_index}
    problems = []
    for f, oid, _ in blobs:
        if f in index_paths:
            data = index_prefixes.get(oid)
        else:
            status, data = read_working_prefix(root, f, PREFIX_BYTES)
            if status != "ok":
                data = None
        if data is None:
            continue
        kind = classify(data)
        if kind is None:
            continue
        problems.append(
            f"{f}: tracked {kind} with no entry in {MANIFEST} "
            f"(add one, or do not commit the binary)"
        )
    return problems


def do_list(entries: list[dict]) -> int:
    for entry in entries:
        print(entry["path"])
        print(f"  version   {entry['version']}")
        print(f"  upstream  {entry['upstream']}")
        print(f"  asset     {entry['asset']}")
        print(f"  sha256    {entry['sha256']}")
        print(f"  size      {entry['size']} bytes")
        if entry.get("notes"):
            print(f"  notes     {entry['notes']}")
        print("")
    print(f"{plural(len(entries), 'vendored binary', 'vendored binaries')} "
          f"in {MANIFEST}.")
    return 0


def do_update(root: str, manifest: dict, targets: list[str]) -> int:
    """Rehash the named binaries from the working tree and rewrite the manifest.

    Deliberately requires explicit paths: a bare `--update` that refreshed
    everything would quietly launder a real drift into a passing check.
    """
    entries = manifest["binaries"]
    by_path = {e["path"]: e for e in entries}
    # Accept the Windows-shell spelling and a leading "./" from tab completion,
    # but nothing more aggressive -- lstrip("./") would eat the dot off a real
    # path like ".claude/foo.exe".
    wanted = []
    for t in targets:
        t = t.replace("\\", "/")
        wanted.append(t[2:] if t.startswith("./") else t)

    unknown = [t for t in wanted if t not in by_path]
    if unknown:
        for t in unknown:
            sys.stderr.write(f"{t}: no such entry in {MANIFEST}\n")
        sys.stderr.write("Add the entry by hand first (path, version, upstream, "
                         "asset), then re-run --update to fill in sha256/size.\n")
        return 2

    changed = 0
    for target in wanted:
        entry = by_path[target]
        status, data = read_working(root, target)
        if status != "ok" or data is None:
            sys.stderr.write(f"{target}: not present in the working tree\n")
            return 1
        digest = hashlib.sha256(data).hexdigest()
        if digest == entry["sha256"] and len(data) == entry["size"]:
            print(f"{target}: already up to date")
            continue
        print(f"{target}:")
        print(f"  sha256  {entry['sha256']} -> {digest}")
        print(f"  size    {entry['size']} -> {len(data)}")
        entry["sha256"] = digest
        entry["size"] = len(data)
        changed += 1

    if changed:
        with open(os.path.join(root, MANIFEST), "w", encoding="ascii",
                  newline="\n") as fh:
            json.dump(manifest, fh, indent=2)
            fh.write("\n")
        print(f"\nRewrote {MANIFEST} ({plural(changed, 'entry', 'entries')}). "
              f"Update the version and upstream fields by hand if they moved, "
              f"and commit the manifest together with the binary.")
    return 0


def usage(stream) -> None:
    stream.write(
        "usage: check_vendored_binaries.py [--staged | --list | --update <path>...]\n"
        "  (no args)          verify the working tree against the manifest\n"
        "  --staged           verify the git index (used by the pre-commit hook)\n"
        "  --list             print the manifest\n"
        "  --update <path>..  rehash the named binaries and rewrite the manifest\n"
    )


def main(argv: list[str]) -> int:
    args = argv[1:]
    if any(a in ("-h", "--help") for a in args):
        usage(sys.stdout)
        return 0

    flags = [a for a in args if a.startswith("-")]
    paths = [a for a in args if not a.startswith("-")]
    unknown = [f for f in flags if f not in ("--staged", "--list", "--update")]
    if unknown:
        sys.stderr.write(f"unknown option(s): {', '.join(unknown)}\n")
        usage(sys.stderr)
        return 2
    if len(flags) > 1:
        sys.stderr.write("--staged, --list and --update are mutually exclusive\n")
        return 2
    if paths and "--update" not in flags:
        sys.stderr.write("paths are only accepted with --update\n")
        usage(sys.stderr)
        return 2
    if "--update" in flags and not paths:
        sys.stderr.write("--update needs at least one path\n")
        usage(sys.stderr)
        return 2

    staged = "--staged" in flags
    root = repo_root()
    # Anchor at the repo root before touching git. Both `git ls-files` and the
    # `:path` pathspec in `git show` resolve relative to the cwd, so from a
    # subdirectory the coverage sweep would silently see only part of the tree.
    # CI and the pre-commit hook already run from the root; this makes an ad hoc
    # run from anywhere behave identically.
    os.chdir(root)
    manifest = load_manifest(root, staged)

    schema_problems = validate_schema(manifest)
    if schema_problems:
        print(f"Vendored-binary check FAILED: {MANIFEST} is malformed.")
        print("")
        for line in schema_problems:
            print("  " + line)
        return 1

    entries = manifest["binaries"]
    if "--list" in flags:
        return do_list(entries)
    if "--update" in flags:
        return do_update(root, manifest, paths)

    where = "index" if staged else "working tree"
    absent = absent_tool_entries(entries, tracked_paths())
    present = [e for e in entries if e not in absent]
    problems = verify_entries(root, present, staged)
    problems.extend(verify_coverage(root, {e["path"] for e in entries}, staged))

    if problems:
        print(f"Vendored-binary check FAILED ({where}).")
        print(f"Policy: every vendored binary is pinned in {MANIFEST}, which is "
              "the single source of truth for its hash.")
        print("")
        for line in problems:
            print("  " + line)
        print("")
        print("If you deliberately replaced a binary, re-pin it with:")
        print("    python tools/check_vendored_binaries.py --update <path>")
        print("and commit the manifest in the same change as the binary.")
        return 1

    skipped = (f"; skipped {plural(len(absent), 'entry', 'entries')} whose tool "
               f"is not in this checkout" if absent else "")
    print(f"Vendored-binary check passed ({where}): "
          f"{plural(len(present), 'binary', 'binaries')} verified "
          f"against {MANIFEST}{skipped}.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
