"""Save the accepted six-owner log cottage from the public authored payload."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import import_shared_fortifications as importer
from import_cottage_props import require, promote
from import_dryreach_cottage import preserve_entrance_lods
from log_cottage_materials import log_material
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic
from preview_holtburg_tavern_patch import material

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/LytelthorpeLogCottage'
ROOT = '/Game/Mattekar/Rendition/WorldArt/LytelthorpeLogCottage/'
OWNERS = ('010017FE', '04370000', '04370001', '04370002', '04370003', '04370004')


def build(owners=OWNERS):
    """Save the named owners (default all six) after verifying the whole payload."""
    require_no_play_session('Log cottage import')
    owners = frozenset(owners)
    if not owners:
        raise RuntimeError('Select at least one log cottage owner')
    if not owners <= set(OWNERS):
        raise RuntimeError('Unknown log cottage owner: '+', '.join(sorted(owners-set(OWNERS))))
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.log-cottage.v1' or manifest['spdx_license'] != 'MIT':
        raise RuntimeError('Unsupported log cottage payload')
    if sorted(e['owner'] for e in manifest['assets']) != sorted(OWNERS):
        raise RuntimeError('Log cottage requires the exterior and all five rooms')
    needed = {e['file'] for e in manifest['assets']} | {'logs.hlsl', 'green-thatch.hlsl'}
    if set(manifest['files']) != needed:
        raise RuntimeError('Incomplete log cottage payload hashes')
    for name, expected in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise RuntimeError('Log cottage payload hash mismatch: '+name)

    fort = '/Game/Mattekar/Rendition/WorldArt/SharedFortifications/'
    town = '/Game/Mattekar/Rendition/Holtburg/'
    # Promote the shared reed and log finishes only when a selected owner uses them.
    used = {name for e in manifest['assets'] if e['owner'] in owners for name in e['materials']}
    shared = {False: {}, True: {}}
    if 'thatch' in used:
        reeds = {channel: require(town+'Grocer/T_Thatch_'+channel) for channel in ('base', 'normal')}
        thatch = promote(material({'thatch': reeds}, SOURCE/'green-thatch.hlsl', 0, roof_weather=True),
                         ROOT+'M_GreenThatch')
        for sheltered in (False, True):
            shared[sheltered]['thatch'] = thatch
    if 'logs' in used:
        for sheltered in (False, True):
            shared[sheltered]['logs'] = promote(log_material(SOURCE, sheltered),
                ROOT+('M_LogsSheltered' if sheltered else 'M_Logs'))
    finishes = {}
    for sheltered in (False, True):
        prefix = 'M_sheltered_' if sheltered else 'M_fort_'
        finishes[sheltered] = {name: require(path) for name, path in dict(
            stone=town+'Grocer/Interior/M_sill', soot=fort+'M_sheltered_0',
            mortar=fort+prefix+'4', oak=fort+prefix+'2',
            ties=town+'Tavern/M_EaveFascia', foundation=fort+'M_fort_7').items()}
        finishes[sheltered].update(shared[sheltered])
        for name, finish in finishes[sheltered].items():
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
            if errors:
                raise RuntimeError(name+': '+str(errors))

    previous_source, previous_root = importer.SOURCE, importer.ROOT
    importer.SOURCE, importer.ROOT = SOURCE, ROOT
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    unreal.SystemLibrary.execute_console_command(world, flag+' 0')
    report = {}
    try:
        for entry in manifest['assets']:
            owner = entry['owner']
            if owner not in owners:
                continue
            report[owner] = importer.import_mesh(entry, finishes[owner != OWNERS[0]])
            if owner in ('04370000', '04370001'):
                mesh = require(ROOT+'SM_'+owner)
                preserve_entrance_lods(mesh)
                report[owner]['triangles'] = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
                report[owner]['sections'] = [mesh.get_num_sections(i) for i in range(mesh.get_num_lods())]
        write_json_atomic(Path(unreal.Paths.project_saved_dir())/'LogCottageImportReport.json', report, indent=2)
    finally:
        importer.SOURCE, importer.ROOT = previous_source, previous_root
        unreal.SystemLibrary.execute_console_command(world, flag+' '+str(previous))
    print('LOG_COTTAGE_SAVED', len(report), 'owners')


if __name__ == '__main__':
    build(tuple(sys.argv[1:]) or OWNERS)
