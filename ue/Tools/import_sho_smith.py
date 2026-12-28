"""Import the permanent smith exterior and Part00 leaf from four authored LODs (lod_chain keeps three or four).

mesh() is shared by the Sho building importers. Where a family's payload carries a distant bake for a
mesh (<source>/Distant/distant.json, art-lab sho-structures/distant-v1), the bake replaces the authored
last level at that level's screen size: the far chains kept most of LOD0's triangles (#5005). A room
cell's far level is LOD0 reduced as far as room_far_level finds it still looks like the room, instead of
its authored file."""
import hashlib
import importlib
import json
from pathlib import Path
import re
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
import distant_bake as distant
import room_far_level
import section_preserving_lods
import sho_smith_materials as finishes
from import_cottage_props import save
from lod_chain import kept_levels
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session

SOURCE, ROOT = finishes.SOURCE, finishes.ROOT
# Screen size of each authored level; a level lod_chain leaves out takes its band with the level before.
SCREENS = (1., .60, .25, .10)
# Hanging fence/gate bells are ~30 cm across: building screens swapped them at 0.5 m (#9871).
BELL_SCREENS = (1., .14, .05, .02)
# A room cell's far level draws from about 31 m, where a room only shows through a doorway; the authored
# one kept a median 51% of LOD0 (#5005), so room_far_level reduces LOD0 instead. A room smaller than
# this keeps its authored far level: the reducer cannot shrink a few dozen triangles, and such a room
# holds a few kilobytes.
ROOM_FAR_MIN_TRIANGLES = 2000


def payload():
    document = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if document['schema'] != 'mattekar.sho-smith.v1' or document['spdx_license'] != 'MIT':
        raise ValueError('Invalid Sho smith payload')
    for name, digest in document['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Sho smith payload mismatch: ' + name)
    return document


def import_base(owner, source, root, asset_name=None):
    task = unreal.AssetImportTask()
    task.filename, task.destination_path = str(source / (owner + '.fbx')), root.rstrip('/')
    task.destination_name = asset_name or 'SM_' + owner
    task.automated = task.replace_existing = task.replace_existing_settings = True
    task.save = False
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = options.import_textures = options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = False
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    data.compute_weighted_normals = data.remove_degenerates = data.generate_lightmap_u_vs = False
    existing = unreal.load_asset(root + task.destination_name)
    if existing:
        previous = existing.get_editor_property('asset_import_data')
        if isinstance(previous, unreal.FbxStaticMeshImportData):
            for name in ('normal_import_method', 'vertex_color_import_option', 'compute_weighted_normals',
                         'remove_degenerates', 'generate_lightmap_u_vs'):
                previous.set_editor_property(name, data.get_editor_property(name))
    task.options, task.factory = options, unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = next((obj for obj in task.get_objects() if isinstance(obj, unreal.StaticMesh)), None)
    if not asset:
        raise RuntimeError('Sho smith mesh import failed: ' + owner)
    return asset


def distant_bake(source, root, owner):
    """The distant bake of one mesh as (name, record), or None where the payload has none."""
    path = source / 'Distant' / 'distant.json'
    if not path.exists():
        return None
    name = root.rstrip('/').split('/')[-1] + ''.join(part.capitalize() for part in owner.split('_'))
    record = json.loads(path.read_text(encoding='ascii')).get(name)
    return (name, record) if record else None


def chain_levels(owner, policy):
    """The authored levels a mesh keeps (lod_chain). A room cell also leaves out an LOD1 that barely
    reduces LOD0: rooms are about 3 m across, so LOD1 only drew from about 5 m out (#5005)."""
    return kept_levels(policy['triangles'], drop_weak_lod1=owner.startswith('room_'))


def reduces_far_level(owner, policy, levels, baked):
    """Whether a mesh's far level may be LOD0 reduced (room_far_level) rather than its authored file."""
    return (owner.startswith('room_') and not baked and len(levels) > 1
            and policy['triangles'][0] >= ROOM_FAR_MIN_TRIANGLES)


def expected_chain(owner, policy, *, source=SOURCE, root=ROOT):
    """Each saved level's (triangles, sections): chain_levels' authored levels, the last one the distant
    bake's single section where the payload carries one. A room's far level has no fixed count
    (None): chain_matches accepts any no larger than the level before."""
    levels = chain_levels(owner, policy)
    triangles = [policy['triangles'][level] for level in levels]
    sections = [policy['sections']] * len(levels)
    baked = distant_bake(source, root, owner)
    if baked:
        triangles[-1], sections[-1] = baked[1]['triangles'], 1
    elif reduces_far_level(owner, policy, levels, baked):
        triangles[-1] = None
    return triangles, sections


def chain_matches(triangles, sections, expected):
    """Whether a saved chain's per-level triangles and sections are the expected_chain ones."""
    wanted_triangles, wanted_sections = expected
    if list(sections) != list(wanted_sections) or len(triangles) != len(wanted_triangles):
        return False
    return all(saved == wanted if wanted is not None else 0 < saved <= triangles[index - 1]
               for index, (saved, wanted) in enumerate(zip(triangles, wanted_triangles)))


def mesh(owner, materials, policy, *, source=SOURCE, root=ROOT, asset_name=None):
    asset = import_base(owner, source, root, asset_name)
    return build_levels(asset, owner, materials, policy, source=source, root=root)


def build_levels(asset, owner, materials, policy, *, source=SOURCE, root=ROOT):
    """Give an imported (or saved) mesh the authored levels chain_levels keeps above its LOD0, bind its
    finishes and save it, ending in the payload's distant bake where there is one."""
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    # The payload carries four authored levels; one that barely reduces the level before is left out.
    levels = chain_levels(owner, policy)
    baked = distant_bake(source, root, owner)
    if baked:
        levels = levels[:-1]  # install_distant() adds the bake in place of the authored far level
    # A room's far level stays reduced from LOD0; every other level above LOD0 is its authored file.
    share = (room_far_level.share(asset, source / policy['authored_lods'][levels[-1] - 1]['file'])
             if reduces_far_level(owner, policy, levels, baked) else None)
    reduced = len(levels) - 1 if share else 0
    fractions = [share if index == reduced and reduced else 1. for index in range(len(levels))]
    screens = BELL_SCREENS if owner.startswith('bell_') else SCREENS
    section_preserving_lods.build(asset, [(fraction, screens[level]) for fraction, level in zip(fractions, levels)])
    for index, level in enumerate(levels[1:], 1):
        if index == reduced:
            continue
        path = source / policy['authored_lods'][level - 1]['file']
        if editor.import_lod(asset, index, str(path)) != index:
            raise RuntimeError('Sho smith LOD import failed: ' + path.name)
    # The saved camera-body index names a level of the old chain, which can now be a different
    # level or past the end. Start from LOD0: save() sets the shared rule's level for this chain.
    asset.set_editor_property('lod_for_collision', 0)
    for index in range(len(levels)):
        settings = editor.get_lod_build_settings(asset, index)
        settings.recompute_normals = settings.recompute_tangents = settings.compute_weighted_normals = False
        settings.remove_degenerates = False
        editor.set_lod_build_settings(asset, index, settings)
    slots = list(asset.static_materials)
    for slot in slots:
        role = re.sub(r'[._]\d+$', '', str(slot.material_slot_name).removeprefix('SHO_'))
        if role.startswith('Distant_'):
            continue  # a reimport keeps the bake's slot; install() rebinds it
        slot.material_slot_name = 'SHO_' + role
        slot.material_interface = materials[role]
    asset.static_materials = slots
    actual = [asset.get_num_triangles(index) for index in range(len(levels))]
    sections = [asset.get_num_sections(index) for index in range(len(levels))]
    wanted = expected_chain(owner, policy, source=source, root=root)
    if baked:
        wanted = (wanted[0][:-1], wanted[1][:-1])  # the bake is not installed yet
    if not chain_matches(actual, sections, wanted):
        raise RuntimeError('Sho imported geometry differs: ' + str((owner, actual, sections)))
    save(asset)
    if baked:
        install_distant(asset, owner, policy, source=source, root=root)
    return asset


def install_distant(asset, owner, policy, *, source=SOURCE, root=ROOT):
    """Append (or replace) the payload's distant bake as the last LOD of a mesh holding only its close
    levels, at the screen size of the authored level it stands in for, and save it."""
    name, _ = distant_bake(source, root, owner)
    finish = distant.material(source, root + 'Distant/', name, weather.OAK, winter_cap='shingle_and_walls')
    distant.install(source, root + 'Distant/', name, asset, finish, SCREENS[chain_levels(owner, policy)[-1]],
                    prefix='SHO_')
    saved = ([asset.get_num_triangles(index) for index in range(asset.get_num_lods())],
             [asset.get_num_sections(index) for index in range(asset.get_num_lods())])
    if not chain_matches(*saved, expected_chain(owner, policy, source=source, root=root)):
        raise RuntimeError('Sho distant chain differs: ' + str((owner, saved)))


def build():
    require_no_play_session('Importing the Sho smith')
    document = payload()
    importlib.reload(finishes)
    materials = finishes.build()
    policies = json.loads((SOURCE / 'counts.json').read_text(encoding='ascii'))
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        meshes = {owner: mesh(owner, materials, policy) for owner, policy in policies.items()}
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    report = dict(source_revision=document['source_revision'],
        meshes={owner: dict(triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],
                            sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())])
                for owner, asset in meshes.items()},
        materials={role: material.get_path_name() for role, material in materials.items()})
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'ShoSmithImportReport.json', report,
                      indent=2, encoding='ascii', trailing_newline=True)
    print('SHO_SMITH_SAVED', json.dumps(report))


if __name__ == '__main__':
    build()
