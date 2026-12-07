"""What retail draws for spells, offline: the survey behind the spell effect remaster (#4742 S0).

A spell's look has three sources. Its target effect (a PScriptType, from the DAT spell table) plays on whoever it
lands on, through that object's PhysicsScriptTable, which picks one PhysicsScript by the cast's speed (its level). A
war or void spell also launches projectile weenies (ACE's spell row names the wcid), whose Setup draws the bolt. And
the caster's windup (MagicPowerUp01..10, one per level) and cast gesture play animations whose hooks draw the hand
swirls. This reads the three DAT exports and the ACE world dump and groups the effect types into the families look
development works in (one core look per family, its colours as tints):

    py -m tools.spell_effect_survey export            run datpipe's spell table, particle program and motion
                                                      particle exports into out/spell-effects/export (once per DAT set)
    py -m tools.spell_effect_survey                   the families, the projectiles by element and shape, and how
                                                      many spell emitters other effects also create
    py -m tools.spell_effect_survey --type 16         one effect type (an id or a name such as AttribUpPurple): its
                                                      spells, the scripts each table picks, what each emitter draws
    py -m tools.spell_effect_survey --projectile 1499 one projectile weenie (a wcid or part of its name): its spells,
                                                      shapes and what its Setup draws
    py -m tools.spell_effect_survey --projectile "Flame Bolt" --row firebolt
                                                      the matches as one look of the product's spell projectile table
                                                      (ue/Plugins/AcBridge/Resources/Effects/spell_projectiles_v1.json)
    py -m tools.spell_effect_survey --family "Attrib Up" --row attribup
                                                      a family as one look of the product's spell aura table
                                                      (ue/Plugins/AcBridge/Resources/Effects/spell_auras_v1.json),
                                                      each script tinted with the colour of the texture retail
                                                      draws it in (from out/gfx/textures)
    py -m tools.spell_effect_survey --casting         the windup levels and cast gestures, and the stages each reaches
    py -m tools.spell_effect_survey --wakes           every projectile weenie by element into the product's spell
                                                      wake table (ue/Plugins/AcBridge/Resources/Effects/
                                                      spell_wakes_v1.json), keeping each element's tuned wake
    ... --textures sheet.png                         with --type or --projectile: the emitters' textures as a
                                                      labelled sheet (from out/gfx/textures, the DAT texture dump)

Everything read comes from the player's DATs or the ACE dump in out/ (both gitignored); nothing here is committed.
"""
from __future__ import annotations

import argparse
import collections
import functools
import json
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools import ace_world  # noqa: E402
from ue.Tools.manifest_io import write_json_atomic  # noqa: E402
from tools.weapon_element_survey import PARTICLE_TYPES, TEXTURES, write_texture_sheet  # noqa: E402

EXPORT = REPO / 'out' / 'spell-effects' / 'export'
DATPIPE = REPO / 'datpipe' / 'bin' / 'Release' / 'net10.0-windows' / 'datpipe.exe'
EXPORTS = (('export-spell-table', 'spell_table.json'), ('export-particle-programs', 'particle_programs_v1.json'),
           ('export-motion-particles', 'motion_particles_v1.json'))

# The tables a player's spells play through (ACE's human template, wcid 1: PhysicsEffectTable and MotionTable), and
# the one most items carry, where item enchantments land.
PLAYER_TABLE = '0x34000004'
ITEM_TABLE = '0x3400002B'
PLAYER_MOTIONS = '0x09000001'
# A motion key's high word is its stance's low word: Magic is 0x80000049. A link runs from Ready (0x41000003).
MAGIC_READY = '0x00490003'
WINDUPS = {0x1000006F + level: f'MagicPowerUp{level + 1:02}' for level in range(10)}
WINDUPS.update({0x1000012B + level: f'MagicPowerUp{level + 1:02}Purple' for level in range(10)})
GESTURES = {0x2B: 'MagicBlast', 0x2C: 'MagicSelfHead', 0x2D: 'MagicSelfHeart', 0x2E: 'MagicBonus', 0x2F: 'MagicClap',
            0x30: 'MagicHarm', 0x31: 'MagicHeal', 0x32: 'MagicThrowMissile', 0x33: 'MagicRecoilMissile',
            0x34: 'MagicPenalty', 0x35: 'MagicTransfer', 0x36: 'MagicVision', 0x37: 'MagicEnchantItem',
            0x38: 'MagicPortal', 0x39: 'MagicPray', 0xD3: 'MagicPowerUpCycle', 0xE0: 'UseMagicStaff',
            0xE1: 'UseMagicWand'}

# The retail client's PScriptType names (0..173), in order.
_COLOURS = ('Red', 'Orange', 'Yellow', 'Green', 'Blue', 'Purple')
PSCRIPT_TYPES = (
    ['Invalid', 'Test1', 'Test2', 'Test3', 'Launch', 'Explode']
    + [f'Attrib{way}{colour}' for colour in _COLOURS for way in ('Up', 'Down')]
    + [f'Skill{way}{colour}' for colour in _COLOURS for way in ('Up', 'Down')] + ['SkillDownBlack']
    + [f'{kind}{way}{colour}' for kind in ('Health', 'Regen') for colour in ('Red', 'Blue', 'Yellow')
       for way in ('Up', 'Down')]
    + [f'Shield{way}{colour}' for colour in _COLOURS + ('Grey',) for way in ('Up', 'Down')]
    + [f'Enchant{way}{colour}' for colour in _COLOURS for way in ('Up', 'Down')]
    + ['VitaeUpWhite', 'VitaeDownBlack', 'VisionUpWhite', 'VisionDownBlack']
    + [f'SwapHealth_{source}_To_{target}' for source, targets in (('Red', ('Yellow', 'Blue')),
       ('Yellow', ('Red', 'Blue')), ('Blue', ('Red', 'Yellow'))) for target in targets]
    + ['TransUpWhite', 'TransDownBlack', 'Fizzle', 'PortalEntry', 'PortalExit', 'BreatheFlame', 'BreatheFrost',
       'BreatheAcid', 'BreatheLightning', 'Create', 'Destroy', 'ProjectileCollision']
    + [f'{kind}{height}{side}{face}' for kind in ('Splatter', 'Spark') for height in ('Low', 'Mid', 'Up')
       for side in ('Left', 'Right') for face in ('Back', 'Front')]
    + ['PortalStorm', 'Hide', 'UnHide', 'Hidden', 'DisappearDestroy']
    + [f'SpecialState{index}' for index in (1, 2, 3, 4, 5, 6, 7, 8, 9, 0)]
    + [f'SpecialState{colour}' for colour in _COLOURS + ('White', 'Black')]
    + ['LevelUp', 'EnchantUpGrey', 'EnchantDownGrey', 'WeddingBliss', 'EnchantUpWhite', 'EnchantDownWhite',
       'CampingMastery', 'CampingIneptitude', 'DispelLife', 'DispelCreature', 'DispelAll', 'BunnySmite',
       'BaelZharonSmite', 'WeddingSteele', 'RestrictionEffectBlue', 'RestrictionEffectGreen',
       'RestrictionEffectGold', 'LayingofHands', 'AugmentationUseAttribute', 'AugmentationUseSkill',
       'AugmentationUseResistances', 'AugmentationUseOther', 'BlackMadness', 'AetheriaLevelUp',
       'AetheriaSurgeDestruction', 'AetheriaSurgeProtection', 'AetheriaSurgeRegeneration', 'AetheriaSurgeAffliction',
       'AetheriaSurgeFestering', 'HealthDownVoid', 'RegenDownVoid', 'SkillDownVoid', 'DirtyFightingHealDebuff',
       'DirtyFightingAttackDebuff', 'DirtyFightingDefenseDebuff', 'DirtyFightingDamageOverTime'])
# The script types a projectile's table plays: Launch as it is created (its flight), Explode where it strikes.
LAUNCH, EXPLODE = 4, 5
# Where the product's spell projectile systems live (FAcSpellProjectileTable's rows name them).
SPELL_ROOT = '/Game/Mattekar/RuntimeContent/Effects/SpellProjectiles'
# And its aura systems (FAcSpellAuraTable): what a spell plays on whoever it lands on.
AURA_ROOT = '/Game/Mattekar/RuntimeContent/Effects/SpellAuras'
SCHOOLS = {1: 'war', 2: 'life', 3: 'item', 4: 'creature', 5: 'void'}
# ACE DamageType, the spell row's e_Type.
DAMAGE_TYPES = {1: 'slash', 2: 'pierce', 4: 'blunt', 8: 'frost', 16: 'fire', 32: 'acid', 64: 'lightning',
                128: 'health', 256: 'stamina', 512: 'mana', 1024: 'nether'}
_KINDS = 'Attrib|Skill|Health|Regen|Shield|Enchant|Vitae|Vision|Trans'


def type_name(script_type: int) -> str:
    return PSCRIPT_TYPES[script_type] if 0 <= script_type < len(PSCRIPT_TYPES) else f'type {script_type}'


def type_id(text: str) -> int | None:
    """An effect type from its id or (case-insensitive) name."""
    if text.isdigit():
        return int(text)
    names = {name.casefold(): index for index, name in enumerate(PSCRIPT_TYPES)}
    return names.get(text.casefold())


def family_of(script_type: int) -> tuple[str, str | None]:
    """(the family look development works in, the colour that tints it there, or None): AttribUpPurple is
    ('Attrib Up', 'Purple'), one look for every colour; a type outside the coloured kinds is its own family."""
    name = type_name(script_type)
    if match := re.fullmatch(rf'({_KINDS})(Up|Down)(\w+)', name):
        return f'{match.group(1)} {match.group(2)}', match.group(3).capitalize()
    if match := re.fullmatch(r'SwapHealth_(\w+)_To_(\w+)', name):
        return 'SwapHealth', f'{match.group(1)}->{match.group(2)}'
    if match := re.fullmatch(r'(Dispel|DirtyFighting|AetheriaSurge)(\w+)', name):
        return match.group(1), match.group(2)
    return name, None


def shape_of(row: dict) -> str:
    """How a spell lays out its projectiles (ACE's spell row): a ring, a wall, a volley, or one."""
    count, spread, dims = row.get('num_projectiles') or 1, row.get('spread_angle') or 0, row.get('dims') or [1, 1, 1]
    if spread >= 360:
        return 'ring'
    if count > 1 and (dims[0] or 1) > 1 and not spread:
        return 'wall'
    return 'volley' if count > 1 else 'single'


@dataclass(frozen=True)
class Inputs:
    spells: list[dict]
    programs: dict
    motions: dict
    weenies: dict[int, dict]
    projectiles: dict[int, dict]


def load_inputs(export: Path) -> Inputs:
    missing = [name for _, name in EXPORTS if not (export / name).is_file()]
    if missing:
        raise SystemExit(f'{export} lacks {", ".join(missing)}: run `py -m tools.spell_effect_survey export` first')

    def read(name):
        return json.loads((export / name).read_text(encoding='utf-8'))
    weenies, _, _ = ace_world.load_index()
    return Inputs(read('spell_table.json')['spells'], read('particle_programs_v1.json'),
                  read('motion_particles_v1.json')['motion_tables'], {weenie['wcid']: weenie for weenie in weenies},
                  ace_world.parse_spell_projectiles(ace_world.find_dump()))


def script_emitters(programs: dict, script: str, seen: set[str] | None = None) -> set[str]:
    """The emitter infos a script creates, through the scripts it calls."""
    seen = set() if seen is None else seen
    if script in seen or script not in programs['scripts']:
        return set()
    seen.add(script)
    emitters = set()
    for operation in programs['scripts'][script]['operations']:
        if operation.get('emitter_info'):
            emitters.add(operation['emitter_info'])
        if operation.get('op') == 'call_pes' and operation.get('script'):
            emitters |= script_emitters(programs, operation['script'], seen)
    return emitters


def table_scripts(programs: dict, table: str) -> dict[int, list[tuple[float, str]]]:
    """{effect type: [(speed threshold, script)]} of one PhysicsScriptTable."""
    entries = programs['script_tables'].get(table, {}).get('entries', [])
    return {entry['script_type']: [(candidate['mod'], candidate['script']) for candidate in entry['candidates']]
            for entry in entries}


def spell_types(spells: list[dict]) -> set[int]:
    return {spell[key] for spell in spells for key in ('caster_effect', 'target_effect') if spell.get(key)}


def families(spells: list[dict]) -> dict[str, dict]:
    """{family: {'types': {type: tint}, 'spells', 'schools': Counter, 'up'}} over every effect a spell plays."""
    out: dict[str, dict] = {}
    for spell in spells:
        for key in ('caster_effect', 'target_effect'):
            if not spell.get(key):
                continue
            family, tint = family_of(spell[key])
            entry = out.setdefault(family, {'types': {}, 'spells': 0, 'schools': collections.Counter()})
            entry['types'][spell[key]] = tint
            entry['spells'] += 1
            entry['schools'][SCHOOLS.get(spell.get('school'), '?')] += 1
    return out


def shared_emitters(programs: dict, types: set[int]) -> tuple[set[str], set[str]]:
    """(the emitters any table's spell-type scripts create, those of them other effects create too: another type's
    scripts or a Setup's DefaultScript). A replacement keyed by emitter alone would take those others."""
    spell, other = set(), set()
    for table in programs['script_tables']:
        for script_type, candidates in table_scripts(programs, table).items():
            for _, script in candidates:
                (spell if script_type in types else other).update(script_emitters(programs, script))
    for setup in programs['setups'].values():
        if setup.get('default_script'):
            other |= script_emitters(programs, setup['default_script'])
    return spell, spell & other


def played_emitters(programs: dict, clips: list[dict]) -> list[str]:
    """The emitters the hooks of the frames these clips play create: each clip plays its own animation from its low
    to its high frame (a negative high frame: to the animation's end)."""
    emitters = set()
    for clip in clips:
        low, high = clip.get('low_frame', 0), clip.get('high_frame', -1)
        for operation in programs['animations'].get(clip['anim'], {}).get('operations', []):
            frame = operation.get('frame_index', 0)
            if operation.get('emitter_info') and frame >= low and (high < 0 or frame <= high):
                emitters.add(operation['emitter_info'])
    return sorted(emitters)


def windup_stages(inputs: Inputs, table: str = PLAYER_MOTIONS) -> list[tuple[str, int, list[str]]]:
    """(windup, last frame played (-1: an animation's end), the emitters it reaches) per windup motion of a motion
    table, in order: each level plays a longer range of one animation, so it reaches more of that animation's
    hooks."""
    rows = []
    for motion in inputs.motions.get(table, []):
        if motion['kind'] != 'link' or motion['from'] != MAGIC_READY or int(motion['to'], 16) not in WINDUPS:
            continue
        highs = [clip['high_frame'] for clip in motion['anims']]
        reach = -1 if any(high < 0 for high in highs) else max(highs)
        rows.append((WINDUPS[int(motion['to'], 16)], reach, played_emitters(inputs.programs, motion['anims'])))
    return rows


def gestures(inputs: Inputs, table: str = PLAYER_MOTIONS) -> list[tuple[str, list[str]]]:
    """(cast gesture, the emitters it creates) per Magic-stance cycle of a motion table: the link from Ready into the
    gesture (its action, 0x40000000 over the motion) plays its first frames, the cycle the rest."""
    motions = inputs.motions.get(table, [])
    links = {int(motion['to'], 16): motion['anims'] for motion in motions
             if motion['kind'] == 'link' and motion['from'] == MAGIC_READY}
    rows = []
    for motion in motions:
        key = int(motion.get('key', '0x0'), 16)
        if motion['kind'] != 'cycle' or key >> 16 != 0x49:
            continue
        clips = links.get(0x40000000 | (key & 0xFFFF), []) + motion['anims']
        rows.append((GESTURES.get(key & 0xFFFF, f'0x{key & 0xFFFF:04X}'), played_emitters(inputs.programs, clips)))
    return rows


def drawn_texture(programs: dict, emitter: str) -> str | None:
    """The texture an emitter's particles wear. The client draws only the hardware GfxObj (hw_gfx_id; an emitter
    without one is destroyed), never the software gfx_id beside it, whose texture is another file."""
    info = programs['emitter_infos'].get(emitter) or {}
    return programs['meshes'].get(info.get('hw_gfx_id') or '', {}).get('tex')


def describe_emitter(programs: dict, emitter: str) -> str:
    """One line: how often it emits, its cap and life, how its particles move, size, fade and texture."""
    info = programs['emitter_infos'].get(emitter)
    if not info:
        return f'{emitter}: not in the export'
    rate, kind = info['birthrate'], info['emitter_type']
    if kind & 1:
        emits = f'{1.0 / rate:.3g}/s' if rate > 0 else '1 a tick'
    elif kind & 2:
        emits = f'1 per {rate * 100:g} cm moved' if rate > 0 else '1 a tick while moving'
    else:
        emits = f"{info.get('initial_particles', 0)} at start only"
    motion = PARTICLE_TYPES.get(info['particle_type'], f"type {info['particle_type']}")
    return (f"{emitter}: {emits}, max {info['max_particles']}, life {info['lifespan']:g}s, {motion}; scale "
            f"{info['start_scale']:g}->{info['final_scale']:g}, translucency {info['start_trans']:g}->"
            f"{info['final_trans']:g}; gfx {info.get('hw_gfx_id', '?')} texture "
            f"{drawn_texture(programs, emitter) or '?'}")


def projectile_weenies(inputs: Inputs) -> dict[int, list[tuple[int, dict]]]:
    """{projectile wcid: [(spell id, ACE spell row)]}."""
    out = collections.defaultdict(list)
    for spell_id, row in sorted(inputs.projectiles.items()):
        out[row['wcid']].append((spell_id, row))
    return out


def _sheet(inputs: Inputs, emitters, path: Path, texture_dir: Path):
    records = [{'emitter_info': emitter, 'gfx': inputs.programs['emitter_infos'][emitter].get('hw_gfx_id')}
               for emitter in sorted(emitters) if emitter in inputs.programs['emitter_infos']]
    found = write_texture_sheet(records, inputs.programs['meshes'], texture_dir, path)
    print(f'textures: {path} ({found} found in {texture_dir})')


def _summary(inputs: Inputs) -> int:
    types = spell_types(inputs.spells)
    named = [spell for spell in inputs.spells if spell['name'].strip()]
    player = table_scripts(inputs.programs, PLAYER_TABLE)
    scripts = {script for script_type in types for _, script in player.get(script_type, [])}
    emitters = set().union(*(script_emitters(inputs.programs, script) for script in scripts))
    spell_emitters, shared = shared_emitters(inputs.programs, types)
    print(f'{len(named)} spells play {len(types)} effect types; the player table ({PLAYER_TABLE}) gives them '
          f'{len(scripts)} scripts creating {len(emitters)} emitters')
    print(f'across every table: {len(spell_emitters)} spell emitters, {len(shared)} of them also created by other '
          f'effects (so a replacement keyed by emitter alone would take those too)')
    print('\nfamilies (one core look each; its colours are tints):')
    for family, entry in sorted(families(inputs.spells).items(), key=lambda item: -item[1]['spells']):
        tints = ', '.join(sorted({tint for tint in entry['types'].values() if tint}))
        schools = ', '.join(f'{school} {count}' for school, count in entry['schools'].most_common())
        print(f"  {family:<22} {entry['spells']:>5} spells, {len(entry['types']):>2} types ({schools})"
              + (f'; {tints}' if tints else ''))
    by_element = collections.defaultdict(collections.Counter)
    for wcid, rows in projectile_weenies(inputs).items():
        for _, row in rows:
            by_element[DAMAGE_TYPES.get(row['damage_type'], f"type {row['damage_type']}")][shape_of(row)] += 1
    print(f'\nprojectiles: {len(projectile_weenies(inputs))} weenies for {len(inputs.projectiles)} spells, by '
          f'element (spells per shape):')
    for element, shapes in sorted(by_element.items(), key=lambda item: -sum(item[1].values())):
        print(f"  {element:<10} {', '.join(f'{shape} {count}' for shape, count in shapes.most_common())}")
    setups = collections.Counter(inputs.weenies.get(wcid, {}).get('setup') for wcid in projectile_weenies(inputs))
    shared_setup, sharing = setups.most_common(1)[0] if setups else (None, 0)
    if sharing > 1:
        print(f'  they draw {len(setups)} Setups; {sharing} share 0x{shared_setup or 0:08X} and differ only by script '
              f'table (Launch draws the flight, Explode the impact), so claim a projectile by script, not Setup')
    windups = windup_stages(inputs)
    print(f'\ncasting: {len(windups)} windups and {len(gestures(inputs))} Magic-stance gestures draw hand '
          f'particles (--casting)')
    return 0


def _type(inputs: Inputs, script_type: int, sheet: Path | None, texture_dir: Path) -> int:
    family, tint = family_of(script_type)
    users = [spell for spell in inputs.spells
             if script_type in (spell.get('caster_effect'), spell.get('target_effect')) and spell['name'].strip()]
    print(f'{script_type} {type_name(script_type)}: family {family}' + (f', tint {tint}' if tint else '')
          + f'; {len(users)} spells')
    categories = collections.Counter(spell['category'] for spell in users)
    for category, count in categories.most_common(12):
        sample = sorted(spell['name'] for spell in users if spell['category'] == category)[:3]
        print(f"  category {category:>4}: {count:>3} spells, e.g. {', '.join(sample)}")
    emitters = set()
    for table in (PLAYER_TABLE, ITEM_TABLE):
        for mod, script in table_scripts(inputs.programs, table).get(script_type, []):
            created = script_emitters(inputs.programs, script)
            emitters |= created
            print(f"  {table} speed >= {mod:g}: {script} -> {' '.join(sorted(created)) or 'no emitters'}")
    variants = {script for table in inputs.programs['script_tables']
                for _, script in table_scripts(inputs.programs, table).get(script_type, [])}
    print(f'  {len(variants)} distinct scripts across every table')
    for emitter in sorted(emitters):
        print(f'    {describe_emitter(inputs.programs, emitter)}')
    if sheet:
        _sheet(inputs, emitters, sheet, texture_dir)
    return 0


def projectile_element(rows: list[tuple[int, dict]]) -> str:
    """The element a projectile weenie's spells deal (the first spell's damage type)."""
    damage = rows[0][1].get('damage_type') if rows else None
    return DAMAGE_TYPES.get(damage, f'type {damage}')


def matching_projectiles(inputs: Inputs, text: str, element: str | None = None) -> list[int]:
    """The projectile weenies a wcid or (case-insensitive) part of a name picks; with element, only those whose
    spells deal it (some weenies share an element's name and deal another: a pierce 'Flame Bolt')."""
    return [wcid for wcid, rows in projectile_weenies(inputs).items()
            if ((text.isdigit() and wcid == int(text)) or
                (not text.isdigit() and text.casefold() in inputs.weenies.get(wcid, {}).get('name', '').casefold()))
            and (element is None or projectile_element(rows) == element)]


# Each element's colour (sRGB): the caster's windup flushes to it as it hands over to the bolt.
ELEMENT_COLOURS = {'fire': '#FF7A1F', 'frost': '#8FD8FF', 'acid': '#6BE33A', 'lightning': '#B07BFF',
                   'pierce': '#E8E2D0', 'blunt': '#C9B08A', 'slash': '#FFD45A', 'nether': '#7A2FB0',
                   'health': '#E23A3A', 'stamina': '#F2D23C', 'mana': '#3A7AE2'}


def projectile_row(inputs: Inputs, wcids: list[int], name: str) -> dict:
    """A look's row of the product's spell projectile table (Resources/Effects/spell_projectiles_v1.json,
    FAcSpellProjectileTable): the weenies' Setups, and the emitters their tables' Launch scripts (the flight) and
    Explode scripts (the impact) create, each at the lowest speed threshold that creates it (the spell's level, 0..1).
    The systems are named after the look; author them, or edit the paths."""
    setups, phases = set(), {LAUNCH: {}, EXPLODE: {}}
    for wcid in wcids:
        weenie = inputs.weenies.get(wcid, {})
        if weenie.get('setup'):
            setups.add(f"0x{weenie['setup']:08X}")
        table = weenie.get('script_table')
        scripts = table_scripts(inputs.programs, f'0x{table:08X}') if table else {}
        for script_type, levels in phases.items():
            for mod, script in scripts.get(script_type, []):
                for emitter in script_emitters(inputs.programs, script):
                    levels[emitter] = min(levels.get(emitter, mod), mod)
    stem = f'NS_AcSpell{name[:1].upper()}{name[1:]}'
    weenies = projectile_weenies(inputs)
    elements = {projectile_element(weenies[wcid]) for wcid in wcids if wcid in weenies}
    colour = ELEMENT_COLOURS.get(next(iter(elements))) if len(elements) == 1 else None
    return {'name': name, 'system': f'{SPELL_ROOT}/{stem}.{stem}', 'impact_system': f'{SPELL_ROOT}/{stem}Impact.{stem}Impact',
            **({'colour': colour} if colour else {}),
            'projectiles': sorted(wcids), 'setups': sorted(setups),
            'flight': dict(sorted(phases[LAUNCH].items())), 'impact': dict(sorted(phases[EXPLODE].items()))}


# What a colour name stands for (sRGB) where retail's own texture is not at hand. An aura row's tints are measured
# from the textures instead (script_tint): the colour tells a player which buff or debuff landed, and retail's differ
# by family under one name (Strength's red is an orange red, a weapon skill's a crimson; Endurance's yellow is a
# yellow green, Stamina's a gold).
TINTS = {'Red': '#FF4A3D', 'Orange': '#FF9A2E', 'Yellow': '#FFD84A', 'Green': '#4CD964', 'Blue': '#3D8BFF',
         'Purple': '#A45CFF', 'Grey': '#A0A4AA', 'White': '#FFFFFF', 'Black': '#3A3340', 'Void': '#7A2FB0'}
# The windup orb's edge colour by its set. Retail's levels VII and VIII windup is a hot pink-magenta, far from the buff
# families' purple above, so it has its own.
WINDUP_EDGE_TINTS = {'white': TINTS['Blue'], 'purple': '#FF40E0'}


@functools.lru_cache(maxsize=None)
def texture_tint(path: Path) -> str | None:
    """The colour a retail sprite adds to the picture, at full brightness ('#RRGGBB'): the mean of its pixels weighted
    by alpha and brightness (most of a sprite is its dark edge; the lit middle is the colour a player reads), scaled
    so its strongest channel is 255. None without the file, or for a sprite that draws nothing."""
    if not path.is_file():
        return None
    from PIL import Image
    data = Image.open(path).convert('RGBA').tobytes()
    total, sums = 0.0, [0.0, 0.0, 0.0]
    for offset in range(0, len(data), 4):
        red, green, blue, alpha = data[offset:offset + 4]
        weight = alpha * max(red, green, blue)
        total += weight
        sums = [sums[0] + red * weight, sums[1] + green * weight, sums[2] + blue * weight]
    peak = max(sums)
    if total <= 0 or peak <= 0:
        return None
    return '#' + ''.join(f'{round(255 * channel / peak):02X}' for channel in sums)


def emitter_population(info: dict) -> float:
    """About how many of an emitter's particles are in the air at once: those it starts with plus those it emits over
    one lifespan, within its cap and its total. One that emits only at its start has just those. One that emits by
    distance moved, or every tick, is taken at its cap: nothing here says how fast its owner moves or ticks. One
    with no cap draws nothing (the product's particle component does not start it) and has none."""
    cap, initial = info.get('max_particles', 0), info.get('initial_particles', 0)
    kind, rate = info.get('emitter_type', 0), info.get('birthrate', 0)
    if cap <= 0:
        return 0.0
    if kind & 1:
        alive = initial + info.get('lifespan', 0) / rate if rate > 0 else cap
    elif kind & 2:
        alive = cap
    else:
        alive = initial
    total = info.get('total_particles', 0)
    return min(alive, cap, total) if total > 0 else min(alive, cap)


def script_textures(programs: dict, script: str, texture_dir: Path) -> list[tuple[str, Path, bool]]:
    """The textures a script's particles wear, the one a player reads first, each as (its tint, its file, whether
    retail lays it over the picture instead of adding it as light). A texture on real geometry comes before one on a
    sprite (a ward's body-sized plates before the small stars that outnumber them); within each, the one more
    particles in the air wear (an item enchantment's coloured stars before its white flash). One texture per tint:
    the first that has it. Laid over when more of the particles wearing it in the air are on a GfxObj that is not
    additive than on one that is. Everything a row says of a script's colour comes from this one choice. Empty with
    no texture at hand."""
    worn: dict[str, list[float]] = {}
    for emitter in script_emitters(programs, script):
        info = programs['emitter_infos'].get(emitter) or {}
        population = emitter_population(info)
        if population > 0 and (texture := drawn_texture(programs, emitter)):
            mesh = programs['meshes'].get(info.get('hw_gfx_id') or '', {})
            sprite = bool(mesh.get('billboard', True))
            entry = worn.setdefault(texture, [sprite, 0.0, 0.0])
            entry[0] = entry[0] and sprite
            entry[1] += population
            entry[2] += population if mesh.get('additive') is False else 0.0
    chosen: list[tuple[str, Path, bool]] = []
    for texture, (_, population, laid) in sorted(worn.items(), key=lambda item: (item[1][0], -item[1][1], item[0])):
        path = texture_dir / f'{texture[2:]}.png'
        tint = texture_tint(path)
        if tint and all(tint != other for other, _, _ in chosen):
            chosen.append((tint, path, laid * 2 > population))
    return chosen


def script_tints(programs: dict, script: str, texture_dir: Path) -> list[str]:
    """Retail's colours for a script, the one a player reads first: the tint of each texture its particles wear
    (script_textures). Empty with no texture at hand."""
    return [tint for tint, _, _ in script_textures(programs, script, texture_dir)]


@functools.lru_cache(maxsize=None)
def texture_variety(path: Path) -> tuple[str | None, int]:
    """How a retail texture's hue departs from its own colour (texture_tint): (accent, drift). The accent is the
    colour of what is more than 40 degrees of hue off it ('#RRGGBB' at full brightness), when that is half a percent
    or more of the texture's light (the red flecks in an acid ward's green), else None. The drift is how far the
    rest of it turns, in degrees of hue, signed (an acid ward's toward a pure green): on the side more of its light
    has turned 12 degrees or more to, the turn nine tenths of that light is within; 0 when under 3% of its light
    has turned so far. Greys and near-black count for nothing, and each pixel counts for as much as it is drawn
    (its alpha): what a texture hides is no part of how its hue varies."""
    tint = texture_tint(path)
    if tint is None:
        return None, 0
    import colorsys
    from PIL import Image
    own = colorsys.rgb_to_hsv(*(int(tint[index:index + 2], 16) / 255 for index in (1, 3, 5)))[0] * 360
    data = Image.open(path).convert('RGBA').tobytes()
    light, far, far_sum, near = 0.0, 0.0, [0.0, 0.0, 0.0], []
    for offset in range(0, len(data), 4):
        red, green, blue, alpha = data[offset:offset + 4]
        hue, saturation, value = colorsys.rgb_to_hsv(red / 255, green / 255, blue / 255)
        if alpha == 0 or value < 0.15 or saturation < 0.3:
            continue
        cover = alpha / 255
        value *= cover
        light += value
        turn = (hue * 360 - own + 180) % 360 - 180
        if abs(turn) > 40:
            far += value
            far_sum = [far_sum[0] + red * cover, far_sum[1] + green * cover, far_sum[2] + blue * cover]
        else:
            near.append((turn, value))
    accent = None
    if light > 0 and far / light >= 0.005 and max(far_sum) > 0:
        accent = '#' + ''.join(f'{round(255 * channel / max(far_sum)):02X}' for channel in far_sum)
    # The side more of its light has turned to, by a clear step (12 degrees and more); a texture of one hue has
    # next to none on either.
    sides = {sign: sorted((abs(turn), value) for turn, value in near if turn * sign >= 12) for sign in (1, -1)}
    sign = max(sides, key=lambda side: sum(value for _, value in sides[side]))
    turned = sum(value for _, value in sides[sign])
    drift = 0
    if light > 0 and turned / light >= 0.03:
        seen = 0.0
        for turn, value in sides[sign]:
            seen += value
            drift = round(turn) * sign
            if seen >= 0.9 * turned:
                break
    return accent, drift


@functools.lru_cache(maxsize=None)
def texture_shade(path: Path) -> str | None:
    """A retail texture's colour as it is ('#RRGGBB'): the plain mean of its pixels, weighted by alpha, not brought
    to full brightness as texture_tint is. What a texture laid over the picture shows; None without the file."""
    if not path.is_file():
        return None
    from PIL import Image
    data = Image.open(path).convert('RGBA').tobytes()
    total, sums = 0, [0, 0, 0]
    for offset in range(0, len(data), 4):
        red, green, blue, alpha = data[offset:offset + 4]
        total += alpha
        sums = [sums[0] + red * alpha, sums[1] + green * alpha, sums[2] + blue * alpha]
    return '#' + ''.join(f'{round(channel / total):02X}' for channel in sums) if total else None


def script_shade(programs: dict, script: str, texture_dir: Path) -> str | None:
    """The colour of a script whose first colour retail lays over the picture instead of adding to it (its GfxObj is
    not additive: the dark panes of an Armor ward, where every other ward's are light), as texture_shade has it;
    None for one it adds, as most are. Its full-brightness tint would call a charcoal ward white. The texture is
    the one its first colour comes from (script_textures)."""
    textures = script_textures(programs, script, texture_dir)
    return texture_shade(textures[0][1]) if textures and textures[0][2] else None


def script_variety(programs: dict, script: str, texture_dir: Path) -> tuple[str | None, int]:
    """texture_variety of the texture a script's first colour comes from (script_textures): its plates', for a
    ward."""
    textures = script_textures(programs, script, texture_dir)
    return texture_variety(textures[0][1]) if textures else (None, 0)


def script_tint(programs: dict, script: str, texture_dir: Path) -> str | None:
    """Retail's colour for a script (the first of script_tints), or None with no texture at hand."""
    tints = script_tints(programs, script, texture_dir)
    return tints[0] if tints else None


def guessed_tints(programs: dict, row: dict, texture_dir: Path) -> list[str]:
    """The scripts of an aura row whose tint is its colour name's guess: no texture of theirs was at hand."""
    return sorted(script for script in row['scripts'] if script_tint(programs, script, texture_dir) is None)


def family_row(inputs: Inputs, family: str, name: str, texture_dir: Path = TEXTURES) -> dict:
    """A family's row of the product's spell aura table (Resources/Effects/spell_auras_v1.json, FAcSpellAuraTable):
    every script any table plays for one of the family's effect types, at the lowest speed threshold that picks it
    (the spell's level, 0..1), tinted with the colour retail draws it in (script_tints; its type's colour name where
    the texture dump lacks it), with the script's second colour as tint2 when it wears one (a ward's stars beside
    its plates), and how its first colour's texture varies (script_variety): an accent colour and a hue drift in
    degrees, each only when it has one. A script whose first colour retail lays over the picture instead of adding
    to it says so (blend: over) and is tinted with that texture's colour as it is (script_shade). The system is named
    after the look."""
    types = families(inputs.spells).get(family, {}).get('types', {})
    scripts: dict[str, dict] = {}
    for table in inputs.programs['script_tables']:
        for script_type, candidates in table_scripts(inputs.programs, table).items():
            if script_type not in types:
                continue
            named = TINTS.get(types[script_type] or '', '#FFFFFF')
            for mod, script in candidates:
                if script == '0x00000000':
                    continue
                known = scripts.get(script)
                if known is None or mod < known['level']:
                    tints = script_tints(inputs.programs, script, texture_dir) or [named]
                    accent, drift = script_variety(inputs.programs, script, texture_dir)
                    shade = script_shade(inputs.programs, script, texture_dir)
                    scripts[script] = {'level': mod, 'tint': shade or tints[0],
                                       **({'blend': 'over'} if shade else {}),
                                       **({'tint2': tints[1]} if tints[1:] else {}),
                                       **({'accent': accent} if accent else {}), **({'drift': drift} if drift else {})}
    stem = f'NS_AcSpell{name[:1].upper()}{name[1:]}'
    return {'name': name, 'family': family, 'system': f'{AURA_ROOT}/{stem}.{stem}',
            'types': sorted(type_name(script_type) for script_type in types), 'scripts': dict(sorted(scripts.items()))}


def _projectile(inputs: Inputs, text: str, sheet: Path | None, texture_dir: Path, row: str | None = None,
                element: str | None = None) -> int:
    weenies = projectile_weenies(inputs)
    matches = matching_projectiles(inputs, text, element)
    if matches and row:
        print(json.dumps(projectile_row(inputs, matches, row), indent=2))
        return 0
    if not matches:
        print(f'no projectile weenie matches {text}')
        return 1
    for wcid in matches:
        weenie = inputs.weenies.get(wcid, {})
        setup = weenie.get('setup')
        setup_id = f'0x{setup:08X}' if setup else None
        program = inputs.programs['setups'].get(setup_id, {}) if setup_id else {}
        spells = weenies[wcid]
        shapes = collections.Counter(shape_of(row) for _, row in spells)
        print(f"{wcid} {weenie.get('name', '?')} Setup {setup_id}: {len(spells)} spells "
              f"({', '.join(f'{shape} {count}' for shape, count in shapes.most_common())}), e.g. "
              f"{', '.join(row['name'] for _, row in spells[:3])}")
        # A bolt is usually drawn by its table's Launch script, played as it is created, not by a DefaultScript.
        emitters = set()
        default = program.get('default_script', '0x00000000')
        if default != '0x00000000':
            emitters |= script_emitters(inputs.programs, default)
            print(f"  DefaultScript {default} -> {' '.join(sorted(emitters))}")
        table = weenie.get('script_table')
        for script_type, candidates in sorted(table_scripts(inputs.programs, f'0x{table:08X}').items()) if table \
                else ():
            for mod, script in candidates:
                created = script_emitters(inputs.programs, script)
                emitters |= created
                print(f"  0x{table:08X} {type_name(script_type)} speed >= {mod:g}: {script} -> "
                      f"{' '.join(sorted(created)) or 'no emitters'}")
        for emitter in sorted(emitters):
            print(f'    {describe_emitter(inputs.programs, emitter)}')
        if sheet and len(matches) == 1:
            _sheet(inputs, emitters, sheet, texture_dir)
    return 0


WAKES = REPO / 'ue' / 'Plugins' / 'AcBridge' / 'Resources' / 'Effects' / 'spell_wakes_v1.json'
WAKE_SCHEMA = 'mattekar.spell-wakes.v1'
# The wake an element's projectiles leave in the wind (#4951; FAcSpellWakeTable) until it is tuned in the table: a
# force bolt and a blade carry the most air, every other bolt a clear share of it, lightning and the drains the least.
# strength 1 is about a strong gust's push at the path (Shock Wave's 3 was judged live), reach_cm how far off the path
# it is felt (falling to nothing there), and spread how far it pushes out from the path rather than along it (a
# pressure ring pushes outward).
WAKE_ELEMENTS = {
    'blunt': {'strength': 3.0, 'reach_cm': 400, 'spread': 0.7},
    'slash': {'strength': 2.6, 'reach_cm': 300, 'spread': 0.35},
    'pierce': {'strength': 2.0, 'reach_cm': 250, 'spread': 0.3},
    'fire': {'strength': 1.6, 'reach_cm': 220, 'spread': 0.4},
    'frost': {'strength': 1.6, 'reach_cm': 220, 'spread': 0.3},
    'acid': {'strength': 1.4, 'reach_cm': 200, 'spread': 0.3},
    'nether': {'strength': 1.6, 'reach_cm': 220, 'spread': 0.4},
    'lightning': {'strength': 1.2, 'reach_cm': 180, 'spread': 0.3},
    'health': {'strength': 1.2, 'reach_cm': 180, 'spread': 0.3},
    'stamina': {'strength': 1.2, 'reach_cm': 180, 'spread': 0.3},
    'mana': {'strength': 1.2, 'reach_cm': 180, 'spread': 0.3},
}


def wake_table(inputs: Inputs, existing: dict | None = None) -> dict:
    """The product's spell wake table: every projectile weenie by its element, and each element's wake, kept from
    existing (the table as tuned) where it has one."""
    tuned = (existing or {}).get('elements', {})
    projectiles = {str(wcid): projectile_element(rows) for wcid, rows in sorted(projectile_weenies(inputs).items())}
    projectiles = {wcid: element for wcid, element in projectiles.items() if element in WAKE_ELEMENTS}
    used = sorted(set(projectiles.values()))
    return {'schema': WAKE_SCHEMA,
            'elements': {element: tuned.get(element, WAKE_ELEMENTS[element]) for element in used},
            'projectiles': projectiles}


def _wakes(inputs: Inputs, path: Path = WAKES) -> int:
    existing = json.loads(path.read_text(encoding='utf-8')) if path.is_file() else None
    table = wake_table(inputs, existing)
    write_json_atomic(str(path), table, indent=2, encoding='utf-8', newline='\n', trailing_newline=True)
    counts = collections.Counter(table['projectiles'].values())
    print(f"{path}: {len(table['projectiles'])} projectile weenies "
          f"({', '.join(f'{element} {count}' for element, count in counts.most_common())})")
    return 0


CASTING_ROOT = '/Game/Mattekar/RuntimeContent/Effects/SpellCasting'


def casting_row(inputs: Inputs, name: str) -> dict:
    """The product's spell casting table (Resources/Effects/spell_casting_v1.json, FAcSpellCastingTable): the emitters
    each windup stage first reaches (MagicPowerUp01..10 white, then the Purple set), and the hand emitters every cast
    gesture shares (the hand trail), which the windup look reads for where the hands are. The system is named after
    the look; the edge tints start from the survey's blue and purple."""
    # The cast gestures (Magic*, not a wand's or staff's use) all draw the hand trail.
    casts = [set(emitters) for gesture, emitters in gestures(inputs) if gesture.startswith('Magic')]
    hands = set.intersection(*casts) if casts else set()
    stages: dict[str, dict] = {}
    previous: set[str] = set()
    for windup, _, emitters in windup_stages(inputs):
        purple = windup.endswith('Purple')
        number = int(re.match(r'MagicPowerUp(\d+)', windup).group(1))
        if number == 1:
            previous = set()
        for emitter in sorted(set(emitters) - previous - hands):
            stages.setdefault(emitter, {'stage': number, 'set': 'purple' if purple else 'white'})
        previous = set(emitters)
    # The animation each windup set plays further into, and its last frame (the tenth stage's reach): a caster's frame
    # in it, over that, is how far its windup has gone.
    animations: dict[str, int] = {}
    for motion in inputs.motions.get(PLAYER_MOTIONS, []):
        if motion['kind'] != 'link' or motion['from'] != MAGIC_READY or int(motion['to'], 16) not in WINDUPS:
            continue
        for clip in motion['anims']:
            animations[clip['anim']] = max(animations.get(clip['anim'], 0), clip['high_frame'])
    stem = f'NS_AcSpell{name[:1].upper()}{name[1:]}'
    return {'schema': 'mattekar.spell-casting.v1', 'system': f'{CASTING_ROOT}/{stem}.{stem}',
            'edge_tints': dict(WINDUP_EDGE_TINTS),
            'animations': dict(sorted(animations.items())),
            'hands': sorted(hands), 'stages': dict(sorted(stages.items()))}


def _casting(inputs: Inputs) -> int:
    print(f'windups ({PLAYER_MOTIONS}, from Magic Ready): each level plays further into one animation')
    previous: set[str] = set()
    for windup, reach, emitters in windup_stages(inputs):
        if re.fullmatch(r'MagicPowerUp01\w*', windup):
            previous = set()  # a new set of windups (the plain ones, then the Purple)
        new = sorted(set(emitters) - previous)
        frames = f"0-{reach if reach >= 0 else 'end'}"
        print(f"  {windup:<22} frames {frames:<7} {len(emitters)} emitters; adds {' '.join(new) or 'none'}")
        previous = set(emitters)
    print('cast gestures (Magic-stance cycles):')
    for gesture, emitters in gestures(inputs):
        print(f"  {gesture:<20} {' '.join(emitters)}")
    shown = {emitter for _, _, emitters in windup_stages(inputs) for emitter in emitters}
    shown |= {emitter for _, emitters in gestures(inputs) for emitter in emitters}
    for emitter in sorted(shown):
        print(f'    {describe_emitter(inputs.programs, emitter)}')
    return 0


def export(export_dir: Path) -> int:
    for verb, _ in EXPORTS:
        subprocess.run([str(DATPIPE), '--dat', str(REPO / 'dat'), verb, '--out', str(export_dir)], check=True)
    return 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', nargs='?', choices=['export'])
    parser.add_argument('--export-dir', type=Path, default=EXPORT)
    what = parser.add_mutually_exclusive_group()
    what.add_argument('--type')
    what.add_argument('--projectile')
    what.add_argument('--casting', action='store_true')
    what.add_argument('--family', help='with --row: a family the summary lists, e.g. "Attrib Up"')
    what.add_argument('--wakes', action='store_true', help="write the product's spell wake table")
    parser.add_argument('--textures', type=Path, help='with --type or --projectile: write the textures as a sheet')
    parser.add_argument('--row', help="with --projectile, --family or --casting: print one look of the product's "
                                      "spell projectile, aura or casting table, named this (lower-case letters and "
                                      "digits)")
    parser.add_argument('--element', choices=sorted(set(DAMAGE_TYPES.values())),
                        help='with --projectile: only weenies whose spells deal this element')
    parser.add_argument('--texture-dir', type=Path, default=TEXTURES)
    args = parser.parse_args(argv)
    if args.element and not args.projectile:
        parser.error('--element goes with --projectile')
    if args.command == 'export':
        return export(args.export_dir)
    if args.textures and not (args.type or args.projectile):
        parser.error('--textures goes with --type or --projectile')
    if args.row is not None and (not (args.projectile or args.family or args.casting) or
                                 not re.fullmatch(r'[a-z][a-z0-9]*', args.row)):
        parser.error('--row goes with --projectile, --family or --casting and takes a lower-case name of letters and '
                     'digits')
    if args.family and args.row is None:
        parser.error('--family goes with --row')
    inputs = load_inputs(args.export_dir)
    if args.type:
        script_type = type_id(args.type)
        if script_type is None:
            parser.error(f'--type takes an effect type id or name, not {args.type}')
        return _type(inputs, script_type, args.textures, args.texture_dir)
    if args.projectile:
        return _projectile(inputs, args.projectile, args.textures, args.texture_dir, args.row, args.element)
    if args.casting:
        if args.row:
            print(json.dumps(casting_row(inputs, args.row), indent=2))
            return 0
        return _casting(inputs)
    if args.wakes:
        return _wakes(inputs)
    if args.family:
        if args.family not in families(inputs.spells):
            parser.error(f'--family must be one the summary lists, not {args.family}')
        row = family_row(inputs, args.family, args.row, args.texture_dir)
        if guessed := guessed_tints(inputs.programs, row, args.texture_dir):
            print(f'{len(guessed)} of {len(row["scripts"])} tints are guesses by colour name, not what retail draws: '
                  f'{args.texture_dir} lacks the textures of {" ".join(guessed)}', file=sys.stderr)
        print(json.dumps(row, indent=2))
        return 0
    return _summary(inputs)


if __name__ == '__main__':
    sys.exit(main())
