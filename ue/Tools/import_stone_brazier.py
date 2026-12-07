"""Import the accepted stone brazier using only its public source payload."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import save
from import_earth_tunnel import mesh
from import_stone_brazier_materials import ROOT, ASSET_ROOT, build, hidden_material
from material_graph_edit import require_no_play_session


def check_payload():
    manifest=json.loads((ROOT/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.stone-brazier.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid brazier source identity/license')
    for name,digest in manifest['files'].items():
        path=(ROOT/name).resolve()
        if not path.is_relative_to(ROOT.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Brazier payload mismatch: '+name)
    return manifest


def texture(role):
    task=unreal.AssetImportTask()
    task.filename=str(ROOT/('stone-'+role+'.png'))
    task.destination_path=ASSET_ROOT.rstrip('/');task.destination_name='T_Stone_'+role
    task.automated=task.replace_existing=True;task.save=False;task.factory=unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    result=unreal.load_asset(ASSET_ROOT+task.destination_name)
    if not result:raise RuntimeError('Cannot import stone '+role)
    result.set_editor_property('srgb',role=='color')
    if role=='normal':
        result.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_NORMALMAP)
        result.set_editor_property('flip_green_channel',True)
    save(result)
    return result


def import_kit():
    require_no_play_session('Importing stone braziers')
    check_payload()
    textures={role:texture(role) for role in ('color','normal','roughness','metallic')}
    palette=build(textures);hidden_material()
    flag='Interchange.FeatureFlags.Import.FBX'
    old=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:
        meshes={part:mesh(ROOT,ASSET_ROOT,part,material,[1,.25,.10,.035])
                for part,material in palette.items()}
    finally:
        unreal.SystemLibrary.execute_console_command(None,flag+' '+str(old))
    print('STONE_BRAZIER_SAVED',{part:[asset.get_num_triangles(i) for i in range(4)]
                                for part,asset in meshes.items()})
    return meshes


if __name__=='__main__':
    import_kit()
