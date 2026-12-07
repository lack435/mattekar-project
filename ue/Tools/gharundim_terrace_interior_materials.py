"""Saved physical finishes for the accepted terrace interior session."""
from pathlib import Path
import unreal

import authored_roof_weather as weather
from gharundim_bazaar_materials import expression, finish
from import_cottage_props import promote, save
from material_graph_edit import batch, quiet

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior'
ROOT='/Game/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior/'
SHARED='/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/'
BAZAAR='/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/'
MODEL={'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'}}
# Finishes placed stairs, lanterns and basins also wear, wherever they stand, compose the gated
# exterior stage, which stays dry under a roof (#4596). The rest stay the hall's interior.
EXTERIOR={**{name:weather.OAK for name in ('lower_tread','lower_stringer','tread_x','tread_y',
                                           'stringer_upper','stringer_lower','peg','lantern_wood')},
          'rough_plaster':weather.PLASTER,'basin_stone':weather.STONE,'basin_rim':weather.STONE,
          'lantern_copper':weather.IRON,'lantern_bronze':weather.IRON,
          'lantern_inlay':weather.IRON,'lantern_soot':weather.STONE}


def maps(root,names):
    result={name:unreal.load_asset(root+'T_'+name) for name in names}
    if not all(result.values()):raise RuntimeError('Missing shared terrace maps: '+str(names))
    return result


def physical(name,shader,inputs,textures,specular=.25,metallic=0.,two_sided=False):
    row={'shader':shader,'inputs':dict(MODEL,**inputs),'specular':specular,'metallic':metallic}
    if name in EXTERIOR:row['weather_response']=EXTERIOR[name]
    else:row['weather_exemption']='interior'
    material=finish(SOURCE,'terrace_'+name,row,textures)
    if two_sided:
        with batch(material) as compiled:quiet(material,'two_sided',True)
        if compiled.errors:raise RuntimeError(str(compiled.errors))
    return promote(material,ROOT+'M_'+name)


def plaster(hall=False):
    names=['upper_plaster_base','upper_plaster_relief','upper_plaster_roughness']
    return physical('hall_plaster' if hall else 'rough_plaster','roughcast.hlsl',
        {'UpperPlate':{'texture':names[0]},'UpperRelief':{'texture':names[1]},
         'UpperRough':{'texture':names[2]},'Scale':.85 if hall else 1.35,
         'Strength':1.4 if hall else 1.65,'Tint':[1.12,.88,.65] if hall else [.93,.91,.82]},
        maps(SHARED,names),specular=.20,two_sided=True)


def ceiling():
    textures=maps(BAZAAR,['timber_base','timber_normal','timber_orm'])
    material=finish(SOURCE.parent/'Bazaar','terrace_hall_ceiling',
        {'native_timber':True,'weather_exemption':'interior'},textures)
    editing=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        plate=next(node for node in editing.get_material_expressions(material)
            if isinstance(node,unreal.MaterialExpressionTextureSample) and node.texture==textures['timber_base'])
        tint=expression(material,unreal.MaterialExpressionConstant3Vector,constant=unreal.LinearColor(1.4,1.25,.85,1.))
        multiply=expression(material,unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(plate,'RGB',multiply,'A')
        editing.connect_material_expressions(tint,'',multiply,'B')
        editing.connect_material_property(multiply,'',unreal.MaterialProperty.MP_BASE_COLOR)
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    return promote(material,ROOT+'M_hall_ceiling')


def masonry():
    result={}
    for role,plate,scale,strength in [('stone','rough_stone',.65,.396),('mortar','adobe',.45,.40)]:
        names=[plate+'_base',plate+'_normal']
        result['hall_'+role]=physical('hall_'+role,'interior_masonry.hlsl',
            {'Vertex':{'semantic':'Vertex'},'Packing':{'semantic':'Packing'},
             'Plate':{'texture':names[0]},'Relief':{'texture':names[1]},
             'Scale':scale,'Strength':strength,'Mortar':float(role=='mortar')},maps(BAZAAR,names))
    return result


def basin():
    from import_assets_materials import import_texture
    textures={}
    for channel in ('base','normal','roughness'):
        name='basin_mineral_'+channel
        compression={'base':unreal.TextureCompressionSettings.TC_DEFAULT,
            'normal':unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP,
            'roughness':unreal.TextureCompressionSettings.TC_GRAYSCALE}[channel]
        path=import_texture(unreal.AssetToolsHelpers.get_asset_tools(),str(SOURCE/(name+'.png')),
            ROOT+'Textures',channel=='base',compression,save=False,strict=True)
        texture=unreal.load_asset(path)
        # Metric triplanar UVs cannot be inferred by the texture streamer. Keep
        # this small 1024-square prop set resident; ordinary mip selection stays on.
        texture.set_editor_property('never_stream',True)
        textures[channel]=save(texture)
    inputs={'Vertex':{'semantic':'Vertex'},'Packing':{'semantic':'Packing'},
        'Plate':{'texture':'base'},'Relief':{'texture':'normal'},'Rough':{'texture':'roughness'}}
    return {role:physical(role,'basin_stone.hlsl',dict(inputs,Rim=rim),textures,specular=.27)
        for role,rim in [('basin_stone',0.),('basin_rim',1.)]}


def stairs():
    names=['bench_wood_'+channel for channel in ('base','relief','roughness')]
    textures=maps(SHARED,names)
    inputs={'Plate':{'texture':names[0]},'Relief':{'texture':names[1]},'Rough':{'texture':names[2]}}
    result={}
    for role,tread in [('lower_tread',1.),('lower_stringer',0.)]:
        result[role]=physical(role,'lower_stair_timber.hlsl',
            dict(inputs,Tread=tread,Tint=[.63,.49,.32]),textures,two_sided=True)
    for role,axis in {'tread_x':[1,0,0],'tread_y':[0,1,0],
            'stringer_upper':[-1,0,.8],'stringer_lower':[0,-1,.8],'peg':[0,0,1]}.items():
        result[role]=physical(role,'turning_stair_timber.hlsl',
            dict(inputs,Vertex={'semantic':'Vertex'},Axis=axis,Tint=[.78,.62,.41]),textures)
    return result


def lantern():
    result={role:physical('lantern_'+role,'lantern_metal.hlsl',{'Finish':index},{},
        specular=.35,metallic=.68 if not index else .78) for role,index in [('copper',0.),('bronze',1.)]}
    names=['bench_wood_'+channel for channel in ('base','relief','roughness')]
    result['wood']=physical('lantern_wood','lantern_wood.hlsl',
        {'Plate':{'texture':names[0]},'Relief':{'texture':names[1]},'Rough':{'texture':names[2]}},
        maps(SHARED,names),specular=.24)
    for role,specular in [('inlay',.35),('soot',.08)]:
        result[role]=physical('lantern_'+role,'lantern_inlay.hlsl',{'Vertex':{'semantic':'Vertex'}},{},specular=specular)
    return result


def build(counts):
    from gharundim_terrace_water_flame import water,flame
    result={'terrace_rough_plaster':plaster(),'hall_plaster':plaster(True),'hall_ceiling':ceiling(),
        'water':promote(water(SOURCE),ROOT+'M_water'),
        'blue_flame':promote(flame(SOURCE),ROOT+'M_blue_flame')}
    result.update(masonry());result.update(basin());result.update(stairs());result.update(lantern())
    for role in {role for part in counts.values() for role in part['finishes']}:
        if role not in result:result[role]=unreal.load_asset(SHARED+'M_'+role)
    if not all(result.values()):raise RuntimeError('Incomplete saved terrace finishes')
    return result
