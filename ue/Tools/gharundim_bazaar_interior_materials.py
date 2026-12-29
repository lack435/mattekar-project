"""Reconstruct the accepted bazaar interior finishes from public authored inputs.

Interior surfaces use physical lighting; only lantern glass emits fixture glow.
"""
import copy
import json
from pathlib import Path
import unreal

ROOT=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior'


def red_tile_glaze(material):
    from gharundim_bazaar_materials import expression
    from material_graph_edit import batch,quiet
    editing=unreal.MaterialEditingLibrary
    prop=unreal.MaterialProperty
    with batch(material) as built:
        vertex=next(node for node in editing.get_material_expressions(material)
                    if isinstance(node,unreal.MaterialExpressionVertexColor))
        node=editing.get_material_property_input_node(material,prop.MP_SPECULAR)
        if not isinstance(node,unreal.MaterialExpressionCustom):
            pins=[]
            for name in ('Vertex','Packing'):
                pin=unreal.CustomInput();pin.set_editor_property('input_name',name);pins.append(pin)
            node=expression(material,unreal.MaterialExpressionCustom,inputs=pins,
                            output_type=unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        quiet(node,'code','float redGlaze=saturate((Vertex.r-Vertex.g*1.6)*4)*smoothstep(.08,.85,Packing); return lerp(.25,.55,redGlaze);')
        if not editing.connect_material_expressions(vertex,'',node,'Vertex'):
            raise RuntimeError('Cannot connect glaze pigment')
        if not editing.connect_material_expressions(vertex,'A',node,'Packing'):
            raise RuntimeError('Cannot connect glaze shoulder mask')
        editing.connect_material_property(node,'',prop.MP_SPECULAR)
    if built.errors:raise RuntimeError(str(built.errors))


def finishes(textures):
    from gharundim_bazaar_materials import finish as exterior_finish,expression
    from material_graph_edit import batch,quiet,surface_tail,mesh_position
    import lamp_housing_glow
    directory=ROOT.parent/'Bazaar'
    import authored_roof_weather as weather
    catalogue=json.loads((directory/'finishes.json').read_text(encoding='ascii'))
    # Finishes placed fixtures, furniture and stair kits also wear, wherever they stand, compose
    # the gated exterior stage, which stays dry under a roof (#4596).
    exterior={'lamp_body':weather.IRON,'lamp_bronze':weather.IRON,'lamp_glass':weather.IRON,
              'upper_timber':weather.OAK,'upper_window_timber':weather.OAK,
              'upper_stair_timber':weather.OAK,'pot_clay':weather.STONE,'pot_banded':weather.STONE,
              'basket_reed':weather.OAK,'bench_cloth':weather.PLASTER,'bench_wood':weather.OAK,
              'panel_mosaic':weather.STONE,'stone':weather.STONE}
    def finish(directory,role,row,textures):
        if role in exterior:
            return exterior_finish(directory,role,dict(row,weather_response=exterior[role]),textures)
        # The enclosed interior has no rain response. Avoid carrying the
        # outdoor wetness/snow graph through every visible interior pixel.
        return exterior_finish(directory,role,dict(row,weather_exemption='interior'),textures)
    roles={r for part in json.loads((ROOT/'counts.json').read_text())['parts'].values() for r in part['finishes']}
    # FBX reimport retains the now-unused material slot from the closed roundels.
    roles.update(('plaster','panel_iron','dome_hidden','stone_service_mask','upper_stair_timber','stair_wall','corridor_wall'))
    result={}
    roles.discard('water')
    for role in sorted(roles):
        if role.startswith('lamp_'):
            index={'lamp_body':0,'lamp_bronze':1,'lamp_glass':2}[role]
            row={'shader':'lamp_surface.hlsl','specular':(.26,.42,.5)[index],
                 'metallic':(.50,.75,0)[index],
                 'inputs':{'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'},
                           'Plate':{'texture':'adobe_base'},'Scale':(.24,.10,.18)[index],
                           'Finish':float(index)}}
            material=finish(ROOT,role,row,textures)
            if role!='lamp_glass':
                lamp_housing_glow.light(material,'gharundim-lamp')
        elif role.startswith('floor_'):
            floor_index={'floor_red':0,'floor_olive':1,'floor_ochre':2,'floor_grout':3}[role]
            row={'shader':'floor_surface.hlsl','specular':(.28,.42,.36,.18)[floor_index],
                 'inputs':{'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'},
                           'Vertex':{'semantic':'Vertex'},'Packing':{'semantic':'Packing'},
                           'Plate':{'texture':'adobe_base'},'Relief':{'texture':'adobe_normal'},
                           'Scale':.28,'Rough':(.77,.67,.70,.98)[floor_index],
                           'Strength':(.24,.14,.19,.36)[floor_index],'Finish':float(floor_index)}}
            material=finish(ROOT,role,row,textures)
        elif role.startswith('upper_'):
            row={'shader':'upper_timber.hlsl' if role.endswith('_timber') else 'upper_surface.hlsl',
                 'specular':.25,
                 'inputs':{'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'},
                           'Vertex':{'semantic':'Vertex'},'Packing':{'semantic':'Packing'},
                           'Plate':{'texture':'adobe_base'},'Relief':{'texture':'adobe_normal'},
                            'Rough':.76 if role.endswith('_tile') else .86,
                            'Finish':1. if role.endswith('_tile') else 0.,
                            'WearPlate':{'texture':'upper_plaster_base'},
                            'WearRelief':{'texture':'upper_plaster_relief'}}}
            if role.endswith('_timber'):
                row['inputs'].update(Plate={'texture':'bench_wood_base'},Relief={'texture':'bench_wood_relief'},
                                     Rough={'texture':'bench_wood_roughness'},
                                     Tint=[.90,.72,.45] if role=='upper_window_timber' else [.36,.27,.19])
                if role=='upper_stair_timber':
                    row['inputs'].update(Packing=0.,Tint=[.63,.49,.32])
            material=finish(ROOT,role,row,textures)
            if role.endswith('_tile'):red_tile_glaze(material)
        elif role in ('bench_wood','bench_cloth'):
            row={'shader':role+'.hlsl','specular':.24 if role=='bench_wood' else .20,
                 'inputs':{'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'},
                           'Vertex':{'semantic':'Vertex'},'Packing':{'semantic':'Packing'},
                           'Plate':{'texture':'timber_grain_base'},'Relief':{'texture':'timber_grain_normal'}}}
            if role=='bench_wood':
                row['inputs'].update(Plate={'texture':'bench_wood_base'},Relief={'texture':'bench_wood_relief'},
                                     Rough={'texture':'bench_wood_roughness'})
            material=finish(ROOT,role,row,textures)
        elif role=='basket_reed':
            row={'shader':'basket_surface.hlsl','specular':.24,
                 'inputs':{'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'},
                           'Vertex':{'semantic':'Vertex'},'Packing':{'semantic':'Packing'},
                           'Plate':{'texture':'timber_grain_base'},'Relief':{'texture':'timber_grain_normal'}}}
            material=finish(ROOT,role,row,textures)
        elif role in ('pot_clay','pot_banded'):
            row={'shader':'pot_banded_surface.hlsl' if role=='pot_banded' else 'pot_surface.hlsl','specular':.34,
                 'inputs':{'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'},
                           'Packing':{'semantic':'Packing'},'Plate':{'texture':'pot_base'},
                           'Relief':{'texture':'pot_relief'},'Rough':{'texture':'pot_roughness'}}}
            material=finish(ROOT,role,row,textures)
        elif role=='vendor_counter':
            row={'shader':'counter_surface.hlsl','specular':.26,
                 'inputs':{'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'},
                           'Vertex':{'semantic':'Vertex'},'Packing':{'semantic':'Packing'},
                           'Plate':{'texture':'rough_stone_base'},'Relief':{'texture':'rough_stone_normal'}}}
            material=finish(ROOT,role,row,textures)
        elif role in ('vendor_stone','stone_service_mask'):
            row=copy.deepcopy(catalogue['finishes']['panel_mosaic' if role=='vendor_stone' else 'stone'])
            if role=='vendor_stone':
                row['inputs'].update(Rough=.80,Strength=.22,Scale=.40)
                row['specular']=.30
            else:
                # Only the three service walls and entrance jambs in the shared
                # room frame. Their authored solids replace these visuals.
                # The inner return lies on abs(x)=1.50 m. Keep a 2 cm guard
                # beyond it: a threshold on that plane flickers with rounding.
                row['mask']='float3 p=Model*.01; bool bay=((abs(p.x)>4.98 && abs(p.x)<5.52 && abs(p.y)<2.501) || (p.y< -4.98 && p.y> -5.52 && abs(p.x)<2.501)) && p.z<3.045; bool entry=abs(p.x)>1.52 && abs(p.x)<2.51 && p.y>9.0 && p.y<10.01 && p.z<3.48; return (bay || entry) && p.z>-.01 ? 0 : 1;'
                # Lower stair heads belong to stone, unlike the upper plaster.
                # Leave native backing below the rolled spring at 1.90 m.
                lower='float3 p=Model*.01; if(abs(p.y-6.25)<1.025 && abs(p.x)>2.48 && abs(p.x)<2.80 && p.z>1.95 && p.z<3.08) return 0;'
                row['mask']='{'+lower+'}\n'+row['mask']
            material=finish(directory,role,row,textures)
        else:
            base_role='stone' if role in ('entrance_stone','stair_wall') else ('plaster' if role in ('stair_plaster','circuit_plaster','corridor_wall') else role)
            row=copy.deepcopy(catalogue['finishes'][base_role]);row.pop('mask',None)
            if role in ('stair_wall','corridor_wall'):
                row['mask']=(ROOT/'stair_wall_mask.hlsl').read_text(encoding='ascii')
            if role=='mortar':
                row['inputs'].update(Tint=[.37,.33,.26],Strength=.28)
                row['specular']=.18
            if role in ('plaster','stair_plaster','circuit_plaster','corridor_wall'):
                if role=='plaster':
                    window=(ROOT/'upper_window_mask.hlsl').read_text(encoding='ascii')
                    stair=(ROOT/'stair_opening_mask.hlsl').read_text(encoding='ascii')
                    row['mask']='{'+stair.replace('return head ? 0 : 1;','if (head) return 0;')+'}\n'+window
                row['inputs'].update(UpperPlate={'texture':'upper_plaster_base'},
                                     UpperRelief={'texture':'upper_plaster_relief'},
                                     UpperRough={'texture':'upper_plaster_roughness'})
            material=finish(directory,role,row,textures)
            if role in ('plaster','stair_plaster','circuit_plaster','corridor_wall'):
                tail=surface_tail([('Base',3),('Roughness',1),('Normal',3),('Occlusion',1)])
                plaster_patch=(ROOT/'upper_plaster_patch.hlsl').read_text(encoding='ascii')
                if role=='stair_plaster':
                    # Unwrap the curved return along the arch and wall depth.
                    # Wall projection collapses to a line beneath the crown.
                    plaster_patch=plaster_patch.replace('float2 dx=ddx(raw),dy=ddy(raw);','''
    bool reveal=abs(wallNormal.y)<.9;
    if(reveal)
    {
        float x=abs(upperP.x)-6.25;
        raw=float2(x*(1.02+.18*x*x),upperP.y)/.95;
        along=normalize(float3(sign(upperP.x),0,-1.25663706*sin(x*1.57079633)));
        up=float3(0,1,0);
    }
    float2 dx=ddx(raw),dy=ddy(raw);''').replace(
                        'UpperPlasterPatches patches;',
                        'if(reveal) { plane=25; direction=-157; }\n    UpperPlasterPatches patches;')
                if role=='circuit_plaster':
                    plaster_patch=plaster_patch.replace('float2 dx=ddx(raw),dy=ddy(raw);','''
    bool side=abs(upperP.x)>5;
    bool reveal=side ? abs(wallNormal.y)<.9 : abs(wallNormal.x)<.9;
    if(reveal)
    {
        float x=side ? abs(upperP.x)-6.25 : -upperP.y-6.25;
        raw=float2(x*(1.02+.18*x*x),side ? upperP.y : upperP.x)/.95;
        along=normalize(float3(side ? sign(upperP.x) : 0,side ? 0 : -1,
                               -1.25663706*sin(x*1.57079633)));
        up=side ? float3(0,1,0) : float3(1,0,0);
    }
    float2 dx=ddx(raw),dy=ddy(raw);''').replace(
                        'UpperPlasterPatches patches;',
                        'if(reveal) { plane=25; direction=157; }\n    UpperPlasterPatches patches;')
                with batch(material) as patched:
                    for node in unreal.MaterialEditingLibrary.get_material_expressions(material):
                        if isinstance(node,unreal.MaterialExpressionCustom):
                            code=str(node.get_editor_property('code'))
                            if code.endswith(tail):
                                quiet(node,'code',code[:-len(tail)]+plaster_patch+'\n'+tail)
                if patched.errors:raise RuntimeError(str(patched.errors))
        if not row.get('hidden'):
            with batch(material) as built:
                # Native shells are thin; authored solids use one-sided shading.
                quiet(material,'two_sided',role in ('plaster','stone_service_mask','stair_wall',
                      'corridor_wall','upper_stair_timber','timber'))
                if role=='lamp_glass':
                    editing=unreal.MaterialEditingLibrary;prop=unreal.MaterialProperty
                    color=editing.get_material_property_input_node(material,prop.MP_BASE_COLOR)
                    fixture=expression(material,unreal.MaterialExpressionScalarParameter,
                        parameter_name='LampFixtureGlow',default_value=0,
                        use_custom_primitive_data=True,primitive_data_index=0)
                    gain=expression(material,unreal.MaterialExpressionMultiply,const_b=.34)
                    editing.connect_material_expressions(fixture,'',gain,'A')
                    emission=expression(material,unreal.MaterialExpressionMultiply)
                    editing.connect_material_expressions(color,'',emission,'A')
                    editing.connect_material_expressions(gain,'',emission,'B')
                    editing.connect_material_property(emission,'',prop.MP_EMISSIVE_COLOR)
            if built.errors:raise RuntimeError(role+str(built.errors))
        result[role]=material
    # Native shells have shared corner normals, so only their plaster uses face projection.
    material=result['plaster']
    with batch(material) as built:
        for node in unreal.MaterialEditingLibrary.get_material_expressions(material):
            if isinstance(node,unreal.MaterialExpressionCustom):
                code=str(node.get_editor_property('code'))
                quiet(node,'code',code.replace('float3 n=normalize(ModelNormal);',
                    'float3 n=normalize(cross(ddy(metres),ddx(metres)));\nn*=dot(n,ModelNormal)<0 ? -1 : 1;'))
    if built.errors:raise RuntimeError(str(built.errors))
    # Save variants for the permanent exterior owner's Remastered surfaces.
    masks={role:'upper_window_mask.hlsl' for role in ('plaster','panel_iron','timber','roundel_timber')}
    masks.update(stone='upper_arch_mask.hlsl',mortar='upper_arch_mask.hlsl',dome_bed='dome_base_mask.hlsl')
    for role,mask in masks.items():
        row=copy.deepcopy(catalogue['finishes'][role])
        row['mask']=(ROOT/mask).read_text(encoding='ascii')
        result['exterior_'+role]=exterior_finish(directory,role,row,textures)
    result['water']=result['dome_hidden']
    return result
