#!/usr/bin/env python3
"""Sanitized fixture serialization for AC1Bridge snapshots."""
from __future__ import annotations

import base64
import json
from dataclasses import dataclass
from pathlib import Path
from typing import Iterable

try:
    from . import ac1_shmem as ac
except ImportError:  # direct script execution
    import ac1_shmem as ac


SCHEMA = "mattekar.ac1bridge.frames.v2"
SCHEMA_VERSION = 2


@dataclass(frozen=True)
class FixtureBundle:
    snapshots: tuple[ac.Snapshot, ...]
    overlay: ac.OverlayFrame | None = None
    markers: ac.MarkersFrame | None = None
    script_events: ac.ScriptEventsFrame | None = None
    inventory: ac.InventoryFrame | None = None
    vitals: ac.Vitals | None = None
    selection: ac.Selection | None = None
    ui_events: ac.UiEventsFrame | None = None
    action_bar: ac.ActionBarFrame | None = None
    teleport: ac.Teleport | None = None


def _hex(v: int) -> str:
    return f"0x{v:08X}"


def _int(v: int | str) -> int:
    if isinstance(v, str):
        return int(v, 0)
    return int(v)


def _floats(values: Iterable[float]) -> list[float]:
    return [round(float(v), 6) for v in values]


def object_to_record(obj: ac.AcObject) -> dict:
    return {
        "object_id": _hex(obj.object_id),
        "flags": obj.flags,
        "setup_id": _hex(obj.setup_id),
        "cell_id": _hex(obj.cell_id),
        "origin": _floats(obj.origin),
        "rotation": _floats(obj.rotation),
        "velocity": _floats(obj.velocity),
        "anim_state": _hex(obj.anim_state),
        "scale": round(float(obj.scale), 6),
        "anim_speed": round(float(obj.anim_speed), 6),
        "action_seq": obj.action_seq,
        "placement_id": obj.placement_id,
        "aux_cmds": obj.aux_cmds,
        "side_speed": round(float(obj.side_speed), 6),
        "turn_speed": round(float(obj.turn_speed), 6),
        "playback_anim_id": _hex(obj.playback_anim_id),
        "playback_frame": round(float(obj.playback_frame), 6),
        "playback_framerate": round(float(obj.playback_framerate), 6),
        "playback_low_frame": obj.playback_low_frame,
        "playback_high_frame": obj.playback_high_frame,
        "playback_seq": obj.playback_seq,
        "playback_flags": obj.playback_flags,
        "item_material_type": obj.item_material_type,
        "material_flags": obj.material_flags,
        "weenie_class_id": obj.weenie_class_id,
    }


def object_from_record(record: dict) -> ac.AcObject:
    return ac.AcObject(
        object_id=_int(record["object_id"]),
        flags=int(record["flags"]),
        setup_id=_int(record["setup_id"]),
        cell_id=_int(record["cell_id"]),
        origin=tuple(float(v) for v in record["origin"]),
        rotation=tuple(float(v) for v in record["rotation"]),
        velocity=tuple(float(v) for v in record["velocity"]),
        anim_state=_int(record["anim_state"]),
        scale=float(record["scale"]),
        anim_speed=float(record["anim_speed"]),
        action_seq=int(record["action_seq"]),
        placement_id=int(record["placement_id"]),
        aux_cmds=int(record["aux_cmds"]),
        side_speed=float(record["side_speed"]),
        turn_speed=float(record["turn_speed"]),
        playback_anim_id=_int(record.get("playback_anim_id", 0)),
        playback_frame=float(record.get("playback_frame", 0.0)),
        playback_framerate=float(record.get("playback_framerate", 0.0)),
        playback_low_frame=int(record.get("playback_low_frame", 0)),
        playback_high_frame=int(record.get("playback_high_frame", 0)),
        playback_seq=_int(record.get("playback_seq", 0)),
        playback_flags=_int(record.get("playback_flags", 0)),
        item_material_type=_int(record.get("item_material_type", 0)),
        material_flags=_int(record.get("material_flags", 0)),
        weenie_class_id=_int(record.get("weenie_class_id", 0)),
    )


def radar_contact_to_record(contact: ac.RadarContact) -> dict:
    return {
        "object_id": _hex(contact.object_id),
        "shape": contact.shape,
        "radar_behavior": contact.radar_behavior,
        "flags": contact.flags,
        "relative": _floats(contact.relative),
        "color_rgba": _floats(contact.color_rgba),
        "name": contact.name,
    }


def radar_contact_from_record(record: dict) -> ac.RadarContact:
    return ac.RadarContact(
        object_id=_int(record["object_id"]),
        shape=int(record["shape"]),
        radar_behavior=int(record["radar_behavior"]),
        flags=int(record["flags"]),
        relative=tuple(float(v) for v in record["relative"]),
        color_rgba=tuple(float(v) for v in record["color_rgba"]),
        name=str(record.get("name", "")),
    )


def snapshot_to_record(snapshot: ac.Snapshot) -> dict:
    h = snapshot.header
    return {
        "frame_index": h.frame_index,
        "seq": h.seq,
        "flags": h.flags,
        "player_object_id": _hex(h.player_object_id),
        "override_count": h.override_count,
        "part_swap_count": h.part_swap_count,
        "pal_shift_count": h.pal_shift_count,
        "palette_count": h.palette_count,
        "camera": {
            "origin": _floats(h.camera.origin),
            "rotation": _floats(h.camera.rotation),
            "fov": round(float(h.camera.fov), 6),
            "mode": h.camera.mode,
            "cell_id": _hex(h.camera.cell_id),
        },
        "lighting": {
            "game_time": round(float(h.lighting.game_time), 6),
            "sun_dir": _floats(h.lighting.sun_dir),
            "sun_color": h.lighting.sun_color,
            "ambient_color": h.lighting.ambient_color,
            "flags": h.lighting.flags,
            "ambient_level": round(float(h.lighting.ambient_level), 6),
            "ambient_source_color": h.lighting.ambient_source_color,
        },
        "objects": [object_to_record(obj) for obj in snapshot.objects],
        "overrides": [
            {
                "object_id": _hex(item.object_id),
                "old_tex": _hex(item.old_tex),
                "new_tex": _hex(item.new_tex),
            }
            for item in snapshot.overrides
        ],
        "part_swaps": [
            {
                "object_id": _hex(item.object_id),
                "part_index": item.part_index,
                "gfx_did": _hex(item.gfx_did),
                "source_item_id": _hex(item.source_item_id),
                "source_material_type": item.source_material_type,
                "source_flags": item.source_flags,
            }
            for item in snapshot.part_swaps
        ],
        "pal_shifts": [
            {
                "object_id": _hex(item.object_id),
                "part_index": item.part_index,
                "palette_index": item.palette_index,
            }
            for item in snapshot.pal_shifts
        ],
        "palettes": [
            {
                "base_did": _hex(item.base_did),
                "colors": [_hex(color) for color in item.colors],
            }
            for item in snapshot.palettes
        ],
        "radar": {
            "flags": snapshot.radar.flags,
            "player_object_id": _hex(snapshot.radar.player_object_id),
            "source_count": snapshot.radar.source_count,
            "range": round(float(snapshot.radar.range), 6),
            "heading_degrees": round(float(snapshot.radar.heading_degrees), 6),
            "coordinate_east_west": round(float(snapshot.radar.coordinate_east_west), 6),
            "coordinate_north_south": round(float(snapshot.radar.coordinate_north_south), 6),
            "contacts": [
                radar_contact_to_record(contact) for contact in snapshot.radar.contacts
            ],
        },
        "weather": {
            "flags": snapshot.weather.flags,
            "day_group_index": snapshot.weather.day_group_index,
            "kind": snapshot.weather.kind,
            "weather_epoch": snapshot.weather.weather_epoch,
            "rain_intensity": round(float(snapshot.weather.rain_intensity), 6),
            "cloud_coverage": round(float(snapshot.weather.cloud_coverage), 6),
            "wind_x": round(float(snapshot.weather.wind_x), 6),
            "wind_y": round(float(snapshot.weather.wind_y), 6),
            "fog_near": round(float(snapshot.weather.fog_near), 6),
            "fog_far": round(float(snapshot.weather.fog_far), 6),
            "fog_color": snapshot.weather.fog_color,
        },
    }


def snapshot_from_record(record: dict) -> ac.Snapshot:
    camera = record["camera"]
    lighting = record["lighting"]
    objects = tuple(object_from_record(obj) for obj in record["objects"])
    header = ac.FrameHeader(
        seq=int(record["seq"]),
        object_count=len(objects),
        player_object_id=_int(record["player_object_id"]),
        flags=int(record["flags"]),
        frame_index=int(record["frame_index"]),
        override_count=int(record["override_count"]),
        part_swap_count=int(record["part_swap_count"]),
        pal_shift_count=int(record["pal_shift_count"]),
        palette_count=int(record["palette_count"]),
        camera=ac.Camera(
            tuple(float(v) for v in camera["origin"]),
            tuple(float(v) for v in camera["rotation"]),
            float(camera["fov"]),
            int(camera["mode"]),
            _int(camera["cell_id"]),
        ),
        lighting=ac.Lighting(
            float(lighting["game_time"]),
            tuple(float(v) for v in lighting["sun_dir"]),
            int(lighting["sun_color"]),
            int(lighting["ambient_color"]),
            int(lighting["flags"]),
            float(lighting["ambient_level"]),
            int(lighting["ambient_source_color"]),
        ),
    )
    control = ac.Control(
        magic=ac.MAGIC,
        version=ac.PROTOCOL_VERSION,
        active_buffer=0,
        writer_pid=0,
        max_objects=ac.MAX_OBJECTS,
        status=0,
        section_name="fixture",
    )
    overrides = tuple(
        ac.TextureOverride(
            _int(item["object_id"]), _int(item["old_tex"]), _int(item["new_tex"])
        )
        for item in record.get("overrides", [])
    )
    part_swaps = tuple(
        ac.PartSwap(
            _int(item["object_id"]), int(item["part_index"]), _int(item["gfx_did"]),
            _int(item.get("source_item_id", 0)),
            _int(item.get("source_material_type", 0)),
            _int(item.get("source_flags", 0)),
        )
        for item in record.get("part_swaps", [])
    )
    pal_shifts = tuple(
        ac.PalShift(
            _int(item["object_id"]), int(item["part_index"]), int(item["palette_index"])
        )
        for item in record.get("pal_shifts", [])
    )
    palettes = tuple(
        ac.Palette(
            _int(item["base_did"]), tuple(_int(color) for color in item.get("colors", []))
        )
        for item in record.get("palettes", [])
    )
    radar_record = record.get("radar")
    if radar_record is None:
        radar = ac.RadarFrame(0, 0, 0, 0.0, 0.0)
    else:
        radar = ac.RadarFrame(
            flags=int(radar_record["flags"]),
            player_object_id=_int(radar_record["player_object_id"]),
            source_count=int(radar_record["source_count"]),
            range=float(radar_record["range"]),
            heading_degrees=float(radar_record["heading_degrees"]),
            coordinate_east_west=float(radar_record.get("coordinate_east_west", 0.0)),
            coordinate_north_south=float(radar_record.get("coordinate_north_south", 0.0)),
            contacts=tuple(
                radar_contact_from_record(item)
                for item in radar_record.get("contacts", [])
            ),
        )
    weather_record = record.get("weather", {})
    weather = ac.Weather(
        flags=int(weather_record.get("flags", 0)),
        day_group_index=int(weather_record.get("day_group_index", 0)),
        kind=int(weather_record.get("kind", ac.AC_WEATHER_KIND_CLEAR)),
        weather_epoch=int(weather_record.get("weather_epoch", 0)),
        rain_intensity=float(weather_record.get("rain_intensity", 0.0)),
        cloud_coverage=float(weather_record.get("cloud_coverage", 0.0)),
        wind_x=float(weather_record.get("wind_x", 0.0)),
        wind_y=float(weather_record.get("wind_y", 0.0)),
        fog_near=float(weather_record.get("fog_near", 0.0)),
        fog_far=float(weather_record.get("fog_far", 0.0)),
        fog_color=int(weather_record.get("fog_color", 0)),
    )
    return ac.Snapshot(
        control, header, objects, overrides, part_swaps, pal_shifts, palettes, radar, weather
    )


def overlay_to_record(overlay: ac.OverlayFrame) -> dict:
    return {
        "seq": overlay.seq,
        "width": overlay.width,
        "height": overlay.height,
        "pitch": overlay.pitch,
        "format": overlay.format,
        "flags": overlay.flags,
        "pixels_b64": base64.b64encode(overlay.pixels).decode("ascii"),
    }


def overlay_from_record(record: dict) -> ac.OverlayFrame:
    return ac.OverlayFrame(
        int(record["seq"]),
        int(record["width"]),
        int(record["height"]),
        int(record["pitch"]),
        int(record["format"]),
        int(record["flags"]),
        base64.b64decode(record.get("pixels_b64", ""), validate=True),
    )


def marker_to_record(marker: ac.Marker) -> dict:
    return {
        "id": _hex(marker.marker_id),
        "flags": marker.flags,
        "anchor_kind": marker.anchor_kind,
        "anchor_guid": _hex(marker.anchor_guid),
        "anchor_coords": _floats(marker.anchor_coords),
        "anchor_frac": round(float(marker.anchor_frac), 6),
        "anchor_offset": _floats(marker.anchor_offset),
        "orient_kind": marker.orient_kind,
        "orient_guid": _hex(marker.orient_guid),
        "orient_coords": _floats(marker.orient_coords),
        "orient_frac": round(float(marker.orient_frac), 6),
        "visual_kind": marker.visual_kind,
        "shape": marker.shape,
        "color": _hex(marker.color),
        "color2": _hex(marker.color2),
        "scale": round(float(marker.scale), 6),
        "text": marker.text,
    }


def marker_from_record(record: dict) -> ac.Marker:
    return ac.Marker(
        marker_id=_int(record["id"]),
        flags=int(record["flags"]),
        anchor_kind=int(record["anchor_kind"]),
        anchor_guid=_int(record["anchor_guid"]),
        anchor_coords=tuple(float(v) for v in record["anchor_coords"]),
        anchor_frac=float(record["anchor_frac"]),
        anchor_offset=tuple(float(v) for v in record["anchor_offset"]),
        orient_kind=int(record["orient_kind"]),
        orient_guid=_int(record["orient_guid"]),
        orient_coords=tuple(float(v) for v in record["orient_coords"]),
        orient_frac=float(record["orient_frac"]),
        visual_kind=int(record["visual_kind"]),
        shape=int(record["shape"]),
        color=_int(record["color"]),
        color2=_int(record["color2"]),
        scale=float(record["scale"]),
        text=str(record.get("text", "")),
    )


def markers_to_record(markers: ac.MarkersFrame) -> dict:
    return {
        "seq": markers.seq,
        "markers": [marker_to_record(marker) for marker in markers.markers],
    }


def markers_from_record(record: dict) -> ac.MarkersFrame:
    return ac.MarkersFrame(
        int(record["seq"]),
        tuple(marker_from_record(marker) for marker in record.get("markers", [])),
    )


def script_events_to_record(events: ac.ScriptEventsFrame) -> dict:
    return {
        "seq": events.seq,
        "first_seq": events.first_seq,
        "events": [
            {"object_id": _hex(event.object_id), "script_id": _hex(event.script_id)}
            for event in events.events
        ],
    }


def script_events_from_record(record: dict) -> ac.ScriptEventsFrame:
    return ac.ScriptEventsFrame(
        int(record["seq"]),
        int(record["first_seq"]),
        tuple(
            ac.ScriptEvent(_int(event["object_id"]), _int(event["script_id"]))
            for event in record.get("events", [])
        ),
    )


def inventory_to_record(inventory: ac.InventoryFrame) -> dict:
    return {
        "seq": inventory.seq,
        "player_iid": _hex(inventory.player_iid),
        "flags": inventory.flags,
        "items": [
            {
                "iid": _hex(item.iid),
                "wield_loc": _hex(item.wield_loc),
                "item_type": _hex(item.item_type),
                "container_iid": _hex(item.container_iid),
            }
            for item in inventory.items
        ],
    }


def inventory_from_record(record: dict) -> ac.InventoryFrame:
    return ac.InventoryFrame(
        int(record["seq"]),
        _int(record["player_iid"]),
        int(record["flags"]),
        tuple(
            ac.InventoryItem(
                _int(item["iid"]), _int(item["wield_loc"]),
                _int(item["item_type"]), _int(item["container_iid"]),
            )
            for item in record.get("items", [])
        ),
    )


def vitals_to_record(vitals: ac.Vitals) -> dict:
    return {
        "seq": vitals.seq,
        "flags": vitals.flags,
        "player_iid": _hex(vitals.player_iid),
        "health": list(vitals.health),
        "stamina": list(vitals.stamina),
        "mana": list(vitals.mana),
    }


def vitals_from_record(record: dict) -> ac.Vitals:
    return ac.Vitals(
        int(record["seq"]),
        int(record["flags"]),
        _int(record["player_iid"]),
        tuple(int(v) for v in record["health"]),
        tuple(int(v) for v in record["stamina"]),
        tuple(int(v) for v in record["mana"]),
    )


def selection_to_record(selection: ac.Selection) -> dict:
    return {
        "seq": selection.seq,
        "flags": selection.flags,
        "selected_iid": _hex(selection.selected_iid),
        "health_fraction": round(float(selection.health_fraction), 6),
        "name": selection.name,
    }


def selection_from_record(record: dict) -> ac.Selection:
    return ac.Selection(
        int(record["seq"]),
        int(record["flags"]),
        _int(record["selected_iid"]),
        float(record["health_fraction"]),
        str(record.get("name", "")),
    )


def ui_event_to_record(event: ac.UiEvent) -> dict:
    record: dict = {"type": event.type, "flags": event.flags}
    if event.combat is not None:
        record["combat"] = {
            "other_iid": _hex(event.combat.other_iid),
            "damage_type": _hex(event.combat.damage_type),
            "amount": event.combat.amount,
            "health_fraction": round(float(event.combat.health_fraction), 6),
            "hit_part": event.combat.hit_part,
            "name": event.combat.name,
            "text": event.combat.text,
        }
    if event.appraisal is not None:
        appraisal = event.appraisal
        record["appraisal"] = {
            "iid": _hex(appraisal.iid),
            "flags": appraisal.flags,
            "item_type": _hex(appraisal.item_type),
            "value": appraisal.value,
            "encumbrance": appraisal.encumbrance,
            "workmanship": appraisal.workmanship,
            "armor_level": appraisal.armor_level,
            "damage_type": _hex(appraisal.damage_type),
            "weapon_skill": _hex(appraisal.weapon_skill),
            "weapon_damage": appraisal.weapon_damage,
            "weapon_time": appraisal.weapon_time,
            "damage_variance": round(float(appraisal.damage_variance), 6),
            "damage_mod": round(float(appraisal.damage_mod), 6),
            "weapon_offense": round(float(appraisal.weapon_offense), 6),
            "weapon_defense": round(float(appraisal.weapon_defense), 6),
            "creature_health": appraisal.creature_health,
            "creature_health_max": appraisal.creature_health_max,
            "creature_stamina": appraisal.creature_stamina,
            "creature_stamina_max": appraisal.creature_stamina_max,
            "creature_mana": appraisal.creature_mana,
            "creature_mana_max": appraisal.creature_mana_max,
            "creature_strength": appraisal.creature_strength,
            "creature_endurance": appraisal.creature_endurance,
            "creature_coordination": appraisal.creature_coordination,
            "creature_quickness": appraisal.creature_quickness,
            "creature_focus": appraisal.creature_focus,
            "creature_self": appraisal.creature_self,
            "creature_level": appraisal.creature_level,
            "armor_mods": _floats(appraisal.armor_mods),
            "name": appraisal.name,
        }
    if event.chat is not None:
        chat = event.chat
        record["chat"] = {
            "sender_iid": _hex(chat.sender_iid),
            "target_iid": _hex(chat.target_iid),
            "chat_type": chat.chat_type,
            "secret_flags": chat.secret_flags,
            "sender_name": chat.sender_name,
            "text": chat.text,
        }
    if event.vital_change is not None:
        vital_change = event.vital_change
        record["vital_change"] = {
            "vital": vital_change.vital,
            "amount": vital_change.amount,
            "name": vital_change.name,
        }
    return record


def ui_event_from_record(record: dict) -> ac.UiEvent:
    combat = None
    appraisal = None
    chat = None
    if "combat" in record:
        c = record["combat"]
        combat = ac.UiCombat(
            other_iid=_int(c["other_iid"]),
            damage_type=_int(c["damage_type"]),
            amount=int(c["amount"]),
            health_fraction=float(c["health_fraction"]),
            hit_part=int(c["hit_part"]),
            name=str(c.get("name", "")),
            text=str(c.get("text", "")),
        )
    if "appraisal" in record:
        a = record["appraisal"]
        appraisal = ac.UiAppraisal(
            iid=_int(a["iid"]),
            flags=int(a.get("flags", 0)),
            item_type=_int(a.get("item_type", 0)),
            value=int(a.get("value", 0)),
            encumbrance=int(a.get("encumbrance", 0)),
            workmanship=int(a.get("workmanship", 0)),
            armor_level=int(a.get("armor_level", 0)),
            damage_type=_int(a.get("damage_type", 0)),
            weapon_skill=_int(a.get("weapon_skill", 0)),
            weapon_damage=int(a.get("weapon_damage", 0)),
            weapon_time=int(a.get("weapon_time", 0)),
            damage_variance=float(a.get("damage_variance", 0.0)),
            damage_mod=float(a.get("damage_mod", 0.0)),
            weapon_offense=float(a.get("weapon_offense", 0.0)),
            weapon_defense=float(a.get("weapon_defense", 0.0)),
            creature_health=int(a.get("creature_health", 0)),
            creature_health_max=int(a.get("creature_health_max", 0)),
            creature_stamina=int(a.get("creature_stamina", 0)),
            creature_stamina_max=int(a.get("creature_stamina_max", 0)),
            creature_mana=int(a.get("creature_mana", 0)),
            creature_mana_max=int(a.get("creature_mana_max", 0)),
            creature_strength=int(a.get("creature_strength", 0)),
            creature_endurance=int(a.get("creature_endurance", 0)),
            creature_coordination=int(a.get("creature_coordination", 0)),
            creature_quickness=int(a.get("creature_quickness", 0)),
            creature_focus=int(a.get("creature_focus", 0)),
            creature_self=int(a.get("creature_self", 0)),
            creature_level=int(a.get("creature_level", 0)),
            armor_mods=tuple(float(v) for v in a.get("armor_mods", (0.0,) * 8)),
            name=str(a.get("name", "")),
        )
    if "chat" in record:
        c = record["chat"]
        chat = ac.UiChat(
            _int(c.get("sender_iid", 0)),
            _int(c.get("target_iid", 0)),
            int(c.get("chat_type", 0)),
            int(c.get("secret_flags", 0)),
            str(c.get("sender_name", "")),
            str(c.get("text", "")),
        )
    vital_change = None
    if "vital_change" in record:
        v = record["vital_change"]
        vital_change = ac.UiVitalChange(int(v["vital"]), int(v["amount"]), str(v.get("name", "")))
    return ac.UiEvent(int(record["type"]), int(record["flags"]),
                      combat=combat, appraisal=appraisal, chat=chat, vital_change=vital_change)


def ui_events_to_record(events: ac.UiEventsFrame) -> dict:
    return {
        "seq": events.seq,
        "first_seq": events.first_seq,
        "events": [ui_event_to_record(event) for event in events.events],
    }


def ui_events_from_record(record: dict) -> ac.UiEventsFrame:
    return ac.UiEventsFrame(
        int(record["seq"]),
        int(record["first_seq"]),
        tuple(ui_event_from_record(event) for event in record.get("events", [])),
    )


def action_bar_spell_to_record(spell: ac.ActionBarSpell) -> dict:
    return {
        "spell_id": _hex(spell.spell_id),
        "icon_id": _hex(spell.icon_id),
        "icon_power_level": spell.icon_power_level,
        "flags": spell.flags,
        "school": spell.school,
        "category": spell.category,
        "bitfield": spell.bitfield,
        "target_type": spell.target_type,
        "base_mana": spell.base_mana,
        "power": spell.power,
        "display_order": spell.display_order,
        "recovery_interval": spell.recovery_interval,
        "cooldown_duration": spell.cooldown_duration,
        "cooldown_remaining": spell.cooldown_remaining,
        "name": spell.name,
        "description": spell.description,
    }


def action_bar_spell_from_record(record: dict) -> ac.ActionBarSpell:
    return ac.ActionBarSpell(
        _int(record["spell_id"]),
        _int(record["icon_id"]),
        int(record["icon_power_level"]),
        int(record["flags"]),
        int(record["school"]),
        int(record["category"]),
        int(record["bitfield"]),
        int(record["target_type"]),
        int(record["base_mana"]),
        int(record["power"]),
        int(record["display_order"]),
        float(record["recovery_interval"]),
        float(record["cooldown_duration"]),
        float(record["cooldown_remaining"]),
        str(record["name"]),
        str(record["description"]),
    )


def action_bar_to_record(action_bar: ac.ActionBarFrame) -> dict:
    return {
        "seq": action_bar.seq,
        "flags": action_bar.flags,
        "combat_mode": action_bar.combat_mode,
        "presentation": action_bar.presentation,
        "active_tab": action_bar.active_tab,
        "source_spell_count": action_bar.source_spell_count,
        "combat": {
            "flags": action_bar.combat.flags,
            "attack_height": action_bar.combat.attack_height,
            "power_bar_mode": action_bar.combat.power_bar_mode,
            "desired_power": action_bar.combat.desired_power,
            "charge_power": action_bar.combat.charge_power,
            "requested_power": action_bar.combat.requested_power,
            "queued_power": action_bar.combat.queued_power,
        },
        "tabs": [
            {
                "first_spell": tab.first_spell,
                "copied_count": tab.copied_count,
                "source_count": tab.source_count,
                "selected_spell_id": _hex(tab.selected_spell_id),
            }
            for tab in action_bar.tabs
        ],
        "spells": [action_bar_spell_to_record(spell) for spell in action_bar.spells],
    }


def action_bar_from_record(record: dict) -> ac.ActionBarFrame:
    combat = record.get("combat", {})
    return ac.ActionBarFrame(
        int(record["seq"]),
        int(record["flags"]),
        int(record["combat_mode"]),
        int(record["presentation"]),
        int(record["active_tab"]),
        int(record["source_spell_count"]),
        tuple(
            ac.ActionBarTab(
                int(tab["first_spell"]),
                int(tab["copied_count"]),
                int(tab["source_count"]),
                _int(tab["selected_spell_id"]),
            )
            for tab in record.get("tabs", [])
        ),
        tuple(action_bar_spell_from_record(spell) for spell in record.get("spells", [])),
        ac.CombatBar(
            int(combat.get("flags", 0)),
            int(combat.get("attack_height", 0)),
            int(combat.get("power_bar_mode", 0)),
            float(combat.get("desired_power", 0.0)),
            float(combat.get("charge_power", 0.0)),
            float(combat.get("requested_power", 0.0)),
            float(combat.get("queued_power", 0.0)),
        ),
    )


def teleport_to_record(teleport: ac.Teleport) -> dict:
    return {
        "seq": teleport.seq,
        "flags": teleport.flags,
        "teleport_seq": teleport.teleport_seq,
        "dest_landblock": _hex(teleport.dest_landblock),
        "dest_cell_id": _hex(teleport.dest_cell_id),
        "held_ms": teleport.held_ms,
    }


def teleport_from_record(record: dict) -> ac.Teleport:
    return ac.Teleport(
        int(record["seq"]),
        int(record["flags"]),
        int(record["teleport_seq"]),
        _int(record["dest_landblock"]),
        _int(record["dest_cell_id"]),
        int(record["held_ms"]),
    )


def fixture_from_snapshots(
    snapshots: Iterable[ac.Snapshot],
    purpose: str = "",
    *,
    overlay: ac.OverlayFrame | None = None,
    markers: ac.MarkersFrame | None = None,
    script_events: ac.ScriptEventsFrame | None = None,
    inventory: ac.InventoryFrame | None = None,
    vitals: ac.Vitals | None = None,
    selection: ac.Selection | None = None,
    ui_events: ac.UiEventsFrame | None = None,
    action_bar: ac.ActionBarFrame | None = None,
    teleport: ac.Teleport | None = None,
) -> dict:
    frames = [snapshot_to_record(snapshot) for snapshot in snapshots]
    fixture = {
        "schema": SCHEMA,
        "schema_version": SCHEMA_VERSION,
        "protocol_version": ac.PROTOCOL_VERSION,
        "max_objects": ac.MAX_OBJECTS,
        "purpose": purpose,
        "frames": frames,
    }
    channels = {}
    if overlay is not None:
        channels["overlay"] = overlay_to_record(overlay)
    if markers is not None:
        channels["markers"] = markers_to_record(markers)
    if script_events is not None:
        channels["script_events"] = script_events_to_record(script_events)
    if inventory is not None:
        channels["inventory"] = inventory_to_record(inventory)
    if vitals is not None:
        channels["vitals"] = vitals_to_record(vitals)
    if selection is not None:
        channels["selection"] = selection_to_record(selection)
    if ui_events is not None:
        channels["ui_events"] = ui_events_to_record(ui_events)
    if action_bar is not None:
        channels["action_bar"] = action_bar_to_record(action_bar)
    if teleport is not None:
        channels["teleport"] = teleport_to_record(teleport)
    if channels:
        fixture["channels"] = channels
    return fixture


def snapshots_from_fixture(fixture: dict) -> list[ac.Snapshot]:
    if fixture.get("schema") != SCHEMA:
        raise ValueError(f"unsupported fixture schema: {fixture.get('schema')}")
    if int(fixture.get("schema_version", 0)) != SCHEMA_VERSION:
        raise ValueError(f"unsupported fixture schema_version: {fixture.get('schema_version')}")
    if int(fixture.get("protocol_version", 0)) != ac.PROTOCOL_VERSION:
        raise ValueError(
            f"fixture protocol v{fixture.get('protocol_version')} does not match v{ac.PROTOCOL_VERSION}"
        )
    return [snapshot_from_record(record) for record in fixture.get("frames", [])]


def bundle_from_fixture(fixture: dict) -> FixtureBundle:
    snapshots = tuple(snapshots_from_fixture(fixture))
    channels = fixture.get("channels", {})
    return FixtureBundle(
        snapshots,
        overlay_from_record(channels["overlay"]) if "overlay" in channels else None,
        markers_from_record(channels["markers"]) if "markers" in channels else None,
        script_events_from_record(channels["script_events"])
        if "script_events" in channels else None,
        inventory_from_record(channels["inventory"]) if "inventory" in channels else None,
        vitals_from_record(channels["vitals"]) if "vitals" in channels else None,
        selection_from_record(channels["selection"]) if "selection" in channels else None,
        ui_events_from_record(channels["ui_events"]) if "ui_events" in channels else None,
        action_bar_from_record(channels["action_bar"]) if "action_bar" in channels else None,
        teleport_from_record(channels["teleport"]) if "teleport" in channels else None,
    )


def validate_snapshots(snapshots: Iterable[ac.Snapshot], require_in_world: bool = False) -> list[str]:
    errors: list[str] = []
    previous_frame: int | None = None
    for index, snapshot in enumerate(snapshots):
        if snapshot.header.object_count != len(snapshot.objects):
            errors.append(
                f"frame {index}: header object_count {snapshot.header.object_count} "
                f"!= {len(snapshot.objects)} object records"
            )
        if snapshot.header.object_count > ac.MAX_OBJECTS:
            errors.append(
                f"frame {index}: object_count {snapshot.header.object_count} exceeds {ac.MAX_OBJECTS}"
            )
        side_counts = (
            ("override_count", snapshot.header.override_count, len(snapshot.overrides), ac.MAX_OVERRIDES),
            ("part_swap_count", snapshot.header.part_swap_count, len(snapshot.part_swaps), ac.MAX_PART_SWAPS),
            ("pal_shift_count", snapshot.header.pal_shift_count, len(snapshot.pal_shifts), ac.MAX_PAL_SHIFTS),
            ("palette_count", snapshot.header.palette_count, len(snapshot.palettes), ac.MAX_PALETTES),
        )
        for label, header_count, actual_count, maximum in side_counts:
            if header_count != actual_count:
                errors.append(
                    f"frame {index}: header {label} {header_count} != {actual_count} records"
                )
            if header_count > maximum:
                errors.append(f"frame {index}: {label} {header_count} exceeds {maximum}")
        if previous_frame is not None and snapshot.header.frame_index < previous_frame:
            errors.append(
                f"frame {index}: frame_index {snapshot.header.frame_index} "
                f"went backwards from {previous_frame}"
            )
        previous_frame = snapshot.header.frame_index

        # Per-frame invariants only: game_time is the client's per-PROCESS clock,
        # so it legitimately resets across a relog/restart -- no cross-frame
        # monotonic requirement here (the live probe checks the advance rate).
        errors.extend(
            f"frame {index}: {error}"
            for error in ac.check_lighting(snapshot.header.lighting)
        )
        errors.extend(
            f"frame {index}: {error}"
            for error in ac.check_radar(snapshot.radar)
        )
        errors.extend(
            f"frame {index}: {error}"
            for error in ac.check_weather(snapshot.weather)
        )
        if (snapshot.radar.valid and snapshot.radar.player_object_id !=
                snapshot.header.player_object_id):
            errors.append(
                f"frame {index}: radar player 0x{snapshot.radar.player_object_id:08X} "
                f"!= frame player 0x{snapshot.header.player_object_id:08X}"
            )

        ids = [obj.object_id for obj in snapshot.objects]
        if len(ids) != len(set(ids)):
            errors.append(f"frame {index}: duplicate object ids")
        if snapshot.header.player_object_id:
            player = snapshot.object_by_id(snapshot.header.player_object_id)
            if player is None:
                errors.append(
                    f"frame {index}: player 0x{snapshot.header.player_object_id:08X} "
                    "is not present"
                )
            elif not player.is_player:
                errors.append(
                    f"frame {index}: player 0x{snapshot.header.player_object_id:08X} "
                    "does not have AC_OBJ_PLAYER"
                )
        if require_in_world and not snapshot.header.in_world:
            errors.append(f"frame {index}: AC_FRAME_IN_WORLD is not set")
        for shift_index, shift in enumerate(snapshot.pal_shifts):
            if shift.palette_index >= len(snapshot.palettes):
                errors.append(
                    f"frame {index}: pal_shift {shift_index} references missing palette "
                    f"{shift.palette_index}"
                )
        for palette_index, palette in enumerate(snapshot.palettes):
            if len(palette.colors) > ac.PAL_MAX_COLORS:
                errors.append(
                    f"frame {index}: palette {palette_index} has {len(palette.colors)} colors"
                )
    return errors


def validate_bundle(bundle: FixtureBundle, require_in_world: bool = False) -> list[str]:
    errors = validate_snapshots(bundle.snapshots, require_in_world=require_in_world)
    if bundle.overlay is not None:
        overlay = bundle.overlay
        errors.extend(ac.check_overlay_dims(
            overlay.width, overlay.height, overlay.pitch, len(overlay.pixels)
        ))
    if bundle.markers is not None:
        if len(bundle.markers.markers) > ac.MAX_MARKERS:
            errors.append(f"marker count exceeds {ac.MAX_MARKERS}")
        ids = [marker.marker_id for marker in bundle.markers.markers]
        if len(ids) != len(set(ids)):
            errors.append("duplicate marker ids")
    if bundle.script_events is not None:
        events = bundle.script_events
        if len(events.events) > ac.MAX_SCRIPT_EVENTS:
            errors.append(f"script event count exceeds {ac.MAX_SCRIPT_EVENTS}")
        expected_first = (events.seq - len(events.events)) & 0xFFFFFFFF
        if events.first_seq != expected_first:
            errors.append(
                f"script first_seq {events.first_seq} != expected {expected_first}"
            )
    if bundle.inventory is not None:
        inventory = bundle.inventory
        if len(inventory.items) > ac.MAX_INVENTORY:
            errors.append(f"inventory item count exceeds {ac.MAX_INVENTORY}")
        iids = [item.iid for item in inventory.items]
        if len(iids) != len(set(iids)):
            errors.append("duplicate inventory item iids")
    if bundle.vitals is not None:
        errors.extend(ac.check_vitals(bundle.vitals))
    if bundle.selection is not None:
        errors.extend(ac.check_selection(bundle.selection))
    if bundle.ui_events is not None:
        errors.extend(ac.check_ui_events(bundle.ui_events))
    if bundle.action_bar is not None:
        errors.extend(ac.check_action_bar(bundle.action_bar))
    if bundle.teleport is not None:
        errors.extend(ac.check_teleport(bundle.teleport))
    return errors


def write_fixture(
    path: Path,
    snapshots: Iterable[ac.Snapshot],
    purpose: str = "",
    *,
    overlay: ac.OverlayFrame | None = None,
    markers: ac.MarkersFrame | None = None,
    script_events: ac.ScriptEventsFrame | None = None,
    inventory: ac.InventoryFrame | None = None,
    vitals: ac.Vitals | None = None,
    selection: ac.Selection | None = None,
    ui_events: ac.UiEventsFrame | None = None,
    action_bar: ac.ActionBarFrame | None = None,
    teleport: ac.Teleport | None = None,
) -> None:
    fixture = fixture_from_snapshots(
        snapshots,
        purpose=purpose,
        overlay=overlay,
        markers=markers,
        script_events=script_events,
        inventory=inventory,
        vitals=vitals,
        selection=selection,
        ui_events=ui_events,
        action_bar=action_bar,
        teleport=teleport,
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(fixture, indent=2, sort_keys=True) + "\n", encoding="ascii")


def read_fixture(path: Path) -> list[ac.Snapshot]:
    return snapshots_from_fixture(json.loads(path.read_text(encoding="ascii")))


def read_fixture_bundle(path: Path) -> FixtureBundle:
    return bundle_from_fixture(json.loads(path.read_text(encoding="ascii")))
