"""Shared saved gallery pieces reused by the generated-room editor audition."""
import json
import math
import time

import unreal

import art_preview_session as owner
import olthoi_hive_materials as hive

ROOT = "/Game/Mattekar/Rendition/WorldArt/Dungeons/"
_rendition_cache = (None,0.,False)


def remastered(world):
    global _rendition_cache
    previous,when,value = _rendition_cache
    now = time.monotonic()
    if previous != world or now-when > .25:
        game = unreal.GameplayStatics.get_game_instance(world)
        subsystem = next((r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem) if r.get_outer() == game),None)
        value = bool(subsystem and any(f.family == unreal.MattekarRenditionFamily.WORLD_ART and
                                      f.effective == unreal.MattekarRenditionChoiceV1.REMASTERED
                                      for f in subsystem.get_status_snapshot().families))
        _rendition_cache = (world,now,value)
    return value


def saved_pieces(record):
    group = record.get("reuse_group")
    result = {}
    if group:
        manifest = json.loads((hive.SOURCE/"modules.json").read_text(encoding="ascii"))["groups"][group]
        for piece in manifest["pieces"]:
            if piece["finish"] in ("ground","crown"):
                continue
            result[piece["name"]] = dict(piece, mesh=unreal.load_asset(hive.ROOT+"SM_"+piece["name"]))
        if not group.endswith("Roof"):
            for name in ("bank_roots" if group == "CornerB" else "bank_roots_"+group,):
                result[name] = dict(mesh=unreal.load_asset(ROOT+"OlthoiGallery/SM_"+name))
        if group in ("CornerARoof","CornerCRoof") and not record.get("spines"):
            name = "spine_"+group.removesuffix("Roof")
            result[name] = dict(mesh=unreal.load_asset(ROOT+"OlthoiCeiling/SM_"+name))
    mount = record.get("gill_mount",{})
    if record.get("central_roof") or mount:
        for name in (("Gills2_shell","Gills2_membrane") if record.get("spines") else ("spine_Cross","Gills2_shell","Gills2_membrane")):
            pose = {key:mount[key] for key in ("translation","rotation","scale") if key in mount}
            result[name] = dict(pose,mesh=unreal.load_asset(ROOT+"OlthoiCeiling/SM_"+name))
    if any(not p["mesh"] for p in result.values()):
        raise RuntimeError("The accepted gallery kit is not installed")
    return result


def spine_organs(record):
    result = {}
    for index,spec in enumerate(record.get("spine_lights",[])):
        x,y,z = spec["normal"]
        rotation = (-y,x,0.,1.+z) if z > -.99999 else (1.,0.,0.,0.)
        length = math.sqrt(sum(v*v for v in rotation))
        pose = dict(translation=spec["point"],rotation=[v/length for v in rotation],scale=spec["scale"])
        for name in ("root","membrane"):
            piece = dict(pose,mesh=unreal.load_asset(ROOT+"OlthoiLightOrgan/SM_"+name))
            if not piece["mesh"]:
                raise RuntimeError("The accepted light organ is not installed")
            if name == "membrane":
                piece.update(no_shadow=True,parameters=dict(VeinGlow=.65,VeinTint=[v/max(spec["colour"]) for v in spec["colour"]]))
            result[f"SpineOrgan{index}_{name}"] = piece
    return result


def add_light(session, pair, position, colour, power, radius, spot=False):
    world = session.active_world
    kind = unreal.SpotLight if spot else unreal.PointLight
    before = set(unreal.GameplayStatics.get_all_actors_of_class(world,kind))
    unreal.SystemLibrary.execute_console_command(world,"summon /Script/Engine."+("SpotLight" if spot else "PointLight"),unreal.GameplayStatics.get_player_controller(world,0))
    created = set(unreal.GameplayStatics.get_all_actors_of_class(world,kind))-before
    if len(created) != 1:
        raise RuntimeError("Cannot create a gallery light audition")
    actor = created.pop()
    pair.setdefault("fit_lights",[]).append(actor)
    actor.tags = [owner.TAG]
    light = actor.get_component_by_class(unreal.SpotLightComponent if spot else unreal.PointLightComponent)
    light.set_mobility(unreal.ComponentMobility.MOVABLE)
    source = pair["source"]
    actor.set_actor_location(unreal.MathLibrary.transform_location(source.get_world_transform(),unreal.Vector(*position)),False,True)
    actor.attach_to_actor(source.get_owner(),"None",unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,False)
    if spot:
        actor.set_actor_rotation(unreal.Rotator(pitch=-90),True)
        light.set_inner_cone_angle(45)
        light.set_outer_cone_angle(75)
        light.set_source_length(160)
    light.set_editor_property("intensity_units",unreal.LightUnits.UNITLESS)
    light.set_editor_property("use_inverse_squared_falloff",False)
    light.set_light_color(unreal.LinearColor(*colour,1))
    light.set_light_falloff_exponent(1.6 if spot else 2.)
    light.set_attenuation_radius(radius)
    light.set_source_radius(32. if spot else 14.)
    light.set_cast_shadows(True)
    light.set_intensity(power)
    return light


def bind(session, pair, record, pieces):
    pair["fit_weather"] = unreal.load_asset("/Game/Mattekar/RuntimeContent/MPC_AcWeather")
    pair["fit_motion_materials"] = [component.create_dynamic_material_instance(0)
                                    for name,component in pair["fit_components"].items()
                                    if name.startswith("bank_roots") or name == "Gills2_membrane"]
    group = record.get("reuse_group")
    if group:
        manifest = json.loads((hive.SOURCE/"modules.json").read_text(encoding="ascii"))["groups"][group]
        for spec in manifest["lights"]:
            if spec["strength"] > 0 and spec.get("target") is None:
                add_light(session,pair,spec["position"],spec["colour"],263.9*spec["strength"],spec["radius"])
            for name,component in pair["fit_components"].items():
                if name == spec["piece"]:
                    material = component.create_dynamic_material_instance(0)
                    material.set_vector_parameter_value("HiveColour",unreal.LinearColor(*spec["colour"],1))
                    material.set_scalar_parameter_value("HiveGlow",263.9*spec["glow"])
    mount = record.get("gill_mount",{})
    if record.get("central_roof") or mount:
        emitter = mount.get("emitter",(-51.7630534712,-108.121091334,213.731533983))
        scale = mount.get("scale",1.)
        power = 315.9*scale**2
        spot = add_light(session,pair,emitter,(.62,.53,.67),power,1150.,True)
        spot.set_source_radius(32.*scale)
        spot.set_source_length(160.*scale)
        light = add_light(session,pair,emitter,(.62,.53,.67),power*.8,260.*scale)
        light.set_cast_shadows(False)
        light.set_indirect_lighting_intensity(0.)
    for spec in record.get("spine_lights",[]):
        offset = spec.get("emitter_offset",22.)
        position = [p+n*offset for p,n in zip(spec["point"],spec["normal"])]
        light = add_light(session,pair,position,spec["colour"],spec["power"],spec["reach"])
        light.set_light_falloff_exponent(spec["falloff"])
        light.set_source_radius(12.)


def advance(pair, shown):
    for actor in pair.get("fit_lights",[]):
        if owner.valid(actor):
            actor.get_component_by_class(unreal.LightComponent).set_visibility(shown)
    world = owner.world()
    now = unreal.GameplayStatics.get_time_seconds(world)
    previous = pair.get("fit_last_clock",now)
    pair["fit_last_clock"] = now
    clock = pair.get("fit_clock",0.)
    weather = pair.get("fit_weather")
    reduced = unreal.MaterialLibrary.get_scalar_parameter_value(world,weather,"BiomeReducedMotion") if weather else 0.
    if shown and 0. <= now-previous < 1.:
        clock += (now-previous)*(1.-max(0.,min(1.,reduced)))
    pair["fit_clock"] = clock
    for material in pair.get("fit_motion_materials",[]):
        material.set_scalar_parameter_value("TissueTime",clock)
        material.set_scalar_parameter_value("OrganTime",clock)


def clear(pair):
    for actor in pair.get("fit_lights",[]):
        if owner.valid(actor):
            actor.destroy_actor()
    pair["fit_lights"] = []
