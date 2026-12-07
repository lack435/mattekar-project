"""The world town index: every outdoor landblock's server-spawned destinations (issue #2620).

Wells, lifestones, bindstones, portals, forges, signs and NPCs are not cell-DAT statics; they
are `landblock_instance` rows the emulator spawns. This index holds them for the whole world,
from the public ACE world database (ACE-World-16PY overlaid with ACE-World-16PY-Patches), so
town care (compact_coverage_v1.ParentAdmission) and town wear read one source. A landblock is
listed when it holds at least one outdoor destination; its indoor destinations are kept too
(a shopkeeper marks an attended building). Doors, chests, generators and decor are left out.
An NPC is a creature its weenie makes unattackable and does not dress as an object: monsters
(attackable by default), fishing holes, statues and the traps, hotspots and fields the class-name
rules cannot tell apart never count.

The derived JSON is checked in; the SQL is fetched on demand:

    git clone --depth 1 --filter=blob:none --sparse https://github.com/ACEmulator/ACE-World-16PY.git
    git -C ACE-World-16PY sparse-checkout set "Database/3-Core/6 LandBlockExtendedData" \\
        "Database/3-Core/9 WeenieDefaults"
    git clone --depth 1 --filter=blob:none --sparse https://github.com/ACEmulator/ACE-World-16PY-Patches.git
    git -C ACE-World-16PY-Patches sparse-checkout set "Database/Patches/6 LandBlockExtendedData" \\
        "Database/Patches/9 WeenieDefaults"
    py -m tools.biome.town_index_v1 --base ACE-World-16PY --patches ACE-World-16PY-Patches
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.biome import town_instances

SCHEMA = 'mattekar.town-index.v1'
PATH = ROOT / 'tools' / 'biome' / 'data' / 'town_index_v1.json'
ROW = ('kind', 'cell', 'x_cm', 'y_cm', 'z_cm', 'link_child', 'name')
DESTINATION_KINDS = ('well', 'lifestone', 'bindstone', 'portal', 'forge', 'npc', 'sign')
BLOCK_CM = 19200
MAX_BYTES = 16 * 1024 * 1024
BASE_SQL = Path('Database/3-Core/6 LandBlockExtendedData/SQL')
PATCH_SQL = Path('Database/Patches/6 LandBlockExtendedData')
BASE_WEENIES = Path('Database/3-Core/9 WeenieDefaults/SQL')
PATCH_WEENIES = Path('Database/Patches/9 WeenieDefaults')
ITEM_TYPE_CREATURE = 16
_WEENIE = re.compile(r"INSERT INTO `weenie` \(`class_Id`, `class_Name`, `type`, `last_Modified`\)\s*"
                     r"VALUES \((\d+), '((?:[^']|'')*)', \d+,")
_ITEM_TYPE = re.compile(r"\(\d+,\s*1,\s*(-?\d+)\) /\* ItemType")
_ATTACKABLE = re.compile(r"\(\d+,\s*19,\s*(True|False)\s*\) /\* Attackable")
_LOOKS_LIKE_OBJECT = re.compile(r"\(\d+,\s*83,\s*True\s*\) /\* NpcLooksLikeObject")


class TownIndexError(ValueError):
    pass


@dataclass(frozen=True)
class Instance:
    """One destination; x/y/z are landblock-local centimetres, cell the low 16 bits."""
    kind: str
    cell: int
    x_cm: int
    y_cm: int
    z_cm: int
    link_child: bool
    name: str

    @property
    def outdoor(self) -> bool:
        return self.cell < 0x100


class TownIndex:
    """The parsed, validated index; `data` is the exact file bytes the tiers bind."""

    def __init__(self, data: bytes):
        if len(data) > MAX_BYTES:
            raise TownIndexError('town index exceeds its size limit')
        try:
            document = json.loads(data.decode('ascii'))
        except (UnicodeDecodeError, json.JSONDecodeError) as error:
            raise TownIndexError(f'town index is not ASCII JSON: {error}') from error
        if (not isinstance(document, dict) or set(document) != {'schema', 'provenance', 'units', 'row', 'blocks'}
                or document['schema'] != SCHEMA or document['row'] != list(ROW)
                or not isinstance(document['blocks'], dict)):
            raise TownIndexError('town index schema is invalid')
        blocks = {}
        for key, rows in document['blocks'].items():
            word = _word(key)
            if not isinstance(rows, list) or not rows:
                raise TownIndexError(f'town index block {key} is empty')
            blocks[word] = tuple(_instance(key, row) for row in rows)
            if not any(row.outdoor for row in blocks[word]):
                raise TownIndexError(f'town index block {key} has no outdoor destination')
        self.data = bytes(data)
        self.blocks = blocks

    def tag(self) -> int:
        """A nonzero 32-bit tag of the exact index bytes, for the tier version markers."""
        return int.from_bytes(hashlib.sha256(self.data).digest()[:4], 'big') or 1


def _word(key) -> int:
    if not isinstance(key, str) or len(key) != 6 or not key.startswith('0x') or key != key[:2] + key[2:].upper():
        raise TownIndexError(f'town index landblock {key!r} is not canonical')
    word = int(key, 16)
    if (word >> 8) > 0xFE or (word & 0xFF) > 0xFE:
        raise TownIndexError(f'town index landblock {key} is outside the world')
    return word


def _instance(key, row) -> Instance:
    if not isinstance(row, list) or len(row) != len(ROW):
        raise TownIndexError(f'town index row in {key} has the wrong arity')
    kind, cell, x, y, z, link, name = row
    if (kind not in DESTINATION_KINDS or type(cell) is not int or not 0 <= cell <= 0xFFFF
            or any(type(v) is not int for v in (x, y, z)) or link not in (0, 1)
            or not isinstance(name, str)):
        raise TownIndexError(f'town index row in {key} is invalid: {row!r}')
    return Instance(kind, cell, x, y, z, bool(link), name)


def load(path: Path | None = None) -> TownIndex:
    return TownIndex(Path(path or PATH).read_bytes())


# -- building the index from the ACE world database ------------------------------------------


@dataclass(frozen=True)
class Weenie:
    class_name: str
    npc: bool  # an unattackable creature that does not look like an object


def _sql_files(base: Path, patches: Path) -> dict[str, Path]:
    """Landblock SQL by file name; a patch supersedes the base file of the same landblock."""
    files = {path.name.upper(): path for path in sorted((Path(base) / BASE_SQL).glob('*.sql'))}
    files.update({path.name.upper(): path for path in sorted((Path(patches) / PATCH_SQL).glob('*.sql'))})
    if not files:
        raise TownIndexError('no landblock SQL found under the ACE world checkouts')
    return files


def read_weenies(base: Path, patches: Path) -> dict[int, Weenie]:
    """Every weenie's class name and NPC-ness; a patch supersedes the base definition."""
    weenies = {}
    for root in (Path(base) / BASE_WEENIES, Path(patches) / PATCH_WEENIES):
        for path in sorted(root.rglob('*.sql')):
            text = path.read_text(encoding='utf-8', errors='replace')
            match = _WEENIE.search(text)
            if match is None:
                continue
            item_type = _ITEM_TYPE.search(text)
            attackable = _ATTACKABLE.search(text)
            npc = (item_type is not None and int(item_type.group(1)) == ITEM_TYPE_CREATURE
                   and attackable is not None and attackable.group(1) == 'False'
                   and _LOOKS_LIKE_OBJECT.search(text) is None)
            weenies[int(match.group(1))] = Weenie(match.group(2).replace("''", "'"), npc)
    if not weenies:
        raise TownIndexError('no weenie SQL found under the ACE world checkouts')
    return weenies


def rows(text: str, weenies: dict[int, Weenie]) -> list[list]:
    """One landblock's destination rows, in the index's row shape."""
    result = []
    names = {wcid: weenie.class_name for wcid, weenie in weenies.items()}
    for row in town_instances.parse_rows(text, names):
        if row['kind'] not in DESTINATION_KINDS:
            continue
        if row['kind'] == 'npc' and not weenies[row['wcid']].npc:
            continue
        x, y, z = (round(value * 100) for value in row['pos_m'])
        result.append([row['kind'], row['cell'], x, y, z, int(row['link_child']), row['name']])
    return result


def build_document(base: Path, patches: Path, provenance: str) -> dict:
    weenies = read_weenies(base, patches)
    blocks = {}
    for name, path in _sql_files(base, patches).items():
        block_rows = rows(path.read_text(encoding='utf-8', errors='replace'), weenies)
        if not any(row[1] < 0x100 for row in block_rows):
            continue
        word = int(Path(name).stem, 16)
        # Dungeons and other interior-only landblocks never reach here; an outdoor block's
        # rows are always landblock-local, so they must fall inside it.
        if any(row[1] < 0x100 and not (0 <= row[2] < BLOCK_CM and 0 <= row[3] < BLOCK_CM)
               for row in block_rows):
            raise TownIndexError(f'{path.name}: an outdoor row lies outside its landblock')
        blocks[f'0x{word:04X}'] = sorted(block_rows, key=lambda row: (row[1], row[2], row[3], row[0], row[6]))
    return {'schema': SCHEMA, 'provenance': provenance,
            'units': 'AC landblock-local centimetres; cell is the low 16 bits of obj_Cell_Id',
            'row': list(ROW), 'blocks': dict(sorted(blocks.items()))}


def encode(document: dict) -> bytes:
    """One block per key and one row per line, so a database update diffs by row."""
    head = {key: document[key] for key in ('schema', 'provenance', 'units', 'row')}
    lines = ['{']
    lines.extend(f' {json.dumps(key)}: {json.dumps(value)},' for key, value in head.items())
    lines.append(' "blocks": {')
    blocks = list(document['blocks'].items())
    for index, (key, block_rows) in enumerate(blocks):
        lines.append(f'  {json.dumps(key)}: [')
        lines.extend(f'   {json.dumps(row)}' + (',' if number < len(block_rows) - 1 else '')
                     for number, row in enumerate(block_rows))
        lines.append('  ]' + (',' if index < len(blocks) - 1 else ''))
    lines.extend([' }', '}', ''])
    return '\n'.join(lines).encode('ascii')


def _commit(checkout: Path) -> str:
    try:
        return subprocess.run(['git', '-C', str(checkout), 'rev-parse', 'HEAD'], capture_output=True,
                              text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return 'unknown'


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--base', type=Path, required=True, help='ACE-World-16PY checkout')
    parser.add_argument('--patches', type=Path, required=True, help='ACE-World-16PY-Patches checkout')
    parser.add_argument('--out', type=Path, default=PATH)
    args = parser.parse_args(argv)
    provenance = (f'ACEmulator/ACE-World-16PY master {_commit(args.base)}, overlaid by '
                  f'ACEmulator/ACE-World-16PY-Patches master {_commit(args.patches)}: landblock '
                  f'instances and weenie defaults')
    data = encode(build_document(args.base, args.patches, provenance))
    index = TownIndex(data)
    temporary = args.out.with_suffix('.tmp')
    temporary.write_bytes(data)
    temporary.replace(args.out)
    kinds = {}
    for block_rows in index.blocks.values():
        for row in block_rows:
            kinds[row.kind] = kinds.get(row.kind, 0) + 1
    print(f'town index: {len(index.blocks)} landblocks, {sum(kinds.values())} destinations '
          f'{dict(sorted(kinds.items()))}, {len(data):,} bytes, tag {index.tag():08x}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
