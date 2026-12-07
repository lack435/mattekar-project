"""Build the accepted original finishes in each reusable module's own frame."""
from pathlib import Path
import json
import math
import runpy
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from material_graph_edit import batch,quiet,mesh_position
from import_cottage_props import promote
from material_weather_intent import exempt

ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/'
SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive'
RECIPES=SOURCE/'Recipe/source/assets/dungeons'
PLACEMENTS={'CornerA':'North','CornerB':'West','CornerC':'South','CornerD':'East','Cross':'Centre','MouthA':'Entry','MouthB':'Exit'}


def recipe(folder):return runpy.run_path(str(RECIPES/folder/'material.py'))


def maps():
    builder=recipe('olthoi-academy-v1');output=SOURCE/'Recipe/exports'
    result={}
    for family,folder in (('floor','olthoi-worked-floor-v2'),('crown','olthoi-pincer-crown-v1'),('wall','olthoi-wall-relief-v8')):
        for channel,file in (('colour','colour.png'),('surface','surface.png')):
            key=('palettev8' if channel=='colour' else 'surfacev8') if family=='wall' else family+channel
            texture=builder['import_texture'](key,output/folder/file,False)
            if channel=='surface':
                texture.set_editor_property('srgb',False);texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_MASKS)
            if not unreal.EditorAssetLibrary.save_loaded_asset(texture):raise RuntimeError('Cannot save '+key)
            result[key]=(output/folder/file,False)
    for key,folder,file in (('excavation','olthoi-excavated-ground-v1','excavation.png'),('bankface','olthoi-bank-face-v1','face.png'),('roomcuts','olthoi-excavation-room-v1','cuts.png')):
        texture=builder['import_texture'](key,output/folder/file,False)
        texture.set_editor_property('srgb',False);texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_MASKS)
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture):raise RuntimeError('Cannot save '+key)
    return result


def node_link(edit,source,target,pin):
    expression,output=source if isinstance(source,tuple) else (source,'')
    if not edit.connect_material_expressions(expression,output,target,pin):raise RuntimeError('Cannot localize hive '+pin)


def localize(material,frame):
    """The audition's coordinate system becomes a material frame, not a world locator.

    Its gradients and normals are computed together in that frame, then returned
    to the actual placement's world. Motion's genuine world inputs stay untouched.
    """
    edit=unreal.MaterialEditingLibrary
    original=list(edit.get_material_expressions(material));customs=[e for e in original if isinstance(e,unreal.MaterialExpressionCustom)]
    if not customs:return material
    angle=math.radians(frame['yaw']);c,s=math.cos(angle),math.sin(angle);x,y,z=frame['origin_cm']
    with batch(material) as build:
        def node(kind):return edit.create_material_expression(material,kind)
        world=node(unreal.MaterialExpressionWorldPosition);model=mesh_position(material,world)
        def custom(code,bindings):
            e=node(unreal.MaterialExpressionCustom);pins=[]
            for name in bindings:
                p=unreal.CustomInput();p.set_editor_property('input_name',name);pins.append(p)
            quiet(e,'inputs',pins);quiet(e,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3);quiet(e,'code',code)
            for name,value in bindings.items():node_link(edit,value,e,name)
            return e
        position=custom(f'return float3(({c:.9f})*V.x+({-s:.9f})*V.y+({x:.7f}),({s:.9f})*V.x+({c:.9f})*V.y+({y:.7f}),V.z+({z:.7f}));',dict(V=model))
        n=node(unreal.MaterialExpressionPreSkinnedNormal);interpolate=node(unreal.MaterialExpressionVertexInterpolator);node_link(edit,n,interpolate,'')
        normal=custom(f'return normalize(float3(({c:.9f})*V.x+({-s:.9f})*V.y,({s:.9f})*V.x+({c:.9f})*V.y,V.z));',dict(V=interpolate))
        for e in customs:
            names=[str(p.get_editor_property('input_name')) for p in e.get_editor_property('inputs')]
            if 'P' in names:node_link(edit,position,e,'P')
            if 'ShellNormal' in names:node_link(edit,normal,e,'ShellNormal')
        attributes=edit.get_material_property_input_node(material,unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES)
        if attributes:
            names=list(edit.get_material_expression_input_names(attributes));inputs=list(edit.get_inputs_for_material_expression(material,attributes))
            previous=inputs[names.index('Normal')]
        else:previous=edit.get_material_property_input_node(material,unreal.MaterialProperty.MP_NORMAL)
        if previous:
            local=custom(f'return normalize(float3(({c:.9f})*V.x+({s:.9f})*V.y,({-s:.9f})*V.x+({c:.9f})*V.y,V.z));',dict(V=previous))
            transformed=node(unreal.MaterialExpressionTransform)
            quiet(transformed,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
            quiet(transformed,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
            node_link(edit,local,transformed,'')
            if attributes:node_link(edit,transformed,attributes,'Normal')
            elif not edit.connect_material_property(transformed,'',unreal.MaterialProperty.MP_NORMAL):raise RuntimeError('Cannot return hive normal to world')
    if build.errors:raise RuntimeError('Hive placement frame: '+str(build.errors))
    return material


def plain(role,textures):
    folders={'floor':('floorcolour','floorsurface'),'crown':('crowncolour','crownsurface'),'wall':('palettev8','surfacev8'),
             'join':tuple(textures),'native_floor':('floorcolour','floorsurface'),'contact':tuple(textures)}
    code=RECIPES/'olthoi-surface-hierarchy-v1'/(role+'.hlsl')
    if role=='native_floor':code=RECIPES/'olthoi-gallery-room-v1/native-floor.hlsl'
    if role=='contact':code=RECIPES/'olthoi-hive-rock-contact-v1/surface.hlsl'
    material=recipe('olthoi-academy-v1')['create'](code,{k:textures[k] for k in folders[role]})
    if role=='join':
        from surface_weather_graph import AC_DISSOLVE_DITHER_HLSL
        edit=unreal.MaterialEditingLibrary
        with batch(material) as build:
            quiet(material,'blend_mode',unreal.BlendMode.BLEND_MASKED)
            colour=edit.create_material_expression(material,unreal.MaterialExpressionVertexColor)
            edge=edit.create_material_expression(material,unreal.MaterialExpressionCustom);p=unreal.CustomInput();p.set_editor_property('input_name','Amount')
            quiet(edge,'inputs',[p]);quiet(edge,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            quiet(edge,'code','float Coverage=smoothstep(0.,.12,Amount)*(1.-smoothstep(.75,1.,Amount));\n'+AC_DISSOLVE_DITHER_HLSL)
            node_link(edit,(colour,'R'),edge,'Amount');edit.connect_material_property(edge,'',unreal.MaterialProperty.MP_OPACITY_MASK)
        if build.errors:raise RuntimeError(str(build.errors))
    return material


def nodule():
    material=unreal.new_object(unreal.Material);edit=unreal.MaterialEditingLibrary
    with batch(material) as build:
        quiet(material,'used_with_instanced_static_meshes',True)
        colour=edit.create_material_expression(material,unreal.MaterialExpressionVectorParameter);quiet(colour,'parameter_name','HiveColour');quiet(colour,'default_value',unreal.LinearColor(.2,.4,1,1))
        glow=edit.create_material_expression(material,unreal.MaterialExpressionScalarParameter);quiet(glow,'parameter_name','HiveGlow');quiet(glow,'default_value',0.)
        emission=edit.create_material_expression(material,unreal.MaterialExpressionMultiply);node_link(edit,colour,emission,'A');node_link(edit,glow,emission,'B')
        edit.connect_material_property(emission,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        body=edit.create_material_expression(material,unreal.MaterialExpressionConstant3Vector);quiet(body,'constant',unreal.LinearColor(.008,.012,.024,1));edit.connect_material_property(body,'',unreal.MaterialProperty.MP_BASE_COLOR)
        rough=edit.create_material_expression(material,unreal.MaterialExpressionConstant);quiet(rough,'r',.56);edit.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    if build.errors:raise RuntimeError(str(build.errors))
    return exempt(material,'interior')


def candidate(group,role,frame,textures):
    """Build an unsaved finish for both component and instanced kit placements."""
    name=group.removesuffix('Roof');placement=PLACEMENTS[name]
    if role=='nodule':material=nodule()
    elif role=='gel':material=recipe('olthoi-gel-presence-v1')['create']()
    elif role in ('neck','drop'):material=recipe('olthoi-wet-hero-v1')['create']('gel','neck' if role=='neck' else True)
    elif role=='ground':material=recipe('olthoi-excavation-room-v1')['create']()
    elif role=='lower' and placement!='West':material=recipe('olthoi-excavation-room-v1')['create'](placement)
    elif placement=='West' and role in ('wall','join','lower'):material=recipe('olthoi-hive-rock-contact-v1')['create'](role)
    elif placement in ('North','East') and role in ('wall','join'):
        entry=json.loads((SOURCE/'Recipe/exports/olthoi-mucus-room-v1/layout.json').read_text())[placement]
        material=recipe('olthoi-mucus-room-v1')['wall'](role,entry)
    elif placement=='South' and role in ('wall','join'):material=recipe('olthoi-mucus-wet-finish-v3')['wall'](role)
    elif placement=='South' and role=='crown':material=recipe('olthoi-wet-hero-v1')['create']('crown')
    else:material=plain(role,textures)
    if role!='nodule':localize(material,frame)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError(group+' '+role+': '+str(errors))
    return material


def create(group,role,frame,textures):
    return promote(candidate(group,role,frame,textures),ROOT+'M_'+group+'_'+role)
