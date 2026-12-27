"""Save the accepted bazaar exterior with up to three close LODs and a distant bake.

Run in the editor outside PIE. No private art-lab dependency is needed.
"""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from gharundim_bazaar_materials import finish
from import_cottage_props import promote,save
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic
import distant_bake as distant
from lod_chain import narrow_band
import section_preserving_lods

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Bazaar'
ROOT='/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/'


def payload():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.gharundim-bazaar.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid bazaar payload identity/license')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Bazaar payload mismatch: '+name)
    return manifest,json.loads((SOURCE/'finishes.json').read_text(encoding='ascii'))


def texture(key):
    task=unreal.AssetImportTask()
    task.filename=str(SOURCE/'Textures'/(key+'.png'))
    task.destination_path=ROOT.rstrip('/');task.destination_name='T_'+key
    task.automated=True;task.replace_existing=True;task.save=False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset=unreal.load_asset(ROOT+'T_'+key)
    if not asset:
        raise RuntimeError('Texture import failed: '+key)
    normal=key.endswith('_normal');masks=key.endswith('_orm')
    asset.set_editor_property('srgb',not (normal or masks))
    compression=(unreal.TextureCompressionSettings.TC_NORMALMAP if normal else
                 unreal.TextureCompressionSettings.TC_MASKS if masks else unreal.TextureCompressionSettings.TC_DEFAULT)
    asset.set_editor_property('compression_settings',compression)
    asset.set_editor_property('never_stream',False)
    asset.set_editor_property('max_texture_size',2048)
    asset.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    save(asset)
    return asset


def mesh(name,materials,distant_screen):
    task=unreal.AssetImportTask()
    task.filename=str(SOURCE/(name+'.fbx'));task.destination_path=ROOT.rstrip('/')
    task.destination_name='SM_'+name;task.automated=True;task.replace_existing=True;task.save=False
    options=unreal.FbxImportUI()
    options.import_mesh=True;options.import_materials=False;options.import_textures=False
    options.import_as_skeletal=False;options.mesh_type_to_import=unreal.FBXImportType.FBXIT_STATIC_MESH
    data=options.static_mesh_import_data
    data.combine_meshes=True;data.auto_generate_collision=False
    data.vertex_color_import_option=unreal.VertexColorImportOption.REPLACE
    data.normal_import_method=unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options=options;task.factory=unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset=next((o for o in task.get_objects() if isinstance(o,unreal.StaticMesh)),None)
    if not asset:raise RuntimeError('Mesh import failed: '+name)
    slots=list(asset.static_materials)
    for slot in slots:
        role=str(slot.material_slot_name).removeprefix('GH_')
        # Reimport may retain the distant slot; it is rebound after the close LODs.
        if role=='Distant_'+name:
            continue
        slot.material_interface=materials[role]
    asset.static_materials=slots
    build_lods(asset,distant_screen)
    asset.set_editor_property('lod_for_collision',0)  # A changed level count can leave the camera-body index on another level: save() sets the rule's (#4995).
    save(asset)
    return asset


def build_lods(asset,distant_screen):
    levels=((1.,1.),(.60,.55),(.40,.24))
    # The close LOD2 is left out where the distant bake takes over within a hair of its switch:
    # the exterior's drew from .24 to .20 and held 43 MB (#4995). The arcades' bake comes at .05.
    if narrow_band(levels[-1][1],distant_screen):levels=levels[:-1]
    section_preserving_lods.build(asset,levels,weighted=True,preserve_surfaces=True)


def build():
    require_no_play_session('Importing the Gharundim bazaar')
    manifest,recipes=payload()
    textures={key:texture(key) for key in recipes['textures']}
    materials={role:promote(finish(SOURCE,role,row,textures),ROOT+'M_'+role)
               for role,row in recipes['finishes'].items()}
    distant_materials={name:distant.material(SOURCE,ROOT+'Distant/',name) for name in manifest['meshes']}
    flag='Interchange.FeatureFlags.Import.FBX'
    previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:
        meshes={name:mesh(name,materials,manifest['distant']['screen_sizes'][name]) for name in manifest['meshes']}
        for name,asset in meshes.items():
            distant.install(SOURCE,ROOT+'Distant/',name,asset,distant_materials[name],
                            manifest['distant']['screen_sizes'][name])
    finally:
        unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report={'meshes':{name:{'triangles':[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],
                            'sections':[asset.get_num_sections(i) for i in range(asset.get_num_lods())]} for name,asset in meshes.items()},
            'materials':{role:str(unreal.MaterialEditingLibrary.get_statistics(mat)) for role,mat in materials.items()},
            'textures':len(textures),'source_revision':manifest['source_revision']}
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimBazaarImportReport.json',report,indent=2,encoding='ascii',trailing_newline=True)
    print('GHARUNDIM_BAZAAR_SAVED',json.dumps(report['meshes']))
    from gharundim_terrace_materials import refresh_shared_plaster
    refresh_shared_plaster()


if __name__=='__main__':
    build()
