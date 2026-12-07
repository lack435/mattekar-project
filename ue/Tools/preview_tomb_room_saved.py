"""Hot-patch rebuilt Tomb meshes onto their fitted placements in PIE, then save the accepted ones.

Through the editor console (or editor MCP ExecConsole), standing in the Tomb in PIE:

    py <repo>/ue/Tools/preview_tomb_room_saved.py run <candidate folder> [mesh ...]
    py <repo>/ue/Tools/art_preview_session.py camera-lock      (then baseline / replacement / capture <name>)
    py <repo>/ue/Tools/preview_tomb_room_saved.py accept [mesh ...]
    py <repo>/ue/Tools/art_preview_session.py end               (or: drop the candidate)

`--passage` before the folder selects the riverstone passage kit instead of the story room.
The candidate folder is an export of the kit (art-lab export_story.py or export_passage.py into a
scratch folder): its record (payload.json / passage.json) and Meshes/. Without mesh names, run takes
every mesh whose candidate hash differs from the saved payload's record. Each one is drawn, unsaved,
in place of every loaded copy of its saved mesh, keeping the finish each placement wears, in the
same PIE session, player, camera and loaded cells (saved_kit_audition.py; the reduced levels and
LOD rule come with the import). A mesh that cannot be previewed is named with the reason.

accept copies the accepted candidates into the kit's payload (rewriting their record hashes), ends
the audition and saves them in one batch through pie_restart_review.py: PIE stops, the kit's
importer saves those meshes and the kit asset, PIE starts again and the view comes back at the same
pose in the free camera. A candidate that also changes something other than mesh bytes (room.json,
a shader, a material binding) is refused: that is a full import (import_tomb_room.build()).
"""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import art_preview_session as preview
import import_drudge_citadel
from manifest_io import write_json_atomic
import pie_restart_review
import saved_kit_audition
from tomb_room_materials import ROOT, SOURCE

STATE = '_mattekar_tomb_saved_preview'
TAG = 'TOMB_SAVED_PREVIEW'


def import_room(names):
    import import_tomb_room
    import_tomb_room.meshes(names)
    import_tomb_room.save_kit()


def import_passage(names):
    import import_tomb_passage
    import_tomb_passage.meshes(names)
    import_tomb_passage.save_kit()


# One row per Tomb kit: its content folder, payload folder, record file and the record's mesh hashes.
KITS = {
    'room': {'root': ROOT + 'Meshes/', 'source': SOURCE, 'record': 'payload.json',
             'hashes': lambda record: record['files'], 'key': lambda name: 'Meshes/%s.mesh.bin' % name,
             'save': import_room},
    'passage': {'root': ROOT + 'Passage/Meshes/', 'source': SOURCE / 'Passage', 'record': 'passage.json',
                'hashes': lambda record: record['meshes'], 'key': lambda name: '%s.mesh.bin' % name,
                'save': import_passage},
}


def read_record(folder, kit):
    path = Path(folder) / kit['record']
    if not path.is_file():
        raise ValueError('%s has no %s; pass an export of the kit, or name the meshes' % (folder, kit['record']))
    return json.loads(path.read_text(encoding='ascii'))


def mesh_names(kit, hashes):
    prefix, suffix = kit['key']('\0').split('\0')
    return sorted(key[len(prefix):-len(suffix)] for key in hashes if key.startswith(prefix) and key.endswith(suffix))


def changed(candidate, saved, kit):
    """The meshes whose candidate hash differs from the saved record's."""
    new, old = kit['hashes'](candidate), kit['hashes'](saved)
    return [name for name in mesh_names(kit, new) if new[kit['key'](name)] != old.get(kit['key'](name))]


def other_changes(candidate, saved, kit):
    """What the candidate changes besides mesh bytes: anything that needs a full import."""
    new, old = kit['hashes'](candidate), kit['hashes'](saved)
    meshes = {kit['key'](name) for name in mesh_names(kit, new) + mesh_names(kit, old)}
    differences = sorted(key for key in set(new) | set(old) if key not in meshes and new.get(key) != old.get(key))
    rest = lambda record, hashes: {key: value for key, value in record.items() if value is not hashes}
    if rest(candidate, new) != rest(saved, old):
        differences.append(kit['record'])
    return differences + ['new mesh ' + name for name in sorted(set(mesh_names(kit, new)) - set(mesh_names(kit, old)))]


def write_record(path, record):
    """Rewrite a record in its own layout (the exporters write indent 2 and indent 1)."""
    text = Path(path).read_text(encoding='ascii')
    second = text.split('\n', 2)[1] if text.count('\n') >= 2 else ''
    indent = len(second) - len(second.lstrip(' ')) or 2
    write_json_atomic(str(path), record, indent=indent, encoding='ascii', newline='\n', trailing_newline=True)


def meshes_folder(folder):
    folder = Path(folder).resolve()
    return folder / 'Meshes' if (folder / 'Meshes').is_dir() else folder


def run(folder, names=None, kit_name='room'):
    """Audition the named (default: changed) candidate meshes over the saved kit in this PIE world."""
    kit = KITS[kit_name]
    folder = Path(folder).resolve()
    if names is None or not list(names):
        if folder == kit['source'].resolve():
            raise ValueError('The candidate folder is the saved payload itself; name the meshes to audition')
        names = changed(read_record(folder, kit), read_record(kit['source'], kit), kit)
        if not names:
            raise ValueError('No candidate mesh differs from the saved payload')
    names = list(names)
    source = meshes_folder(folder)
    session = saved_kit_audition.run(
        kit['root'], names, lambda name: import_drudge_citadel.levels(name, source)[0],
        lambda name, saved: saved.get_material(0), True, TAG)
    setattr(unreal, STATE, {'kit': kit_name, 'folder': str(folder), 'names': names, 'session': session})
    return session


def promote(folder, names, kit):
    """Copy the accepted candidate meshes into the kit's payload and rewrite their record hashes."""
    target_record = kit['source'] / kit['record']
    saved = read_record(kit['source'], kit)
    if (folder / kit['record']).is_file():
        refused = other_changes(read_record(folder, kit), saved, kit)
        if refused:
            raise ValueError('The candidate also changes ' + ', '.join(refused) +
                             '; promote the whole export and run the full import instead')
    source = meshes_folder(folder)
    hashes = kit['hashes'](saved)
    unknown = [name for name in names if kit['key'](name) not in hashes]
    if unknown:
        raise ValueError('Not in the saved %s: %s' % (kit['record'], ', '.join(unknown)))
    # Read every candidate before the first replacement, and put the old bytes back if any write fails:
    # the importer verifies the payload against its record, so the two must change together.
    staged = [(kit['key'](name), (source / (name + '.mesh.bin')).read_bytes()) for name in names]
    originals = {}
    try:
        for key, data in staged:
            target = kit['source'] / key
            old = target.read_bytes()
            if old != data:
                originals[target] = old
                temporary = target.with_suffix('.tmp')
                temporary.write_bytes(data)
                temporary.replace(target)
            hashes[key] = hashlib.sha256(data).hexdigest()
        write_record(target_record, saved)
    except BaseException:
        for target, old in originals.items():
            target.write_bytes(old)
        raise


def accept(names=None):
    """Save the auditioned (or the named) candidates in one batch, restarting PIE around the import."""
    active = getattr(unreal, STATE, None)
    if not active:
        raise ValueError('No Tomb audition; run one first')
    names = list(names) if names else active['names']
    unknown = [name for name in names if name not in active['names']]
    if unknown:
        raise ValueError('Not auditioned: ' + ', '.join(unknown))
    kit = KITS[active['kit']]
    folder = Path(active['folder'])
    if pie_restart_review.busy():
        raise ValueError('A PIE restart is already running; wait for ready')
    if folder != kit['source'].resolve():
        promote(folder, names, kit)
    # The review view, while the audition's comparison camera still holds it.
    bookmark = preview.camera_bookmark(preview.world())
    session = getattr(unreal, preview.STATE, None)
    if session:
        session.restore()
        setattr(unreal, preview.STATE, None)
    setattr(unreal, STATE, None)
    return pie_restart_review.restart(lambda: kit['save'](names), 'tomb %s accept %s' % (active['kit'], ' '.join(names)),
                                      bookmark)


def main():
    arguments = sys.argv[1:]
    try:
        action = arguments.pop(0) if arguments else ''
        kit_name = 'room'
        if arguments and arguments[0] == '--passage':
            kit_name = arguments.pop(0)[2:]
        if action == 'run' and arguments:
            session = run(arguments[0], arguments[1:], kit_name)
            result = dict(session.status(), unplaced=session.unplaced)
        elif action == 'accept':
            result = accept(arguments).status()
        else:
            raise ValueError('usage: preview_tomb_room_saved.py run [--passage] <folder> [mesh ...] | accept [mesh ...]')
    except Exception as error:
        result = {'state': 'failed', 'error': str(error)}
    print(TAG + ' ' + json.dumps(result, ensure_ascii=True, default=str))


if __name__ == '__main__':
    main()
