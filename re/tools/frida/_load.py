#!/usr/bin/env python3
"""Shared loader for the Frida scripts in this directory.

WHY THIS EXISTS

There is no module system for these scripts and no frida-compile step: `create_script`
takes source TEXT, and every driver here used to do `session.create_script(open(p).read())`
independently. So the d3d9!EndScene resolver -- the thing PR #295 had to fix in a hurry
when a stale hardcoded RVA started killing the client -- got copy-pasted into ~14 files,
and the next d3d9/Decal lesson would have landed in some subset of them.

This module gives the scripts a textual `#include`, which is the only mechanism available
when the payload is source text. A script writes, at top level:

    // #include _endscene.js

and `read_script()` substitutes that file's contents in place of the marker line.

FAIL-SAFE: a loader that does NOT go through here leaves the marker as an ordinary JS
comment. The included names are then simply undefined, and the script's resolve step
throws a ReferenceError inside the try/catch that sets its `g_pumpError` -- no hook is
installed and the main-thread exports reject with a clear reason. That is the same
degradation a genuine resolve failure takes, and it is why the marker must never be
"helpfully" stubbed out: patching a guessed address is what killed the client.

Substitution is IN PLACE, not a prepend, for two reasons: it keeps a script's `'use
strict'` on line 1 (a prepend would demote it to a no-op string expression), and it lets
the script say where the shared code goes. It does shift the line numbers of everything
below the marker in any stack trace -- keep the marker near the top so the offset is a
constant you can subtract.

Usage from a driver:

    import _load                       # this file, same directory
    script = _load.load_script(session, "cast")
"""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))

# A line that is nothing but an include directive. Deliberately strict: an accidental
# match inside prose or a string literal would corrupt the script we are about to inject
# into a live process.
_INCLUDE_RE = re.compile(r"^[ \t]*//[ \t]*#include[ \t]+([A-Za-z0-9_.\-]+\.js)[ \t]*$")


class ScriptLoadError(Exception):
    """A script could not be read or its includes could not be resolved."""


def resolve_includes(src, base_dir=HERE, _seen=None, _origin="<source>"):
    """Return `src` with each `// #include name.js` line replaced by that file's text.

    Includes resolve recursively and AT MOST ONCE per load: two scripts including the
    same file, or a diamond (A includes B and C, both include D), would otherwise emit
    duplicate top-level `const` declarations -- a SyntaxError that takes the whole script
    down. A repeat include collapses to a comment instead.

    Raises ScriptLoadError for a missing or unreadable include: a resolver that silently
    did not arrive is exactly the failure this module exists to prevent.
    """
    if _seen is None:
        _seen = set()
    out = []
    for lineno, line in enumerate(src.splitlines(), 1):
        m = _INCLUDE_RE.match(line)
        if m is None:
            out.append(line)
            continue
        name = m.group(1)
        path = os.path.normpath(os.path.join(base_dir, name))
        # Keep includes inside this directory: the name is baked into a script we inject
        # into the live client, so a traversal out of the tree is never intended.
        if os.path.dirname(path) != os.path.normpath(base_dir):
            raise ScriptLoadError(
                f"{_origin}:{lineno}: include '{name}' escapes {base_dir}")
        key = os.path.normcase(path)
        if key in _seen:
            out.append(f"// (#include {name} -- already included above)")
            continue
        _seen.add(key)
        if not os.path.exists(path):
            raise ScriptLoadError(
                f"{_origin}:{lineno}: include '{name}' not found in {base_dir}")
        try:
            with open(path, encoding="utf-8") as f:
                text = f.read()
        except OSError as e:
            raise ScriptLoadError(f"{_origin}:{lineno}: cannot read '{name}': {e}")
        out.append(f"// ---- begin {name} (included by {os.path.basename(_origin)}) ----")
        out.append(resolve_includes(text, base_dir, _seen, _origin=path))
        out.append(f"// ---- end {name} ----")
    return "\n".join(out)


def read_script(name, base_dir=HERE):
    """Read `<name>.js` (or `<name>`, if it already ends in .js) from this directory and
    resolve its includes. Returns the source text ready for `session.create_script`."""
    fname = name if name.endswith(".js") else name + ".js"
    path = os.path.normpath(os.path.join(base_dir, fname))
    if not os.path.exists(path):
        raise ScriptLoadError(f"script {fname} not found in {base_dir}")
    with open(path, encoding="utf-8") as f:
        src = f.read()
    return resolve_includes(src, base_dir, _origin=path)


def load_script(session, name, on_message=None, base_dir=HERE):
    """create_script(read_script(name)) + optional message handler + load().

    Returns the loaded frida script. The caller keeps ownership: hold the reference (a
    garbage-collected script is unloaded and its hooks reverted) and unload it when done.
    """
    script = session.create_script(read_script(name, base_dir))
    if on_message is not None:
        script.on("message", on_message)
    script.load()
    return script


if __name__ == "__main__":
    # `py re/tools/frida/_load.py cast` prints the fully-resolved source -- the exact text
    # that would be injected. Useful for eyeballing an include without a live client.
    import sys
    if len(sys.argv) != 2:
        sys.exit("usage: _load.py <script-name>   (prints resolved source)")
    print(read_script(sys.argv[1]))
