"""Save the accepted hybrid Sho/Aluvian finishes using existing public texture maps."""
from pathlib import Path
import uuid

import unreal
from material_graph_edit import batch,quiet,surface_tail
from import_cottage_props import promote

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Arcanum'
ROOT='/Game/Mattekar/Rendition/WorldArt/Sho/Arcanum/'


def tinted(source,name,factor):
    material=unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
        name,'/Game/_LocalArtAuditions/ShoArcanum_'+uuid.uuid4().hex[:8],source)
    editing=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        colour=editing.get_material_property_input_node(material,unreal.MaterialProperty.MP_BASE_COLOR)
        if not colour:raise RuntimeError('Accepted oak has no colour input')
        tint=editing.create_material_expression(material,unreal.MaterialExpressionConstant3Vector)
        quiet(tint,'constant',unreal.LinearColor(*factor,1))
        multiply=editing.create_material_expression(material,unreal.MaterialExpressionMultiply)
        assert editing.connect_material_expressions(colour,'',multiply,'A')
        assert editing.connect_material_expressions(tint,'',multiply,'B')
        assert editing.connect_material_property(multiply,'',unreal.MaterialProperty.MP_BASE_COLOR)
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    return material


def green_oak(source):
    return tinted(source,'M_green_oak',(.55,1.10,.48))


def brown_oak(source):
    return tinted(source,'M_brown_oak',(1.3,1.08,.72))


def soffit_oak(source):
    material=tinted(source,'M_soffit_oak',(1.3,1.08,.72))
    with batch(material) as compiled:
        node=next(n for n in unreal.MaterialEditingLibrary.get_material_expressions(material)
                  if isinstance(n,unreal.MaterialExpressionCustom) and 'float2 woodUV=' in n.get_editor_property('code'))
        code=node.get_editor_property('code')
        old='clamp(UV.x-2,.01,.99)'
        if old not in code:raise RuntimeError('Accepted oak atlas mapping changed')
        quiet(node,'code',code.replace(old,'frac((UV.x-2)*1000./48.)'))
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    return material


def surface_copy(source,name,marker,transform):
    """Replace only the source surface body; keep the saved weather composer."""
    material=unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
        name,'/Game/_LocalArtAuditions/ShoArcanum_'+uuid.uuid4().hex[:8],source)
    with batch(material) as compiled:
        candidates=[node for node in unreal.MaterialEditingLibrary.get_material_expressions(material)
                    if isinstance(node,unreal.MaterialExpressionCustom)
                    and marker in node.get_editor_property('code')]
        if len(candidates)!=1:raise RuntimeError('Expected one saved surface: '+name)
        node=candidates[0]
        quiet(node,'code',transform(node.get_editor_property('code')))
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    return material


def pale_upper(source):
    body=(SOURCE/'weathered-courses.hlsl').read_text(encoding='ascii')
    material=unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
        'M_weathered_pale_infill','/Game/_LocalArtAuditions/ShoArcanum_'+uuid.uuid4().hex[:8],source)
    editing=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        node=next(n for n in editing.get_material_expressions(material)
                  if isinstance(n,unreal.MaterialExpressionCustom)
                  and 'float2 size=float2(Vertex.g*400.' in n.get_editor_property('code'))
        timber=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_base')
        if not timber:raise RuntimeError('Missing existing authored oak plate')
        pin=unreal.CustomInput();quiet(pin,'input_name','Timber')
        quiet(node,'inputs',[*node.get_editor_property('inputs'),pin])
        texture=editing.create_material_expression(material,unreal.MaterialExpressionTextureObject)
        quiet(texture,'texture',timber)
        assert editing.connect_material_expressions(texture,'',node,'Timber')
        quiet(node,'code',body+'\n'+surface_tail([('Base',3),('Roughness',1),('Normal',3),('Occlusion',1)]))
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    return material


def rough_stone(source):
    def relief(code):
        before='float height=(grain-.15)*.15+(mineral-.5)*.035+moss*.035;'
        if before not in code:raise RuntimeError('Saved stone surface changed')
        code=code.replace(before,'float height=(grain-.15)*1.75+(mineral-.5)*.24+moss*.035;')
        code=code.replace('float3 p=Model/40.;','float3 p=Model/90.;')
        code=code.replace('Vertex.rgb*1.35','Vertex.rgb*3.3')
        # RGB is colour, alpha is linear packing. Decode only the former.
        code=code.replace('mineralColour*Vertex.rgb', 'mineralColour*linearTint')
        return ('float3 linearTint=lerp(Vertex.rgb/12.92,pow((Vertex.rgb+.055)/1.055,2.4),step(.04045,Vertex.rgb));\n'+code)
    return surface_copy(source,'M_worn_foundation','struct Rock',relief)


def window_glass(source):
    def cames(code):
        replacements={'q.x/18+q.y/27,q.x/18-q.y/27':'q.x/30+q.y/45,q.x/30-q.y/45',
                      '.033-feather,.033+feather':'.075-feather,.075+feather',
                      'float3(.045,.049,.044)':'float3(.065,.039,.018)',
                      'lead*.58':'lead*.05','lead*.08':'lead*.4',
                      'float3(.23,.115,.034)':'float3(.15,.12,.075)',
                      'float3(.52,.335,.135)':'float3(.36,.30,.195)'}
        for old,new in replacements.items():
            if old not in code:raise RuntimeError('Accepted glass changed: '+old)
            code=code.replace(old,new)
        return code
    return surface_copy(source,'M_glass_brown_cames','struct GlassField',cames)


def lime_plaster(source):
    material=tinted(source,'M_lime_plaster',(.80,.96,1.14))
    editing=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        colour=editing.get_material_property_input_node(material,unreal.MaterialProperty.MP_BASE_COLOR)
        node=editing.create_material_expression(material,unreal.MaterialExpressionCustom)
        quiet(node,'description','Recessed grime beside the actual green frame and braces')
        quiet(node,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs=[]
        for name in ('Surface','UV','Cross'):
            pin=unreal.CustomInput();quiet(pin,'input_name',name);inputs.append(pin)
        quiet(node,'inputs',inputs)
        quiet(node,'code','''
float edge=min(min(UV.x,1.-UV.x),min(UV.y,1.-UV.y));
float border=1.-smoothstep(.01,.045,edge);
float diagonal=min(abs(UV.x-UV.y),abs(UV.x+UV.y-1.))*.70710678;
float brace=(1.-smoothstep(.025,.075,diagonal))*Cross;
float contact=max(border,brace);
float grey=dot(Surface,float3(.2126,.7152,.0722));
return grey*float3(.68,.70,.73)*lerp(float3(1.,1.,1.),float3(.56,.58,.56),contact*.3);
''')
        uv=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
        vertex=editing.create_material_expression(material,unreal.MaterialExpressionVertexColor)
        assert editing.connect_material_expressions(colour,'',node,'Surface')
        assert editing.connect_material_expressions(uv,'',node,'UV')
        assert editing.connect_material_expressions(vertex,'R',node,'Cross')
        assert editing.connect_material_property(node,'',unreal.MaterialProperty.MP_BASE_COLOR)
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    return material


def floor_material():
    source=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Town/Remaster/M_Planks')
    if not source:raise RuntimeError('Missing accepted Holtburg floor material')
    material=unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
        'M_arcanum_floor_boards','/Game/_LocalArtAuditions/ShoArcanum_'+uuid.uuid4().hex[:8],source)
    editing=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        node=next(n for n in editing.get_material_expressions(material)
                  if isinstance(n,unreal.MaterialExpressionCustom)
                  and '// Physical centimetre mapping' in n.get_editor_property('code'))
        inputs=list(node.get_editor_property('inputs'))
        names={str(pin.get_editor_property('input_name')) for pin in inputs}
        for name in ('UV','Shade'):
            if name in names:continue
            pin=unreal.CustomInput();quiet(pin,'input_name',name);inputs.append(pin)
        quiet(node,'inputs',inputs)
        uv=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
        vertex=editing.create_material_expression(material,unreal.MaterialExpressionVertexColor)
        assert editing.connect_material_expressions(uv,'',node,'UV')
        assert editing.connect_material_expressions(vertex,'',node,'Shade')
        body=(SOURCE/'floor.hlsl').read_text(encoding='ascii')
        quiet(node,'code',body+'\n'+surface_tail([('Colour',3),('Normal',3),('Roughness',1),('AO',1),('Metallic',1)]))
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    return material


def build():
    oak=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Town/TowerHouse/M_oak')
    stone=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Sho/Smith/M_stone')
    upper=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Sho/Archmage/M_bamboo_panel')
    plaster=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Arcanum/M_plaster')
    glass=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Arcanum/M_glass')
    if not all((oak,stone,upper,plaster,glass)):raise RuntimeError('Missing accepted Arcanum finish source')
    candidates=dict(brown_timber=brown_oak(oak),green_timber=green_oak(oak),soffit=soffit_oak(oak),
        stone=rough_stone(stone),upper_plaster=pale_upper(upper),lower_plaster=lime_plaster(plaster),
        glass=window_glass(glass),floor_boards=floor_material())
    result={role:promote(material,ROOT+'M_'+role) for role,material in candidates.items()}
    return result
