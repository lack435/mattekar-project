"""ac1_shmem snapshot/marker/ui-event parsers and small object utilities."""
from __future__ import annotations

import os as _os
import sys as _sys
_HERE = _os.path.dirname(_os.path.abspath(__file__))
if _HERE not in _sys.path:
    _sys.path.insert(0, _HERE)

try:  # package import (tools.harness.*)
    from tools.harness.ac1_shmem_constants import *  # noqa: F401,F403
    from tools.harness.ac1_shmem_model import *  # noqa: F401,F403
except ImportError:  # pragma: no cover - flat/script import
    from ac1_shmem_constants import *  # noqa: F401,F403
    from ac1_shmem_model import *  # noqa: F401,F403


def object_low_motion(anim_state: int) -> int:
    return anim_state & 0xFFFF


def is_likely_death_or_transition(anim_state: int) -> bool:
    low = object_low_motion(anim_state)
    # Conservative filter for the training-ground observations. These are not
    # semantic protocol values; they only keep the auto-selector from choosing
    # targets already in a visible hit/death/respawn transition.
    return low in {0x0011, 0x0051, 0x0052}


def describe_object(obj: AcObject) -> dict:
    return {
        "id": f"0x{obj.object_id:08X}",
        "flags": obj.flags,
        "setup": f"0x{obj.setup_id:08X}",
        "cell": f"0x{obj.cell_id:08X}",
        "pos": [round(v, 3) for v in obj.origin],
        "anim": f"0x{obj.anim_state:08X}",
        "action_seq": obj.action_seq,
        "placement": obj.placement_id,
    }


def _parse_snapshot(control: Control, hdr: bytes, objs: bytes, ovr: bytes,
                    swap: bytes, shift: bytes, pal: bytes,
                    radar_hdr: bytes, radar_contacts: bytes, weather_blob: bytes, n: int,
                    stale: bool) -> Snapshot:
    seq, count, player, flags = struct.unpack_from("<4I", hdr, 0)
    (frame_index,) = struct.unpack_from("<Q", hdr, 16)
    cx, cy, cz = struct.unpack_from("<3f", hdr, 24)
    qw, qx, qy, qz = struct.unpack_from("<4f", hdr, 36)
    (fov,) = struct.unpack_from("<f", hdr, 52)
    (mode,) = struct.unpack_from("<I", hdr, 56)
    (camera_cell,) = struct.unpack_from("<I", hdr, 60)
    override_count, part_swap_count, pal_shift_count, palette_count = struct.unpack_from(
        "<4I", hdr, 64
    )
    (game_time,) = struct.unpack_from("<d", hdr, 80)
    sun_dir = struct.unpack_from("<3f", hdr, 88)
    sun_color, ambient_color, lflags = struct.unpack_from("<3I", hdr, 100)
    (ambient_level,) = struct.unpack_from("<f", hdr, 112)
    (ambient_source_color,) = struct.unpack_from("<I", hdr, 124)

    # Clamp the reported counts to what this snapshot actually carries so the
    # header always describes the snapshot's own tuples: a live frame exceeding
    # a MAX_* cap would otherwise capture into a fixture that fixture validation
    # then rejects (header count != record count).
    header = FrameHeader(
        seq=seq,
        object_count=n,
        player_object_id=player,
        flags=flags,
        frame_index=frame_index,
        override_count=min(override_count, MAX_OVERRIDES),
        part_swap_count=min(part_swap_count, MAX_PART_SWAPS),
        pal_shift_count=min(pal_shift_count, MAX_PAL_SHIFTS),
        palette_count=min(palette_count, MAX_PALETTES),
        camera=Camera((cx, cy, cz), (qw, qx, qy, qz), fov, mode, camera_cell),
        lighting=Lighting(game_time, sun_dir, sun_color, ambient_color, lflags,
                          ambient_level, ambient_source_color),
        stale=stale,
    )

    objects: list[AcObject] = []
    for i in range(n):
        off = i * OBJ_SIZE
        oid, oflags, setup, cell = struct.unpack_from("<4I", objs, off)
        origin = struct.unpack_from("<3f", objs, off + 16)
        rotation = struct.unpack_from("<4f", objs, off + 28)
        velocity = struct.unpack_from("<3f", objs, off + 44)
        (anim_state,) = struct.unpack_from("<I", objs, off + 56)
        (scale,) = struct.unpack_from("<f", objs, off + 60)
        (anim_speed,) = struct.unpack_from("<f", objs, off + 64)
        (action_seq,) = struct.unpack_from("<I", objs, off + 68)
        (placement_id,) = struct.unpack_from("<I", objs, off + 72)
        (aux_cmds,) = struct.unpack_from("<I", objs, off + 76)
        side_speed, turn_speed = struct.unpack_from("<2f", objs, off + 80)
        (playback_anim_id, playback_frame, playback_framerate,
         playback_low_frame, playback_high_frame, playback_seq,
         playback_flags) = struct.unpack_from("<IffiiII", objs, off + 88)
        item_material_type, material_flags, weenie_class_id = struct.unpack_from("<3I", objs, off + 116)
        objects.append(
            AcObject(
                object_id=oid,
                flags=oflags,
                setup_id=setup,
                cell_id=cell,
                origin=origin,
                rotation=rotation,
                velocity=velocity,
                anim_state=anim_state,
                scale=scale,
                anim_speed=anim_speed,
                action_seq=action_seq,
                placement_id=placement_id,
                aux_cmds=aux_cmds,
                side_speed=side_speed,
                turn_speed=turn_speed,
                playback_anim_id=playback_anim_id,
                playback_frame=playback_frame,
                playback_framerate=playback_framerate,
                playback_low_frame=playback_low_frame,
                playback_high_frame=playback_high_frame,
                playback_seq=playback_seq,
                playback_flags=playback_flags,
                item_material_type=item_material_type,
                material_flags=material_flags,
                weenie_class_id=weenie_class_id,
            )
        )

    overrides = tuple(
        TextureOverride(*struct.unpack_from("<3I", ovr, i * OVR_SIZE))
        for i in range(min(override_count, MAX_OVERRIDES))
    )
    part_swaps = tuple(
        PartSwap(*struct.unpack_from("<6I", swap, i * SWAP_SIZE))
        for i in range(min(part_swap_count, MAX_PART_SWAPS))
    )
    pal_shifts = tuple(
        PalShift(*struct.unpack_from("<3I", shift, i * SHIFT_SIZE))
        for i in range(min(pal_shift_count, MAX_PAL_SHIFTS))
    )
    palettes = []
    for i in range(min(palette_count, MAX_PALETTES)):
        off = i * PAL_SIZE
        base_did, num_colors = struct.unpack_from("<2I", pal, off)
        num_colors = min(num_colors, PAL_MAX_COLORS)
        colors = struct.unpack_from(f"<{num_colors}I", pal, off + 8) if num_colors else ()
        palettes.append(Palette(base_did, tuple(colors)))
    rflags, rplayer, rcount, rsource = struct.unpack_from("<4I", radar_hdr, 0)
    rrange, rheading, rew, rns = struct.unpack_from("<4f", radar_hdr, 16)
    contacts = []
    for i in range(min(rcount, MAX_RADAR_CONTACTS)):
        off = i * RADAR_CONTACT_SIZE
        oid, shape, behavior, cflags = struct.unpack_from("<4I", radar_contacts, off)
        relative = struct.unpack_from("<3f", radar_contacts, off + 16)
        rgba = struct.unpack_from("<4f", radar_contacts, off + 28)
        raw = radar_contacts[off + 44:off + 44 + RADAR_NAME_MAX]
        name = raw.split(b"\0", 1)[0].decode("utf-8", errors="replace")
        contacts.append(RadarContact(oid, shape, behavior, cflags, relative, rgba, name))
    radar = RadarFrame(rflags, rplayer, rsource, rrange, rheading, rew, rns,
                       tuple(contacts))
    weather_values = struct.unpack_from("<4I6f2I", weather_blob, 0)
    weather = Weather(
        flags=weather_values[0],
        day_group_index=weather_values[1],
        kind=weather_values[2],
        weather_epoch=weather_values[3],
        rain_intensity=weather_values[4],
        cloud_coverage=weather_values[5],
        wind_x=weather_values[6],
        wind_y=weather_values[7],
        fog_near=weather_values[8],
        fog_far=weather_values[9],
        fog_color=weather_values[10],
    )
    return Snapshot(
        control,
        header,
        tuple(objects),
        overrides,
        part_swaps,
        pal_shifts,
        tuple(palettes),
        radar,
        weather,
    )


def _parse_marker(blob: bytes, off: int) -> Marker:
    values = struct.unpack_from(MARKER_FMT, blob, off)
    raw_text = values[22].split(b"\0", 1)[0]
    return Marker(
        marker_id=values[0],
        flags=values[1],
        anchor_kind=values[2],
        anchor_guid=values[3],
        anchor_coords=tuple(values[4:7]),
        anchor_frac=values[7],
        anchor_offset=tuple(values[8:11]),
        orient_kind=values[11],
        orient_guid=values[12],
        orient_coords=tuple(values[13:16]),
        orient_frac=values[16],
        visual_kind=values[17],
        shape=values[18],
        color=values[19],
        color2=values[20],
        scale=values[21],
        text=raw_text.decode("utf-8", errors="replace"),
    )


def _parse_ui_event(buf, off: int) -> UiEvent:
    """Decode one AcUiEvent (UI_EVENT_SIZE bytes) from a buffer at `off`. The union is discriminated by
    `type`: COMBAT reads the AcUiCombat sub-struct (signed amount / hit_part), while APPRAISAL
    reads the structured examine result. Shared by the live reader and fixture
    round-trip so the two can never drift. `buf` may be an mmap or a bytes/bytearray."""
    etype, eflags = struct.unpack_from("<2I", buf, off)
    combat = None
    appraisal = None
    chat = None
    vital_change = None
    if etype == AC_UI_EVENT_COMBAT:
        other_iid, damage_type = struct.unpack_from("<2I", buf, off + 8)
        (amount,) = struct.unpack_from("<i", buf, off + 16)
        (health_fraction,) = struct.unpack_from("<f", buf, off + 20)
        (hit_part,) = struct.unpack_from("<i", buf, off + 24)
        name_bytes = bytes(buf[off + 32:off + 32 + UI_NAME_MAX]).split(b"\0", 1)[0]
        text_bytes = bytes(
            buf[off + 72:off + 72 + UI_COMBAT_TEXT_MAX]
        ).split(b"\0", 1)[0]
        combat = UiCombat(
            other_iid=other_iid,
            damage_type=damage_type,
            amount=amount,
            health_fraction=health_fraction,
            hit_part=hit_part,
            name=name_bytes.decode("utf-8", errors="replace"),
            text=text_bytes.decode("utf-8", errors="replace"),
        )
    elif etype == AC_UI_EVENT_APPRAISAL:
        values = struct.unpack_from("<3I4i2I2i4f6I", buf, off + 8)
        attributes = struct.unpack_from("<6I", buf, off + 192)
        (creature_level,) = struct.unpack_from("<i", buf, off + 216)
        armor_mods = struct.unpack_from("<8f", buf, off + 92)
        name_bytes = bytes(
            buf[off + 124:off + 124 + UI_APPRAISAL_NAME_MAX]
        ).split(b"\0", 1)[0]
        appraisal = UiAppraisal(
            iid=values[0],
            flags=values[1],
            item_type=values[2],
            value=values[3],
            encumbrance=values[4],
            workmanship=values[5],
            armor_level=values[6],
            damage_type=values[7],
            weapon_skill=values[8],
            weapon_damage=values[9],
            weapon_time=values[10],
            damage_variance=values[11],
            damage_mod=values[12],
            weapon_offense=values[13],
            weapon_defense=values[14],
            creature_health=values[15],
            creature_health_max=values[16],
            creature_stamina=values[17],
            creature_stamina_max=values[18],
            creature_mana=values[19],
            creature_mana_max=values[20],
            creature_strength=attributes[0],
            creature_endurance=attributes[1],
            creature_coordination=attributes[2],
            creature_quickness=attributes[3],
            creature_focus=attributes[4],
            creature_self=attributes[5],
            creature_level=creature_level,
            armor_mods=tuple(armor_mods),
            name=name_bytes.decode("utf-8", errors="replace"),
        )
    elif etype == AC_UI_EVENT_CHAT:
        sender_iid, target_iid, chat_type, secret_flags = struct.unpack_from(
            "<4I", buf, off + 8
        )
        name_off = off + 24
        text_off = name_off + UI_CHAT_NAME_MAX
        name_bytes = bytes(buf[name_off:text_off]).split(b"\0", 1)[0]
        text_bytes = bytes(buf[text_off:text_off + UI_CHAT_TEXT_MAX]).split(b"\0", 1)[0]
        chat = UiChat(
            sender_iid,
            target_iid,
            chat_type,
            secret_flags,
            name_bytes.decode("utf-8", errors="replace"),
            text_bytes.decode("utf-8", errors="replace"),
        )
    elif etype == AC_UI_EVENT_VITAL_CHANGE:
        vital, amount = struct.unpack_from("<Ii", buf, off + 8)
        name_bytes = bytes(buf[off + 16:off + 16 + UI_NAME_MAX]).split(b"\0", 1)[0]
        vital_change = UiVitalChange(vital, amount, name_bytes.decode("utf-8", errors="replace"))
    return UiEvent(etype, eflags, combat=combat, appraisal=appraisal, chat=chat,
                   vital_change=vital_change)


def stable_objects(first: Snapshot, second: Snapshot) -> Iterable[tuple[AcObject, AcObject]]:
    by_id = {obj.object_id: obj for obj in first.objects}
    for obj in second.objects:
        prev = by_id.get(obj.object_id)
        if prev is not None:
            yield prev, obj
