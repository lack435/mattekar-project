"""What a batch takes on with each prop, before its concepts (#4567): report-only, no gate.

For each prop in a batch manifest:

- ``fire``: the Setup's light and default particle script, and the emitter textures that script draws by kind (flame,
  smoke, glow, other), from ue/Content/AcAssets/particle_programs_v1.json. The batch plans the kit fire or leaves
  the prop out; retail's sprites otherwise keep burning over the remaster.
- ``twins``: the other single-part Setups on the prop's single-part model (datpipe find-part-gfx), with their
  placements, light and script, and whether a RoleEntries role maps them or another system claims them. The batch
  maps each, gives it its own look, or says why it stays retail.
- ``bare``: rank.bare_audit's rows for the batch's models.

    py -m tools.props.pipeline check <manifest> [--data-root <checkout>]
"""
import collections
import json
import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from tools.props import placements, rank

PROGRAMS = Path('ue') / 'Content' / 'AcAssets' / 'particle_programs_v1.json'
# Retail particle textures by what they draw; anything else reports as 'other'.
TEXTURE_KINDS = {
    0x060038AD: ('flame', ''), 0x060037CC: ('flame', 'fire puff'), 0x060038E8: ('flame', ''),
    0x0600394F: ('flame', 'torch flame'), 0x060038E9: ('flame', 'blue magical flame'),
    0x060038AE: ('smoke', ''), 0x060038AF: ('smoke', ''),
    0x06003A31: ('glow', ''), 0x06003948: ('glow', ''), 0x060038E7: ('glow', ''),
}
_USER = re.compile(r'^setup 0x([0-9A-Fa-f]{8}) part\[\d+\] \(of (\d+)\)', re.MULTILINE)


def effects_summary(inspect_text):
    """(parts, lights, default script) from `datpipe inspect <setup>`."""
    parts, _, _ = rank.setup_summary(inspect_text)
    effects = rank._EFFECTS.search(inspect_text)
    return parts, int(effects.group(1)) if effects else 0, int(effects.group(2), 16) if effects else 0


def part_users_from(find_text):
    """[(setup, part count)] from `datpipe find-part-gfx <gfx>`."""
    return [(int(setup, 16), int(count)) for setup, count in _USER.findall(find_text)]


def script_textures(script, programs):
    """The emitter textures a particle script draws, its nested scripts (call_pes) followed, as sorted ids. Only the
    hardware GfxObj draws: the client renders it and destroys an emitter without one (datpipe Particles.cs)."""
    textures, seen, pending = set(), set(), [script]
    while pending:
        current = pending.pop()
        if not current or current in seen:
            continue
        seen.add(current)
        for operation in programs['scripts'].get(f'0x{current:08X}', {}).get('operations', []):
            if operation.get('script'):
                pending.append(int(operation['script'], 16))
            emitter = programs['emitter_infos'].get(operation.get('emitter_info', '')) or {}
            texture = programs['meshes'].get(emitter.get('hw_gfx_id') or '', {}).get('tex')
            if texture and int(texture, 16):
                textures.add(int(texture, 16))
    return sorted(textures)


def texture_kinds(textures):
    """{kind: [texture label]} for a script's textures, kinds in flame, smoke, glow, other order."""
    kinds = collections.defaultdict(list)
    for texture in textures:
        kind, note = TEXTURE_KINDS.get(texture, ('other', ''))
        kinds[kind].append(f'0x{texture:08X}' + (f' ({note})' if note else ''))
    return {kind: kinds[kind] for kind in ('flame', 'smoke', 'glow', 'other') if kind in kinds}


def fire(setup, summary, programs):
    """{lights, script, kinds} for a Setup, or None when it has neither a light nor a default script."""
    _, lights, script = summary(setup)
    if not lights and not script:
        return None
    return {'lights': lights, 'script': script, 'kinds': texture_kinds(script_textures(script, programs))}


def check(props, summary, placed, part_users, programs, roles, claimed, bare_rows):
    """A row per manifest prop: {key, setup, parts, placements, fire, twins, bare}.

    ``summary(setup)`` is effects_summary for a setup, ``placed`` counts placements by model id, ``part_users(gfx)``
    is part_users_from for a model, ``roles`` is policy_tables' {id: role}, ``claimed`` the ids another system draws
    (claimed_ids), and ``bare_rows`` rank.bare_audit's rows."""
    rows = []
    for prop in props:
        setup = int(prop['setup'], 16)
        parts, _, _ = summary(setup)
        twins = []
        if len(parts) == 1:
            for twin, count in part_users(parts[0]):
                if twin == setup or count != 1:
                    continue
                twins.append({'setup': twin, 'placements': placed.get(twin, 0), 'fire': fire(twin, summary, programs),
                              'role': roles.get(twin, ''), 'claimed': twin in claimed})
        models = {setup, *parts}
        rows.append({'key': prop['key'], 'setup': setup, 'parts': parts, 'placements': placed.get(setup, 0),
                     'fire': fire(setup, summary, programs), 'twins': twins,
                     'bare': [row for row in bare_rows if int(row['part'], 16) in models
                              or int(row['setup'], 16) == setup]})
    return rows


def _fire_text(found):
    if not found['script']:
        return f"lights={found['lights']} no script"
    kinds = '  '.join(f"{kind} {', '.join(labels)}" for kind, labels in found['kinds'].items())
    return f"lights={found['lights']} script=0x{found['script']:08X}" + (f'  {kinds}' if kinds else '  (no emitters)')


def report(rows):
    """The check's rows as readable lines."""
    lines = []
    for row in rows:
        flagged = row['fire'] or row['twins'] or row['bare']
        model = f"0x{row['parts'][0]:08X}" if len(row['parts']) == 1 else f"{len(row['parts'])} parts"
        lines.append(f"{row['key']:<20} 0x{row['setup']:08X}  {model:<10}  placed {row['placements']:5}"
                     + ('' if flagged else '  clean'))
        if row['fire']:
            lines.append(f"  fire:  {_fire_text(row['fire'])}")
        for twin in row['twins']:
            mapped = f"role {twin['role']}" if twin['role'] else 'claimed' if twin['claimed'] else 'UNMAPPED'
            lit = _fire_text(twin['fire']) if twin['fire'] else 'unlit'
            lines.append(f"  twin:  0x{twin['setup']:08X}  placed {twin['placements']:5}  {mapped:<20}  {lit}")
        for bare in row['bare']:
            lines.append(f"  bare:  {bare['kind']:<5} {bare['part']}  placed {bare['placements']:5}  {bare['role']}"
                         f" via {bare['setup']}")
    return lines


def run(manifest, data_root=rank.ROOT):
    """check over the manifest's props with the live world, policy and datpipe; ``data_root`` is the checkout whose
    gitignored dat/, AcAssets and datpipe build it reads (a worktree has none)."""
    data_root = Path(data_root)
    datpipe = data_root / rank.DATPIPE.relative_to(rank.ROOT)
    dat = data_root / 'dat'

    def datpipe_text(*args):
        # A failed lookup must not read as a clean prop.
        result = subprocess.run([str(datpipe), '--dat', str(dat), *args], capture_output=True, text=True)
        if result.returncode:
            raise SystemExit(f"datpipe {' '.join(args)} failed ({result.returncode}): {result.stderr.strip()}")
        return result.stdout
    texts = {}

    def inspect(setup):
        if setup not in texts:
            texts[setup] = datpipe_text('inspect', f'0x{setup:08X}')
        return texts[setup]

    def part_users(gfx):
        return part_users_from(datpipe_text('find-part-gfx', f'0x{gfx:08X}'))
    policy = rank.POLICY.read_text(encoding='utf-8')
    roles, _ = rank.policy_tables(policy)
    setups = sorted({model for model in roles if model >> 24 == 0x02}
                    | {int(prop['setup'], 16) for prop in manifest['props']})
    with ThreadPoolExecutor(8) as pool:  # one datpipe process per setup: bare_audit reads every role setup
        texts.update(zip(setups, pool.map(lambda setup: datpipe_text('inspect', f'0x{setup:08X}'), setups)))
    assets = data_root / placements.ASSETS.relative_to(placements.ROOT)
    placed = collections.Counter(model for _, model in placements.statics(assets))
    claimed = rank.claimed_ids()
    bare_rows = rank.bare_audit(placed, policy, lambda setup: rank.setup_summary(inspect(setup)), claimed)
    programs = json.loads((data_root / PROGRAMS).read_text(encoding='utf-8'))
    return check(manifest['props'], lambda setup: effects_summary(inspect(setup)), placed, part_users, programs, roles,
                 claimed, bare_rows)
