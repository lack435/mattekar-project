"""Local facade finishes; accepted shared materials are never modified."""
from pathlib import Path
import json
import importlib
import gharundim_arcanum_gable as gable
import gharundim_arcanum_timber as timber
import gharundim_arcanum_interior as interior
from import_cottage_props import promote
import unreal
from gharundim_bazaar_materials import finish
import authored_roof_weather as weather

ROOT=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Arcanum25E3'
GH='/Game/Mattekar/Rendition/WorldArt/Gharundim/'


def jade_bed():
    return finish(ROOT,'arcanum_jade_bed',dict(shader='frieze.hlsl',specular=.12,
        weather_response=weather.STONE,inputs={'Model':{'semantic':'Model'},
            'ModelNormal':{'semantic':'ModelNormal'}}),{})


def build():
    for module in (gable,timber,interior):importlib.reload(module)
    textures={name:unreal.load_asset(GH+'Bazaar/T_'+name)
              for name in ('rough_stone_base','rough_stone_normal')}
    if not all(textures.values()): raise RuntimeError('Missing shared facade textures')
    common={'Model':{'semantic':'Model'},'ModelNormal':{'semantic':'ModelNormal'}}
    result={}
    # The facade's brick, frieze and glass stand outdoors in placed Setups, so they compose the
    # gated exterior stage, which stays dry under a roof (#4596).
    for role,joint in (('brick',0),('brick_bed',1)):
        result[role]=finish(ROOT,'arcanum_'+role,dict(shader='brick.hlsl',specular=.15,
            weather_response=weather.STONE,inputs=dict(common,Vertex={'semantic':'Vertex'},Packing={'semantic':'Packing'},
                Plate={'texture':'rough_stone_base'},Relief={'texture':'rough_stone_normal'},Joint=joint)),textures)
    result['frieze']=jade_bed()
    result['glass']=finish(ROOT,'arcanum_glass',dict(shader='glass.hlsl',specular=.42,
        weather_response=weather.IRON,inputs=common),{})
    result['gable_timber']=gable.timber(
        unreal.load_asset(GH+'Bazaar/M_native_timber'))
    result['timber']=timber.copy(
        unreal.load_asset(GH+'Bazaar/M_native_timber'))
    result.update(interior.build())
    result={role:promote(material,'/Game/Mattekar/Rendition/WorldArt/Gharundim/Arcanum25E3/M_'+role)
            for role,material in result.items()}
    shared={role:unreal.load_asset(path) for role,path in json.loads((ROOT/'reuse.json').read_text(encoding='ascii')).items()}
    if not all(shared.values()):raise RuntimeError('Missing shared Arcanum finishes')
    shared.update(result)
    return shared
