"""Remastered item-icon pipeline: retail icon -> imagegen -> checked, corrected icon.

Run from the repository root; work files go to out/icons/ (gitignored):

    py -m tools.icons.pipeline status                         # what is promoted, in a batch, and next
    py -m tools.icons.pipeline export                         # datpipe export-item-icons + spell table + clothing and character icons (once per DAT set)
    py -m tools.icons.pipeline rank --take 24 --name batch-02 # next batch: 24 looks, most-seen first, whole families
    py -m tools.icons.pipeline spells --take 24 --name batch-30-spells   # the same for spell icons (kind spell)
    py -m tools.icons.pipeline character --take 60 --name batch-NN-character   # skill, attribute, vital icons (kind character)
    py -m tools.icons.pipeline batch set <manifest.json> 0x06001735 object="a pair of gauntlets" orientation=...
    py -m tools.icons.pipeline generate <manifest.json> [did ...]   # imagegen + post + sheet, unattended
    py -m tools.icons.pipeline batch set <manifest.json> 0x06001735 review="the fingers point up"
    py -m tools.icons.pipeline refine <manifest.json> [did ...]     # each review note -> refine + post + sheet
    py -m tools.icons.pipeline derive <manifest.json> [did ...] [--from 0x06002D28]  # a recoloured sibling
    py -m tools.icons.pipeline edit <manifest.json> 0x06002B2D --base 0x06002B29 "Copy the first image ..."
    py -m tools.icons.pipeline edit <manifest.json> --plan <edits.json>   # a set's edits, a few at a time
    py -m tools.icons.pipeline batch accept <manifest.json> [did ...]
    py -m tools.icons.pipeline gold <manifest.json> ... --out <gold-set.png>   # accepted icons as a style sheet

generate makes every icon that has no concept yet (or the DIDs given, afresh): it writes the references, builds
each prompt, runs the vendored codex-imagegen server (imagegen.py) a few icons at a time with, in order, the
soft reference, the retail style sheet and the batch's gold set, then posts each result and rebuilds the review
sheet (out/icons/review/<batch>.png, or <batch>-1.png, -2.png, ... a page per 24 icons); it leaves out icons waiting
to be derived. derive makes such a sibling (retail recoloured part of one render: the portal gems) from its accepted
master's final, recoloured pixel by pixel the way their retail icons differ (derive.py), and posts it keeping those colours. refine applies each icon's `review` note to its session with the soft
reference, posts the new version and clears the note. batch accept marks icons accepted, files the approved
concept as concepts/<did>.png and deletes the session's other drafts. The single steps remain for one-offs:

    py -m tools.icons.pipeline refs <manifest.json>            # soft references + the retail style sheet
    py -m tools.icons.pipeline prompt <manifest.json> 0x06001735
    py -m tools.icons.pipeline post <manifest.json> 0x06001735 <generated.png>
    py -m tools.icons.pipeline sheet <manifest.json>
    py -m tools.icons.pipeline contact <manifest.json>        # the retail icons to describe a batch from
    py -m tools.icons.pipeline review <manifest.json>         # the review page; Submit writes <batch>-feedback.json
    py -m tools.icons.pipeline feedback <manifest.json> --after 2 --wait   # block for and print the next round
    py -m tools.icons.pipeline batch new <manifest.json> --name batch-01 0x06001735:"a pair of gauntlets" ...

rank and status read the ACE world database dump in out/ace-world/ (ace_world.py says where it comes from) and the
art-lab checkout beside this one (MATTEKAR_ART_LAB overrides; --art names the remastered-icons folder itself).

Manifests live in art-lab's source/assets/remastered-icons/batches/; that asset folder holds concepts/ and the
final/ icons post writes, and paths in a manifest are relative to it. post reframes and colour-corrects the
icon when that improves it (post.py), runs the checks (checks.py) and records the result. Retail icons, references and the retail style sheet are made from the player's DATs
and never leave out/ (ADR 0045).
"""
import argparse
import collections
import json
import os
import re
import shutil
import subprocess
import sys
import time
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402

from tools import ace_world  # noqa: E402
from tools.icons import batch, checks, derive, images, imagegen, post, prompts, rank, sheet  # noqa: E402

WORK = ROOT / 'out' / 'icons'
EXPORT = WORK / 'export'
REFS = WORK / 'refs'
REVIEW = WORK / 'review'
DATPIPE = ROOT / 'datpipe' / 'bin' / 'Release' / 'net10.0-windows' / 'datpipe.exe'
STYLE_BOARD = REFS / 'retail_style_board.png'
SPELL_STYLE_BOARD = REFS / 'retail_spell_style_board.png'
CHARACTER_STYLE_BOARD = REFS / 'retail_character_style_board.png'
SPELL_TABLE = EXPORT / 'spell_table.json'
CLOTHING_ICONS = EXPORT / 'clothing_icons.json'
CHARACTER_ICONS = EXPORT / 'character_icons.json'


_EXPORTED = {}


def retail(did):
    """The exported retail icon for a DID (export first), in the format datpipe recorded for it (PNG, or JPEG
    for a texture with no alpha, which loads opaque)."""
    manifest = EXPORT / 'item_icons.json'
    if not _EXPORTED.get(manifest):
        if not manifest.is_file():
            raise SystemExit(f'{manifest} is missing; run `py -m tools.icons.pipeline export` first')
        _EXPORTED[manifest] = json.loads(manifest.read_text(encoding='utf-8'))['icons']
    key = f'0x{int(did, 16):08X}'
    if key not in _EXPORTED[manifest]:
        raise SystemExit(f'{key} is not in the export (failed or not an icon DID)')
    image = Image.open(EXPORT / _EXPORTED[manifest][key]).convert('RGBA')
    # The Character window's icons are opaque on black: keyed, like the item icons' white (#7662).
    return images.clear_dark_surround(image) if key in character_dids() else image


def character_dids():
    """The skill, attribute and vital icon DIDs of the export (none before it has character_icons.json)."""
    if 'character' not in _EXPORTED:
        listing = json.loads(CHARACTER_ICONS.read_text(encoding='utf-8')) if CHARACTER_ICONS.is_file() else {}
        _EXPORTED['character'] = {f"0x{entry['icon']:08X}" for group in rank.CHARACTER_GROUPS
                                  for entry in listing.get(group, ())}
    return _EXPORTED['character']


def save_manifest(path, manifest):
    write_json_atomic(Path(path), manifest, indent=1, encoding='utf-8', newline='\n', trailing_newline=True)


def asset_folder(manifest_path):
    """The icon asset folder a manifest belongs to (the manifest sits in its batches/)."""
    return Path(manifest_path).resolve().parent.parent


def relative(path, folder):
    """A path as the manifest records it: relative to the asset folder when inside it."""
    path = Path(path).resolve()
    try:
        return path.relative_to(folder).as_posix()
    except ValueError:
        return str(path)


def cmd_export(args):
    EXPORT.mkdir(parents=True, exist_ok=True)
    for verb, output in (('export-item-icons', EXPORT / 'item_icons.json'), ('export-spell-table', SPELL_TABLE),
                         ('export-clothing-icons', CLOTHING_ICONS), ('export-character-icons', CHARACTER_ICONS)):
        if output.is_file() and not args.force:
            print(f'{output} already exported (--force to redo)')
            continue
        subprocess.run([str(DATPIPE), '--dat', str(ROOT / 'dat'), verb, '--out', str(EXPORT)], check=True)


def prompt_kind(manifest):
    """The art direction a batch's icons are drawn with: its kind (item, spell or character)."""
    return batch.kind(manifest)


def style_board(manifest):
    """(the retail style sheet's path, its DIDs) for the batch's art direction."""
    kind = prompt_kind(manifest)
    if kind == 'spell':
        return SPELL_STYLE_BOARD, prompts.RETAIL_SPELL_STYLE_BOARD
    if kind == 'character':
        return CHARACTER_STYLE_BOARD, prompts.RETAIL_CHARACTER_STYLE_BOARD
    return STYLE_BOARD, prompts.RETAIL_STYLE_BOARD


def _save_aside(image, path):
    """Save beside the path, then move into place: a generate running at the same time never reads half a file."""
    staged = path.with_name(path.name + f'.{os.getpid()}.new')
    image.save(staged, format='PNG')
    os.replace(staged, path)


def write_references(manifest, icons=None):
    """The retail style board and the soft reference of each icon (every icon in the batch unless icons are given),
    from retail without its detached specks. Rewritten every time: they are quick to make, and one written by an
    earlier version of this would otherwise be reused."""
    REFS.mkdir(parents=True, exist_ok=True)
    board, dids = style_board(manifest)
    _save_aside(images.board([checks.without_specks(retail(did)) for did in dids]), board)
    for icon in manifest['icons'] if icons is None else icons:
        _save_aside(images.soft_reference(checks.without_specks(retail(icon['did']))), REFS / f"{icon['did']}.png")


def references(manifest_path, manifest, icon):
    """The imagegen references, in the order the prompt names them."""
    paths = [REFS / f"{icon['did']}.png", style_board(manifest)[0]]
    if manifest.get('gold'):
        paths.append(asset_folder(manifest_path) / manifest['gold'])
    return paths + reference_art(manifest_path, icon)


def reference_art(manifest_path, icon):
    """[the final of the icon's `reference`] (an accepted icon it shows small: a scroll's spell), or []."""
    if not icon.get('reference'):
        return []
    folder = asset_folder(manifest_path)
    return [folder / accepted_icon(folder, icon['reference'])['final']]


def cmd_refs(args):
    write_references(batch.load(args.manifest))
    print(f'references in {REFS}')


def cmd_prompt(args):
    manifest = batch.load(args.manifest)
    icon = batch.find(manifest, args.did)
    print(prompts.build(batch.spec(icon), gold=bool(manifest.get('gold')), kind=prompt_kind(manifest),
                        reference=bool(icon.get('reference'))))
    print('references, in order:', *references(args.manifest, manifest, icon), sep='\n  ', file=sys.stderr)


def post_icon(manifest_path, icon, image):
    """Post one generated image as the icon's final (art, checks); updates icon, returns the report. A derived
    icon keeps its colours (derive fitted them to retail); clearing derive_from matches them again."""
    art, report = post.finalize(retail(icon['did']), Image.open(image),
                                      match_colour=icon.get('colour') != 'keep' and not icon.get('derive_from'))
    folder = asset_folder(manifest_path)
    (folder / 'final').mkdir(parents=True, exist_ok=True)
    stem = folder / 'final' / icon['did']
    # Every output is written aside first and only then moved into place, so a failed write leaves the icon's
    # previous final and report together.
    outputs = (Path(f'{stem}.png'), Path(f'{stem}.json'))
    staged = [path.with_name(path.name + '.new') for path in outputs]
    art.save(staged[0], format='PNG')
    write_json_atomic(staged[1], report, indent=1, encoding='utf-8', newline='\n', trailing_newline=True)
    _replace_together(staged, outputs)
    icon['concept'] = relative(image, folder)
    icon['final'] = relative(f'{stem}.png', folder)
    icon['flags'] = report['flags']
    return report


def _replace_together(staged, outputs):
    """Move each staged file over its output; if one cannot be replaced, put every earlier output back."""
    moved_aside = []
    try:
        for new, path in zip(staged, outputs):
            if path.exists():
                old = path.with_name(path.name + '.old')
                path.replace(old)
                moved_aside.append((old, path))
            new.replace(path)
    except OSError:
        for old, path in moved_aside:
            old.replace(path)
        raise
    for old, _ in moved_aside:
        old.unlink()


def cmd_post(args):
    manifest = batch.load(args.manifest)
    report = post_icon(args.manifest, batch.find(manifest, args.did), args.image)
    save_manifest(args.manifest, manifest)
    print(json.dumps(report))


def session_name(icon):
    """A new imagegen session for the icon: icon-<did>, then icon-<did>-2, ... each time it is generated afresh."""
    base = f"icon-{icon['did']}"
    match = re.fullmatch(re.escape(base) + r'(?:-(\d+))?', icon.get('session') or '')
    if not match:
        return base
    return f'{base}-{int(match.group(1) or 1) + 1}'


def _run(args, manifest, targets, start, record, after=None, prepare=None):
    """start(client, icon) -> image for each target, a few at a time; post each image as it arrives, record() it
    and save the manifest, then rebuild the review sheet. after maps a target's DID to the target it is built from:
    it starts once that one is posted, and fails with it. prepare(icon) sets what post reads just before posting,
    undone if the post fails. A failure is reported and does not stop the rest."""
    after = after or {}
    failed = []
    waiting = [icon for icon in targets if after.get(icon['did'])]

    def fail(did, reason):
        failed.append(did)
        print(f'{did}: FAILED {reason}', flush=True)
        for dependant in [icon for icon in waiting if after[icon['did']] == did]:
            waiting.remove(dependant)
            fail(dependant['did'], f'its base {did} failed')

    with imagegen.ImageGen() as client, ThreadPoolExecutor(max_workers=args.jobs) as pool:
        running = {pool.submit(start, client, icon): icon for icon in targets if not after.get(icon['did'])}
        while running:
            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for future in done:
                icon = running.pop(future)
                before = dict(icon)
                try:
                    image = future.result()
                    if prepare:
                        prepare(icon)
                    report = post_icon(args.manifest, icon, image)
                except (imagegen.ImageGenError, ValueError, OSError) as error:
                    icon.clear()
                    icon.update(before)
                    fail(icon['did'], error)
                    continue
                record(icon)
                save_manifest(args.manifest, manifest)
                print(f"{icon['did']}: {', '.join(report['flags']) or 'ok'} {' '.join(report['applied'])}", flush=True)
                for dependant in [row for row in waiting if after[row['did']] == icon['did']]:
                    waiting.remove(dependant)
                    running[pool.submit(start, client, dependant)] = dependant
    if any(icon.get('final') for icon in manifest['icons']):
        cmd_sheet(args)
    if failed:
        raise SystemExit(f"{len(failed)} failed: {' '.join(failed)}")


SESSION_ATTEMPTS = 20


def cmd_generate(args):
    manifest = batch.load(args.manifest)
    if args.dids:
        targets = list({batch.find(manifest, did)['did']: batch.find(manifest, did) for did in args.dids}.values())
    else:
        waiting = [icon['did'] for icon in manifest['icons'] if batch.stage(icon) == 'derive']
        if waiting:
            print(f"{len(waiting)} wait to be derived, not generated (pipeline derive): {' '.join(waiting)}", flush=True)
        targets = [icon for icon in manifest['icons'] if not icon.get('concept') and icon['did'] not in waiting]
    if not targets:
        raise SystemExit('every icon already has a concept or waits to be derived (name DIDs to generate them afresh)')
    undescribed = [icon['did'] for icon in targets if not icon.get('object')]
    if undescribed:
        raise SystemExit(f"describe these first (batch set ... object=...): {' '.join(undescribed)}")
    write_references(manifest, targets)
    concepts = asset_folder(args.manifest) / 'concepts'
    sessions = {icon['did']: session_name(icon) for icon in targets}

    def start(client, icon):
        prompt = prompts.build(batch.spec(icon), gold=bool(manifest.get('gold')), kind=prompt_kind(manifest),
                               reference=bool(icon.get('reference')))
        for attempt in range(SESSION_ATTEMPTS):
            if attempt:
                # The name was taken by an earlier run (another batch, a trial): nothing was spent, take the next.
                sessions[icon['did']] = session_name({'did': icon['did'], 'session': sessions[icon['did']]})
            try:
                return client.generate(prompt, references(args.manifest, manifest, icon), sessions[icon['did']],
                                       concepts)
            except imagegen.SessionExists:
                continue
        raise imagegen.ImageGenError(f"no free session name: tried {SESSION_ATTEMPTS}, up to {sessions[icon['did']]}")

    def record(icon):
        icon['session'] = sessions[icon['did']]
        icon['accepted'] = False

    print(f'generating {len(targets)} icons, {args.jobs} at a time', flush=True)
    _run(args, manifest, targets, start, record)


def refine_reference(manifest):
    """What every refine note ends with: an edit request that does not say so can come back on an opaque background."""
    return (f'The attached reference is the original small icon, enlarged and softened. Keep '
            f'{prompts.KEEP[prompt_kind(manifest)]}, and everything this note does not mention.')


def cmd_refine(args):
    manifest = batch.load(args.manifest)
    if args.dids:
        targets = list({batch.find(manifest, did)['did']: batch.find(manifest, did) for did in args.dids}.values())
    else:
        targets = [icon for icon in manifest['icons'] if icon.get('review') and not icon.get('accepted')]
    if not targets:
        raise SystemExit('no icon has a review note to apply (batch set ... review=...)')
    derived = [icon['did'] for icon in targets if icon.get('derive_from')]
    if derived:
        raise SystemExit(f"these are derived, not generated: derive them again, or clear derive_from (batch set ... "
                         f"derive_from=) to refine their own session: {' '.join(derived)}")
    unready = [icon['did'] for icon in targets if not (icon.get('review') and icon.get('session'))]
    if unready:
        raise SystemExit(f"these need a session and a review note (batch set ... review=...): {' '.join(unready)}")
    write_references(manifest, targets)

    def start(client, icon):
        extra = reference_art(args.manifest, icon)  # after the soft reference, so the SECOND image when given
        note = f"{icon['review']} {refine_reference(manifest)}"
        if extra:
            note += ' ' + prompts.reference_sentence('SECOND', prompt_kind(manifest))
        return client.refine(icon['session'], note, [REFS / f"{icon['did']}.png"] + extra)

    def record(icon):
        icon['review'] = ''
        icon['accepted'] = False

    print(f'refining {len(targets)} icons, {args.jobs} at a time', flush=True)
    _run(args, manifest, targets, start, record)


# edit wraps its note in these: the base image comes first, the icon's own soft reference second.
EDIT_OPENING = {'item': 'Make a game inventory icon on a fully transparent background.',
                'spell': 'Make a game spell icon.',
                'character': 'Make a game skill icon.'}
EDIT_CLOSING = ('The {ordinal} image is the original low-resolution icon, for the layout and colours only. '
                'Keep {keep}.')


def edit_session_name(did, taken):
    """icon-<did>-edit, then -edit-2, ...: the first a previous edit (or another run) has not used."""
    base = f'icon-{did}-edit'
    return next(name for name in [base] + [f'{base}-{number}' for number in range(2, 2 + len(taken) + 1)]
                if name not in taken)


EDIT_KEYS = {'did', 'base', 'note', 'keep_colour', 'with'}


def edit_plan(args):
    """The edits to make: the --plan file's entries ({did, base, note, keep_colour?} each), or the one the command
    line names."""
    if not args.plan:
        if not (args.did and args.note and args.base):
            raise SystemExit('edit needs a DID, a note and --base (or --plan <edits.json> for several)')
        entry = {'did': args.did, 'base': args.base, 'note': args.note, 'keep_colour': args.keep_colour}
        if args.with_image:
            entry['with'] = args.with_image
        return [entry]
    if args.did or args.note or args.base or args.keep_colour or args.with_image:
        raise SystemExit('--plan takes every edit from its file: name no DID, note, --base, --with or --keep-colour')
    plan = Path(args.plan)
    if not plan.is_file():
        raise SystemExit(f'no plan at {plan}')
    entries = json.loads(plan.read_text(encoding='utf-8'))
    if not (isinstance(entries, list) and entries):
        raise SystemExit(f'{plan}: a plan is a JSON list of edits, each {{"did", "base", "note", "keep_colour"}}')
    for number, entry in enumerate(entries, 1):
        if not (isinstance(entry, dict) and {'did', 'base', 'note'} <= entry.keys() <= EDIT_KEYS
                and all(isinstance(entry[key], str) and entry[key] for key in ('did', 'base', 'note'))
                and isinstance(entry.get('keep_colour', False), bool)
                and isinstance(entry.get('with', ''), str)):
            raise SystemExit(f'{plan}: edit {number} needs a did, base and note (and may set keep_colour true or '
                             f'false, and with an image), nothing else: {json.dumps(entry)}')
    return entries


def cmd_edit(args):
    """Icons from other images: each a new imagegen session given the base image (an accepted icon's final, a file,
    the icon's own current concept, or the final another edit in the same plan makes) and the icon's soft reference,
    with the note saying what to keep and what to change. For what a pixel mask cannot separate (a whole arrowhead in
    its aura), another icon's drawing to build on (gauntlets with a sibling's sword), and a set built from one master
    (--plan: shield covers edited from the plain shield, their recolours from the first cover). Run a few at a time
    like generate; an edit built on another starts once that one is posted, and fails with it."""
    manifest = batch.load(args.manifest)
    folder = asset_folder(args.manifest)
    entries = edit_plan(args)
    icons = {}
    for entry in entries:
        icon = batch.find(manifest, entry['did'])
        if icon['did'] in icons:
            raise SystemExit(f"{icon['did']} is edited twice: one edit per icon a run")
        icons[icon['did']] = icon
    bases, after = {}, {}
    for entry, did in zip(entries, icons):
        if entry['base'] == 'self':
            if not icons[did].get('concept'):
                raise SystemExit(f'{did} has no concept yet to edit (generate or derive it first)')
            bases[did] = folder / icons[did]['concept']
        elif re.fullmatch(r'(0x)?[0-9a-fA-F]{1,8}', entry['base']):
            source = batch.did_hex(entry['base'])
            if source in icons:  # another edit in this plan: built on the final it makes
                after[did] = source
                continue
            bases[did] = folder / accepted_icon(folder, source)['final']
        else:
            bases[did] = Path(entry['base'])
        if not bases[did].is_file():
            raise SystemExit(f'no base image at {bases[did]}')
    extras = {}
    for entry, did in zip(entries, icons):
        if entry.get('with'):
            extras[did] = edit_image(folder, entry['with'])
    for did in after:
        chain = [did]
        while chain[-1] in after:
            chain.append(after[chain[-1]])
            if chain[-1] in chain[:-1]:
                raise SystemExit(f"these edits are each other's base: {' <- '.join(chain)} (self edits an icon's own "
                                 'concept)')
    write_references(manifest, list(icons.values()))
    notes = {did: entry['note'] for did, entry in zip(icons, entries)}
    keep_colour = {did: bool(entry.get('keep_colour')) for did, entry in zip(icons, entries)}
    tried, used = {did: set() for did in icons}, {}

    def start(client, icon):
        did = icon['did']
        base = folder / icons[after[did]]['final'] if did in after else bases[did]
        print(f'editing {did} from {base.name}', flush=True)
        kind = prompt_kind(manifest)
        images = [base] + ([extras[did]] if did in extras else []) + [REFS / f'{did}.png']
        ordinal = 'third' if did in extras else 'second'
        prompt = f'{EDIT_OPENING[kind]} {notes[did]} {EDIT_CLOSING.format(ordinal=ordinal, keep=prompts.KEEP[kind])}'
        for _ in range(SESSION_ATTEMPTS):
            session = edit_session_name(did, tried[did])
            tried[did].add(session)
            try:
                image = client.generate(prompt, images, session, folder / 'concepts')
            except imagegen.SessionExists:  # an earlier edit took the name: nothing was spent, take the next
                continue
            used[did] = session
            return image
        raise imagegen.ImageGenError(f'no free session name: tried {SESSION_ATTEMPTS}')

    def prepare(icon):
        # An edit is the icon's own drawing from now on: no longer derived (so refine takes it, and post matches
        # retail's colours unless keep_colour asks it not to).
        icon['derive_from'] = ''
        icon['colour'] = 'keep' if keep_colour[icon['did']] else ''

    def record(icon):
        icon['session'] = used[icon['did']]
        icon['review'] = ''
        icon['accepted'] = False

    if len(icons) > 1:
        print(f'editing {len(icons)} icons, {args.jobs} at a time ({len(after)} once their base is edited)', flush=True)
    _run(args, manifest, list(icons.values()), start, record, after, prepare)


def edit_image(folder, spec):
    """An edit's second image (--with): an accepted icon's final by DID, or an image file. The note says what to take
    from it (a set's shared sphere, a sibling's eye)."""
    if re.fullmatch(r'(0x)?[0-9a-fA-F]{1,8}', spec):
        image = folder / accepted_icon(folder, batch.did_hex(spec))['final']
    else:
        image = Path(spec)
    if not image.is_file():
        raise SystemExit(f'no image at {image}')
    return image


class NotAccepted(ValueError):
    """A master in a batch that is not accepted yet: its siblings wait for it."""


def accepted_icon(folder, did):
    """The accepted icon did from any batch in the asset folder, to derive siblings from."""
    did = batch.did_hex(did)
    for _, manifest in batches(folder):
        icon = next((row for row in manifest['icons'] if row['did'] == did), None)
        if icon:
            if not (icon.get('accepted') and icon.get('final')):
                raise NotAccepted(f'{did} is not accepted yet: derive from a reviewed icon, so its siblings share its shape')
            return icon
    raise ValueError(f'{did} is not in any batch in {folder}')


def cmd_derive(args):
    manifest = batch.load(args.manifest)
    if args.dids:
        targets = list({batch.find(manifest, did)['did']: batch.find(manifest, did) for did in args.dids}.values())
    else:
        targets = [icon for icon in manifest['icons'] if batch.stage(icon) == 'derive']
    if not targets:
        raise SystemExit('no icon waits to be derived (name DIDs, with --from the accepted icon to derive them from)')
    folder = asset_folder(args.manifest)
    (folder / 'concepts').mkdir(parents=True, exist_ok=True)
    waiting, refused = [], []
    for icon in targets:
        source = args.source or icon.get('derive_from')
        if not source:
            raise SystemExit(f"{icon['did']}: name the accepted icon to derive it from (--from <did>)")
        try:
            master = accepted_icon(folder, source)
        except NotAccepted as error:  # its master (in this batch, say) is not reviewed yet: derive the rest
            waiting.append(icon['did'])
            print(f"{icon['did']}: waits -- {error}", flush=True)
            continue
        except ValueError as error:
            raise SystemExit(str(error)) from None
        concept = folder / 'concepts' / f"icon-{icon['did']}-derived.png"
        try:
            with Image.open(folder / master['final']) as master_final:
                derive.recolour(master_final, retail(master['did']), retail(icon['did'])).save(concept)
        except ValueError as error:  # not that master recoloured (another outline): one icon, not the whole run
            refused.append(icon['did'])
            print(f"{icon['did']}: refused -- {error}", flush=True)
            continue
        # The session stays: clearing derive_from later goes back to refining what imagegen made.
        icon.update(derive_from=master['did'], review='', accepted=False, object=icon.get('object') or master['object'])
        report = post_icon(args.manifest, icon, concept)
        save_manifest(args.manifest, manifest)
        print(f"{icon['did']}: from {master['did']} {', '.join(report['flags']) or 'ok'}", flush=True)
    if len(waiting) + len(refused) < len(targets):
        cmd_sheet(args)
    if waiting:
        print(f"{len(waiting)} wait for their master to be accepted: {' '.join(waiting)}", flush=True)
    if refused:
        raise SystemExit(f"{len(refused)} are not their master recoloured: give each its own drawing (batch set ... "
                         f"derive_from=, then generate) or derive it from another master: {' '.join(refused)}")


def draft_pattern(did):
    """An icon's own drafts in concepts/: its imagegen versions, edits and derived concepts."""
    return f'icon-{did}*.png'


def concept_users(folder, manifests):
    """Each concept file the manifests point at -> the DIDs whose concept it is."""
    users = collections.defaultdict(set)
    for manifest in manifests:
        for icon in manifest['icons']:
            if icon.get('concept'):
                users[(folder / icon['concept']).resolve()].add(icon['did'])
    return users


def accept(manifest_path, icon, users):
    """Mark the icon accepted and file its concept as concepts/<did>.png (prune_drafts then removes the rest,
    once the manifest records this). The concept moves only when it is the icon's own draft and no other icon's
    concept (users, from concept_users); anything else -- another icon's approved concept reused with post, an
    image from outside concepts/ -- is copied, so its owner keeps it. Safe to repeat after an accept that stopped
    partway."""
    if not icon.get('final'):
        raise ValueError(f"{icon['did']} has no final to accept")
    folder = asset_folder(manifest_path)
    approved = (folder / 'concepts' / f"{icon['did']}.png").resolve()
    current = (folder / icon['concept']).resolve()
    if current != approved and current.is_file():
        if (current.parent == approved.parent and current.match(draft_pattern(icon['did']))
                and not users.get(current, set()) - {icon['did']}):
            current.replace(approved)
        else:
            staged = approved.with_name(approved.name + f'.{os.getpid()}.new')
            shutil.copyfile(current, staged)
            os.replace(staged, approved)
    if not approved.is_file():
        raise ValueError(f"{icon['did']}: its concept {icon['concept']} is missing")
    icon['concept'] = relative(approved, folder)
    icon['accepted'] = True


def prune_drafts(manifest_path, icon, users):
    """Delete an accepted icon's other versions: imagegen drafts, derived concepts, images posted by hand. accept
    has filed the approved one as concepts/<did>.png, which this does not match. A draft that is another icon's
    concept (users, from concept_users) stays."""
    for draft in (asset_folder(manifest_path) / 'concepts').glob(draft_pattern(icon['did'])):
        others = users.get(draft.resolve(), set()) - {icon['did']}
        if others:
            print(f"kept {draft.name}: the concept of {' '.join(sorted(others))}")
            continue
        draft.unlink()


def _final(icon, folder):
    path = folder / icon['final']
    return path, path.with_suffix('.json')


def save_sheet(image, out, attempts=5):
    """Save a review or contact sheet, retrying for a few seconds: on Windows an image viewer showing the previous
    sheet holds the file, and the save is refused until it lets go."""
    for attempt in range(attempts):
        try:
            image.save(out)
            return
        except OSError:
            if attempt == attempts - 1:
                raise
            time.sleep(1)


# Icons per review or contact sheet page: past this the sheet is too tall to judge at screen size.
SHEET_PAGE = 24


def save_pages(stem, rows, build):
    """Save build(rows) as sheets of SHEET_PAGE icons: <stem>.png for one page, else <stem>-1.png, <stem>-2.png, ...
    Pages of the other form left from an earlier, differently sized run are removed. Returns the paths."""
    REVIEW.mkdir(parents=True, exist_ok=True)
    chunks = [rows[start:start + SHEET_PAGE] for start in range(0, len(rows), SHEET_PAGE)] or [[]]
    if len(chunks) == 1:
        paths = [REVIEW / f'{stem}.png']
    else:
        paths = [REVIEW / f'{stem}-{number}.png' for number in range(1, len(chunks) + 1)]
    for chunk, path in zip(chunks, paths):
        save_sheet(build(chunk), path)
    page = re.compile(re.escape(stem) + r'(-\d+)?\.png')
    for stale in REVIEW.glob(f'{stem}*.png'):
        if page.fullmatch(stale.name) and stale not in paths:
            try:
                stale.unlink()
            except OSError:
                pass  # held open by a viewer: harmless, the current pages are written
    return paths


def cmd_sheet(args):
    manifest = batch.load(args.manifest)
    folder = asset_folder(args.manifest)
    done = [icon for icon in manifest['icons'] if icon.get('final') and _final(icon, folder)[0].is_file()]
    if not done:
        raise SystemExit('no icon in the batch has been through post yet')
    reports = {icon['did']: json.loads(_final(icon, folder)[1].read_text()) for icon in done}
    outliers = checks.structure_outliers(reports)
    rows = []
    for icon in done:
        art, _ = _final(icon, folder)
        look = 'look: orientation/misread' if icon['did'] in outliers else ''
        label = f"{icon['did'][4:]} {icon['object'][:28]}"
        rows.append((label, retail(icon['did']), Image.open(art), reports[icon['did']], look))
    effects = {did: retail(f'0x{did:08X}') for did in (sheet.MAGICAL, sheet.FIRE)}
    for path in save_pages(manifest['name'], rows, lambda page: sheet.build(page, effects)):
        print(path)


ART_LAB_ICONS = Path('source') / 'assets' / 'remastered-icons'
STAGE_LABELS = {'object': 'to describe', 'derive': 'to derive', 'concept': 'to generate', 'final': 'to post',
                'accepted': 'to review', 'done': 'accepted'}


def art_folder(args):
    """The art-lab remastered-icons folder: --art, else the art-lab checkout beside this one."""
    if getattr(args, 'art', None):
        return Path(args.art)
    from tools.sibling_checkout import ART_LAB, sibling_checkout  # noqa: PLC0415 -- only rank and status need it
    return sibling_checkout(ART_LAB) / ART_LAB_ICONS


def promoted():
    """(the promoted icon DIDs, the authored revision) from the product's provenance.json."""
    from tools.interface_art import remastered_item_icons  # noqa: PLC0415
    record = json.loads((remastered_item_icons.SOURCE / 'provenance.json').read_text(encoding='utf-8'))
    return {f"0x{entry['did']}" for entry in record['textures']}, record['authored_revision']


def batches(folder):
    return [(path, batch.load(path)) for path in sorted((folder / 'batches').glob('*.json'))]


def exported_icons():
    """({did: exported retail icon path}, the inventory's chrome DIDs) from the retail export."""
    export = EXPORT / 'item_icons.json'
    if not export.is_file():
        raise SystemExit(f'{export} is missing; run `py -m tools.icons.pipeline export` first')
    listing = json.loads(export.read_text(encoding='utf-8'))
    icons = {did: EXPORT / path for did, path in listing['icons'].items()}
    return icons, set(listing['item_type_backgrounds'].values()) | set(listing['ui_effect_icons'].values())


def weenies():
    try:
        dump = ace_world.find_dump()
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from None
    return rank.parse(dump)


def spell_table():
    if not SPELL_TABLE.is_file():
        raise SystemExit(f'{SPELL_TABLE} is missing; run `py -m tools.icons.pipeline export` first')
    return json.loads(SPELL_TABLE.read_text(encoding='utf-8'))


def clothing_icons():
    if not CLOTHING_ICONS.is_file():
        raise SystemExit(f'{CLOTHING_ICONS} is missing; run `py -m tools.icons.pipeline export` first')
    return rank.clothing_icons(json.loads(CLOTHING_ICONS.read_text(encoding='utf-8')))


def ranking():
    """(ranked carried-item icons, their recolour families) from the ACE dump and the retail export, the icons
    items' ClothingTables give their palette templates included (#3992)."""
    icons, chrome = exported_icons()
    ranked = rank.rank(weenies(), icons, chrome, clothing_icons())
    return ranked, rank.families(ranked, icons)


def spell_ranking():
    """(ranked spell icons, their recolour families) from the exported spell table and the retail export."""
    icons, chrome = exported_icons()
    ranked = rank.spells(spell_table(), icons, chrome)
    return ranked, rank.families(ranked, icons)


def character_ranking():
    """(the Character window's skill, attribute and vital icons in its order, their recolour families) from the
    exported character icons and the retail export (#7662)."""
    if not CHARACTER_ICONS.is_file():
        raise SystemExit(f'{CHARACTER_ICONS} is missing; run `py -m tools.icons.pipeline export` first')
    icons, chrome = exported_icons()
    ranked = rank.character(json.loads(CHARACTER_ICONS.read_text(encoding='utf-8')), icons, chrome)
    # Keyed, as generate and derive see them: on their shared black ground every icon has the same outline.
    return ranked, rank.families(ranked, icons, load=retail)


# rank's commands: (the ranking, looked up when called, what it ranks, the kind of batch --take starts).
RANKINGS = {'rank': (lambda: ranking(), 'carried-item', 'item'),
            'spells': (lambda: spell_ranking(), 'spell', 'spell'),
            'character': (lambda: character_ranking(), 'skill, attribute and vital', 'character')}


def _rank_line(row, family, sizes):
    leader = family.get(row['did'])
    kin = f"family of {sizes[leader]}" + ('' if leader == row['did'] else f' ({leader})') if leader else ''
    return f"  {row['did']}  {row['score']:5d}  {kin:<30} {', '.join(row['names'])[:60]}"


def take(remaining, family, count):
    """The next count looks (recolour families, or icons in none), each with every member still to do, in rank
    order within it: a family is remastered together, one master and its derived siblings."""
    looks = {}
    for row in remaining:
        look = family.get(row['did'], row['did'])
        if look in looks:
            looks[look].append(row)
        elif len(looks) < count:
            looks[look] = [row]
    return [row for rows in looks.values() for row in rows]


def plan(taken, family, masters, retail_of):
    """[(row, derive_from)] for a batch. A look has one master: the accepted icon its first member recolours, or
    else that member, generated. Each member derives from the look's master when it recolours it, else from the
    first other master ({did: retail icon}, accepted icons first, then this batch's) it recolours. A member that
    recolours none once its look has a master (a scroll with a symbol of its own) is left for a later batch, where
    it leads its own look: a family never gets a second generated master. masters is extended with the batch's."""
    chosen, master_of = [], {}
    for row in taken:
        image = retail_of(row['did'])
        look = family.get(row['did'], row['did'])
        preferred = master_of.get(look)
        candidates = {preferred: masters[preferred], **masters} if preferred in masters else masters
        source = derive.suggest(image, candidates)
        if source:
            master_of.setdefault(look, source)
            chosen.append((row, source))
        elif look not in master_of:
            master_of[look] = row['did']
            masters[row['did']] = image
            chosen.append((row, ''))
    return chosen


def claimed_icons(folder):
    """Every icon promoted or in a batch."""
    done, _ = promoted()
    return done | {icon['did'] for _, manifest in batches(folder) for icon in manifest['icons']}


def cmd_rank(args):
    """rank (carried items), spells (spell icons, a batch of kind spell) or character (the Character window's skill,
    attribute and vital icons, a batch of kind character): the next icons, or --take a batch."""
    ranker, what, kind = RANKINGS[args.command]
    folder = art_folder(args)
    claimed = claimed_icons(folder)
    ranked, family = ranker()
    remaining = [row for row in ranked if row['did'] not in claimed]
    sizes = collections.Counter(family.values())
    if not args.take:
        print(f'{len(remaining)} of {len(ranked)} {what} icons are not promoted or in a batch; next:')
        for row in remaining[:args.limit]:
            print(_rank_line(row, family, sizes))
        return
    if not args.name:
        raise SystemExit(f'{args.command} --take needs --name batch-NN')
    path = folder / 'batches' / f'{args.name}.json'
    if path.exists():
        raise SystemExit(f'{path} already exists')
    # A recolour of an accepted icon, or of this batch's master of its family, is derived from it rather than
    # generated with a drawing of its own.
    masters = {icon['did']: retail(icon['did']) for _, other in batches(folder) for icon in other['icons']
               if icon.get('accepted') and icon.get('final') and not icon.get('derive_from')}
    if getattr(args, 'derived_only', False):
        # #3992: only icons that recolour an accepted icon, so the batch is derived whole and generates nothing.
        index = derive.MasterIndex(masters)
        remaining = [row for row in remaining if index.suggest(retail(row['did']))]
        print(f'{len(remaining)} of them recolour an accepted icon')
    chosen = plan(take(remaining, family, args.take), family, masters, retail)
    manifest = batch.new(args.name, [(row['did'], '') for row, _ in chosen])
    if kind != 'item':
        manifest['kind'] = kind
    for icon, (row, source) in zip(manifest['icons'], chosen):
        icon['names'] = row['names']  # what the game calls it: a hint for the object line, not part of the prompt
        icon['derive_from'] = source
    save_manifest(path, manifest)
    print(path)
    for row, source in chosen:
        print(_rank_line(row, family, sizes) + (f"  [derive from {source}]" if source else ''))
    generated = sum(1 for _, source in chosen if not source)
    print(f'{len(chosen)} icons: {generated} to generate, {len(chosen) - generated} to derive')
    args.manifest = path
    cmd_contact(args)


def cmd_contact(args):
    manifest = batch.load(args.manifest)
    rows = [([icon['did'] + (f" from {icon['derive_from']}" if icon.get('derive_from') else ''),
              icon['object'] or ', '.join(icon.get('names') or [])], retail(icon['did'])) for icon in manifest['icons']]
    for path in save_pages(f"{manifest['name']}-contact", rows, sheet.contact):
        print(path)


def cmd_status(args):
    folder = art_folder(args)
    done, revision = promoted()
    print(f'promoted: {len(done)} icons (authored revision {revision})')
    print(f"batches in {folder / 'batches'}:")
    for path, manifest in batches(folder):
        stages = collections.Counter(batch.stage(icon) for icon in manifest['icons'])
        parts = [f'{stages[stage]} {label}' for stage, label in STAGE_LABELS.items() if stages[stage]]
        waiting = sum(1 for icon in manifest['icons'] if icon.get('accepted') and icon['did'] not in done)
        if waiting:
            parts.append(f'{waiting} accepted but not promoted')
        print(f"  {path.stem}: {len(manifest['icons'])} icons -- {', '.join(parts)}")
    try:
        ranked, family = ranking()
    except SystemExit as missing:
        print(f'ranking unavailable: {missing}')
        return
    claimed = done | {icon['did'] for _, manifest in batches(folder) for icon in manifest['icons']}
    remaining = [row for row in ranked if row['did'] not in claimed]
    looks = {family.get(row['did'], row['did']) for row in remaining}
    print(f'ranking: {len(remaining)} of {len(ranked)} carried-item icons left, {len(looks)} distinct looks; next:')
    sizes = collections.Counter(family.values())
    for row in remaining[:args.limit]:
        print(_rank_line(row, family, sizes))
    for command, label in (('spells', 'spells'), ('character', 'character')):
        ranker, what, _ = RANKINGS[command]
        try:
            rows, kin = ranker()
        except SystemExit as missing:
            print(f'{what} ranking unavailable: {missing}')
            continue
        left = [row for row in rows if row['did'] not in claimed]
        looks = {kin.get(row['did'], row['did']) for row in left}
        print(f'{label}: {len(left)} of {len(rows)} {what} icons left, {len(looks)} distinct looks (pipeline {command})')


def consolidation(manifests, family, rank_order, retail_of):
    """[(master, [(member, manifest path)])]: the recolour families whose accepted icons were generated separately
    (two or more without derive_from), most-seen first. The master is the earliest accepted of them (the reviewer
    approved it first); the members are the others that recolour it (derive.same_render). manifests is
    [(path, manifest)] in batch order."""
    generated = collections.defaultdict(list)
    for path, manifest in manifests:
        for icon in manifest['icons']:
            if icon.get('accepted') and icon.get('final') and not icon.get('derive_from') and icon['did'] in family:
                generated[family[icon['did']]].append((icon['did'], path))
    plans = []
    for leader in sorted(generated, key=lambda did: rank_order.get(did, len(rank_order))):
        icons = generated[leader]
        if len(icons) < 2:
            continue
        master = icons[0][0]
        image = retail_of(master)
        members = [(did, path) for did, path in icons[1:] if derive.same_render(image, retail_of(did))]
        if members:
            plans.append((master, members))
    return plans


def _drop_moved(manifests, moved, destination):
    """Remove the moved icons from every manifest but the destination; returns how many were removed."""
    removed = 0
    for source, old in manifests:
        if Path(source).resolve() == Path(destination).resolve():
            continue
        kept = [icon for icon in old['icons'] if icon['did'] not in moved]
        if len(kept) != len(old['icons']):
            removed += len(old['icons']) - len(kept)
            save_manifest(source, dict(old, icons=kept))
    return removed


def cmd_consolidate(args):
    """Move the separately generated members of recolour families into a new batch, to be derived from one master
    each: an icon is in one manifest at a time (promote refuses one accepted twice)."""
    folder = art_folder(args)
    if not args.name:
        raise SystemExit('consolidate needs --name batch-NN-families')
    path = folder / 'batches' / f'{args.name}.json'
    if path.exists():
        # Finish a move that stopped after the new manifest was written: its icons leave their old batches.
        moved = {icon['did'] for icon in batch.load(path)['icons'] if icon.get('moved_from')}
        left = _drop_moved(batches(folder), moved, path)
        print(f'{path} exists: {left} icons it holds were still in their old batches, removed now')
        return
    ranked, family = ranking()
    order = {row['did']: index for index, row in enumerate(ranked)}
    manifests = batches(folder)
    plans = consolidation(manifests, family, order, retail)
    if args.take:
        plans = plans[:args.take]
    if not plans:
        raise SystemExit('no recolour family has two or more members generated separately')
    moving = {did: (source, master) for master, members in plans for did, source in members}
    manifest = batch.new(args.name, [])
    for source, old in manifests:
        for icon in old['icons']:
            if icon['did'] in moving:
                # No concept: it waits to be derived. Its approved concept stays on disk as concepts/<did>.png, to be
                # posted back (with derive_from cleared) if the reviewer keeps the drawing they approved; its own
                # colour setting is kept aside for that (batch.set_fields restores it).
                moved = dict(icon, derive_from=moving[icon['did']][1], accepted=False, review='', concept='', colour='')
                moved.update(moved_from=source.stem, moved_colour=icon.get('colour', ''))
                manifest['icons'].append(moved)
    # The new manifest is written first: an interrupted move leaves an icon in both, accepted only in its old one,
    # and running the same consolidate again finishes it.
    save_manifest(path, manifest)
    _drop_moved(manifests, set(moving), path)
    print(path)
    for master, members in plans:
        print(f"  {master}: {len(members)} to derive -- {' '.join(did for did, _ in members)}")
    print(f'{len(moving)} icons from {len(plans)} families; next: pipeline derive {path}')


def cmd_gold(args):
    accepted = []
    for path in args.manifests:
        accepted += [Image.open(asset_folder(path) / icon['final']) for icon in batch.load(path)['icons']
                     if icon.get('accepted') and icon.get('final')]
    if not accepted:
        raise SystemExit('no accepted icons in those manifests')
    images.board(accepted[:args.limit]).save(args.out)
    print(f'{min(len(accepted), args.limit)} accepted icons -> {args.out}')


def cmd_review(args):
    from tools.icons import review  # noqa: PLC0415 -- review imports this module
    review.serve(args.manifest, args.port)


def cmd_feedback(args):
    from tools.icons import review  # noqa: PLC0415
    review.show_feedback(args.manifest, args.after, args.wait)


def cmd_batch(args):
    if args.action == 'new':
        if not args.name or not args.items:
            raise SystemExit('batch new needs --name and at least one did[:object]')
        if Path(args.manifest).exists():
            raise SystemExit(f'{args.manifest} already exists; edit it with batch set')
        manifest = batch.new(args.name, [tuple((entry.split(':', 1) + [''])[:2]) for entry in args.items])
    else:
        manifest = batch.load(args.manifest)
        if args.action == 'set':
            if len(args.items) < 2:
                raise SystemExit('batch set needs a DID and at least one key=value')
            batch.set_fields(manifest, args.items[0], args.items[1:])
        elif args.action == 'card':
            if len(args.items) != 1 or not args.items[0].isdigit() or int(args.items[0]) < 1:
                raise SystemExit('batch card needs one Kanboard task id')
            manifest['card'] = int(args.items[0])
        elif args.action == 'gold':
            if len(args.items) != 1:
                raise SystemExit('batch gold needs the gold-set image path')
            manifest['gold'] = args.items[0]
        elif args.action == 'accept':
            icons = ([batch.find(manifest, did) for did in args.items] if args.items
                     else [icon for icon in manifest['icons'] if icon.get('final')])
            folder = asset_folder(args.manifest)
            for icon in icons:
                # Another icon may reuse this one's drawing (post with its concept): that file stays where it is.
                # The other batches are read again for each icon, so a post saved meanwhile is seen.
                others = [other for path, other in batches(folder) if path.resolve() != Path(args.manifest).resolve()]
                users = concept_users(folder, [manifest] + others)
                accept(args.manifest, icon, users)
                save_manifest(args.manifest, manifest)  # the filed concept is on record before drafts go
                prune_drafts(args.manifest, icon, users)
    if args.action != 'show':
        save_manifest(args.manifest, manifest)
    print(batch.summary(manifest))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('export'); p.add_argument('--force', action='store_true'); p.set_defaults(func=cmd_export)
    p = sub.add_parser('refs'); p.add_argument('manifest'); p.set_defaults(func=cmd_refs)
    p = sub.add_parser('prompt'); p.add_argument('manifest'); p.add_argument('did'); p.set_defaults(func=cmd_prompt)
    p = sub.add_parser('post'); p.add_argument('manifest'); p.add_argument('did'); p.add_argument('image')
    p.set_defaults(func=cmd_post)
    for name, func in (('generate', cmd_generate), ('refine', cmd_refine)):
        p = sub.add_parser(name); p.add_argument('manifest'); p.add_argument('dids', nargs='*')
        p.add_argument('--jobs', type=int, default=4, help='image turns at once (the server runs at most 4)')
        p.set_defaults(func=func)
    p = sub.add_parser('derive', help="a recoloured sibling from an accepted icon's final (every icon waiting to be "
                       'derived when none is named)')
    p.add_argument('manifest'); p.add_argument('dids', nargs='*')
    p.add_argument('--from', dest='source', default='', help='the accepted icon to derive from (default: derive_from)')
    p.set_defaults(func=cmd_derive)
    p = sub.add_parser('edit', help="an icon from another image in a new session: --base an accepted icon's DID, an "
                       "image file, or self (its own concept); the note says what to keep and what to change. --plan "
                       "edits.json runs a set's edits a few at a time; a base may be another edit in the plan")
    p.add_argument('manifest'); p.add_argument('did', nargs='?'); p.add_argument('note', nargs='?')
    p.add_argument('--base'); p.add_argument('--keep-colour', action='store_true',
                                             help='post without matching retail colours')
    p.add_argument('--with', dest='with_image', help="a second image after the base: an accepted icon's DID or an "
                   'image file; the note says what to take from it (a set\'s shared sphere)')
    p.add_argument('--plan', help='a JSON list of edits: {"did", "base", "note", "keep_colour", "with"} each')
    p.add_argument('--jobs', type=int, default=4, help='image turns at once (the server runs at most 4)')
    p.set_defaults(func=cmd_edit)
    p = sub.add_parser('sheet'); p.add_argument('manifest'); p.set_defaults(func=cmd_sheet)
    p = sub.add_parser('contact'); p.add_argument('manifest'); p.set_defaults(func=cmd_contact)
    p = sub.add_parser('review', help='the review page on 127.0.0.1; Submit writes <batch>-feedback.json')
    p.add_argument('manifest'); p.add_argument('--port', type=int, default=8765); p.set_defaults(func=cmd_review)
    p = sub.add_parser('feedback', help='the review rounds submitted after --after N; --wait blocks for the next')
    p.add_argument('manifest'); p.add_argument('--after', type=int, default=0); p.add_argument('--wait', action='store_true')
    p.set_defaults(func=cmd_feedback)
    p = sub.add_parser('status'); p.add_argument('--art', help='the art-lab remastered-icons folder')
    p.add_argument('--limit', type=int, default=10); p.set_defaults(func=cmd_status)
    for name, what in (('rank', 'carried-item icons'), ('spells', 'spell icons (a batch of kind spell)'),
                       ('character', "Character window skill, attribute and vital icons (a batch of kind character)")):
        p = sub.add_parser(name, help=f'the next {what} to remaster; --take N --name batch-NN starts that batch')
        p.add_argument('--art', help='the art-lab remastered-icons folder'); p.add_argument('--limit', type=int, default=30)
        p.add_argument('--take', type=int, default=0); p.add_argument('--name', default='')
        p.add_argument('--derived-only', action='store_true',
                       help='with --take: only icons that recolour an accepted icon (a batch that generates nothing)')
        p.set_defaults(func=cmd_rank)
    p = sub.add_parser('consolidate', help='move the separately generated members of recolour families into a new '
                       'batch --name N, each to be derived from its family master (--take the N most-seen families)')
    p.add_argument('--art', help='the art-lab remastered-icons folder'); p.add_argument('--name', default='')
    p.add_argument('--take', type=int, default=0); p.set_defaults(func=cmd_consolidate)
    p = sub.add_parser('gold'); p.add_argument('manifests', nargs='+'); p.add_argument('--out', required=True)
    p.add_argument('--limit', type=int, default=16); p.set_defaults(func=cmd_gold)
    p = sub.add_parser('batch', help='batch manifest: new <manifest> --name N did[:object] ... | show <manifest> | '
                       'set <manifest> <did> key=value ... | card <manifest> <task id> | gold <manifest> <image> | '
                       'accept <manifest> [did ...] (every icon with a final when none is named)')
    p.add_argument('action', choices=('new', 'show', 'set', 'card', 'gold', 'accept')); p.add_argument('manifest')
    p.add_argument('items', nargs='*'); p.add_argument('--name', default='')
    p.set_defaults(func=cmd_batch)
    args = parser.parse_args(argv)
    try:
        args.func(args)
    except ValueError as error:
        raise SystemExit(str(error)) from None


if __name__ == '__main__':
    sys.exit(main())
