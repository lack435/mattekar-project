"""Stage the frozen ADR 0025 P4 runtime manifests from a datpipe export.

Set AC_IMPORT_SRC to the directory produced by `datpipe export-ambient`, or pass
`--src=<directory>` to the Unreal Python commandlet/editor action.
"""

import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.append(TOOLS_DIR)

for argument in sys.argv[1:]:
    if argument.startswith("--src="):
        os.environ.setdefault("AC_IMPORT_SRC", argument.split("=", 1)[1])

if not os.environ.get("AC_IMPORT_SRC"):
    repo_root = os.path.abspath(os.path.join(TOOLS_DIR, "..", ".."))
    formal_src = os.path.join(repo_root, "out", "audio-p4", "export-m")
    if os.path.isfile(os.path.join(formal_src, "ambient_profiles.json")):
        os.environ["AC_IMPORT_SRC"] = formal_src

os.environ["AC_IMPORT_AUDIO_MANIFESTS_ONLY"] = "1"

import import_assets
