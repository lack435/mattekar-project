"""Import the promoted Remastered item icons; run as a PythonScript commandlet with the editor closed.

    -script="ue/Tools/import_remastered_item_icons.py"          import (and save) the icons not yet released
    -script="ue/Tools/import_remastered_item_icons.py --scrub"  then, in a second run, strip local paths

Then `py -m tools.interface_art.remastered_item_icons release <art-lab checkout>` pins and releases them
(ADR 0051). Add --all to either run to import or scrub every icon. Pass an absolute -script path: the commandlet resolves a
relative one against the engine's binaries folder.
"""
import sys
from pathlib import Path

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.interface_art import remastered_item_icons as icons  # noqa: E402

everything = '--all' in sys.argv[1:]
if '--scrub' in sys.argv[1:]:
    report = icons.scrub_textures(everything=everything)
    unreal.log(f'[remastered-item-icons] scrubbed {len(report)} packages')
    unreal.log('REMASTERED_ITEM_ICON_SCRUB PASS')
else:
    saved = icons.import_textures(everything=everything)
    unreal.log(f'[remastered-item-icons] imported {len(saved)} textures')
    unreal.log('REMASTERED_ITEM_ICON_IMPORT PASS')
