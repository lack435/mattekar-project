"""Import the four independently authored twin-peak pavilion shell owners."""
import hashlib
import importlib
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
import canvas_pavilion_material

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/WeddingPavilion'
ROOT='/Game/Mattekar/Rendition/WorldArt/WeddingPavilion/'
PARTS=('exterior','left','right','entry')


def validate_source():
    manifest=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.wedding-pavilion.payload.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid wedding pavilion identity/license')
    if set(manifest['files'])!={'wedding-pavilion.mesh.json','pavilion.hlsl','pavilion-wind.hlsl','T_CanvasBase.png'}:
        raise ValueError('Incomplete wedding pavilion payload')
    for name,digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Wedding pavilion payload mismatch: '+name)
    data=json.loads((SOURCE/'wedding-pavilion.mesh.json').read_text(encoding='ascii'))
    names=[part['name'] for part in data['meshes']]
    if data['schema']!='mattekar.wedding-pavilion.v1' or set(names)!=set(PARTS) or len(names)!=4:
        raise ValueError('Incomplete wedding pavilion geometry')
    for part in data['meshes']:
        if len(part['lods'])!=2:
            raise ValueError('Three authored LODs required')
        previous=90001
        for mesh in (part,*part['lods']):
            count,indices=len(mesh['vertices']),mesh['triangles']
            if not 0<count<20000 or not indices or len(indices)%3 or len(indices)>=previous:
                raise ValueError('Invalid pavilion LOD budget: '+part['name'])
            previous=len(indices)
            if any(type(i)!=int or not 0<=i<count for i in indices):
                raise ValueError('Invalid triangle index')
            for channel,width in (('vertices',3),('uvs',2),('colors',4)):
                if len(mesh[channel])!=count or any(len(row)!=width or any(not math.isfinite(v) for v in row) for row in mesh[channel]):
                    raise ValueError('Invalid vertex channel')
    return data


def build_material():
    """Refresh the saved cloth finish without rebuilding unchanged meshes."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing wedding pavilion assets')
    validate_source()
    from import_assets_materials import import_texture
    path=import_texture(unreal.AssetToolsHelpers.get_asset_tools(),
        str(SOURCE/'T_CanvasBase.png'),ROOT.rstrip('/'),True,
        unreal.TextureCompressionSettings.TC_DEFAULT,save=False,strict=True)
    if not path:
        raise RuntimeError('Wedding canvas texture import failed')
    texture=unreal.load_asset(path)
    texture.set_editor_property('power_of_two_mode',unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
    texture.set_editor_property('max_texture_size',2048)
    texture.set_editor_property('mip_gen_settings',unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    texture.set_editor_property('address_x',unreal.TextureAddress.TA_MIRROR)
    texture.set_editor_property('address_y',unreal.TextureAddress.TA_MIRROR)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
        raise RuntimeError('Cannot save wedding canvas texture')
    importlib.reload(canvas_pavilion_material)
    candidate=canvas_pavilion_material.material(SOURCE/'pavilion.hlsl',wedding=True)
    return save_material(candidate,ROOT+'M_Canvas',two_sided=True)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing wedding pavilion assets')
    data=validate_source()
    finish=build_material()
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for part in data['meshes']:
        path=ROOT+'SM_'+part['name']
        mesh=create_mesh(part,finish,path)
        extension=0 if part['name']=='entry' else 40
        mesh.set_editor_property('positive_bounds_extension',unreal.Vector(extension,extension,extension))
        mesh.set_editor_property('negative_bounds_extension',unreal.Vector(extension,extension,extension))
        mesh.set_editor_property('generate_mesh_distance_field',True)
        for level,geometry in enumerate(part['lods'],1):
            scratch_path=ROOT+'SM_ImportLOD'
            scratch=create_mesh(geometry,finish,scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install wedding pavilion LOD')
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if mesh.get_num_lods()!=3 or not editor.set_lod_screen_sizes(mesh,[1,.30,.10]):
            raise RuntimeError('Cannot configure pavilion LODs')
        for level in range(3):
            settings=editor.get_lod_build_settings(mesh,level)
            settings.use_full_precision_u_vs=True
            settings.use_mikk_t_space=False
            editor.set_lod_build_settings(mesh,level,settings)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save '+path)
        print('WEDDING_SAVED',part['name'],[mesh.get_num_triangles(i) for i in range(3)])
    print('WEDDING_IMPORT_COMPLETE')


if __name__=='__main__':
    build()
