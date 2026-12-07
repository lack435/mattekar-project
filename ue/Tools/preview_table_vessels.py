"""Reversible identity-based audition of the pewter cup and tall green bottle."""
import importlib.util
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from preview_bottle_grapes import material as bottle_material, custom
from preview_inn_tableware import material as pewter_material, on_table as cup_support
from preview_general_store_props import constant, NOISE

spec=importlib.util.spec_from_file_location('table_vessels_core',HERE/'preview_tavern_tableware.py')
core=importlib.util.module_from_spec(spec);spec.loader.exec_module(core)
core.STATE='_table_vessels_audition'
core.TAG='TableVesselsAudition'
core.ROLES={0x020000E6:'pewter-cup',0x02001288:'green-bottle'}
core.SLOTS={'pewter-cup':{'surface_0x080001C2'},'green-bottle':{'surface_0x0800033D'}}
core.FINISH={part:None for part in ('pewter','glass','cork')}
default_support=core.on_table


def green_glass():
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    cloud=custom(mel,mat,NOISE,{'UV':uv,'S':constant(mel,mat,.45)})
    colour=custom(mel,mat,'return float3(.006,.034,.009)*lerp(.85,1.12,Cloud.x);',{'Cloud':cloud})
    mel.connect_material_property(colour,'',unreal.MaterialProperty.MP_BASE_COLOR)
    rough=custom(mel,mat,'return (.105+.065*Cloud.x).xxx;',{'Cloud':cloud})
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(constant(mel,mat,.5),'',unreal.MaterialProperty.MP_SPECULAR)
    mel.recompile_material(mat)
    return mat


def material(part):
    result=pewter_material('worn-pewter') if part=='pewter' else green_glass() if part=='glass' else bottle_material(part)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors:raise RuntimeError(str(errors))
    return result


core.material=material
core.on_table=lambda source,tables: cup_support(source,tables) if set(map(str,source.get_material_slot_names()))==core.SLOTS['pewter-cup'] else default_support(source,tables)

if __name__=='__main__':
    if sys.argv[1:]==['restore']:core.restore()
    elif sys.argv[1:]==['verify']:core.verify()
    else:core.preview(sys.argv[1])
