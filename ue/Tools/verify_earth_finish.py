"""Check saved shared earth finishes and every mesh that consumes them."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_earth_tunnel_materials import EARTH_ROOT


def verify():
    editing=unreal.MaterialEditingLibrary
    materials={name:unreal.load_asset(EARTH_ROOT+name) for name in ('M_Earth','M_MossTransition','CutEarth/M_CutEarth')}
    report={}
    for name,material in materials.items():
        if not material or material.get_editor_property('two_sided') or material.get_editor_property('tangent_space_normal'):
            raise RuntimeError('Invalid architectural earth master: '+name)
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError(name+': '+str(errors))
        nodes=editing.get_material_expressions(material)
        textures=[node.get_editor_property('texture') for node in nodes if isinstance(node,unreal.MaterialExpressionTextureObject)]
        expected={'T_clay_Color','T_gravel_Color','T_clay_Surface','T_gravel_Surface','T_Earth_floor'}
        if {texture.get_name() for texture in textures if texture}!=expected:
            raise RuntimeError('Incomplete saved earth texture set: '+name)
        for texture in textures:
            if not texture or not texture.get_path_name().startswith(EARTH_ROOT):
                raise RuntimeError('Preview or missing earth texture dependency: '+name)
            normal=texture.get_name().endswith('_Surface')
            if texture.get_editor_property('srgb')==normal:
                raise RuntimeError('Wrong earth texture colour space: '+texture.get_name())
            if normal and texture.get_editor_property('compression_settings')!=unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP:
                raise RuntimeError('Packed normal roughness lost: '+texture.get_name())
            if normal and texture.get_editor_property('compression_no_alpha'):
                raise RuntimeError('Earth normal roughness alpha discarded: '+texture.get_name())
        report[name]=dict(pixel_instructions=editing.get_statistics(material).num_pixel_shader_instructions,meshes=[])
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    for data in registry.get_assets_by_path(EARTH_ROOT.rstrip('/'),recursive=True):
        if str(data.asset_class_path.asset_name)!='StaticMesh':
            continue
        mesh=data.get_asset()
        for slot in mesh.get_editor_property('static_materials'):
            interface=slot.material_interface
            master=interface.get_base_material() if interface else None
            for name,material in materials.items():
                if master==material:
                    if mesh.get_num_lods()!=4:
                        raise RuntimeError('Earth consumer lost authored LODs: '+mesh.get_path_name())
                    report[name]['meshes'].append(mesh.get_path_name())
    if any(not row['meshes'] for row in report.values()):
        raise RuntimeError('A shared earth finish has no saved consumers')
    print('EARTH_FINISH_VERIFIED',report)
    return report


if __name__=='__main__':
    verify()
