"""The ACE world database dump, and a weenie index built from it: which weenie class ids (wcids) draw a Setup, are
called a name, or carry a classname, so an item can be spawned (`@ci <wcid>`, wield_item) without the dump at hand.

The dump is the ACE-World-16PY-Patches release's ACE-World-Database-<version>.sql.zip (DUMP_SOURCE), kept in
out/ace-world/ (gitignored, like the retail export); the .sql is extracted from the zip on first use. The index is
out/ace-world/weenie-index.json, built from the newest dump on first use and rebuilt when a newer dump appears.

    py -m tools.ace_world fetch     download the latest release when it is newer than the local dump, build the
                                    index, and delete older dumps

setup.bat and the nightly refresh run the fetch; nothing else downloads.
"""
import argparse
import json
import os
import re
import shutil
import sys
import urllib.request
import uuid
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT / 'ue' / 'Tools') not in sys.path:
    sys.path.append(str(ROOT / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402

DUMP_FOLDER = ROOT / 'out' / 'ace-world'
DUMP_SOURCE = 'https://github.com/ACEmulator/ACE-World-16PY-Patches/releases (ACE-World-Database-<version>.sql.zip)'
DUMP_FETCH = 'py -m tools.ace_world fetch'
LATEST_RELEASE = 'https://api.github.com/repos/ACEmulator/ACE-World-16PY-Patches/releases/latest'
_DUMP_NAME = re.compile(r'ACE-World-Database-v?[\d.]+\.sql(\.zip)?')
INDEX_NAME = 'weenie-index.json'
# Bump when the entries change shape, so an index built by older code is rebuilt.
INDEX_FORMAT = 3

NUMBER_ROW = re.compile(r"\((\d+),(\d+),(\d+),(-?\d+)\)")
STRING_ROW = re.compile(r"\((\d+),(\d+),(\d+),'((?:[^'\\]|\\.)*)'\)")
_FLOAT_ROW = re.compile(r"\((\d+),(\d+),(\d+),(-?[\d.]+(?:[eE][-+]?\d+)?)\)")
# weenie: (class_Id, class_Name, type (WeenieType), last_Modified)
_WEENIE_ROW = re.compile(r"\((\d+),'((?:[^'\\]|\\.)*)',(-?\d+),")
# landblock_instance: (guid, weenie_Class_Id, obj_Cell_Id, origin_X, origin_Y, origin_Z, angles W X Y Z, ...)
_NUMBER = r"(-?[\d.]+(?:[eE][-+]?\d+)?)"
_PLACEMENT_ROW = re.compile(r"\((\d+),(\d+),(\d+)," + ",".join([_NUMBER] * 7) + ",")
# weenie_properties_position: (id, object_Id, position_Type, obj_Cell_Id, origin and angles...)
_POSITION_ROW = re.compile(r"\((\d+),(\d+),(\d+),(\d+),")
_POSITION_DESTINATION = 2
_ESCAPE = re.compile(r'\\(.)')
_ESCAPED = {'0': '\0', 'n': '\n', 'r': '\r', 't': '\t', 'Z': '\x1a'}

# ACE property ids (ACE.Entity/Enum/Properties): PropertyDataId, PropertyInt, PropertyString, PropertyFloat.
_DIDS = {1: 'setup', 6: 'palette_base', 7: 'clothing_base', 8: 'icon', 22: 'script_table'}
_INTS = {1: 'item_type', 3: 'palette_template', 50: 'ammo_type', 158: 'wield_requirements', 159: 'wield_skill_type',
         160: 'wield_difficulty'}
# ACE AmmoType flags: what a launcher fires, or what a piece of ammunition is (a launcher fires the ammo sharing a flag).
AMMO_TYPES = {1: 'arrow', 2: 'bolt', 4: 'atlatl dart', 8: 'crystal arrow', 16: 'crystal bolt', 32: 'crystal atlatl dart',
              64: 'chorizite arrow', 128: 'chorizite bolt', 256: 'chorizite atlatl dart'}
# ACE WeenieType: a bow, crossbow or atlatl; the arrows, quarrels and darts it fires.
WEENIE_LAUNCHER = 3
WEENIE_AMMUNITION = 5
_STRING_NAME = 1
_FLOAT_SHADE = 12


class DumpMissing(FileNotFoundError):
    pass


def unescape(value):
    """A mysqldump string literal's body as text: \\' -> ', \\\\ -> \\, \\n -> newline."""
    return _ESCAPE.sub(lambda match: _ESCAPED.get(match.group(1), match.group(1)), value)


def inserts(dump):
    """(table, line) for every INSERT line of the dump."""
    with open(dump, encoding='utf-8', errors='replace') as handle:
        for line in handle:
            if line.startswith('INSERT INTO `'):
                yield line[13:line.index('`', 13)], line


def _version(path):
    """ACE-World-Database-v0.9.296.sql(.zip) -> (0, 9, 296), so v0.9.300 sorts after v0.9.296."""
    return tuple(int(part) for part in re.findall(r'\d+', path.name.split('.sql')[0]))


def _dump_member(archive, name):
    """The zip's one top-level .sql member; ValueError otherwise."""
    members = [member for member in archive.namelist()
               if member.endswith('.sql') and '/' not in member and '\\' not in member]
    if len(members) != 1:
        raise ValueError(f'{name}: expected one .sql file at its top level')
    return members[0]


def find_dump(folder=DUMP_FOLDER):
    """The newest ACE world SQL dump in folder, extracting it from its downloaded zip when that is newer than
    every extracted dump. Raises DumpMissing, naming where to get one, when the folder has none."""
    dumps = list(folder.glob('ACE-World-Database-*.sql'))
    archives = list(folder.glob('ACE-World-Database-*.sql.zip'))
    if not dumps and not archives:
        raise DumpMissing(f'no ACE world database in {folder}: run `{DUMP_FETCH}` from the repo root '
                          f'(setup.bat and the nightly refresh run it), or download {DUMP_SOURCE} there')
    newest = max(dumps + archives, key=lambda path: (_version(path), path.suffix == '.sql'))
    if newest.suffix == '.sql':
        return newest
    try:
        with zipfile.ZipFile(newest) as archive:
            member = _dump_member(archive, newest.name)
            # Extracted under a name the dump glob skips, then renamed whole, so a concurrent reader never
            # indexes a half-written dump.
            dump = folder / member
            partial = folder / f'.{member}.{os.getpid()}.{uuid.uuid4().hex}.part'
            try:
                with archive.open(member) as source, open(partial, 'wb') as target:
                    shutil.copyfileobj(source, target)
                os.replace(partial, dump)
            finally:
                partial.unlink(missing_ok=True)
    except zipfile.BadZipFile as error:
        raise ValueError(f'{newest.name}: {error} (download it again)') from None
    return dump


def parse_weenies(dump):
    """[{'wcid', 'classname', 'weenie_type', and 'name', 'item_type', 'setup', 'icon', 'palette_base',
    'clothing_base', 'script_table' (its PhysicsScriptTable), 'palette_template', 'shade', 'ammo_type' and the wield
    requirement ('wield_requirements', 'wield_skill_type', 'wield_difficulty') where the weenie sets them}], by wcid."""
    weenies = {}

    def entry(wcid):
        return weenies.setdefault(int(wcid), {'wcid': int(wcid)})

    for table, line in inserts(dump):
        if table == 'weenie':
            for wcid, classname, weenie_type in _WEENIE_ROW.findall(line):
                entry(wcid).update(classname=unescape(classname), weenie_type=int(weenie_type))
        elif table == 'weenie_properties_d_i_d':
            for _, wcid, key, value in NUMBER_ROW.findall(line):
                if int(key) in _DIDS:
                    entry(wcid)[_DIDS[int(key)]] = int(value)
        elif table == 'weenie_properties_int':
            for _, wcid, key, value in NUMBER_ROW.findall(line):
                if int(key) in _INTS:
                    entry(wcid)[_INTS[int(key)]] = int(value)
        elif table == 'weenie_properties_string':
            for _, wcid, key, value in STRING_ROW.findall(line):
                if int(key) == _STRING_NAME:
                    entry(wcid)['name'] = unescape(value)
        elif table == 'weenie_properties_float':
            for _, wcid, key, value in _FLOAT_ROW.findall(line):
                if int(key) == _FLOAT_SHADE:
                    entry(wcid)['shade'] = float(value)
    # A property row whose weenie row is missing is an orphan, not a weenie @ci can create.
    return [weenie for _, weenie in sorted(weenies.items()) if 'classname' in weenie]


def parse_placements(dump):
    """Every static placement the server spawns (landblock_instance): [{'guid', 'wcid', 'cell' (the full cell id),
    'origin' (landblock-local AC metres), 'rotation' (w, x, y, z)}]. Generator-spawned objects are not here."""
    placements = []
    for table, line in inserts(dump):
        if table == 'landblock_instance':
            for row in _PLACEMENT_ROW.findall(line):
                guid, wcid, cell = (int(value) for value in row[:3])
                values = [float(value) for value in row[3:]]
                placements.append(dict(guid=guid, wcid=wcid, cell=cell, origin=values[:3], rotation=values[3:]))
    return placements


def parse_destinations(dump):
    """Where each weenie with a Destination position sends its user (a portal's, chiefly): [(name, full cell id)],
    the weenie's Name ('' when it has none). Read for ADR 0058's dungeon name table: which cell a named portal lands in."""
    names = {}
    cells = []
    for table, line in inserts(dump):
        if table == 'weenie_properties_string':
            for _, wcid, key, value in STRING_ROW.findall(line):
                if int(key) == _STRING_NAME:
                    names[int(wcid)] = unescape(value)
        elif table == 'weenie_properties_position':
            for _, wcid, kind, cell in _POSITION_ROW.findall(line):
                if int(kind) == _POSITION_DESTINATION:
                    cells.append((int(wcid), int(cell)))
    return [(names.get(wcid, ''), cell) for wcid, cell in cells]


_SPELL_TABLE = 'CREATE TABLE `spell` ('
_SPELL_COLUMN = re.compile(r'\s+`(\w+)`')
# One parenthesised row of an INSERT, quoted strings kept whole; then its fields.
_ROW = re.compile(r"\(((?:'(?:[^'\\]|\\.)*'|[^'()])*)\)")
_FIELD = re.compile(r"'(?:[^'\\]|\\.)*'|[^,]+")


def _spell_value(text):
    if text == 'NULL':
        return None
    if text.startswith("'"):
        return unescape(text[1:-1])
    return float(text) if any(mark in text for mark in '.eE') else int(text)


def parse_spell_projectiles(dump):
    """{spell id: {'name', 'wcid', 'num_projectiles', 'spread_angle', 'dims', 'damage_type'}} for every spell whose
    server row launches a projectile weenie (`spell.wcid`, the war and void bolts, streaks, arcs, rings and walls):
    how many it launches, across what angle (360 a ring), the launch grid's dims (a wall's width) and its damage type
    (ACE DamageType, the row's e_Type). Read straight from the dump, about a second; the weenie index does not carry
    spells."""
    columns, spells = [], {}
    with open(dump, encoding='utf-8', errors='replace') as handle:
        for line in handle:
            if line.startswith(_SPELL_TABLE):
                columns = []
                for column_line in handle:
                    match = _SPELL_COLUMN.match(column_line)
                    if not match:
                        break
                    columns.append(match.group(1))
            elif line.startswith('INSERT INTO `spell` VALUES') and columns:
                for row in _ROW.findall(line[line.index('VALUES') + 6:]):
                    fields = dict(zip(columns, (_spell_value(field) for field in _FIELD.findall(row))))
                    if fields.get('wcid'):
                        spells[fields['id']] = {
                            'name': fields.get('name'), 'wcid': fields['wcid'],
                            'num_projectiles': fields.get('num_Projectiles'),
                            'spread_angle': fields.get('spread_Angle'),
                            'dims': [fields.get(f'dims_Origin_{axis}') for axis in 'XYZ'],
                            'damage_type': fields.get('e_Type')}
    return spells


def load_index(folder=DUMP_FOLDER):
    """(weenies, source dump name, rebuilt) from folder's index, building it from the newest dump when it is
    missing, stale or from an older format."""
    dump = find_dump(folder)
    path = folder / INDEX_NAME
    stamp = {'format': INDEX_FORMAT, 'source': dump.name, 'source_size': dump.stat().st_size}
    try:
        index = json.loads(path.read_text(encoding='utf-8'))
        if all(index.get(key) == value for key, value in stamp.items()):
            return index['weenies'], dump.name, False
    except (OSError, ValueError):
        pass
    weenies = parse_weenies(dump)
    write_json_atomic(str(path), {**stamp, 'weenies': weenies}, encoding='utf-8')
    return weenies, dump.name, True


def _hex(value):
    return f'0x{value:08X}'


def describe(weenie):
    """A weenie index entry for display: data ids and item type in 0x hex, and the ammo it is or fires by name."""
    out = dict(weenie)
    for key in ('setup', 'icon', 'palette_base', 'clothing_base', 'script_table', 'item_type'):
        if key in out:
            out[key] = _hex(out[key])
    if weenie.get('ammo_type'):
        out['ammo'] = [name for flag, name in AMMO_TYPES.items() if weenie['ammo_type'] & flag]
    return out


def launchers_for(weenies, ammo):
    """The launchers (bows, crossbows, atlatls) that fire `ammo` (an index entry): those sharing an ammo type flag."""
    kinds = ammo.get('ammo_type', 0)
    return [weenie for weenie in weenies
            if weenie.get('weenie_type') == WEENIE_LAUNCHER and weenie.get('ammo_type', 0) & kinds]


def search(weenies, setup=None, name=None, wcid=None):
    """The weenies matching every given filter: a Setup DID, a case-insensitive substring of the name or
    classname, a wcid."""
    needle = name.casefold() if name else None
    return [weenie for weenie in weenies
            if (setup is None or weenie.get('setup') == setup)
            and (wcid is None or weenie['wcid'] == wcid)
            and (needle is None or needle in weenie.get('name', '').casefold()
                 or needle in weenie['classname'].casefold())]


def _open(url):
    request = urllib.request.Request(url, headers={'User-Agent': 'mattekar-ace-world'})
    return urllib.request.urlopen(request, timeout=120)


def _latest_asset():
    """(name, size, download url) of the latest release's dump zip."""
    with _open(LATEST_RELEASE) as response:
        release = json.load(response)
    assets = [asset for asset in release.get('assets', [])
              if _DUMP_NAME.fullmatch(asset.get('name', '')) and asset['name'].endswith('.zip')]
    if len(assets) != 1:
        raise ValueError(f"release {release.get('tag_name')}: expected one ACE-World-Database-*.sql.zip asset, "
                         f'found {len(assets)}')
    return assets[0]['name'], int(assets[0]['size']), assets[0]['browser_download_url']


def _local_dumps(folder):
    return [path for path in folder.glob('ACE-World-Database-*') if _DUMP_NAME.fullmatch(path.name)]


def _download(url, size, target):
    """Download url to target whole: written under a name the dump glob skips, checked for size and for one
    top-level .sql, then renamed into place."""
    partial = target.with_name(f'.{target.name}.{os.getpid()}.{uuid.uuid4().hex}.part')
    try:
        with _open(url) as response, open(partial, 'wb') as handle:
            shutil.copyfileobj(response, handle)
        if partial.stat().st_size != size:
            raise ValueError(f'{target.name}: downloaded {partial.stat().st_size} bytes, the release lists {size}')
        try:
            with zipfile.ZipFile(partial) as archive:
                _dump_member(archive, target.name)
        except zipfile.BadZipFile as error:
            raise ValueError(f'{target.name}: {error}') from None
        os.replace(partial, target)
    finally:
        partial.unlink(missing_ok=True)


def fetch(folder=DUMP_FOLDER, log=print):
    """Bring folder up to the latest released dump: download it when no local dump is as new, build the index,
    then delete the dumps older than the one indexed. Returns the indexed dump's name."""
    name, size, url = _latest_asset()
    folder.mkdir(parents=True, exist_ok=True)
    local = _local_dumps(folder)
    if any(_version(path) >= _version(Path(name)) for path in local):
        log(f'ace world: {name} is current')
    else:
        log(f'ace world: downloading {name} ({size / 1e6:.1f} MB)')
        _download(url, size, folder / name)
    _, source, rebuilt = load_index(folder)
    if rebuilt:
        log(f'ace world: built the weenie index from {source}')
    for path in _local_dumps(folder):
        if _version(path) < _version(Path(source)):
            path.unlink()
            log(f'ace world: deleted the older {path.name}')
    return source


def main(argv=None):
    parser = argparse.ArgumentParser(description='The ACE world database dump in out/ace-world/.')
    parser.add_argument('command', choices=['fetch'], help='download the latest dump when newer, and index it')
    parser.parse_args(argv)
    try:
        fetch()
    except (OSError, ValueError, KeyError) as error:
        print(f'ace world: fetch failed: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
