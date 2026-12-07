"""Import the accepted Black Swan kit from its self-contained public payload."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import promote
from import_sho_smith import mesh
from manifest_io import write_json_atomic
from material_graph_edit import batch,quiet,surface_node,require_no_play_session
import authored_roof_weather as weather

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/BlackSwan'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/BlackSwan/'


def payload():
    document=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if document['schema']!='mattekar.sho-black-swan.v1' or document['spdx_license']!='MIT':
        raise ValueError('Invalid Black Swan payload')
    for name,digest in document['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Black Swan payload mismatch: '+name)
    return document


def header_material():
    task=unreal.AssetImportTask()
    task.filename=str(SOURCE/'header-pattern.png')
    task.destination_path=ROOT.rstrip('/');task.destination_name='T_header_pattern'
    task.automated=task.replace_existing=True;task.save=False
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    pattern=unreal.load_asset(ROOT+'T_header_pattern')
    if not pattern:raise RuntimeError('Black Swan stencil import failed')
    pattern.set_editor_property('srgb',False)
    pattern.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_GRAYSCALE)
    pattern.set_editor_property('address_x',unreal.TextureAddress.TA_WRAP)
    pattern.set_editor_property('address_y',unreal.TextureAddress.TA_WRAP)
    unreal.EditorAssetLibrary.save_loaded_asset(pattern)
    material=unreal.new_object(unreal.Material)
    editing=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'tangent_space_normal',True)
        vertex=editing.create_material_expression(material,unreal.MaterialExpressionVertexColor)
        bindings=dict(Vertex=vertex,UV=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate))
        shared=SOURCE.parent/'Smith'
        paths=json.loads((shared/'textures.json').read_text(encoding='ascii'))
        for name,texture in (('Pattern',pattern),('Plate',unreal.load_asset(paths['worked_plaster_base'])),
                             ('Relief',unreal.load_asset(paths['worked_plaster_normal']))):
            if not texture:raise RuntimeError('Missing Black Swan material input '+name)
            node=editing.create_material_expression(material,unreal.MaterialExpressionTextureObject)
            quiet(node,'texture',texture);bindings[name]=node
        bindings['DetailTier']=editing.create_material_expression(material,unreal.MaterialExpressionConstant)
        quiet(bindings['DetailTier'],'r',1.)
        outputs=surface_node(material,(SOURCE/'shaders/header-infill.hlsl').read_text(encoding='ascii'),bindings,
            [('Base',3),('Roughness',1),('Normal',3),('Occlusion',1)])
        for name,channel in (('Base',unreal.MaterialProperty.MP_BASE_COLOR),('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                             ('Normal',unreal.MaterialProperty.MP_NORMAL),('Occlusion',unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)):
            editing.connect_material_property(outputs[name],'',channel)
        specular=editing.create_material_expression(material,unreal.MaterialExpressionConstant)
        quiet(specular,'r',.18)
        editing.connect_material_property(specular,'',unreal.MaterialProperty.MP_SPECULAR)
        weather.compose_exterior(material,{'response':weather.PLASTER})
    if compiled.errors:raise RuntimeError('Black Swan header: '+str(compiled.errors))
    result=promote(material,ROOT+'M_header_infill')
    return result


def build():
    require_no_play_session('Importing the Black Swan Inn')
    document=payload()
    finishes={role:unreal.load_asset(path) for role,path in json.loads((SOURCE/'reuse.json').read_text()).items()}
    if not all(finishes.values()):raise RuntimeError('Missing shared Sho material')
    finishes['header_infill']=header_material()
    policies=json.loads((SOURCE/'counts.json').read_text())
    flag='Interchange.FeatureFlags.Import.FBX';previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:
        assets={owner:mesh(owner,finishes,policy,source=SOURCE,root=ROOT) for owner,policy in policies.items()}
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report=dict(source_revision=document['source_revision'],meshes={owner:dict(asset=asset.get_path_name(),
        triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())],
        collision_lod=asset.get_editor_property('lod_for_collision')) for owner,asset in assets.items()})
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'BlackSwanImportReport.json',report,
        indent=2,encoding='ascii',trailing_newline=True)
    print('BLACK_SWAN_SAVED',json.dumps(report))


if __name__=='__main__':build()
