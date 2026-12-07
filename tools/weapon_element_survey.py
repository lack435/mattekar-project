"""Which Setups the Remastered weapon element table claims, offline (#3248).

The runtime owner is AcWeaponElementTable.cpp: Resources/Effects/weapon_elements_v1.json names each element's
emitters (core, companion, glow), the Setups that keep their Classic effect and the Setups that draw as one element
whatever their emitters' rows say. This applies the same rule to the retail particle export (setup_particles.json) and names each Setup by its weenies (the ACE world index,
tools/ace_world.py), so a new row can be checked before it ships:

    py -m tools.weapon_element_survey                   coverage of weapon Setups, and every claimed non-weapon
    py -m tools.weapon_element_survey --unclaimed       weapon Setups with particles the table leaves Classic,
                                                        grouped by the emitters they run
    py -m tools.weapon_element_survey --emitter 0x...   every Setup running that emitter, and what the table makes of it
    py -m tools.weapon_element_survey --setup 0x... [--textures sheet.png]
                                                        what retail draws on one Setup: each emitter's rate, life,
                                                        motion, hooks, size and fade, its texture, and what the table
                                                        makes of it; --textures writes the textures as a labelled sheet
                                                        (from out/gfx/textures, the DAT exporter's dump)
"""
from __future__ import annotations

import argparse
import collections
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools import ace_world  # noqa: E402

TABLE = REPO / "ue" / "Plugins" / "AcBridge" / "Resources" / "Effects" / "weapon_elements_v1.json"
PARTICLES = REPO / "ue" / "Content" / "AcAssets" / "setup_particles.json"
TEXTURES = REPO / "out" / "gfx" / "textures"
SCHEMA = "mattekar.weapon-elements.v1"
# The elements, as AcWeaponElementRegistry.cpp reads them (#3570): a new one is an entry there, not a code change.
REGISTRY = TABLE.with_name("weapon_element_systems_v1.json")


def registry_elements(path: Path = REGISTRY) -> tuple[str, ...]:
    """The element names the registry at path lists, in order."""
    return tuple(entry["name"] for entry in json.loads(path.read_text(encoding="utf-8"))["elements"])


ELEMENTS = registry_elements()
ROLES = ("core", "companion", "glow")
# ACE ItemType: MeleeWeapon, MissileWeapon, Caster.
WEAPON_TYPES = 0x1 | 0x100 | 0x8000


@dataclass(frozen=True)
class Row:
    element: str
    role: str
    strength: float


@dataclass(frozen=True)
class Claim:
    element: str
    strength: float


@dataclass(frozen=True)
class Table:
    emitters: dict[int, Row]
    excluded: frozenset[int]
    claimed: dict[int, str]


def _hex(text) -> int | None:
    if not isinstance(text, str) or not re.fullmatch(r"0[xX][0-9a-fA-F]{1,8}", text):
        return None
    return int(text, 16)


def _tint_ok(entry) -> bool:
    """A tint only colours the claim; a bad one is refused as the runtime refuses it."""
    return "tint" not in entry or (isinstance(entry["tint"], str)
                                   and re.fullmatch(r"#[0-9a-fA-F]{6}", entry["tint"]) is not None)


def load_table(text: str) -> Table:
    """The table, or ValueError naming the first bad row (the runtime refuses the same tables)."""
    data = json.loads(text)
    if data.get("schema") != SCHEMA or not isinstance(data.get("emitters"), list):
        raise ValueError("not a weapon element table")
    emitters = {}
    for index, entry in enumerate(data["emitters"]):
        emitter = _hex(entry.get("emitter"))
        element, role = entry.get("element"), entry.get("role")
        strength = entry.get("strength") if role == "glow" else 1.0
        if (emitter is None or element not in ELEMENTS or role not in ROLES or emitter in emitters or not _tint_ok(entry)
                or isinstance(strength, bool) or not isinstance(strength, (int, float)) or not 0.0 < strength <= 1.0):
            raise ValueError(f"emitter row {index} needs a new 0x emitter, an element ({', '.join(ELEMENTS)}), a role "
                             f"({', '.join(ROLES)}), for a glow a strength in (0, 1], and any tint as \"#RRGGBB\"")
        emitters[emitter] = Row(element, role, float(strength))
    if not isinstance(data.get("excluded_setups"), list):
        raise ValueError("the table needs an excluded_setups array")
    excluded = set()
    for index, entry in enumerate(data["excluded_setups"]):
        setup = _hex(entry.get("setup"))
        if setup is None:
            raise ValueError(f"excluded Setup {index} needs a 0x setup")
        excluded.add(setup)
    claimed = {}
    if not isinstance(data.get("claimed_setups", []), list):
        raise ValueError("claimed_setups must be an array")
    for index, entry in enumerate(data.get("claimed_setups", [])):
        setup = _hex(entry.get("setup"))
        if (setup is None or setup in claimed or setup in excluded or entry.get("element") not in ELEMENTS
                or not _tint_ok(entry)):
            raise ValueError(f"claimed Setup {index} needs a new 0x setup that is not excluded, an element and any "
                             f"tint as \"#RRGGBB\"")
        claimed[setup] = entry["element"]
    return Table(emitters, frozenset(excluded), claimed)


def classify(table: Table, emitter: int, setup_emitters: set[int]) -> Claim | None:
    """What the table makes of one emitter on a Setup running setup_emitters (AcWeaponElementTable::Classify)."""
    row = table.emitters.get(emitter)
    if not row:
        return None
    rows = [table.emitters.get(other) for other in setup_emitters]
    if row.role == "core" or any(other and other.role == "core" and other.element == row.element for other in rows):
        return Claim(row.element, 1.0)
    glows = [other.strength for other in rows if other and other.role == "glow" and other.element == row.element]
    # Like the runtime, a weak claim needs the emitter among the Setup's own (known) emitters.
    if emitter in setup_emitters and glows and all(other and other.element == row.element for other in rows):
        return Claim(row.element, max(glows))
    return None


def classify_setup(table: Table, setup: int, setup_emitters: set[int]) -> Claim | None:
    """The effect a Setup gets: its strongest claim, or None for an excluded Setup or one the table leaves alone."""
    if setup in table.excluded:
        return None
    if setup in table.claimed:
        # Every emitter the Setup runs, at full strength (AcWeaponElementTable::Classify).
        return Claim(table.claimed[setup], 1.0) if setup_emitters else None
    claims = [claim for emitter in setup_emitters if (claim := classify(table, emitter, setup_emitters))]
    return max(claims, key=lambda claim: claim.strength, default=None)


def _load_inputs(particles: Path):
    setups = {int(setup, 16): {int(record["emitter_info"], 16) for record in records}
              for setup, records in json.loads(particles.read_text(encoding="utf-8"))["setups"].items()}
    weenies, _, _ = ace_world.load_index()
    by_setup = collections.defaultdict(list)
    for weenie in weenies:
        if "setup" in weenie:
            by_setup[weenie["setup"]].append(weenie)
    return setups, by_setup


# EAcParticleType (AcParticles.h): how a particle moves once born.
PARTICLE_TYPES = {1: "still", 2: "local velocity", 3: "parabolic LVGA", 4: "parabolic LVGAGR", 5: "swarm", 6: "explode",
                  7: "implode", 8: "parabolic LVLA", 9: "parabolic LVLALR", 10: "parabolic GVGA", 11: "parabolic GVGAGR",
                  12: "global velocity"}


def _vector(values) -> str:
    return "(" + ", ".join(f"{value:g}" for value in values) + ")"


# The exporter's "no part" (AcParticles.h): the emitter hangs off the object's root.
NO_PART = 0xFFFFFFFF


def _part(index) -> str:
    return "root" if index == NO_PART else f"part {index}"


def describe_setup(records, meshes) -> list[str]:
    """One line per emitter a Setup runs (records: its setup_particles.json entries; meshes: the export's GfxObjs),
    those sharing an emitter and GfxObj merged with every hook listed: how often it emits (a second, or per distance
    moved), its cap and life, how its particles move, where they start, their size and fade, and their texture."""
    groups: dict[tuple, list] = {}
    for record in records:
        groups.setdefault((record["emitter_info"], record["gfx"]), []).append(record)
    lines = []
    for (info, gfx), members in groups.items():
        record = members[0]
        hooks = ", ".join(f"{_part(member['part_index'])} {_vector(member['part_offset'][:3])}" for member in members)
        rate = record["birthrate"]
        # UAcParticleComponent::ShouldEmit: the per-second bit wins when both are set; a zero interval admits one
        # a tick (up to the cap); with neither bit the emitter only bursts its initial particles.
        kind = record["emitter_type"]
        if kind & 1:
            emits = f"{1.0 / rate:.3g}/s" if rate > 0 else "1 a tick"
        elif kind & 2:
            emits = f"1 per {rate * 100:g} cm moved" if rate > 0 else "1 a tick while moving"
        else:
            emits = f"{record.get('initial_particles', 0)} at start only"
        motion = PARTICLE_TYPES.get(record["particle_type"], f"type {record['particle_type']}")
        texture = meshes.get(gfx, {}).get("tex", "?")
        lines.append(
            f"{info} x{len(members)} at [{hooks}] m: {emits}, max {record['max_particles']}, life "
            f"{record['lifespan']:g}s, {motion}; offset {record['min_offset']:g}-{record['max_offset']:g} m off "
            f"{_vector(record['offset_dir'])}, a {_vector(record['a'])} x{record['min_a']:g}-{record['max_a']:g}, "
            f"b {_vector(record['b'])} x{record['min_b']:g}-{record['max_b']:g}; scale {record['start_scale']:g}->"
            f"{record['final_scale']:g} +/-{record['scale_rand']:g}, translucency {record['start_trans']:g}->"
            f"{record['final_trans']:g} +/-{record['trans_rand']:g}; gfx {gfx} texture {texture}")
    return lines


def write_texture_sheet(records, meshes, textures: Path, out: Path, cell=96) -> int:
    """A labelled sheet of the textures the Setup's emitters draw, on near-black (glow reads against dark). Returns how
    many it found."""
    from PIL import Image, ImageDraw
    seen = []
    for record in records:
        texture = meshes.get(record["gfx"], {}).get("tex")
        key = (record["emitter_info"], texture)
        if texture and key not in seen:
            seen.append(key)
    columns = max(1, min(len(seen), 8))
    rows = max(1, (len(seen) + columns - 1) // columns)
    sheet = Image.new("RGB", (columns * cell, rows * (cell + 14)), (10, 10, 14))
    draw = ImageDraw.Draw(sheet)
    found = 0
    for index, (info, texture) in enumerate(seen):
        x, y = (index % columns) * cell, (index // columns) * (cell + 14)
        path = textures / f"{texture[2:]}.png"
        if path.exists():
            image = Image.open(path).convert("RGBA")
            background = Image.new("RGBA", image.size, (10, 10, 14, 255))
            background.alpha_composite(image)
            sheet.paste(background.convert("RGB").resize((cell, cell)), (x, y))
            found += 1
        draw.text((x + 2, y + cell + 1), f"{info[-4:]} {texture[-4:]}", fill=(220, 220, 220))
    sheet.save(out)
    return found


def _names(weenies, limit=100) -> str:
    return "; ".join(sorted({weenie.get("name", weenie["classname"]) for weenie in weenies}))[:limit]


def _is_weapon(weenies) -> bool:
    return any(weenie.get("item_type", 0) & WEAPON_TYPES for weenie in weenies)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--table", type=Path, default=TABLE)
    parser.add_argument("--particles", type=Path, default=PARTICLES)
    parser.add_argument("--unclaimed", action="store_true")
    parser.add_argument("--emitter")
    parser.add_argument("--setup")
    parser.add_argument("--textures", type=Path, help="with --setup: write its textures as a labelled sheet here")
    parser.add_argument("--texture-dir", type=Path, default=TEXTURES, help="the exported textures (<id>.png)")
    args = parser.parse_args(argv)
    if args.textures and not args.setup:
        parser.error("--textures goes with --setup")
    table = load_table(args.table.read_text(encoding="utf-8"))
    setups, weenies = _load_inputs(args.particles)
    claims = {setup: classify_setup(table, setup, emitters) for setup, emitters in setups.items()}

    if args.setup:
        setup = _hex(args.setup)
        if setup is None:
            parser.error("--setup takes a 0x Setup id")
        export = json.loads(args.particles.read_text(encoding="utf-8"))
        records = export["setups"].get(f"0x{setup:08X}", [])
        if not records:
            print(f"0x{setup:08X} runs no particles in the export")
            return 1
        claim = claims.get(setup)
        what = f"{claim.element} {claim.strength:g}" if claim else "excluded" if setup in table.excluded else "Classic"
        print(f"0x{setup:08X} {what}: {_names(weenies.get(setup, []), 300)}")
        for line in describe_setup(records, export["meshes"]):
            print(f"  {line}")
        if args.textures:
            found = write_texture_sheet(records, export["meshes"], args.texture_dir, args.textures)
            print(f"textures: {args.textures} ({found} found in {args.texture_dir})")
        return 0

    if args.emitter:
        emitter = _hex(args.emitter)
        if emitter is None:
            parser.error("--emitter takes a 0x emitter info id")
        for setup, emitters in sorted(setups.items()):
            if emitter in emitters:
                claim = classify_setup(table, setup, {emitter}) if setup in table.claimed else                     classify(table, emitter, emitters) if setup not in table.excluded else None
                what = f"{claim.element} {claim.strength:g}" if claim else "excluded" if setup in table.excluded \
                    else "Classic"
                others = " ".join(f"{other:08X}" for other in sorted(emitters - {emitter}))
                print(f"0x{setup:08X} {what:<14} [{others}] {_names(weenies.get(setup, []))}")
        return 0

    weapons = {setup for setup in setups if _is_weapon(weenies.get(setup, []))}
    if args.unclaimed:
        groups = collections.defaultdict(list)
        for setup in sorted(weapons):
            if not claims[setup]:
                groups[frozenset(setups[setup])].append(setup)
        for emitters, members in sorted(groups.items(), key=lambda item: -len(item[1])):
            names = _names([weenie for setup in members for weenie in weenies.get(setup, [])], 140)
            print(f"{len(members):4} [{' '.join(f'{e:08X}' for e in sorted(emitters))}] {names}")
        return 0

    by_kind = collections.Counter()
    for setup in weapons:
        claim = claims[setup]
        by_kind[f"{claim.element} {'full' if claim.strength >= 1.0 else f'{claim.strength:g}'}" if claim
                else "Classic"] += 1
    print(f"weapon Setups with particles: {len(weapons)}")
    for kind, count in sorted(by_kind.items()):
        print(f"  {kind:<16} {count}")
    stray = sorted(setup for setup, claim in claims.items() if claim and setup not in weapons and weenies.get(setup))
    print(f"claimed Setups that are not weapons: {len(stray)} (exclude them, or the row is wrong)")
    for setup in stray:
        claim = claims[setup]
        types = sorted({hex(weenie.get('item_type', 0)) for weenie in weenies[setup]})
        print(f"  0x{setup:08X} {claim.element} {claim.strength:g} {types} {_names(weenies[setup])}")
    unnamed = sum(1 for setup, claim in claims.items() if claim and not weenies.get(setup))
    print(f"claimed Setups no weenie uses: {unnamed}")
    return 1 if stray else 0


if __name__ == "__main__":
    sys.exit(main())
