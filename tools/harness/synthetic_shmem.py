#!/usr/bin/env python3
"""Publish fixture frames into an explicit test-only AC1Bridge shared section."""
from __future__ import annotations

import argparse
import mmap
import os
import struct
import sys
import time
from pathlib import Path

try:
    from .item_examine import pack_examine
    from . import ac1_shmem as ac
    from . import fixture_io
    from .synthetic_shmem_character import (
        _initialize_character,
        _initialize_shortcuts,
        _initialize_player_options,
    )
except ImportError:  # direct script execution
    from item_examine import pack_examine
    import ac1_shmem as ac
    import fixture_io
    from synthetic_shmem_character import (
        _initialize_character,
        _initialize_shortcuts,
        _initialize_player_options,
    )


DEFAULT_SECTION = f"Local\\AC1Bridge.Harness.v{ac.PROTOCOL_VERSION}"


def _final_seq(seq: int) -> int:
    """Normalize a fixture seq to a valid published seqlock value: even and non-zero
    (odd means write-in-progress to every reader; 0 would make the in-progress
    marker even, inverting the torn-read guard)."""
    if seq and not (seq & 1):
        return seq
    return (seq | 1) + 1


def initialize_region(region, *, writer_pid: int = 1) -> None:
    region[:ac.TOTAL] = b"\0" * ac.TOTAL
    struct.pack_into(
        "<6I",
        region,
        0,
        ac.MAGIC,
        ac.PROTOCOL_VERSION,
        0,
        writer_pid,
        ac.MAX_OBJECTS,
        1 | 2 | 8,
    )
    # ADR 0017 P0 exact-schema directory and a real binary graph. This travels
    # through the same shared bytes and UE reader as a live bridge publication.
    struct.pack_into(
        "<16I", region, ac.INVENTORY_EXTENSION_OFF,
        ac.INVENTORY_EXTENSION_MAGIC, ac.INVENTORY_EXTENSION_SCHEMA,
        ac.INVENTORY_EXTENSION_SIZE, 1,
        ac.INVENTORY_SNAPSHOT_OFF - ac.INVENTORY_EXTENSION_OFF,
        ac.INVENTORY_SNAPSHOT_SIZE,
        ac.EXTERNAL_SNAPSHOT_OFF - ac.INVENTORY_EXTENSION_OFF,
        ac.EXTERNAL_SNAPSHOT_SIZE,
        ac.VENDOR_SNAPSHOT_OFF - ac.INVENTORY_EXTENSION_OFF,
        ac.VENDOR_SNAPSHOT_SIZE,
        ac.ITEM_DETAIL_SNAPSHOT_OFF - ac.INVENTORY_EXTENSION_OFF,
        ac.ITEM_DETAIL_SNAPSHOT_SIZE,
        ac.INVENTORY_MAILBOX_OFF - ac.INVENTORY_EXTENSION_OFF,
        ac.INVENTORY_MAILBOX_SIZE,
        ac.INVENTORY_RESULTS_OFF - ac.INVENTORY_EXTENSION_OFF,
        ac.INVENTORY_RESULTS_SIZE,
    )
    _initialize_character(region)
    struct.pack_into(
        "<12I", region, ac.PREWORLD_EXTENSION_OFF,
        ac.PREWORLD_EXTENSION_MAGIC, ac.PREWORLD_EXTENSION_SCHEMA,
        ac.PREWORLD_EXTENSION_SIZE, 1,
        ac.PREWORLD_SNAPSHOT_OFF - ac.PREWORLD_EXTENSION_OFF,
        ac.PREWORLD_SNAPSHOT_SIZE,
        ac.PREWORLD_MAILBOX_OFF - ac.PREWORLD_EXTENSION_OFF,
        ac.PREWORLD_MAILBOX_SIZE,
        ac.PREWORLD_RESULT_CONTROL_OFF - ac.PREWORLD_EXTENSION_OFF,
        ac.PREWORLD_RESULT_CONTROL_SIZE,
        ac.PREWORLD_RESULT_OFF - ac.PREWORLD_EXTENSION_OFF,
        ac.PREWORLD_RESULT_SIZE,
    )
    preworld_header = [
        2, 1,
        ac.AC_PREWORLD_SNAPSHOT_VALID |
        ac.AC_PREWORLD_SNAPSHOT_COMPLETE,
        1, 1, 0, 0xABCD1234, 0x56789ABC,
        1, 1 | 2 | 4 | 8 | 16, 0x50000001, 20,
        2, 1, 3, 0, 0, 0,
    ] + [0] * 6
    struct.pack_into(
        "<24I", region, ac.PREWORLD_SNAPSHOT_OFF, *preworld_header
    )
    preworld_identities = (
        (0x50000001, 15, 0, 0, 0, "+Synthetic One"),
        (0x50000002, 15, 1, 1, 0, "+Synthetic Two"),
        (0x50000003, 49, 2, 0xFFFFFFFF, 86400,
         "+Synthetic Deleted"),
    )
    for index, (gid, flags, order, slot, greyed, name) in enumerate(
            preworld_identities):
        identity_off = (
            ac.PREWORLD_SNAPSHOT_OFF + 96 +
            index * ac.PREWORLD_IDENTITY_SIZE
        )
        struct.pack_into(
            "<8I", region, identity_off,
            gid, flags, order, slot, greyed, 0, 0, 0,
        )
        _pack_inline_name(region, identity_off + 32, name, 64)
        if (flags & ac.AC_PREWORLD_IDENTITY_HAS_DISPLAY_NAME) != 0:
            _pack_inline_name(region, identity_off + 96, name, 64)
    struct.pack_into(
        "<2I", region, ac.PREWORLD_MAILBOX_OFF + 12,
        ac.PREWORLD_EXTENSION_SCHEMA, 1
    )
    struct.pack_into(
        "<4I", region, ac.PREWORLD_RESULT_CONTROL_OFF,
        0, 1, 0, 1,
    )
    struct.pack_into(
        "<16I", region, ac.PREWORLD_CREATION_OFF,
        ac.PREWORLD_CREATION_EXTENSION_MAGIC,
        ac.PREWORLD_CREATION_EXTENSION_SCHEMA,
        ac.PREWORLD_CREATION_EXTENSION_SIZE,
        1,
        ac.PREWORLD_CREATION_CATALOG_OFF -
        ac.PREWORLD_CREATION_OFF,
        ac.PREWORLD_CREATION_CATALOG_SIZE,
        ac.PREWORLD_CREATION_STATE_OFF -
        ac.PREWORLD_CREATION_OFF,
        ac.PREWORLD_CREATION_STATE_SIZE,
        ac.PREWORLD_CREATION_REQUEST_OFF -
        ac.PREWORLD_CREATION_OFF,
        ac.PREWORLD_CREATION_REQUEST_SIZE,
        ac.PREWORLD_CREATION_RESULT_OFF -
        ac.PREWORLD_CREATION_OFF,
        ac.PREWORLD_CREATION_RESULT_SIZE,
        0, 0, 0, 0,
    )
    creation_catalog_header = [
        2, 1, 1 | 2, 1,
        1, 0, 0xA1B2C3D4, 0x10203040,
        5, 1, 1, 1, 1, 0,
    ] + [0] * 18
    struct.pack_into(
        "<32I", region, ac.PREWORLD_CREATION_CATALOG_OFF,
        *creation_catalog_header,
    )
    creation_options = (
        (1, 0, 0, 0, 1, 0, 0, 0, 0, "Synthetic Start"),
        (2, 1, 1, 0, 1, 0, 0, 0, 0, "Synthetic Heritage"),
        (3, 1, 1, 1, 1, 0, 0, 0, 0, "Synthetic Gender"),
        (4, 0, 1, 0, 1, 0, 0, 0, 0, "Synthetic Template"),
        (5, 0, 1, 0, 1 | 8, 0, 0, 1, 0, "Synthetic Skill"),
    )
    for index, option in enumerate(creation_options):
        option_off = (
            ac.PREWORLD_CREATION_CATALOG_OFF +
            ac.PREWORLD_CREATION_CATALOG_HEADER_SIZE +
            index * ac.PREWORLD_CREATION_OPTION_SIZE
        )
        fields = option[:-1]
        label = option[-1].encode("ascii") + b"\0"
        struct.pack_into(
            "<7I2i3I64s", region, option_off,
            *fields, 0, 0, 0, label.ljust(64, b"\0"),
        )
    creation_state_header = [
        2, 1, 1 | 2 | 4, 1,
        1, 0, 1, 0, 0xB1C2D3E4, 0x50607080,
        330, 0, 52, 0, 0, 0,
        0x0200004E, 1, 1, 0, 0, 0, 0,
    ] + [0] * 9
    struct.pack_into(
        "<32I", region, ac.PREWORLD_CREATION_STATE_OFF,
        *creation_state_header,
    )
    proposal_off = (
        ac.PREWORLD_CREATION_STATE_OFF +
        ac.PREWORLD_CREATION_STATE_HEADER_SIZE
    )
    proposal_words = [
        1, 0, 1, 0, 1, 1, 0, 0,
        0, 0, 0, 0, 0, 0, 0xFFFFFFFF, 0xFFFFFFFF,
        0, 0, 0, 0, 0, 0,
    ]
    struct.pack_into("<22I", region, proposal_off, *proposal_words)
    struct.pack_into("<6f", region, proposal_off + 88, *([0.5] * 6))
    struct.pack_into("<6I", region, proposal_off + 112, *([55] * 6))
    struct.pack_into("<I", region, proposal_off + 136, 1)
    struct.pack_into("<I", region, proposal_off + 140, 1)
    part_swap_off = proposal_off + ac.PREWORLD_CREATION_PROPOSAL_SIZE
    struct.pack_into(
        "<6I", region, part_swap_off,
        0, 0, 0x01000001, 0, 0, 0,
    )
    player_iid = 0x50000001
    # ADR 0017 P9b2 comparison fixture. Beyond the original sword/pyreal/pack/nested, add two
    # equipped occupants the two-hander could replace (melee sword + shield), one wielded
    # non-occupant (ring, intersects nothing), and the NOT-wielded selected two-hander whose valid
    # wield mask spans the melee, shield, and two-handed slots. Tuple fields:
    #   (iid, parent_iid, parent_kind, ordinal, depth, name, wielded, valid_wield, current_wield,
    #    slot_kind, item_capacity, stack, icon_kind)
    nodes = (
        (0x80000001, player_iid, 3, 0x100000, 0, "Synthetic Sword",
         1, 0, 0x100000, 3, 0, (1, 1), "sword"),
        (0x80000002, player_iid, 1, 0, 0, "Synthetic Pyreal",
         0, 0, 0, 1, 0, (100, 25000), ""),
        (0x80000003, player_iid, 1, 1, 0, "Synthetic Pack",
         0, 0, 0, 2, 24, (1, 1), ""),
        (0x80000004, 0x80000003, 2, 0, 1, "Nested Pyreal",
         0, 0, 0, 1, 0, (100, 25000), ""),
        (0x80000005, player_iid, 3, 0x200000, 0, "Synthetic Shield",
         1, 0x200000, 0x200000, 3, 0, (1, 1), ""),
        (0x80000006, player_iid, 3, 0x40000, 0, "Synthetic Ring",
         1, 0x40000, 0x40000, 3, 0, (1, 1), ""),
        (0x80000007, player_iid, 1, 2, 0, "Synthetic Two-Hander",
         0, 0x100000 | 0x200000 | 0x2000000, 0, 1, 0, (1, 1), ""),
    )
    direct_count = sum(1 for node in nodes if node[2] == 1)      # parent_kind == PLAYER
    equipped_count = sum(1 for node in nodes if node[6])          # wielded
    recursive_count = sum(1 for node in nodes if not node[6])     # not wielded
    header = [
        2, 1, ac.INVENTORY_SNAPSHOT_SIZE, 1, 1, 0,
        1 | 2 | ac.AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN | ac.AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN,
        len(nodes), len(nodes), direct_count, equipped_count, recursive_count,
        4, 1000, 0,
        100, 48, 102, 8, 1, 0, player_iid, player_iid,
        # v102: Aluvian, blue and yellow sigils unlocked, red locked.
        1, 3,
    ] + [0] * 7
    struct.pack_into("<32I", region, ac.INVENTORY_SNAPSHOT_OFF, *header)
    for index, (iid, parent_iid, parent_kind, ordinal, depth, name, wielded,
                valid_wield, current_wield, slot_kind, item_capacity, stack,
                icon_kind) in enumerate(nodes):
        node_off = ac.INVENTORY_SNAPSHOT_OFF + 128 + index * 192
        fields = [iid, 100 + index, parent_iid, parent_kind, ordinal, depth]
        fields += [0] * 26                          # item_type .. reserved (indices 6..31)
        fields[8] = wielded                          # explicit protocol wielded flag
        fields[9] = valid_wield                       # valid wield locations (multi-slot mask)
        fields[10] = current_wield                    # currently-occupied wield location
        fields[11] = item_capacity                    # pack item capacity
        fields[13], fields[14] = stack                # stack_size, max_stack_size
        if icon_kind == "sword":
            fields[19], fields[20], fields[21] = 0x060029C7, 0x060029C3, 0x060029C4
        else:
            fields[19] = 0x060029C2
        fields[24] = 1 | 2 | 4 | 8 | 64 | 256         # metadata flags, includes known rarity
        fields[26] = 7 if icon_kind == "sword" else 0  # rare_id
        fields[27] = slot_kind
        struct.pack_into("<32I", region, node_off, *fields)
        _pack_inline_name(region, node_off + 128, name, 64)
    struct.pack_into("<3I", region, ac.EXTERNAL_SNAPSHOT_OFF, 0, 2,
                     ac.EXTERNAL_SNAPSHOT_SIZE)
    vendor_header = [
        2, 2, ac.VENDOR_SNAPSHOT_SIZE, 1, 1, 0, 1 | 2 | 4,
        3, 3, 1, 1, 1, 0x70000001, 273, 1, 0, 7848,
        0, 0, 0, 0, 1, 0, 0xFFFFFFFF, 0, 1, 1,
    ]
    struct.pack_into("<27I2f3I", region, ac.VENDOR_SNAPSHOT_OFF,
                     *vendor_header, 0.9, 1.35, 1, 0, 0)
    _pack_inline_name(region, ac.VENDOR_SNAPSHOT_OFF + 128, "Pyreal", 64)
    _pack_inline_name(region, ac.VENDOR_SNAPSHOT_OFF + 192,
                      "Synthetic Shopkeeper", 64)
    vendor_items = (
        (0x80001001, 1001, 0, 1 | 16, 0xFFFFFFFF, 0xFFFFFFFF,
         6750, 6750, "Unlimited Armature"),
        (0x70001002, 1002, 1, 2, 1, 1, 250, 250, "Recently Sold Sword"),
        (0x80000002, 101, 1, 4 | 8, 100, 100, 1, 90,
         "Synthetic Pyreal"),
    )
    for index, (iid, wcid, ordinal, flags, quantity, maximum, unit_price,
                total_price, name) in enumerate(vendor_items):
        item_off = (ac.VENDOR_SNAPSHOT_OFF + ac.VENDOR_SNAPSHOT_HEADER_SIZE +
                    index * ac.VENDOR_ITEM_SIZE)
        fields = [
            iid, wcid, ordinal, flags, quantity, maximum, unit_price,
            total_price, 273, 0x060029C2, 0, 0, 0, 1 | 64, 0, 0,
        ]
        struct.pack_into("<16I", region, item_off, *fields)
        _pack_inline_name(region, item_off + 64, name, 64)
        struct.pack_into("<I", region, item_off + 128, int(unit_price / 1.35))
    # v60 item-detail cache: seq 0 (never published), schema 2, correct byte_size. The
    # detail cache is demand-driven, so the default region carries it empty until a test
    # publishes into it with pack_item_details.
    struct.pack_into("<3I", region, ac.ITEM_DETAIL_SNAPSHOT_OFF, 0,
                     ac.AC_ITEM_DETAIL_SCHEMA, ac.ITEM_DETAIL_SNAPSHOT_SIZE)
    struct.pack_into("<I", region, ac.INVENTORY_MAILBOX_OFF + 12, 1)
    struct.pack_into("<3I", region, ac.INVENTORY_RESULTS_OFF, 0, 1,
                     ac.INVENTORY_RESULTS_SIZE)
    _initialize_shortcuts(region, player_iid)
    # ADR 0022 P1 primary descriptor only. Synthetic tests do not create the
    # independent pixel mapping unless a case explicitly needs it.
    struct.pack_into("<4I", region, ac.LEGACY_VIEW_OFF, 2, 0, 0, 0)
    struct.pack_into(
        "<16I", region,
        ac.LEGACY_VIEW_OFF + ac.LEGACY_VIEW_CONTROL_SIZE,
        2, 1, ac.AC_LEGACY_FRAME_PRODUCER_READY, 0, 1, 15,
        1024, 768, 4096, 22, 1, 1, 0, 0, 15, 0,
    )
    _initialize_player_options(region, player_iid)
    # ADR 0022 P2 ordered input/result rings start empty and bridge-ready.
    struct.pack_into(
        "<8I", region, ac.LEGACY_INPUT_OFF,
        0, 0, 0, 0, ac.AC_LEGACY_INPUT_STATUS_READY, 0,
        0x06004D68, 2,
    )
    # ADR 0023 v59 final-application cursor commit: stable default arrow.
    struct.pack_into(
        "<16I", region, ac.CURSOR_STATE_OFF,
        2, 1, 1, 0, 0, 0x06004D68, 0, 0,
        1, 1, (1 << 0) | (1 << 2) | (1 << 5), 1, 1, 0, 0, 0,
    )
    # ADR 0026 P3 independently valid retail map marker/coordinate snapshot.
    struct.pack_into(
        "<8IQdd", region, ac.MAP_PLAYER_OFF,
        2, ac.AC_MAP_PLAYER_SCHEMA, ac.MAP_PLAYER_SIZE,
        ac.AC_MAP_PLAYER_SNAPSHOT_VALID | ac.AC_MAP_PLAYER_MARKER_VALID |
        ac.AC_MAP_PLAYER_COORDINATE_QUERY_VALID,
        1, 1, player_iid, 0, 1, 1.25, -2.5,
    )
    # ADR 0034 v68 independent Squelch tail. Publish a valid empty Squelch
    # snapshot; focused Social parser tests seed the other families and rows.
    struct.pack_into(
        "<16I", region, ac.SQUELCH_SNAPSHOT_OFF,
        2, 1, ac.SQUELCH_SNAPSHOT_SIZE, 3, 1, 1, player_iid,
        1, 0, 1, 0, 0, 0, 0, 0, 0,
    )


def pack_frame(region, base: int, snapshot: ac.Snapshot,
               frame_index: int | None = None) -> None:
    header = snapshot.header
    final_seq = _final_seq(header.seq)
    struct.pack_into("<I", region, base, final_seq - 1)
    struct.pack_into(
        "<3IQ3f4ff2I4I",
        region,
        base + 4,
        len(snapshot.objects),
        header.player_object_id,
        header.flags,
        header.frame_index if frame_index is None else frame_index,
        *header.camera.origin,
        *header.camera.rotation,
        header.camera.fov,
        header.camera.mode,
        header.camera.cell_id,
        len(snapshot.overrides),
        len(snapshot.part_swaps),
        len(snapshot.pal_shifts),
        len(snapshot.palettes),
    )
    struct.pack_into(
        "<d3f3IfIfI",
        region,
        base + 80,
        header.lighting.game_time,
        *header.lighting.sun_dir,
        header.lighting.sun_color,
        header.lighting.ambient_color,
        header.lighting.flags,
        header.lighting.ambient_level,
        0,
        0.0,
        header.lighting.ambient_source_color,
    )

    for index, obj in enumerate(snapshot.objects[:ac.MAX_OBJECTS]):
        off = base + ac.FRAME_HDR + index * ac.OBJ_SIZE
        struct.pack_into(
            "<4I3f4f3fIff3I2fIffiiIIIII",
            region,
            off,
            obj.object_id,
            obj.flags,
            obj.setup_id,
            obj.cell_id,
            *obj.origin,
            *obj.rotation,
            *obj.velocity,
            obj.anim_state,
            obj.scale,
            obj.anim_speed,
            obj.action_seq,
            obj.placement_id,
            obj.aux_cmds,
            obj.side_speed,
            obj.turn_speed,
            obj.playback_anim_id,
            obj.playback_frame,
            obj.playback_framerate,
            obj.playback_low_frame,
            obj.playback_high_frame,
            obj.playback_seq,
            obj.playback_flags,
            obj.item_material_type,
            obj.material_flags,
            obj.weenie_class_id,
        )
    for index, item in enumerate(snapshot.overrides[:ac.MAX_OVERRIDES]):
        struct.pack_into(
            "<3I", region, base + ac.OVR_OFF + index * ac.OVR_SIZE,
            item.object_id, item.old_tex, item.new_tex,
        )
    for index, item in enumerate(snapshot.part_swaps[:ac.MAX_PART_SWAPS]):
        struct.pack_into(
            "<6I", region, base + ac.SWAP_OFF + index * ac.SWAP_SIZE,
            item.object_id, item.part_index, item.gfx_did,
            item.source_item_id, item.source_material_type, item.source_flags,
        )
    for index, item in enumerate(snapshot.pal_shifts[:ac.MAX_PAL_SHIFTS]):
        struct.pack_into(
            "<3I", region, base + ac.SHIFT_OFF + index * ac.SHIFT_SIZE,
            item.object_id, item.part_index, item.palette_index,
        )
    for index, palette in enumerate(snapshot.palettes[:ac.MAX_PALETTES]):
        off = base + ac.PAL_OFF + index * ac.PAL_SIZE
        colors = palette.colors[:ac.PAL_MAX_COLORS]
        struct.pack_into("<2I", region, off, palette.base_did, len(colors))
        if colors:
            struct.pack_into(f"<{len(colors)}I", region, off + 8, *colors)
    radar = snapshot.radar
    contacts = radar.contacts[:ac.MAX_RADAR_CONTACTS]
    struct.pack_into(
        "<4I4f", region, base + ac.RADAR_OFF,
        radar.flags, radar.player_object_id, len(contacts), radar.source_count,
        radar.range, radar.heading_degrees,
        radar.coordinate_east_west, radar.coordinate_north_south,
    )
    for index, contact in enumerate(contacts):
        off = base + ac.RADAR_OFF + 32 + index * ac.RADAR_CONTACT_SIZE
        raw_name = contact.name.encode("utf-8")[:ac.RADAR_NAME_MAX - 1]
        raw_name = raw_name.decode("utf-8", errors="ignore").encode("utf-8")
        raw_name += b"\0" * (ac.RADAR_NAME_MAX - len(raw_name))
        struct.pack_into(
            "<4I3f4f64s", region, off,
            contact.object_id, contact.shape, contact.radar_behavior, contact.flags,
            *contact.relative, *contact.color_rgba, raw_name,
        )
    weather = snapshot.weather
    struct.pack_into(
        "<4I6f2I", region, base + ac.WEATHER_OFF,
        weather.flags, weather.day_group_index, weather.kind, weather.weather_epoch,
        weather.rain_intensity, weather.cloud_coverage, weather.wind_x, weather.wind_y,
        weather.fog_near, weather.fog_far, weather.fog_color, 0,
    )
    # Fixture schema has no retained poses yet. Publish explicit fault ranges,
    # paired under this world seqlock, so absence never invents a complete empty hold.
    part_base = ac.ANIMATION_PARTS_OFF + ((base - ac.CONTROL_SIZE) // ac.FRAME_SIZE) * ac.ANIMATION_PART_FRAME_SIZE
    struct.pack_into("<Q6I", region, part_base,
                     header.frame_index if frame_index is None else frame_index,
                     len(snapshot.objects), 0, len(snapshot.objects), 0, 0, 0)
    for i, obj in enumerate(snapshot.objects):
        struct.pack_into("<8I", region, part_base + 32 + i * 32,
                         obj.object_id, obj.setup_id, obj.playback_anim_id, obj.playback_seq,
                         0, 0, 0, 4)
    # v93 translucency, v95 attachment and v128 nameplate sub-frames pair with this buffer by frame_index;
    # the UE reader rejects the whole frame when either header names a different frame.
    # The fixture schema carries no records for them, so publish empty paired headers.
    buffer = (base - ac.CONTROL_SIZE) // ac.FRAME_SIZE
    paired_index = header.frame_index if frame_index is None else frame_index
    struct.pack_into("<Q2I", region, ac.TRANSLUCENCY_OFF + buffer * ac.TRANSLUCENCY_FRAME_SIZE,
                     paired_index, 0, 0)
    struct.pack_into("<Q2I", region, ac.ATTACHMENTS_OFF + buffer * ac.ATTACHMENT_FRAME_SIZE,
                     paired_index, 0, 0)
    # v128 nameplate roster: a valid, empty roster paired the same way (no fixture records yet).
    struct.pack_into("<QIIIf2I", region, ac.NAMEPLATES_OFF + buffer * ac.NAMEPLATE_FRAME_SIZE,
                     paired_index, 0, ac.AC_NAMEPLATE_FRAME_VALID, 0, ac.AC_NAMEPLATE_MAX_RANGE_METERS, 0, 0)
    struct.pack_into("<I", region, base, final_seq)


def publish_frame(region, snapshot: ac.Snapshot, frame_index: int | None = None, *,
                  map_bridge_epoch: int | None = None,
                  map_player_epoch: int | None = None) -> None:
    active = struct.unpack_from("<I", region, 8)[0] & 1
    back = 1 - active
    pack_frame(region, ac.CONTROL_SIZE + back * ac.FRAME_SIZE, snapshot, frame_index=frame_index)
    struct.pack_into("<I", region, 8, back)
    actual_frame = snapshot.header.frame_index if frame_index is None else frame_index
    map_player = list(struct.unpack_from("<8IQdd", region, ac.MAP_PLAYER_OFF))
    map_seq = _final_seq((map_player[0] + 2) & 0xFFFFFFFF)
    map_player[0] = map_seq - 1
    map_player[3] = (ac.AC_MAP_PLAYER_SNAPSHOT_VALID |
                     ac.AC_MAP_PLAYER_MARKER_VALID |
                     ac.AC_MAP_PLAYER_COORDINATE_QUERY_VALID
                     if snapshot.header.in_world else 0)
    if map_bridge_epoch is not None:
        if map_bridge_epoch <= 0 or map_bridge_epoch > 0xFFFFFFFF:
            raise ValueError("map_bridge_epoch must fit a nonzero uint32")
        map_player[4] = map_bridge_epoch
        struct.pack_into("<I", region, ac.INVENTORY_EXTENSION_OFF + 12,
                         map_bridge_epoch)
    if map_player_epoch is not None:
        if map_player_epoch <= 0 or map_player_epoch > 0xFFFFFFFF:
            raise ValueError("map_player_epoch must fit a nonzero uint32")
        map_player[5] = map_player_epoch
    map_player[6] = snapshot.header.player_object_id if snapshot.header.in_world else 0
    map_player[8] = actual_frame
    if snapshot.header.in_world:
        map_player[9] = 1.25
        map_player[10] = -2.5
    else:
        map_player[9] = 0.0
        map_player[10] = 0.0
    struct.pack_into("<8IQdd", region, ac.MAP_PLAYER_OFF, *map_player)
    struct.pack_into("<I", region, ac.MAP_PLAYER_OFF, map_seq)
    preworld_header = list(struct.unpack_from(
        "<24I", region, ac.PREWORLD_SNAPSHOT_OFF
    ))
    target_mode = 4 if snapshot.header.in_world else 1
    target_availability = 0 if snapshot.header.in_world else 1 | 2 | 16
    if (preworld_header[8] != target_mode or
            preworld_header[9] != target_availability):
        next_seq = _final_seq((preworld_header[0] + 2) & 0xFFFFFFFF)
        preworld_header[0] = next_seq - 1
        preworld_header[4] = 2 if snapshot.header.in_world else 1
        preworld_header[8] = target_mode
        preworld_header[9] = target_availability
        if snapshot.header.in_world:
            preworld_header[6:8] = [0, 0]
            preworld_header[10:15] = [0, 0, 0, 0, 0]
            identity_begin = ac.PREWORLD_SNAPSHOT_OFF + 96
            identity_end = (
                identity_begin +
                ac.PREWORLD_MAX_IDENTITIES * ac.PREWORLD_IDENTITY_SIZE
            )
            region[identity_begin:identity_end] = (
                b"\0" * (identity_end - identity_begin)
            )
        struct.pack_into(
            "<24I", region, ac.PREWORLD_SNAPSHOT_OFF, *preworld_header
        )
        struct.pack_into("<I", region, ac.PREWORLD_SNAPSHOT_OFF, next_seq)
    # NOTE: do not republish the inventory snapshot with byte-identical content here.
    # An earlier version of this file did, to make the ADR 0017 P9a rebuild gate
    # observable. That was wrong: the live bridge memcmps the snapshot against the last
    # published one and returns WITHOUT publishing when nothing changed
    # (PublishInventoryV41 in bridge/src/object_walk_inventory.cpp), so an unchanged republish is
    # not an event production can produce. The gate is now measured against ApplyModel
    # invocations versus rebuilds, which is a real signal on both sides.


def pack_overlay(region, overlay: ac.OverlayFrame | None) -> None:
    if overlay is None:
        return
    errors = ac.check_overlay_dims(
        overlay.width, overlay.height, overlay.pitch, len(overlay.pixels)
    )
    if errors:
        raise ValueError("; ".join(errors))
    need = overlay.pitch * overlay.height
    final_seq = _final_seq(overlay.seq)
    struct.pack_into("<I", region, ac.OVERLAY_OFF, final_seq - 1)
    struct.pack_into(
        "<5I", region, ac.OVERLAY_OFF + 4,
        overlay.width, overlay.height, overlay.pitch, overlay.format, overlay.flags,
    )
    region[ac.OVERLAY_OFF + 32:ac.OVERLAY_OFF + 32 + need] = overlay.pixels
    struct.pack_into("<I", region, ac.OVERLAY_OFF, final_seq)


def pack_marker(region, off: int, marker: ac.Marker) -> None:
    # Byte-truncate to the 64-byte wire field, then drop any partial trailing
    # code point so the replayed text round-trips instead of decoding to U+FFFD.
    text = marker.text.encode("utf-8")[:63]
    text = text.decode("utf-8", errors="ignore").encode("utf-8")
    text += b"\0" * (64 - len(text))
    struct.pack_into(
        ac.MARKER_FMT,
        region,
        off,
        marker.marker_id,
        marker.flags,
        marker.anchor_kind,
        marker.anchor_guid,
        *marker.anchor_coords,
        marker.anchor_frac,
        *marker.anchor_offset,
        marker.orient_kind,
        marker.orient_guid,
        *marker.orient_coords,
        marker.orient_frac,
        marker.visual_kind,
        marker.shape,
        marker.color,
        marker.color2,
        marker.scale,
        text,
    )


def pack_markers(region, markers: ac.MarkersFrame | None) -> None:
    if markers is None:
        return
    items = markers.markers[:ac.MAX_MARKERS]
    final_seq = _final_seq(markers.seq)
    struct.pack_into("<I", region, ac.MARKERS_OFF, final_seq - 1)
    struct.pack_into("<I", region, ac.MARKERS_OFF + 4, len(items))
    for index, marker in enumerate(items):
        pack_marker(region, ac.MARKERS_OFF + 16 + index * ac.MARKER_SIZE, marker)
    struct.pack_into("<I", region, ac.MARKERS_OFF, final_seq)


def pack_inventory(region, inventory: ac.InventoryFrame | None) -> None:
    if inventory is None:
        return
    items = inventory.items[:ac.MAX_INVENTORY]
    final_seq = _final_seq(inventory.seq)
    struct.pack_into("<I", region, ac.INVENTORY_OFF, final_seq - 1)
    struct.pack_into("<3I", region, ac.INVENTORY_OFF + 4,
                     len(items), inventory.player_iid, inventory.flags)
    for index, item in enumerate(items):
        struct.pack_into(
            "<4I", region, ac.INVENTORY_OFF + 16 + index * ac.INV_ITEM_SIZE,
            item.iid, item.wield_loc, item.item_type, item.container_iid,
        )
    struct.pack_into("<I", region, ac.INVENTORY_OFF, final_seq)


def pack_script_events(region, events: ac.ScriptEventsFrame | None) -> None:
    if events is None:
        return
    items = events.events[-ac.MAX_SCRIPT_EVENTS:]
    first = (events.seq - len(items)) & 0xFFFFFFFF
    for offset, event in enumerate(items):
        cursor = (first + offset) & 0xFFFFFFFF
        slot = cursor % ac.MAX_SCRIPT_EVENTS
        struct.pack_into(
            "<2I",
            region,
            ac.SCRIPT_EVENTS_OFF + 16 + slot * ac.SCRIPT_EVENT_SIZE,
            event.object_id,
            event.script_id,
        )
    struct.pack_into("<I", region, ac.SCRIPT_EVENTS_OFF, events.seq)


def pack_vitals(region, vitals: ac.Vitals | None) -> None:
    if vitals is None:
        return
    final_seq = _final_seq(vitals.seq)
    struct.pack_into("<I", region, ac.VITALS_OFF, final_seq - 1)
    struct.pack_into("<3I", region, ac.VITALS_OFF + 4,
                     vitals.flags, vitals.player_iid, 0)
    struct.pack_into("<6I", region, ac.VITALS_OFF + 16,
                     vitals.health[0], vitals.health[1],
                     vitals.stamina[0], vitals.stamina[1],
                     vitals.mana[0], vitals.mana[1])
    struct.pack_into("<I", region, ac.VITALS_OFF, final_seq)


def pack_item_details(region, snapshot: "ac.ItemDetailSnapshot | None") -> None:
    """Publish the v60 item-detail cache through its seqlock (odd while writing, even when
    stable), mirroring AcBridge_PublishItemDetails. Only the header and the first `count`
    records are written; slots beyond `count` are never read, exactly as in production."""
    if snapshot is None:
        return
    off = ac.ITEM_DETAIL_SNAPSHOT_OFF
    final_seq = _final_seq(snapshot.seq)
    struct.pack_into("<I", region, off, final_seq - 1)   # odd: write in progress
    # schema .. observed_frame_hi (frame lo/hi = 0), then _reserved[6].
    struct.pack_into("<9I", region, off + 4,
                     snapshot.schema, ac.ITEM_DETAIL_SNAPSHOT_SIZE,
                     snapshot.player_epoch, snapshot.generation, snapshot.flags,
                     snapshot.declared_count, snapshot.count, 0, 0)
    struct.pack_into("<6I", region, off + 40, 0, 0, 0, 0, 0, 0)
    # Only the first `count` records are ever read; write exactly those.
    for i in range(min(snapshot.count, len(snapshot.records))):
        r = snapshot.records[i]
        base = off + 64 + i * ac.ITEM_DETAIL_RECORD_SIZE
        # Zero the whole record so stale bytes from a prior publish never leak into an
        # unwritten field (e.g. the tail of a shorter text or spell list).
        region[base:base + ac.ITEM_DETAIL_RECORD_SIZE] = b"\0" * ac.ITEM_DETAIL_RECORD_SIZE
        # Model the producer's truncation: clamp the spell list and text to their on-wire
        # bounds and set the truncation flags, deriving spell_count/text_length from what
        # was actually written. This mirrors AcBridge FillItemDetail and means an
        # over-limit fixture cannot silently overrun the 64-slot array or the 512-byte
        # text field -- the wire form is always self-consistent.
        spells_written = tuple(r.spells)[:ac.ITEM_DETAIL_MAX_SPELLS]
        # Model the producer's ASCII normalization: a non-ASCII byte becomes '?', it does
        # not raise (docs/item-detail-channel.md section 5). Encode once, then derive the
        # truncation flag and text_length from the normalized bytes.
        text_full = r.text.encode("ascii", "replace")
        text_bytes = text_full[:ac.ITEM_DETAIL_TEXT_MAX - 1]
        flags = r.flags
        if len(r.spells) > ac.ITEM_DETAIL_MAX_SPELLS:
            flags |= ac.AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED
        if len(text_full) > ac.ITEM_DETAIL_TEXT_MAX - 1:
            flags |= ac.AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED
        struct.pack_into("<16I", region, base,
                         r.iid, r.player_epoch, r.detail_generation, flags,
                         r.identity_state, r.combat_state, r.armor_state, r.magic_state,
                         r.restriction_state, r.text_state, r.error_code, len(text_bytes),
                         r.value_present_mask, len(spells_written), r.spell_capacity, 0)
        struct.pack_into(f"<{ac.ITEM_DETAIL_VALUE_COUNT}i", region,
                         base + ac.ITEM_DETAIL_OFF_VALUES, *r.values)
        region[base + ac.ITEM_DETAIL_OFF_TEXT:
                base + ac.ITEM_DETAIL_OFF_TEXT + len(text_bytes)] = text_bytes
        if spells_written:
            struct.pack_into(f"<{len(spells_written)}I", region,
                             base + ac.ITEM_DETAIL_OFF_SPELLS, *spells_written)
        struct.pack_into("<4I", region, base + ac.ITEM_DETAIL_OFF_ENCHANT_STATE,
                         r.enchant_state, r.armor_enchant_bits, r.weapon_enchant_bits,
                         r.resist_enchant_bits)
        requirements = [value for pair in r.wield_requirements for value in pair]
        struct.pack_into(ac.ITEM_DETAIL_EXTRAS_FORMAT, region, base + ac.ITEM_DETAIL_OFF_EXTRAS,
                         r.extra_present_mask, r.item_flags, r.rare_id, r.imbued_effects,
                         *requirements, r.missile_defense, r.magic_defense,
                         r.mana_conversion, r.elemental_damage, r.rating_present_mask,
                         *r.ratings, r.item_level, r.item_max_level, r.caster_damage_type, 0)
        examine_base = ac.ITEM_EXAMINE_OFF + i * ac.ITEM_EXAMINE_RECORD_SIZE
        region[examine_base:examine_base + ac.ITEM_EXAMINE_RECORD_SIZE] = pack_examine(r)
    struct.pack_into("<I", region, off, final_seq)       # even: stable


def _pack_inline_name(region, off: int, name: str, width: int) -> None:
    # Byte-truncate to width-1, drop any partial trailing code point, NUL-terminate, pad to width.
    encoded = name.encode("utf-8")[:width - 1]
    encoded = encoded.decode("utf-8", errors="ignore").encode("utf-8")
    encoded += b"\0" * (width - len(encoded))
    region[off:off + width] = encoded


def pack_selection(region, selection: ac.Selection | None) -> None:
    if selection is None:
        return
    final_seq = _final_seq(selection.seq)
    struct.pack_into("<I", region, ac.SELECTION_OFF, final_seq - 1)
    struct.pack_into("<2I", region, ac.SELECTION_OFF + 4,
                     selection.flags, selection.selected_iid)
    struct.pack_into("<f", region, ac.SELECTION_OFF + 12, selection.health_fraction)
    _pack_inline_name(region, ac.SELECTION_OFF + 16, selection.name, ac.SELECTION_NAME_MAX)
    struct.pack_into("<I", region, ac.SELECTION_OFF, final_seq)


def _pack_ui_event(region, base: int, event: ac.UiEvent) -> None:
    # Zero the whole 192-byte record so stale union bytes from a prior slot never leak.
    region[base:base + ac.UI_EVENT_SIZE] = b"\0" * ac.UI_EVENT_SIZE
    struct.pack_into("<2I", region, base, event.type, event.flags)
    if event.combat is not None:
        c = event.combat
        struct.pack_into("<IIifiI", region, base + 8,
                         c.other_iid, c.damage_type, c.amount,
                         c.health_fraction, c.hit_part, 0)
        _pack_inline_name(region, base + 32, c.name, ac.UI_NAME_MAX)
        _pack_inline_name(region, base + 72, c.text, ac.UI_COMBAT_TEXT_MAX)
    elif event.appraisal is not None:
        a = event.appraisal
        struct.pack_into(
            "<3I4i2I2i4f6I",
            region,
            base + 8,
            a.iid,
            a.flags,
            a.item_type,
            a.value,
            a.encumbrance,
            a.workmanship,
            a.armor_level,
            a.damage_type,
            a.weapon_skill,
            a.weapon_damage,
            a.weapon_time,
            a.damage_variance,
            a.damage_mod,
            a.weapon_offense,
            a.weapon_defense,
            a.creature_health,
            a.creature_health_max,
            a.creature_stamina,
            a.creature_stamina_max,
            a.creature_mana,
            a.creature_mana_max,
        )
        struct.pack_into("<6I", region, base + 192,
                         a.creature_strength, a.creature_endurance, a.creature_coordination,
                         a.creature_quickness, a.creature_focus, a.creature_self)
        struct.pack_into("<i", region, base + 216, a.creature_level)
        struct.pack_into("<8f", region, base + 92, *a.armor_mods)
        _pack_inline_name(
            region, base + 124, a.name, ac.UI_APPRAISAL_NAME_MAX
        )
    elif event.chat is not None:
        c = event.chat
        struct.pack_into("<4I", region, base + 8, c.sender_iid, c.target_iid,
                         c.chat_type, c.secret_flags)
        _pack_inline_name(region, base + 24, c.sender_name, ac.UI_CHAT_NAME_MAX)
        _pack_inline_name(region, base + 64, c.text, ac.UI_CHAT_TEXT_MAX)
    elif event.vital_change is not None:
        v = event.vital_change
        struct.pack_into("<Ii", region, base + 8, v.vital, v.amount)
        _pack_inline_name(region, base + 16, v.name, ac.UI_NAME_MAX)


def pack_teleport(region, teleport: ac.Teleport | None) -> None:
    if teleport is None:
        return
    final_seq = _final_seq(teleport.seq)
    struct.pack_into("<I", region, ac.TELEPORT_OFF, final_seq - 1)
    # 5I then a float then _reserved[1]: client_warp took the first _reserved word (layout-compatible,
    # sizeof stays 32). Packing it as an int here would round-trip every warp as 0 and quietly make the
    # transport tests blind to the field.
    struct.pack_into("<5IfI", region, ac.TELEPORT_OFF + 4,
                     teleport.flags, teleport.teleport_seq, teleport.dest_landblock,
                     teleport.dest_cell_id, teleport.held_ms, teleport.client_warp, 0)  # + _reserved[1]
    struct.pack_into("<I", region, ac.TELEPORT_OFF, final_seq)


def pack_ui_events(region, events: ac.UiEventsFrame | None) -> None:
    if events is None:
        return
    items = events.events[-ac.MAX_UI_EVENTS:]
    first = (events.seq - len(items)) & 0xFFFFFFFF
    for offset, event in enumerate(items):
        cursor = (first + offset) & 0xFFFFFFFF
        slot = cursor % ac.MAX_UI_EVENTS
        _pack_ui_event(region, ac.UI_EVENTS_OFF + 16 + slot * ac.UI_EVENT_SIZE, event)
    struct.pack_into("<I", region, ac.UI_EVENTS_OFF, events.seq)


def pack_action_bar(region, action_bar: ac.ActionBarFrame | None) -> None:
    if action_bar is None:
        return
    final_seq = _final_seq(action_bar.seq)
    region[ac.ACTION_BAR_OFF:ac.ACTION_BAR_OFF + ac.ACTION_BAR_SIZE] = (
        b"\0" * ac.ACTION_BAR_SIZE
    )
    struct.pack_into("<I", region, ac.ACTION_BAR_OFF, final_seq - 1)
    struct.pack_into(
        "<7I", region, ac.ACTION_BAR_OFF + 4,
        action_bar.flags, action_bar.combat_mode, action_bar.presentation,
        action_bar.active_tab, len(action_bar.tabs), len(action_bar.spells),
        action_bar.source_spell_count,
    )
    struct.pack_into(
        "<4I4f", region, ac.ACTION_BAR_OFF + 32,
        action_bar.combat.flags, action_bar.combat.attack_height,
        action_bar.combat.power_bar_mode, 0,
        action_bar.combat.desired_power, action_bar.combat.charge_power,
        action_bar.combat.requested_power, action_bar.combat.queued_power,
    )
    for index, tab in enumerate(action_bar.tabs[:ac.ACTION_BAR_TAB_COUNT]):
        struct.pack_into(
            "<4I", region, ac.ACTION_BAR_OFF + 64 + index * ac.ACTION_BAR_TAB_SIZE,
            tab.first_spell, tab.copied_count, tab.source_count, tab.selected_spell_id,
        )
    spells_base = ac.ACTION_BAR_OFF + 64 + ac.ACTION_BAR_TAB_COUNT * ac.ACTION_BAR_TAB_SIZE
    for index, spell in enumerate(action_bar.spells[:ac.ACTION_BAR_MAX_SPELLS]):
        off = spells_base + index * ac.ACTION_BAR_SPELL_SIZE
        struct.pack_into(
            "<8I3i3f", region, off,
            spell.spell_id, spell.icon_id, spell.icon_power_level, spell.flags, spell.school,
            spell.category, spell.bitfield, spell.target_type, spell.base_mana,
            spell.power, spell.display_order, spell.recovery_interval,
            spell.cooldown_duration, spell.cooldown_remaining,
        )
        _pack_inline_name(region, off + 56, spell.name, ac.ACTION_BAR_SPELL_NAME_MAX)
        _pack_inline_name(
            region, off + 120, spell.description, ac.ACTION_BAR_SPELL_DESC_MAX
        )
    struct.pack_into("<I", region, ac.ACTION_BAR_OFF, final_seq)


_SYNTHETIC_DETAIL_TEXT = "A finely wrought pair of studded leather boots."


def synthetic_item_details() -> "ac.ItemDetailSnapshot":
    """One appraised item for the live mirror assert. player_epoch MUST match the
    inventory extension snapshot initialize_region writes (epoch 1) or invariant 10
    drops the record on ingest, and the summary the assert gates on would read 0/0/0/0.
    All six groups KNOWN, slots 0..10 present, three spells -> the UE-side
    GetDetailSummary yields cached=1, known=1, spells=3, value_bits=0x7FF."""
    record = ac.ItemDetailRecord(
        iid=0x80000001, player_epoch=1, detail_generation=1, flags=0,
        identity_state=ac.AC_ITEM_DETAIL_KNOWN, combat_state=ac.AC_ITEM_DETAIL_KNOWN,
        armor_state=ac.AC_ITEM_DETAIL_KNOWN, magic_state=ac.AC_ITEM_DETAIL_KNOWN,
        restriction_state=ac.AC_ITEM_DETAIL_KNOWN, text_state=ac.AC_ITEM_DETAIL_KNOWN,
        error_code=0, text_length=len(_SYNTHETIC_DETAIL_TEXT),
        value_present_mask=(1 << 11) - 1, spell_count=3,
        spell_capacity=ac.ITEM_DETAIL_MAX_SPELLS,
        values=(230, 8, 313, 1400, 1400, 313, 230, 233, 54, 2, 34,
                0, 0, 0, 0, 0, 0, 0, 0, 0),
        text=_SYNTHETIC_DETAIL_TEXT,
        spells=(0x841, 0x5ce, 0x61a),
    )
    return ac.ItemDetailSnapshot(
        seq=2, schema=ac.AC_ITEM_DETAIL_SCHEMA, byte_size=ac.ITEM_DETAIL_SNAPSHOT_SIZE,
        player_epoch=1, generation=1, flags=0, declared_count=1, count=1,
        records=(record,),
    )


def synthetic_comparison_appraisals() -> "tuple[ac.UiEvent, ...]":
    """ADR 0017 P9b2: the appraisal halves for the equipped-gear comparison. The melee sword
    (occupant) and the selected two-hander carry weapon damage 12 and 20; the shield (occupant)
    carries armor. The ring is deliberately left un-appraised AND non-intersecting, so a naive
    "compare every wielded item" implementation over-counts. These publish on the DELAYED UI-event
    path because the reader baselines to the current seq on its first read, so an immediate publish
    would be discarded and HandleAppraisal would never run (the comparison would read empty)."""
    weapon_flags = ac.AC_APPRAISAL_SUCCESS | ac.AC_APPRAISAL_HAS_WEAPON
    armor_flags = (ac.AC_APPRAISAL_SUCCESS | ac.AC_APPRAISAL_HAS_ARMOR
                   | ac.AC_APPRAISAL_HAS_ARMOR_LEVEL)
    return (
        ac.UiEvent(ac.AC_UI_EVENT_APPRAISAL, 0,
                   appraisal=ac.UiAppraisal(iid=0x80000001, flags=weapon_flags, weapon_damage=12)),
        ac.UiEvent(ac.AC_UI_EVENT_APPRAISAL, 0,
                   appraisal=ac.UiAppraisal(iid=0x80000005, flags=armor_flags, armor_level=100)),
        ac.UiEvent(ac.AC_UI_EVENT_APPRAISAL, 0,
                   appraisal=ac.UiAppraisal(iid=0x80000007, flags=weapon_flags,
                                            weapon_damage=20, weapon_time=40)),
    )


def load_region(region, bundle: fixture_io.FixtureBundle, *, include_ui_events: bool = True) -> None:
    initialize_region(region, writer_pid=os.getpid())
    if bundle.snapshots:
        publish_frame(region, bundle.snapshots[0])
    pack_overlay(region, bundle.overlay)
    pack_markers(region, bundle.markers)
    pack_script_events(region, bundle.script_events)
    pack_inventory(region, bundle.inventory)
    pack_vitals(region, bundle.vitals)
    pack_selection(region, bundle.selection)
    if include_ui_events:
        pack_ui_events(region, bundle.ui_events)
    pack_action_bar(region, bundle.action_bar)
    pack_teleport(region, bundle.teleport)


# ADR 0017 P9b2: APPRAISAL joins COMBAT/CHAT in the observable tail. The consumer baselines to
# the current seq on its FIRST read, which happens only once the editor has booted (~60 s after
# the publisher starts). A one-shot event published in the first seconds is long past that
# baseline and is dropped; only events that keep cycling survive to be seen. HandleAppraisal
# merges idempotently, so re-publishing the same appraisal every cycle is safe.
_DELAYED_TAIL_TYPES = (ac.AC_UI_EVENT_COMBAT, ac.AC_UI_EVENT_CHAT, ac.AC_UI_EVENT_APPRAISAL)


def delayed_ui_event_pulse(events: ac.UiEventsFrame | None) -> tuple[ac.UiEvent, ...]:
    """Fixture records plus a UI tail that remains observable across consumer baselines."""
    if events is None:
        return ()
    return events.events + tuple(
        event for event in events.events
        if event.type in _DELAYED_TAIL_TYPES)


def delayed_ui_event_at(pulse: tuple[ac.UiEvent, ...], index: int) -> ac.UiEvent | None:
    """Return the finite pulse record, then cycle its combat/chat/appraisal tail indefinitely."""
    if index < len(pulse):
        return pulse[index]
    tail = tuple(event for event in pulse
                 if event.type in _DELAYED_TAIL_TYPES)
    if not tail:
        return None
    return tail[(index - len(pulse)) % len(tail)]


def serve(path: Path, section: str, duration: float, frame_interval: float,
          ui_events_delay: float = 0.0, ui_events_interval: float = 1.0,
          ready_event=None, stop_event=None) -> int:
    if os.name != "nt":
        print("synthetic shared-memory publishing is Windows-only")
        return 2
    bundle = fixture_io.read_fixture_bundle(path)
    errors = fixture_io.validate_bundle(bundle)
    if errors:
        raise ValueError("; ".join(errors))
    if not bundle.snapshots:
        raise ValueError("fixture has no frames")

    with mmap.mmap(-1, ac.TOTAL, tagname=section, access=mmap.ACCESS_WRITE) as region:
        load_region(region, bundle, include_ui_events=ui_events_delay <= 0.0)
        # ADR 0017 P9b1: the LIVE publisher seeds one appraised item so the mirror assert
        # proves the UE reader INGESTS the v60 detail channel end-to-end, not merely that
        # the bytes are published (the PASS gate lives in AcBridgeEditorModule.cpp). This
        # is deliberately not part of load_region: offline reader fixtures build their own
        # detail snapshots and must not inherit an unrelated seed.
        pack_item_details(region, synthetic_item_details())
        if ready_event is None:
            print(
                f"AC_SYNTHETIC_READY section={section} protocol={ac.PROTOCOL_VERSION} "
                f"bytes={ac.TOTAL}",
                flush=True,
            )
        else:
            ready_event.set()
        delayed_ui_events = (delayed_ui_event_pulse(bundle.ui_events)
                             if ui_events_delay > 0.0 else ())
        if delayed_ui_events:
            # ADR 0017 P9b2: seed the equipped/selected appraisal halves at the FRONT of the
            # delayed pulse, so they land right after the consumer baselines and before the
            # combat/chat tail cycles. Only on the delayed path (an immediate publish is dropped).
            delayed_ui_events = synthetic_comparison_appraisals() + delayed_ui_events
        ui_events_published = (ui_events_delay <= 0.0 or bundle.ui_events is None or
                               not delayed_ui_events)
        ui_events_published_count = 0
        emitted_ui_events: list[ac.UiEvent] = []
        started = time.monotonic()
        deadline = time.monotonic() + duration
        # The UE subsystem treats a frame_index that stops advancing for a few
        # seconds as a dead writer and drops the mapping, so republish with a
        # monotonically increasing index rather than the recorded values (a
        # single-frame fixture would otherwise trip the stall watchdog).
        base_index = max(snap.header.frame_index for snap in bundle.snapshots)
        index = 0
        while (time.monotonic() < deadline and
               not (stop_event is not None and stop_event.is_set())):
            elapsed = time.monotonic() - started
            if not ui_events_published and elapsed >= (
                    ui_events_delay + ui_events_published_count * ui_events_interval):
                pulse_index = ui_events_published_count
                next_event = delayed_ui_event_at(delayed_ui_events, pulse_index)
                if next_event is None:
                    # A non-combat-only pulse is finite. Stop without advancing seq or
                    # repacking old slots under shifted cursors (which would create a phantom).
                    ui_events_published = True
                else:
                    # Keep advancing the monotonic cursor with real typed combat records until
                    # shutdown. A consumer can baseline at any point in the publisher lifetime
                    # and still receive a subsequent combat event deterministically.
                    ui_events_published_count += 1
                    emitted_ui_events.append(next_event)
                    events = tuple(emitted_ui_events[-ac.MAX_UI_EVENTS:])
                    event_seq = bundle.ui_events.first_seq + ui_events_published_count
                    pack_ui_events(region, ac.UiEventsFrame(
                        event_seq, event_seq - len(events), events))
            publish_frame(
                region,
                bundle.snapshots[index % len(bundle.snapshots)],
                frame_index=base_index + index,
            )
            index += 1
            time.sleep(frame_interval)
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("fixture", type=Path, help="schema-v2 fixture to publish")
    ap.add_argument("--section", default=DEFAULT_SECTION,
                    help="explicit test-only named section")
    ap.add_argument("--duration", type=float, default=15.0,
                    help="seconds to keep the section alive")
    ap.add_argument("--frame-interval", type=float, default=1.0,
                    help="seconds between fixture frames")
    ap.add_argument("--ui-events-delay", type=float, default=0.0,
                    help="publish the UI-event ring after this delay (integration tests)")
    ap.add_argument("--ui-events-interval", type=float, default=1.0,
                    help="seconds between delayed UI-event records")
    args = ap.parse_args(argv)
    if "Harness" not in args.section:
        ap.error("--section must be an explicit Harness test section")
    if (args.duration <= 0 or args.frame_interval <= 0 or args.ui_events_delay < 0 or
            args.ui_events_interval <= 0):
        ap.error("duration/frame/UI-event interval must be positive and delay non-negative")
    try:
        return serve(args.fixture, args.section, args.duration, args.frame_interval,
                     args.ui_events_delay, args.ui_events_interval)
    except (OSError, ValueError, KeyError, TypeError) as exc:
        print(f"synthetic replay failed: {exc}")
        return 1


if __name__ == "__main__":
    sys.exit(main())
