"""Import exact public fort payloads, distance LODs and camera-query bodies.

Run outside PIE. No private source repository is needed to rebuild saved assets.
"""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import require,save
import fortification_materials as finishes
from lod_chain import kept_levels
from manifest_io import write_json_atomic
import section_preserving_lods

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/SharedFortifications'
ROOT=finishes.ROOT
REFIT_OWNERS=(
    '01000E2A','020003FB','03E60001','03E60002','03E60003',
    '03EB0001','03EB0002','03EB0003','banner_iron','brazier_char','brazier_ember',
)


def fort_levels(owner,count):
    if owner=='brazier_flame':return ((1.,1.),)
    # Coal beds are ~0.9 m wide: keep small-prop switch distances (~6 m / 15 m)
    # rather than the architectural 0.50 screen size that swapped brazier_char at 1.5 m (#9871).
    if owner=='brazier_char':return ((1.,1.),(.75,.14),(.50,.05))
    if owner=='brazier_ember':return ((1.,1.),(.65,.14),(.35,.05))
    # The stone-heavy FBX already has a bounded near-detail reduction. Tiny
    # meshes retain their silhouette; architectural LODs reduce further
    # as the whole module becomes small on screen.
    # Whole-module reduction below half deleted disconnected stone faces and
    # exposed the backing. Keep coverage rather than chasing a triangle target.
    levels=((1.,1.),(.75,.50),(.60,.22),(.50,.08)) if count>2000 else ((1.,1.),(.65,.18),(.35,.06))
    # An LOD2 that keeps most of LOD1 holds memory without saving drawing; LOD1 takes its band.
    return [levels[i] for i in kept_levels([ratio for ratio,_ in levels])]


def validate():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.shared-fortifications.v1' or manifest['spdx_license']!='MIT':
        raise RuntimeError('Unsupported shared fortification payload')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise RuntimeError('Fort payload hash mismatch: '+name)
    for entry in manifest['assets']:
        if entry['file'] not in manifest['files']:
            raise RuntimeError('Unverified fort mesh payload: '+entry['file'])
    return manifest


def import_mesh(entry,materials):
    task=unreal.AssetImportTask()
    task.filename=str(SOURCE/entry['file']);task.destination_path=ROOT.rstrip('/')
    task.destination_name='SM_'+entry['owner'];task.automated=True;task.replace_existing=True;task.save=False
    options=unreal.FbxImportUI();options.import_mesh=True;options.import_materials=False;options.import_textures=False
    options.import_as_skeletal=False;options.mesh_type_to_import=unreal.FBXImportType.FBXIT_STATIC_MESH
    data=options.static_mesh_import_data
    data.combine_meshes=True;data.auto_generate_collision=False
    data.vertex_color_import_option=unreal.VertexColorImportOption.REPLACE
    data.normal_import_method=unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options=options;task.factory=unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh=require(ROOT+'SM_'+entry['owner'])
    for index,slot in enumerate(mesh.static_materials):
        name=str(slot.material_slot_name)
        if name not in materials:raise RuntimeError('Unexpected fort material slot: '+name)
        mesh.set_material(index,materials[name])
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    count=mesh.get_num_triangles(0)
    levels=fort_levels(entry['owner'],count)
    section_preserving_lods.build(mesh,levels,preserve_surfaces=True)
    # These UVs also encode surface roles and procedural coordinates, so use
    # full precision and UE's geometric tangent fallback for constant-UV faces.
    for level in range(mesh.get_num_lods()):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False
        editor.set_lod_build_settings(mesh,level,settings)
    if entry['owner']=='banner_cloth':
        mesh.set_editor_property('positive_bounds_extension',unreal.Vector(40,40,40))
        mesh.set_editor_property('negative_bounds_extension',unreal.Vector(40,40,40))
    elif entry['owner']!='brazier_flame':
        body=mesh.get_editor_property('body_setup')
        body.set_editor_property('collision_trace_flag',unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        body.set_editor_property('double_sided_geometry',True)
        # Camera traces need silhouette/opening accuracy, not every small pit.
        mesh.set_editor_property('lod_for_collision',min(1,mesh.get_num_lods()-1))
    save(mesh)
    return dict(triangles=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())],
                sections=[mesh.get_num_sections(i) for i in range(mesh.get_num_lods())],
                materials=[mesh.get_material(i).get_path_name() for i in range(len(mesh.static_materials))])


def refit_lods(owners=REFIT_OWNERS):
    """Refit reduced LODs of existing fort assets with the surface guard, keeping LOD0 intact."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before fort refit')
    report={}
    for owner in owners:
        mesh=require(ROOT+'SM_'+owner)
        before=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        levels=fort_levels(owner,mesh.get_num_triangles(0))
        section_preserving_lods.refit(mesh,levels,preserve_surfaces=True)
        section_preserving_lods.save_refit(mesh)
        after=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        report[owner]=dict(before=before,after=after)
        print('FORT_REFIT',owner,before,'->',after)
    return report


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before fort import')
    manifest=validate();materials=finishes.build(SOURCE)
    report=dict(meshes={},materials={})
    for name,mat in materials.items():
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:raise RuntimeError(name+': '+str(errors))
        report['materials'][name]=str(unreal.MaterialEditingLibrary.get_statistics(mat))
    output=Path(unreal.Paths.project_saved_dir())/'FortificationImportReport.json'
    flag='Interchange.FeatureFlags.Import.FBX'
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(world,flag+' 0')
    try:
        for entry in manifest['assets']:
            report['meshes'][entry['owner']]=import_mesh(entry,materials)
            write_json_atomic(output,report,indent=2,encoding='ascii',trailing_newline=True)
            print('FORT_SAVED',entry['owner'],report['meshes'][entry['owner']]['triangles'])
    finally:unreal.SystemLibrary.execute_console_command(world,flag+' '+str(previous))
    print('FORT_PROMOTED',len(report['meshes']),'saved meshes')


if __name__=='__main__':build()
