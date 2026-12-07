"""Dedicated headless UE entry point for the ADR 0025 P1 sound import pass.

Imports the frozen datpipe retail-wave export (AC_IMPORT_SRC/sound_manifest.json +
sounds/*.wav) as USoundWave assets under /Game/AcAssets/Sounds. The generic pipeline
uses a freshly regenerated <repo>\datpipe\out; formal ADR 0025 evidence uses the
byte-identical <repo>\out\audio-p3\export-v4-a or export-v4-b. Run headless via:

  set AC_IMPORT_SRC=<repo>\\datpipe\\out
  UnrealEditor-Cmd.exe ue\\Mattekar.uproject -run=pythonscript ^
    -script="ue\\Tools\\import_sounds.py" -unattended -nullrhi -stdout

When AC_IMPORT_SRC is unset and the machine-local formal export-v4-a exists, this
entry point uses that frozen export. Otherwise the generic datpipe/out default applies.
"""
import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.append(TOOLS_DIR)

# import_assets.py invokes main() at module load. Set the narrow gate first so this
# entry point cannot fan out into the full asset pipeline.
os.environ["AC_IMPORT_SOUNDS_ONLY"] = "1"
if not os.environ.get("AC_IMPORT_SRC"):
    repo_root = os.path.abspath(os.path.join(TOOLS_DIR, "..", ".."))
    formal_src = os.path.join(repo_root, "out", "audio-p3", "export-v4-a")
    if os.path.isfile(os.path.join(formal_src, "sound_manifest.json")):
        os.environ["AC_IMPORT_SRC"] = formal_src
import import_assets  # noqa: E402,F401
