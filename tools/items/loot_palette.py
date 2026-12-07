"""A Remastered item's loot palette composed as the game composes it, without the client, for the item studio's
palette option (ac_item_studio palette=N, #3208).

A loot palette is the palette template wield_item and @ci take. The server builds it from the item's weenie (its
ClothingBase and PaletteBase, in the ACE world database) and the DAT (the ClothingTable's sub-palettes, a
PaletteSet picked by the shade); `datpipe item-palette` does the DAT half, along with the texture changes the same
ClothingTable makes on the item's Setup (#3342). This looks the weenie up and runs it.

    py -m tools.items.loot_palette --setup 0x0200014E --palette 14 [--shade 0.5] [--wcid 359]
    py -m tools.items.loot_palette --setup 0x0200014E --list [--wcid 359]
    py -m tools.items.loot_palette --setup 0x0200108E --textures [--wcid 27350]

prints the composed palette, with --list the palette templates the item offers (its picker), or with --textures the
texture changes alone (a weenie drawn without a palette), as JSON: datpipe's object plus the weenie it came from. The item studio runs it from the repo root and reads stdout;
errors go to stderr with exit 1.
"""
import argparse
import json
import subprocess
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tools import ace_world  # noqa: E402

DATPIPE = ROOT / 'datpipe' / 'bin' / 'Release' / 'net10.0-windows' / 'datpipe.exe'


def choose_weenie(weenies, setup, wcid=None):
    """The weenie whose palette ids compose the item's loot palette: wcid's when given, else one of the weenies
    drawing setup that carry a ClothingBase and a PaletteBase, from the pair most of them share (the lowest wcid
    there). Raises LookupError when there is none."""
    if wcid is not None:
        matches = ace_world.search(weenies, wcid=wcid)
        if not matches:
            raise LookupError(f'no weenie {wcid} in the ACE world database')
        weenie = matches[0]
        if 'clothing_base' not in weenie or 'palette_base' not in weenie:
            raise LookupError(f'weenie {wcid} ({weenie.get("name", weenie["classname"])}) has no ClothingBase and '
                              'PaletteBase, so it has no loot palettes')
        return weenie
    candidates = [weenie for weenie in ace_world.search(weenies, setup=setup)
                  if 'clothing_base' in weenie and 'palette_base' in weenie]
    if not candidates:
        raise LookupError(f'no weenie drawing 0x{setup:08X} has a ClothingBase and a PaletteBase, so it has no loot '
                          'palettes (pass wcid to use another weenie\'s)')
    pairs = Counter((weenie['palette_base'], weenie['clothing_base']) for weenie in candidates)
    # most_common keeps first-seen order among ties, and candidates run by wcid.
    pair = pairs.most_common(1)[0][0]
    return min((weenie for weenie in candidates if (weenie['palette_base'], weenie['clothing_base']) == pair),
               key=lambda weenie: weenie['wcid'])


def _datpipe(weenie, command, arguments, run):
    """datpipe's JSON answer to command for weenie, plus the weenie's wcid and name; ValueError with its message
    when it refuses."""
    result = run([str(DATPIPE), '--dat', str(ROOT / 'dat'), command, *arguments], capture_output=True, text=True)
    if result.returncode != 0:
        raise ValueError((result.stderr or result.stdout).strip() or f'datpipe {command} exited {result.returncode}')
    answer = json.loads(result.stdout)
    answer['wcid'] = weenie['wcid']
    answer['name'] = weenie.get('name', weenie['classname'])
    return answer


def compose(setup, palette, shade=None, wcid=None, run=subprocess.run):
    """The composed palette for setup's item at palette template palette, with the texture changes the weenie's
    ClothingBase makes on setup (the mesh the studio draws, even for another Setup's weenie): datpipe's JSON object
    plus the weenie's wcid and name. Shade defaults to the weenie's own (0 when it has none), as @ci without a shade
    does."""
    weenies, _, _ = ace_world.load_index()
    weenie = choose_weenie(weenies, setup, wcid)
    if shade is None:
        shade = weenie.get('shade', 0.0)
    if not 0.0 <= shade <= 1.0:
        raise ValueError(f'shade {shade} is outside 0..1')
    return _datpipe(weenie, 'item-palette', [f'0x{weenie["palette_base"]:08X}', f'0x{weenie["clothing_base"]:08X}',
                                             str(palette), repr(float(shade)), f'0x{setup:08X}'], run)


def templates(setup, wcid=None, run=subprocess.run):
    """The palette templates setup's item offers (its weenie's ClothingBase's), each {'id'} by id: datpipe's
    JSON object plus the weenie's wcid and name."""
    weenies, _, _ = ace_world.load_index()
    weenie = choose_weenie(weenies, setup, wcid)
    return _datpipe(weenie, 'item-palette-templates', [f'0x{weenie["clothing_base"]:08X}'], run)


def texture_changes(setup, wcid=None, run=subprocess.run):
    """The texture changes the weenie's ClothingBase makes on setup without a palette, as the game draws a weenie
    that sets no palette template: datpipe's JSON object plus the weenie's wcid and name."""
    weenies, _, _ = ace_world.load_index()
    weenie = choose_weenie(weenies, setup, wcid)
    return _datpipe(weenie, 'item-texture-changes', [f'0x{weenie["clothing_base"]:08X}', f'0x{setup:08X}'], run)


def main(argv=None):
    parser = argparse.ArgumentParser(description='An item\'s loot palette composed as the game composes it.')
    parser.add_argument('--setup', required=True, help='the item\'s Setup id (0x0200014E)')
    choice = parser.add_mutually_exclusive_group(required=True)
    choice.add_argument('--palette', type=int, help='the palette template (wield_item\'s palette)')
    choice.add_argument('--list', action='store_true', help='the palette templates the item offers instead')
    choice.add_argument('--textures', action='store_true', help='the texture changes alone, without a palette')
    parser.add_argument('--shade', type=float, help='0..1; default the weenie\'s own')
    parser.add_argument('--wcid', type=int, help='the weenie whose palette ids to use; default picked by Setup')
    args = parser.parse_args(argv)
    try:
        setup = int(args.setup, 0)
        answer = (templates(setup, args.wcid) if args.list
                  else texture_changes(setup, args.wcid) if args.textures
                  else compose(setup, args.palette, args.shade, args.wcid))
    except (LookupError, ValueError, OSError) as error:
        print(f'loot palette: {error}', file=sys.stderr)
        return 1
    print(json.dumps(answer))
    return 0


if __name__ == '__main__':
    sys.exit(main())
