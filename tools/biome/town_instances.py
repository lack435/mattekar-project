"""Server-spawned town objects from an ACE world-database landblock extraction.

Wells, lifestones, town portals, crafting forges, shop signs and NPC homes are not
cell-DAT statics; they are `landblock_instance` rows the emulator spawns. The public
ACE-World-16PY repository ships one SQL file per landblock, and this module turns one
of those files into the small JSON destination list the town footpath experiment reads
(issue #1325). The derived JSON is checked in; the SQL is fetched on demand.
"""

import argparse
import csv
import re
from pathlib import Path

SCHEMA = 'mattekar.town-world-instances.v1'
ROW = re.compile(
    r"VALUES \((0x[0-9A-Fa-f]+),\s*(\d+),\s*(0x[0-9A-Fa-f]+),\s*([-\d.]+),\s*([-\d.]+),"
    r"\s*([-\d.]+),\s*([-\d.]+),\s*([-\d.]+),\s*([-\d.]+),\s*([-\d.]+),\s*(\w+),[^)]*\);"
    r"\s*/\* (.*?) \*/")

# Class-name rules, first match wins. Kinds the footpath tool treats as destinations are
# 'well', 'lifestone', 'bindstone', 'portal', 'forge' and 'npc'; 'door' is used to
# cross-check the DAT-derived apertures; everything else is recorded and ignored.
KIND_RULES = (
    ('door', re.compile(r'^door(?!pedestal)')),
    ('sign', re.compile(r'sign$')),
    ('generator', re.compile(r'gen(erator)?$|gen\d|gen$')),
    ('well', re.compile(r'^well$')),
    ('lifestone', re.compile(r'^lifestone')),
    ('bindstone', re.compile(r'^bindstone')),
    ('portal', re.compile(r'^portal')),
    ('forge', re.compile(r'^craftingforge')),
    ('container', re.compile(r'chest$|^(chest|beerkeg|bottle)')),
    ('decor', re.compile(r'^(statue|doorpedestal)|marker$')),
)


def kind_of(class_name, name):
    """Kind from the weenie class name; a row with no known class is 'unknown', never a
    destination, so a missing weenie map cannot promote doors or chests to NPCs."""
    for kind, rule in KIND_RULES:
        if rule.search(class_name):
            return kind
    if ' Generator' in name or name.endswith(' Gen'):
        return 'generator'
    return 'npc' if class_name else 'unknown'


def parse_rows(text, weenies=None):
    rows = []
    for match in ROW.finditer(text):
        guid, wcid, cell, x, y, z, qw, qx, qy, qz, link, name = match.groups()
        wcid = int(wcid)
        class_name = (weenies or {}).get(wcid, '')
        rows.append({
            'guid': guid, 'wcid': wcid, 'name': name, 'class_name': class_name,
            'kind': kind_of(class_name, name), 'cell': int(cell, 16) & 0xFFFF,
            'pos_m': [float(x), float(y), float(z)],
            'rot': [float(qw), float(qx), float(qy), float(qz)],
            'link_child': link.lower() == 'true',
        })
    return rows


def read_weenies(path):
    with open(path, encoding='utf-8-sig', newline='') as handle:
        return {int(row['Weenie ID']): row['Weenie Class Name']
                for row in csv.DictReader(handle) if row['Weenie ID'].isdigit()}


def build(sql_path, weenies_path, provenance):
    text = Path(sql_path).read_text(encoding='utf-8', errors='replace')
    word = re.search(r"`landblock` = 0x([0-9A-Fa-f]{4})", text)
    rows = parse_rows(text, read_weenies(weenies_path) if weenies_path else None)
    return {'schema': SCHEMA, 'word': '0x' + word.group(1).upper() if word else None,
            'units': 'AC landblock-local metres; cell is the low 16 bits of obj_Cell_Id',
            'provenance': provenance, 'instances': rows}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('sql', help='ACE landblock extraction, e.g. A9B4.sql')
    parser.add_argument('--weenies', required=True, help='weenielist.csv for class names')
    parser.add_argument('--provenance', default='', help='free text recorded in the output')
    parser.add_argument('--out', required=True)
    args = parser.parse_args(argv)
    document = build(args.sql, args.weenies, args.provenance)
    # Only this local derivation writes JSON; the checked-in output is read-only data.
    from ue.Tools.manifest_io import write_json_atomic
    write_json_atomic(Path(args.out), document, indent=1)
    kinds = {}
    for row in document['instances']:
        kinds[row['kind']] = kinds.get(row['kind'], 0) + 1
    print('town instances %s: %d rows %s' % (document['word'], len(document['instances']),
                                              dict(sorted(kinds.items()))))


if __name__ == '__main__':
    main()
