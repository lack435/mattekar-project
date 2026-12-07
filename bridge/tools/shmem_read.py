#!/usr/bin/env python3
"""Read the AC bridge shared-memory region and print the control block (and,
optionally, the active frame header + a few objects). Mirrors the layout in
shared/include/ac_bridge_protocol.h -- keep in sync if the contract changes.

Usage: python shmem_read.py [--objects N] [--radar N] [--action-bar N]
"""
import argparse
import ctypes
import mmap
import struct
import sys
from ctypes import wintypes
from pathlib import Path

# AC_BRIDGE_SHMEM_NAME (Global, cross-session) then the Local\ fallback the bridge
# uses when it lacks SeCreateGlobalPrivilege. Try Global first.
MAGIC = 0x42434131                    # 'AC1B'
# The protocol version (the section name embeds it) comes from stack/protocol_layout.py, the one
# Python copy of AC_BRIDGE_PROTOCOL_VERSION; the harness mirror-checks it against the header.
_STACK = str(Path(__file__).resolve().parents[2] / "stack")
if _STACK not in sys.path:
    sys.path.append(_STACK)
from protocol_layout import LAYOUT_VERSION as PROTOCOL_VERSION  # noqa: E402
from protocol_layout import ORIGINAL_VIEW_ACTOR_ROOMS_SIZE  # noqa: E402
from protocol_layout import SPELLBOOK_SIZE  # noqa: E402
# Section name is version-namespaced (".v<N>") -- must match ac_bridge_protocol.h so a stale
# section from a different protocol version is never reused (see the header comment).
NAMES = [f"Global\\AC1Bridge.State.v{PROTOCOL_VERSION}", f"Local\\AC1Bridge.State.v{PROTOCOL_VERSION}"]
MAX_OBJECTS = 8192
OBJ_SIZE = 128                        # AcObject (v96: +weenie_class_id)
MAX_OVERRIDES = 8192
OVR_SIZE = 12                         # AcTextureOverride: object_id, old_tex, new_tex
MAX_PART_SWAPS = 8192
SWAP_SIZE = 24                        # AcPartSwap: mesh swap + source item/material provenance
MAX_PAL_SHIFTS = 2048
SHIFT_SIZE = 12                       # AcPalShift: object_id, part_index, palette_index
MAX_PALETTES = 256                     # v64
PAL_MAX_COLORS = 2048
PAL_SIZE = 8 + 4 * PAL_MAX_COLORS     # AcPalette: base_did, num_colors, colors[2048]
FRAME_HDR = 128                       # AcFrameHeader (v12: +AcLighting at offset 80)
OVR_OFF = FRAME_HDR + OBJ_SIZE * MAX_OBJECTS  # overrides[] follow objects[] in each frame
SWAP_OFF = OVR_OFF + OVR_SIZE * MAX_OVERRIDES # part_swaps[] follow overrides[]
SHIFT_OFF = SWAP_OFF + SWAP_SIZE * MAX_PART_SWAPS   # pal_shifts[] follow part_swaps[]
PAL_OFF = SHIFT_OFF + SHIFT_SIZE * MAX_PAL_SHIFTS   # palettes[] follow pal_shifts[]
RADAR_OFF = PAL_OFF + PAL_SIZE * MAX_PALETTES       # AcRadarFrame follows palettes[]
MAX_RADAR_CONTACTS = 512
RADAR_NAME_MAX = 64
RADAR_CONTACT_SIZE = 108
RADAR_SIZE = 32 + RADAR_CONTACT_SIZE * MAX_RADAR_CONTACTS
WEATHER_OFF = RADAR_OFF + RADAR_SIZE
WEATHER_SIZE = 48                      # AcWeather (ADR 0015)
PARTICLE_FRAME_OFF = WEATHER_OFF + WEATHER_SIZE
MAX_PARTICLE_EVENTS = 512
MAX_PARTICLE_EMITTERS = 2048
PARTICLE_POSE_SIZE = 76
PARTICLE_RENDER_POLICY_SIZE = 20
PARTICLE_EMITTER_STATE_SIZE = 184
PARTICLE_OWNER_STATE_SIZE = 20
PARTICLE_FRAME_HEADER_SIZE = 72
PARTICLE_FRAME_SIZE = (PARTICLE_FRAME_HEADER_SIZE + PARTICLE_OWNER_STATE_SIZE * MAX_OBJECTS
                       + PARTICLE_EMITTER_STATE_SIZE * MAX_PARTICLE_EMITTERS)
PARTICLE_EVENT_SIZE = 160
PARTICLE_EVENTS_HEADER_SIZE = 32
PARTICLE_EVENTS_SIZE = PARTICLE_EVENTS_HEADER_SIZE + PARTICLE_EVENT_SIZE * MAX_PARTICLE_EVENTS
MAX_PARTICLE_VISUALS = 32768
MAX_PARTICLE_SLOTS = 4096
PARTICLE_VISUAL_STATE_SIZE = 72
PARTICLE_VISUAL_RANGE_SIZE = 28
PARTICLE_VISUAL_FRAME_HEADER_SIZE = 24
PARTICLE_VISUAL_FRAME_OFF = PARTICLE_FRAME_OFF + PARTICLE_FRAME_SIZE
PARTICLE_VISUAL_FRAME_SIZE = (PARTICLE_VISUAL_FRAME_HEADER_SIZE
                              + PARTICLE_VISUAL_RANGE_SIZE * MAX_PARTICLE_EMITTERS
                              + PARTICLE_VISUAL_STATE_SIZE * MAX_PARTICLE_VISUALS)
PARTICLE_CELL_FRAME_OFF = PARTICLE_VISUAL_FRAME_OFF + PARTICLE_VISUAL_FRAME_SIZE
MAX_PARTICLE_CELLS = 8192
PARTICLE_CELL_STATE_SIZE = 8
PARTICLE_CELL_FRAME_HEADER_SIZE = 16
PARTICLE_CELL_FRAME_SIZE = PARTICLE_CELL_FRAME_HEADER_SIZE + PARTICLE_CELL_STATE_SIZE * MAX_PARTICLE_CELLS
SKY_OFF = PARTICLE_CELL_FRAME_OFF + PARTICLE_CELL_FRAME_SIZE  # AcSky appended in v94 (#1437)
MAX_CELESTIAL_BODIES = 8
CELESTIAL_BODY_SIZE = 16                    # AcCelestialBody: gfx_id + heading + arc_angle + transparent
SKY_SIZE = 16 + CELESTIAL_BODY_SIZE * MAX_CELESTIAL_BODIES  # AcSky header(16) + bodies[8]
FRAME_SIZE = SKY_OFF + SKY_SIZE
CONTROL_SIZE = 32
CHAT_COMMAND_MAX = 2048                     # AC_CHAT_COMMAND_MAX, incl NUL (v110; was 256)
INPUT_CHAT_COMMAND_OFF = 80                 # AcInput.chat_command
INPUT_SIZE = 104 + CHAT_COMMAND_MAX         # AcInput 2152 (v110: chat_command widened; v54: logoff)
INPUT_OFF = CONTROL_SIZE + 2 * FRAME_SIZE   # AcInput is appended after the buffers
DEBUG_SIZE = 96                             # AcDebugControl (v13), appended after input
DEBUG_OFF = INPUT_OFF + INPUT_SIZE
OVERLAY_MAX_W = 1920
OVERLAY_MAX_H = 1080
OVERLAY_MAX_BYTES = OVERLAY_MAX_W * OVERLAY_MAX_H * 4
OVERLAY_SIZE = 32 + OVERLAY_MAX_BYTES       # AcOverlay header + BGRA pixels
OVERLAY_OFF = DEBUG_OFF + DEBUG_SIZE
MAX_MARKERS = 256
MARKER_SIZE = 152
MARKERS_SIZE = 16 + MARKER_SIZE * MAX_MARKERS
MARKERS_OFF = OVERLAY_OFF + OVERLAY_SIZE
MAX_SCRIPT_EVENTS = 256
SCRIPT_EVENT_SIZE = 8
SCRIPT_EVENTS_SIZE = 16 + SCRIPT_EVENT_SIZE * MAX_SCRIPT_EVENTS
SCRIPT_EVENTS_OFF = MARKERS_OFF + MARKERS_SIZE
MAX_INVENTORY = 256
INV_ITEM_SIZE = 16                          # AcInventoryItem: iid, wield_loc, item_type, container_iid
INVENTORY_SIZE = 16 + INV_ITEM_SIZE * MAX_INVENTORY
INVENTORY_OFF = SCRIPT_EVENTS_OFF + SCRIPT_EVENTS_SIZE  # AcInventory appended in v22
VITALS_SIZE = 16 + 3 * 8                    # AcVitals: 16-byte header + 3 x AcVitalPair(current,max)
VITALS_OFF = INVENTORY_OFF + INVENTORY_SIZE  # AcVitals appended in v23
TELEPORT_SIZE = 32                          # AcTeleport: seq, flags, teleport_seq, dest_landblock,
                                            #             dest_cell_id, held_ms, client_warp, _reserved[1]
TELEPORT_OFF = VITALS_OFF + VITALS_SIZE      # AcTeleport appended in v27 (ADR 0012)
SELECTION_NAME_MAX = 64
SELECTION_SIZE = 16 + SELECTION_NAME_MAX     # AcSelection: 16-byte header + name[64]
SELECTION_OFF = TELEPORT_OFF + TELEPORT_SIZE  # AcSelection appended in v28 (ADR 0013)
MAX_UI_EVENTS = 256
UI_NAME_MAX = 40
UI_COMBAT_TEXT_MAX = 2048                    # v109: was 120
UI_APPRAISAL_NAME_MAX = 64
UI_APPRAISAL_SIZE = 2100                     # AcUiAppraisal: structured examine result
UI_CHAT_NAME_MAX = 40
UI_CHAT_TEXT_MAX = 2048                      # v109: was 128
UI_SYSTEM_TEXT_MAX = 2048                    # v105 AcUiSystemText text (v109: was 176)
UI_EVENT_SIZE = 2120                         # AcUiEvent: type, flags, 2112-byte discriminated union (v109)
UI_EVENTS_SIZE = 16 + UI_EVENT_SIZE * MAX_UI_EVENTS
UI_EVENTS_OFF = SELECTION_OFF + SELECTION_SIZE  # AcUiEvents appended in v28 (ADR 0013)
ACTION_BAR_TAB_COUNT = 8
ACTION_BAR_MAX_SPELLS = 256
ACTION_BAR_SPELL_NAME_MAX = 64
ACTION_BAR_SPELL_DESC_MAX = 192
ACTION_BAR_TAB_SIZE = 16
ACTION_BAR_SPELL_SIZE = 312
ACTION_BAR_COMBAT_SIZE = 32
ACTION_BAR_SIZE = (64 + ACTION_BAR_TAB_SIZE * ACTION_BAR_TAB_COUNT
                   + ACTION_BAR_SPELL_SIZE * ACTION_BAR_MAX_SPELLS)
ACTION_BAR_OFF = UI_EVENTS_OFF + UI_EVENTS_SIZE  # AcActionBar appended in v33
INVENTORY_EXTENSION_HEADER_SIZE = 64
INVENTORY_EXTENSION_MAGIC = 0x49373141
INVENTORY_EXTENSION_SCHEMA = 1
INVENTORY_NODE_SIZE = 192
INVENTORY_MAX_NODES = 2304
INVENTORY_SNAPSHOT_SIZE = 128 + INVENTORY_NODE_SIZE * INVENTORY_MAX_NODES
EXTERNAL_MAX_NODES = 4096
EXTERNAL_SNAPSHOT_HEADER_SIZE = 192
EXTERNAL_SNAPSHOT_SIZE = EXTERNAL_SNAPSHOT_HEADER_SIZE + INVENTORY_NODE_SIZE * EXTERNAL_MAX_NODES
VENDOR_ITEM_SIZE = 132
VENDOR_MAX_ITEMS = 4096
VENDOR_SNAPSHOT_HEADER_SIZE = 256
VENDOR_SNAPSHOT_SIZE = VENDOR_SNAPSHOT_HEADER_SIZE + VENDOR_ITEM_SIZE * VENDOR_MAX_ITEMS
ITEM_DETAIL_RECORD_SIZE = 1024
ITEM_DETAIL_MAX = 256
ITEM_DETAIL_SNAPSHOT_SIZE = 64 + ITEM_DETAIL_RECORD_SIZE * ITEM_DETAIL_MAX
# v60 interior layout (docs/item-detail-channel.md). The record size is unchanged
# from schema 1, so these offsets are the only thing that can catch a mismatch.
ITEM_DETAIL_VALUE_COUNT = 20
ITEM_DETAIL_MAX_SPELLS = 64
ITEM_DETAIL_TEXT_MAX = 512
ITEM_DETAIL_OFF_VALUE_PRESENT_MASK = 48
ITEM_DETAIL_OFF_VALUES = 64
ITEM_DETAIL_OFF_TEXT = 144
ITEM_DETAIL_OFF_SPELLS = 656
# ADR 0046 P3-14c: named out of the former _reserved[28] (no protocol bump).
ITEM_DETAIL_OFF_ENCHANT_STATE = 912
# v107 (#1915): the former _reserved[24] -- extra_present_mask, item_flags, i32 rare_id,
# imbued_effects, 3 x {kind_and_skill, i32 difficulty}, 4 floats (missile/magic defense, mana
# conversion, elemental damage), u16 rating mask, 14 x i16 ratings, u16 item level / max level /
# caster damage type, u32 reserved.
ITEM_DETAIL_OFF_EXTRAS = 928
ITEM_DETAIL_EXTRAS_FORMAT = "<IIiIIiIiIi4fH14h3HI"
# AcItemDetailExtraPresent / AcItemDetailItemFlag / AcItemDetailRating (v107, #1915).
AC_ITEM_DETAIL_EXTRA_RARE_ID = 1 << 0
AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS = 1 << 1
AC_ITEM_DETAIL_EXTRA_REQUIREMENT_2 = 1 << 2
AC_ITEM_DETAIL_EXTRA_REQUIREMENT_3 = 1 << 3
AC_ITEM_DETAIL_EXTRA_REQUIREMENT_4 = 1 << 4
AC_ITEM_DETAIL_EXTRA_MISSILE_DEFENSE = 1 << 5
AC_ITEM_DETAIL_EXTRA_MAGIC_DEFENSE = 1 << 6
AC_ITEM_DETAIL_EXTRA_MANA_CONVERSION = 1 << 7
AC_ITEM_DETAIL_EXTRA_ELEMENTAL_DAMAGE = 1 << 8
AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL = 1 << 9
AC_ITEM_DETAIL_EXTRA_CASTER_DAMAGE_TYPE = 1 << 10
AC_ITEM_DETAIL_EXTRA_BONDED = 1 << 11
AC_ITEM_DETAIL_EXTRA_ATTUNED = 1 << 12
AC_ITEM_DETAIL_EXTRA_READ = 1 << 31
AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD = 1 << 0
AC_ITEM_DETAIL_ITEM_RETAINED = 1 << 1
AC_ITEM_DETAIL_ITEM_DYEABLE = 1 << 2
AC_ITEM_DETAIL_ITEM_IVORYABLE = 1 << 3
AC_ITEM_DETAIL_ITEM_UNENCHANTABLE = 1 << 4
AC_ITEM_DETAIL_ITEM_RARE_TIMER = 1 << 5
AC_ITEM_DETAIL_ITEM_BONDED_SHIFT = 16
AC_ITEM_DETAIL_ITEM_ATTUNED_SHIFT = 24
AC_ITEM_DETAIL_RATING_DAMAGE = 0
AC_ITEM_DETAIL_RATING_DAMAGE_RESIST = 1
AC_ITEM_DETAIL_RATING_CRIT = 2
AC_ITEM_DETAIL_RATING_CRIT_RESIST = 3
AC_ITEM_DETAIL_RATING_CRIT_DAMAGE = 4
AC_ITEM_DETAIL_RATING_CRIT_DAMAGE_RESIST = 5
AC_ITEM_DETAIL_RATING_HEAL_BOOST = 6
AC_ITEM_DETAIL_RATING_NETHER_RESIST = 7
AC_ITEM_DETAIL_RATING_LIFE_RESIST = 8
AC_ITEM_DETAIL_RATING_VITALITY = 9
AC_ITEM_DETAIL_RATING_PK_DAMAGE = 10
AC_ITEM_DETAIL_RATING_PK_DAMAGE_RESIST = 11
AC_ITEM_DETAIL_RATING_OVERPOWER = 12
AC_ITEM_DETAIL_RATING_OVERPOWER_REDUCTION = 13
ITEM_DETAIL_OFF_ARMOR_ENCHANT_BITS = 916
ITEM_DETAIL_OFF_WEAPON_ENCHANT_BITS = 920
ITEM_DETAIL_OFF_RESIST_ENCHANT_BITS = 924
VENDOR_TRANSACTION_LINE_SIZE = 16
INVENTORY_MAILBOX_SIZE = 256 + VENDOR_TRANSACTION_LINE_SIZE * VENDOR_MAX_ITEMS
INVENTORY_RESULT_SIZE = 256
INVENTORY_RESULT_MAX = 64
INVENTORY_RESULTS_SIZE = 64 + INVENTORY_RESULT_SIZE * INVENTORY_RESULT_MAX
INVENTORY_EXTENSION_SIZE = 2114560
INVENTORY_EXTENSION_OFF = ACTION_BAR_OFF + ACTION_BAR_SIZE
INVENTORY_SNAPSHOT_OFF = INVENTORY_EXTENSION_OFF + INVENTORY_EXTENSION_HEADER_SIZE
EXTERNAL_SNAPSHOT_OFF = INVENTORY_SNAPSHOT_OFF + INVENTORY_SNAPSHOT_SIZE
VENDOR_SNAPSHOT_OFF = EXTERNAL_SNAPSHOT_OFF + EXTERNAL_SNAPSHOT_SIZE
ITEM_DETAIL_SNAPSHOT_OFF = VENDOR_SNAPSHOT_OFF + VENDOR_SNAPSHOT_SIZE
INVENTORY_MAILBOX_OFF = ITEM_DETAIL_SNAPSHOT_OFF + ITEM_DETAIL_SNAPSHOT_SIZE
INVENTORY_RESULTS_OFF = INVENTORY_MAILBOX_OFF + INVENTORY_MAILBOX_SIZE
CHARACTER_SNAPSHOT_HEADER_SIZE = 96
CHARACTER_STAT_RECORD_SIZE = 48
CHARACTER_SKILL_RECORD_SIZE = 56
CHARACTER_AUGMENTATION_RECORD_SIZE = 12
CHARACTER_PRIMARY_COUNT = 6
CHARACTER_VITAL_COUNT = 3
CHARACTER_MAX_SKILLS = 64
CHARACTER_MAX_AUGMENTATIONS = 128
CHARACTER_SNAPSHOT_SIZE = 5648
CHARACTER_MAILBOX_SIZE = 80
CHARACTER_RESULT_CONTROL_SIZE = 32
CHARACTER_RESULT_SIZE = 96
CHARACTER_EXTENSION_SIZE = 5856
CHARACTER_EXTENSION_OFF = INVENTORY_EXTENSION_OFF + INVENTORY_EXTENSION_SIZE
CHARACTER_SNAPSHOT_OFF = CHARACTER_EXTENSION_OFF
CHARACTER_MAILBOX_OFF = CHARACTER_SNAPSHOT_OFF + CHARACTER_SNAPSHOT_SIZE
CHARACTER_RESULT_CONTROL_OFF = CHARACTER_MAILBOX_OFF + CHARACTER_MAILBOX_SIZE
CHARACTER_RESULT_OFF = CHARACTER_RESULT_CONTROL_OFF + CHARACTER_RESULT_CONTROL_SIZE
PREWORLD_EXTENSION_HEADER_SIZE = 48
PREWORLD_EXTENSION_MAGIC = 0x30575041
PREWORLD_EXTENSION_SCHEMA = 3
PREWORLD_IDENTITY_SIZE = 160
PREWORLD_MAX_IDENTITIES = 32
PREWORLD_SNAPSHOT_SIZE = 5216
PREWORLD_MAILBOX_SIZE = 64
PREWORLD_RESULT_CONTROL_SIZE = 32
PREWORLD_RESULT_SIZE = 64
PREWORLD_CREATION_EXTENSION_SIZE = 533960
PREWORLD_EXTENSION_SIZE = 539464
PREWORLD_EXTENSION_OFF = CHARACTER_EXTENSION_OFF + CHARACTER_EXTENSION_SIZE
PREWORLD_SNAPSHOT_OFF = PREWORLD_EXTENSION_OFF + PREWORLD_EXTENSION_HEADER_SIZE
PREWORLD_MAILBOX_OFF = PREWORLD_SNAPSHOT_OFF + PREWORLD_SNAPSHOT_SIZE
PREWORLD_RESULT_CONTROL_OFF = PREWORLD_MAILBOX_OFF + PREWORLD_MAILBOX_SIZE
PREWORLD_RESULT_OFF = PREWORLD_RESULT_CONTROL_OFF + PREWORLD_RESULT_CONTROL_SIZE
PREWORLD_CREATION_OFF = PREWORLD_RESULT_OFF + PREWORLD_RESULT_SIZE
PREWORLD_CREATION_EXTENSION_MAGIC = 0x31435041
PREWORLD_CREATION_EXTENSION_SCHEMA = 1
PREWORLD_CREATION_EXTENSION_HEADER_SIZE = 64
PREWORLD_CREATION_CATALOG_HEADER_SIZE = 128
PREWORLD_CREATION_OPTION_SIZE = 112
PREWORLD_CREATION_MAX_OPTIONS = 4096
PREWORLD_CREATION_CATALOG_SIZE = 458880
PREWORLD_CREATION_PROPOSAL_SIZE = 748
PREWORLD_CREATION_STATE_HEADER_SIZE = 128
PREWORLD_CREATION_STATE_SIZE = 74156
PREWORLD_CREATION_REQUEST_SIZE = 764
PREWORLD_CREATION_RESULT_SIZE = 96
PREWORLD_CREATION_CATALOG_OFF = (
    PREWORLD_CREATION_OFF + PREWORLD_CREATION_EXTENSION_HEADER_SIZE)
PREWORLD_CREATION_STATE_OFF = (
    PREWORLD_CREATION_CATALOG_OFF + PREWORLD_CREATION_CATALOG_SIZE)
PREWORLD_CREATION_REQUEST_OFF = (
    PREWORLD_CREATION_STATE_OFF + PREWORLD_CREATION_STATE_SIZE)
PREWORLD_CREATION_RESULT_OFF = (
    PREWORLD_CREATION_REQUEST_OFF + PREWORLD_CREATION_REQUEST_SIZE)
PREWORLD_DELETION_REQUEST_SIZE = 80
PREWORLD_DELETION_REQUEST_OFF = (
    PREWORLD_CREATION_OFF + PREWORLD_CREATION_EXTENSION_SIZE)
ITEM_SHORTCUT_SLOT_COUNT = 18
ITEM_SHORTCUT_SLOT_SIZE = 32
ITEM_SHORTCUT_SNAPSHOT_SIZE = 640
ITEM_SHORTCUT_MAILBOX_SIZE = 80
ITEM_SHORTCUT_RESULT_CONTROL_SIZE = 32
ITEM_SHORTCUT_RESULT_SIZE = 64
ITEM_SHORTCUT_EXTENSION_SIZE = 816
ITEM_SHORTCUT_EXTENSION_OFF = PREWORLD_EXTENSION_OFF + PREWORLD_EXTENSION_SIZE
ITEM_SHORTCUT_SNAPSHOT_OFF = ITEM_SHORTCUT_EXTENSION_OFF
ITEM_SHORTCUT_MAILBOX_OFF = ITEM_SHORTCUT_SNAPSHOT_OFF + ITEM_SHORTCUT_SNAPSHOT_SIZE
ITEM_SHORTCUT_RESULT_CONTROL_OFF = ITEM_SHORTCUT_MAILBOX_OFF + ITEM_SHORTCUT_MAILBOX_SIZE
ITEM_SHORTCUT_RESULT_OFF = ITEM_SHORTCUT_RESULT_CONTROL_OFF + ITEM_SHORTCUT_RESULT_CONTROL_SIZE
LEGACY_VIEW_CONTROL_SIZE = 16
LEGACY_FRAME_DESCRIPTOR_SIZE = 64
LEGACY_VIEW_SIZE = LEGACY_VIEW_CONTROL_SIZE + LEGACY_FRAME_DESCRIPTOR_SIZE
LEGACY_VIEW_OFF = ITEM_SHORTCUT_EXTENSION_OFF + ITEM_SHORTCUT_EXTENSION_SIZE
PLAYER_OPTION_SNAPSHOT_SIZE = 80
PLAYER_OPTION_MAILBOX_SIZE = 80
PLAYER_OPTION_RESULT_CONTROL_SIZE = 32
PLAYER_OPTION_RESULT_SIZE = 96
PLAYER_OPTION_EXTENSION_SIZE = 288
PLAYER_OPTION_EXTENSION_OFF = LEGACY_VIEW_OFF + LEGACY_VIEW_SIZE
PLAYER_OPTION_SNAPSHOT_OFF = PLAYER_OPTION_EXTENSION_OFF
PLAYER_OPTION_MAILBOX_OFF = PLAYER_OPTION_SNAPSHOT_OFF + PLAYER_OPTION_SNAPSHOT_SIZE
PLAYER_OPTION_RESULT_CONTROL_OFF = PLAYER_OPTION_MAILBOX_OFF + PLAYER_OPTION_MAILBOX_SIZE
PLAYER_OPTION_RESULT_OFF = PLAYER_OPTION_RESULT_CONTROL_OFF + PLAYER_OPTION_RESULT_CONTROL_SIZE
LEGACY_INPUT_CAPACITY = 64
LEGACY_INPUT_EVENT_SIZE = 128
LEGACY_INPUT_RESULT_SIZE = 32
LEGACY_INPUT_SIZE = (32 + LEGACY_INPUT_CAPACITY * LEGACY_INPUT_EVENT_SIZE
                     + LEGACY_INPUT_CAPACITY * LEGACY_INPUT_RESULT_SIZE)
LEGACY_INPUT_OFF = PLAYER_OPTION_EXTENSION_OFF + PLAYER_OPTION_EXTENSION_SIZE
CURSOR_STATE_SIZE = 64
CURSOR_STATE_OFF = LEGACY_INPUT_OFF + LEGACY_INPUT_SIZE
# v60, ADR 0017 P9b1: bridge-owned echo for AcInput::use_seq. Bridge writes, readers
# read; the UE input writer never touches it.
USE_SEQ_STATUS_SIZE = 32
USE_SEQ_STATUS_OFF = CURSOR_STATE_OFF + CURSOR_STATE_SIZE
# v61, ADR 0025 P2 audio: sound-event ring + request/control, tail-appended.
SOUND_EVENT_SIZE = 56
MAX_SOUND_EVENTS = 256
SOUND_EVENTS_SIZE = 24 + SOUND_EVENT_SIZE * MAX_SOUND_EVENTS  # header(24) + events[256]
SOUND_EVENTS_OFF = USE_SEQ_STATUS_OFF + USE_SEQ_STATUS_SIZE
AUDIO_REQUEST_SIZE = 16
AUDIO_REQUEST_OFF = SOUND_EVENTS_OFF + SOUND_EVENTS_SIZE
AUDIO_CONTROL_SIZE = 32
AUDIO_CONTROL_OFF = AUDIO_REQUEST_OFF + AUDIO_REQUEST_SIZE
MAP_PLAYER_SIZE = 56
MAP_PLAYER_OFF = AUDIO_CONTROL_OFF + AUDIO_CONTROL_SIZE
SOCIAL_MEMBER_SIZE = 112
SOCIAL_SNAPSHOT_SIZE = 1200
SOCIAL_MAILBOX_SIZE = 144
SOCIAL_RESULT_CONTROL_SIZE = 32
SOCIAL_RESULT_SIZE = 96
ALLEGIANCE_MEMBER_SIZE = 168
ALLEGIANCE_SNAPSHOT_SIZE = 6088
FRIEND_ENTRY_SIZE = 72
FRIENDS_SNAPSHOT_SIZE = 7264
SQUELCH_ENTRY_SIZE = 68
SQUELCH_SNAPSHOT_SIZE = 6864
SOCIAL_EXTENSION_SIZE = (SOCIAL_SNAPSHOT_SIZE + SOCIAL_MAILBOX_SIZE +
                         SOCIAL_RESULT_CONTROL_SIZE + SOCIAL_RESULT_SIZE +
                         ALLEGIANCE_SNAPSHOT_SIZE + FRIENDS_SNAPSHOT_SIZE +
                         SQUELCH_SNAPSHOT_SIZE)
SOCIAL_EXTENSION_OFF = MAP_PLAYER_OFF + MAP_PLAYER_SIZE
ALLEGIANCE_SNAPSHOT_OFF = (SOCIAL_EXTENSION_OFF + SOCIAL_SNAPSHOT_SIZE +
                           SOCIAL_MAILBOX_SIZE + SOCIAL_RESULT_CONTROL_SIZE +
                            SOCIAL_RESULT_SIZE)
FRIENDS_SNAPSHOT_OFF = ALLEGIANCE_SNAPSHOT_OFF + ALLEGIANCE_SNAPSHOT_SIZE
SQUELCH_SNAPSHOT_OFF = FRIENDS_SNAPSHOT_OFF + FRIENDS_SNAPSHOT_SIZE
MAGIC_SNAPSHOT_SIZE = 1425472
MAGIC_EXTENSION_OFF = SOCIAL_EXTENSION_OFF + SOCIAL_EXTENSION_SIZE
JOURNAL_SNAPSHOT_SIZE = 95264
JOURNAL_EXTENSION_OFF = MAGIC_EXTENSION_OFF + MAGIC_SNAPSHOT_SIZE
TITLE_SNAPSHOT_SIZE = 4160
TITLE_MAILBOX_SIZE = 80
TITLE_EXTENSION_SIZE = TITLE_SNAPSHOT_SIZE + TITLE_MAILBOX_SIZE
TITLE_EXTENSION_OFF = JOURNAL_EXTENSION_OFF + JOURNAL_SNAPSHOT_SIZE
TITLE_SNAPSHOT_OFF = TITLE_EXTENSION_OFF
TITLE_MAILBOX_OFF = TITLE_SNAPSHOT_OFF + TITLE_SNAPSHOT_SIZE
CONTRACT_ACTION_STATE_SIZE = 32
CONTRACT_ACTION_MAILBOX_SIZE = 80
CONTRACT_ACTION_EXTENSION_SIZE = CONTRACT_ACTION_STATE_SIZE + CONTRACT_ACTION_MAILBOX_SIZE
CONTRACT_ACTION_EXTENSION_OFF = TITLE_EXTENSION_OFF + TITLE_EXTENSION_SIZE
CONTRACT_ACTION_STATE_OFF = CONTRACT_ACTION_EXTENSION_OFF
CONTRACT_ACTION_MAILBOX_OFF = CONTRACT_ACTION_STATE_OFF + CONTRACT_ACTION_STATE_SIZE
HOUSING_PAYMENT_SIZE = 144
HOUSING_MAX_PAYMENTS = 8
HOUSING_SNAPSHOT_SIZE = 2400
HOUSING_EXTENSION_OFF = CONTRACT_ACTION_EXTENSION_OFF + CONTRACT_ACTION_EXTENSION_SIZE
HOUSING_PROFILE_SIZE = 2464  # v111: + owner_name[64] (2400 before)
HOUSING_PROFILE_OWNER_NAME_REL = 2400  # v111 (#2086): AcHousingProfileSnapshot.owner_name
HOUSING_OWNER_NAME_MAX = 64  # AC_HOUSING_OWNER_NAME_MAX, incl NUL
HOUSING_PROFILE_OFF = HOUSING_EXTENSION_OFF + HOUSING_SNAPSHOT_SIZE
HOUSING_ACTION_MAILBOX_SIZE = 256
HOUSING_ACTION_MAILBOX_OFF = HOUSING_PROFILE_OFF + HOUSING_PROFILE_SIZE
HOUSING_ACTION_RESULT_SIZE = 128
HOUSING_ACTION_RESULT_OFF = HOUSING_ACTION_MAILBOX_OFF + HOUSING_ACTION_MAILBOX_SIZE
HOUSING_ACCESS_SIZE = 4672
HOUSING_ACCESS_OFF = HOUSING_ACTION_RESULT_OFF + HOUSING_ACTION_RESULT_SIZE
HOUSING_MANAGEMENT_MAILBOX_SIZE = 256
HOUSING_MANAGEMENT_MAILBOX_OFF = HOUSING_ACCESS_OFF + HOUSING_ACCESS_SIZE
HOUSING_MANAGEMENT_RESULT_SIZE = 128
HOUSING_MANAGEMENT_RESULT_OFF = (HOUSING_MANAGEMENT_MAILBOX_OFF +
                                 HOUSING_MANAGEMENT_MAILBOX_SIZE)
HOUSING_EXTENSION_SIZE = (HOUSING_SNAPSHOT_SIZE + HOUSING_PROFILE_SIZE +
                          HOUSING_ACTION_MAILBOX_SIZE + HOUSING_ACTION_RESULT_SIZE +
                          HOUSING_ACCESS_SIZE + HOUSING_MANAGEMENT_MAILBOX_SIZE +
                          HOUSING_MANAGEMENT_RESULT_SIZE)
LINK_STATUS_SIZE = 64
LINK_STATUS_OFF = HOUSING_EXTENSION_OFF + HOUSING_EXTENSION_SIZE
CRAFTING_SESSION_SIZE = 64
CRAFTING_SESSION_OFF = LINK_STATUS_OFF + LINK_STATUS_SIZE
CRAFTING_OPERATION_SIZE = 1744
CRAFTING_OPERATION_OFF = CRAFTING_SESSION_OFF + CRAFTING_SESSION_SIZE
CRAFTING_CONFIRMATION_SIZE = 640
CRAFTING_CONFIRMATION_OFF = CRAFTING_OPERATION_OFF + CRAFTING_OPERATION_SIZE
PARTICLE_EVENTS_OFF = CRAFTING_CONFIRMATION_OFF + CRAFTING_CONFIRMATION_SIZE
# AcActionExtension (v90, ADR 0043): MCP-owned in-world action mailbox appended at
# the tail. This reader never touches it, but TOTAL must span the whole section so
# the mapped view size matches the writer and the mcp/ac_mcp_server.py cross-check.
ACTION_EXTENSION_SIZE = 64 + CHAT_COMMAND_MAX + 260 + 4 + 32 + 64  # 2472 (v110; 680 before)
ACTION_EXTENSION_OFF = PARTICLE_EVENTS_OFF + PARTICLE_EVENTS_SIZE
ANIMATION_MAX_PARTS = 128
ANIMATION_MAX_POSES = 4096
ANIMATION_PART_POSE_SIZE = 32
ANIMATION_PART_RANGE_SIZE = 32
ANIMATION_PART_FRAME_SIZE = 32 + MAX_OBJECTS * ANIMATION_PART_RANGE_SIZE + ANIMATION_MAX_POSES * ANIMATION_PART_POSE_SIZE
ANIMATION_PARTS_OFF = ACTION_EXTENSION_OFF + ACTION_EXTENSION_SIZE
# v93 part translucency frames (AcTranslucencyFrame x2), appended after the part poses.
TRANSLUCENCY_MAX_OBJECTS = 256
TRANSLUCENCY_RECORD_SIZE = 20
TRANSLUCENCY_FRAME_SIZE = 16 + TRANSLUCENCY_MAX_OBJECTS * TRANSLUCENCY_RECORD_SIZE
TRANSLUCENCY_OFF = ANIMATION_PARTS_OFF + 2 * ANIMATION_PART_FRAME_SIZE
TRANSLUCENCY_FRAMES_END = TRANSLUCENCY_OFF + 2 * TRANSLUCENCY_FRAME_SIZE
# v95 child attachment frames (AcAttachmentFrame x2), appended after the translucency
# frames: parent/child object ids, parent part index, wield location and the child's
# part-relative Frame (quat w,x,y,z + origin), one record per child of a placed parent.
ATTACHMENT_MAX_RECORDS = 256
ATTACHMENT_RECORD_SIZE = 44
ATTACHMENT_FRAME_SIZE = 16 + ATTACHMENT_MAX_RECORDS * ATTACHMENT_RECORD_SIZE
ATTACHMENTS_OFF = TRANSLUCENCY_FRAMES_END
# v97 selection indicator (AcSelectionIndicator), appended after the attachment frames:
# seq, flags, target_iid, color_rgba[4], sphere_center[3], sphere_radius, _reserved.
SELECTION_INDICATOR_SIZE = 48
SELECTION_INDICATOR_OFF = ATTACHMENTS_OFF + 2 * ATTACHMENT_FRAME_SIZE
AC_SELECTION_INDICATOR_VALID = 1 << 0
AC_SELECTION_INDICATOR_DISPLAY_ON = 1 << 1
AC_SELECTION_INDICATOR_HAS_TARGET = 1 << 2
# v98 background appraisal (ADR 0046 P3-14b), appended after the selection indicator:
# AcAppraisalRequest (iid, seq, _reserved[2]; UE-written) then the seqlocked AcAppraisalAck
# (seq, bridge_epoch, request_seq, iid, result, _reserved[3]; bridge-written).
APPRAISAL_REQUEST_SIZE = 16
APPRAISAL_REQUEST_OFF = SELECTION_INDICATOR_OFF + SELECTION_INDICATOR_SIZE
APPRAISAL_ACK_SIZE = 32
APPRAISAL_ACK_OFF = APPRAISAL_REQUEST_OFF + APPRAISAL_REQUEST_SIZE
# v107 (#1926): AcCharacterBuffSplit (1,528 bytes, seqlocked) after the ack.
BUFF_SPLIT_OFF = APPRAISAL_ACK_OFF + APPRAISAL_ACK_SIZE
BUFF_SPLIT_SIZE = 1528
# v112 (#2191): the UE-written, seqlocked AcSpellFavoriteRequest then the bridge-written,
# seqlocked AcSpellFavoriteAck after the buff split.
SPELL_FAVORITE_REQUEST_SIZE = 32
SPELL_FAVORITE_REQUEST_OFF = BUFF_SPLIT_OFF + BUFF_SPLIT_SIZE
SPELL_FAVORITE_ACK_SIZE = 48
SPELL_FAVORITE_ACK_OFF = SPELL_FAVORITE_REQUEST_OFF + SPELL_FAVORITE_REQUEST_SIZE
# v115 (#2199): the UE-written atomic {iid, seq} AcWorldNameRequest then the bridge-written,
# seqlocked AcWorldNameAck after the spell-favorite ack.
WORLD_NAME_REQUEST_SIZE = 16
WORLD_NAME_REQUEST_OFF = SPELL_FAVORITE_ACK_OFF + SPELL_FAVORITE_ACK_SIZE
WORLD_NAME_ACK_SIZE = 96
WORLD_NAME_ACK_OFF = WORLD_NAME_REQUEST_OFF + WORLD_NAME_REQUEST_SIZE
ITEM_EXAMINE_OFF = WORLD_NAME_ACK_OFF + WORLD_NAME_ACK_SIZE
ITEM_EXAMINE_RECORD_SIZE = 1544
ITEM_EXAMINE_SIZE = ITEM_EXAMINE_RECORD_SIZE * 256
# v128 (#2340): the nameplate roster, AcNameplateFrame x2 (32-byte header + 64 x 80-byte entries),
# one per world buffer, paired by frame_index.
NAMEPLATE_MAX_ENTRIES = 64
NAMEPLATE_ENTRY_SIZE = 80
NAMEPLATE_FRAME_SIZE = 32 + NAMEPLATE_MAX_ENTRIES * NAMEPLATE_ENTRY_SIZE
NAMEPLATES_OFF = ITEM_EXAMINE_OFF + ITEM_EXAMINE_SIZE
# v134 (#2345 S2): the play-script-type ring, a 16-byte header + 128 x 16-byte
# {object_id, script_type, f32 speed, client_ms} events, after the nameplate roster.
MAX_SCRIPT_TYPE_EVENTS = 128
SCRIPT_TYPE_EVENT_SIZE = 16
SCRIPT_TYPE_EVENTS_SIZE = 16 + SCRIPT_TYPE_EVENT_SIZE * MAX_SCRIPT_TYPE_EVENTS
SCRIPT_TYPE_EVENTS_OFF = NAMEPLATES_OFF + 2 * NAMEPLATE_FRAME_SIZE
# v135 (#2679): the active item cooldowns, a 16-byte header {seq, flags, player_iid, count} +
# 32 x 16-byte {cooldown_id, f32 duration, f32 remaining, _reserved}, after the script-type ring.
ITEM_COOLDOWN_MAX = 32
ITEM_COOLDOWN_SIZE = 16
ITEM_COOLDOWNS_SIZE = 16 + ITEM_COOLDOWN_SIZE * ITEM_COOLDOWN_MAX
ITEM_COOLDOWNS_OFF = SCRIPT_TYPE_EVENTS_OFF + SCRIPT_TYPE_EVENTS_SIZE
# v136 (#2836): AcClientDisplayRequest {seq, width, height, _reserved}, UE's viewport size, after the cooldowns.
CLIENT_DISPLAY_SIZE = 16
CLIENT_DISPLAY_OFF = ITEM_COOLDOWNS_OFF + ITEM_COOLDOWNS_SIZE
# v138 (#2902): AcServerDialogTransport, the server's popups + yes/no questions and UE's answer, after the display request.
SERVER_DIALOG_SIZE = 32 + 4 * (32 + 512) + 32
SERVER_DIALOG_OFF = CLIENT_DISPLAY_OFF + CLIENT_DISPLAY_SIZE
# v139 (#2903): AcBarberExtension, the barber session and UE's request, after the server dialogs.
BARBER_SIZE = 128
BARBER_OFF = SERVER_DIALOG_OFF + SERVER_DIALOG_SIZE
# v142 (#2892 P3): AcRetailCameraOverride, UE's retail camera request and the bridge's status, after the barber.
RETAIL_CAMERA_SIZE = 64
RETAIL_CAMERA_OFF = BARBER_OFF + BARBER_SIZE
# v144 (#3019): AcTradeExtension, the secure trade session and UE's request, after the retail camera override.
TRADE_SIZE = 49344
TRADE_OFF = RETAIL_CAMERA_OFF + RETAIL_CAMERA_SIZE
# v146 (#3209): AcSpellEndowmentExtension, a wielded caster's spell on the spell bar and UE's request, after trade.
SPELL_ENDOWMENT_SIZE = 392
SPELL_ENDOWMENT_OFF = TRADE_OFF + TRADE_SIZE
# v147 (#3225): AcMiniGameExtension, the chess board session and UE's request, after the spell-bar endowment.
MINIGAME_SIZE = 256
MINIGAME_OFF = SPELL_ENDOWMENT_OFF + SPELL_ENDOWMENT_SIZE
# v151 (#3449): AcPlayerMoveTo, the player's move-to and how the last one ended, after the chess board.
PLAYER_MOVE_TO_SIZE = 64
PLAYER_MOVE_TO_OFF = MINIGAME_OFF + MINIGAME_SIZE
AC_PLAYER_MOVE_TO_SCHEMA = 1
AC_PLAYER_MOVE_TO_STALL_MS = 3000
AC_PLAYER_MOVE_TO_VALID = 1 << 0
AC_PLAYER_MOVE_TO_ACTIVE = 1 << 1
PLAYER_MOVE_TO_ENDS = {0: "none", 1: "ended", 2: "blocked", 3: "replaced"}
# v152 (#3490): AcWorldNameArt, the world-name answer's icon, 8 words.
WORLD_NAME_ART_SIZE = 32
WORLD_NAME_ART_OFF = PLAYER_MOVE_TO_OFF + PLAYER_MOVE_TO_SIZE
# v154 (#3698): AcRetailActionTransport, UE's ring of retail input actions: 8 header words, 16 x 4-word entries.
RETAIL_ACTION_RING = 16
RETAIL_ACTIONS_SIZE = 32 + 16 * RETAIL_ACTION_RING
RETAIL_ACTIONS_OFF = WORLD_NAME_ART_OFF + WORLD_NAME_ART_SIZE
# v157 (#3832): AcItemUseTail, one 880-byte AcItemUseRecord per item-detail slot (AC_ITEM_DETAIL_MAX).
ITEM_USE_RECORD_SIZE = 880
ITEM_USE_OFF = RETAIL_ACTIONS_OFF + RETAIL_ACTIONS_SIZE
ITEM_USE_SIZE = ITEM_USE_RECORD_SIZE * 256
# v159 (#3987): AcBookExtension, the book being read (a 256-byte header, 100 x 2128-byte pages) and UE's
# 32-byte request, after the item-use tail.
BOOK_PAGE_SIZE = 2128
BOOK_SESSION_SIZE = 256 + BOOK_PAGE_SIZE * 100
BOOK_SIZE = BOOK_SESSION_SIZE + 32
BOOK_OFF = ITEM_USE_OFF + ITEM_USE_SIZE
# v160 (#3987): AcBookText, a page edit's text (text_length, 3 reserved words, text[2048]), after the book.
BOOK_TEXT_OFF = BOOK_OFF + BOOK_SIZE
BOOK_TEXT_SIZE = 16 + 2048
# v161 (#4010): AcItemInscriptionTail (256 x {iid, player_epoch, detail_generation, flags, scribe_name[64]})
# beside the detail records, then AcInscriptionTransport {publish_seq, bridge_epoch, iid, text_length,
# text[512], answered_seq, result, refusal, answered_iid}, UE's inscription for an item.
ITEM_INSCRIPTION_RECORD_SIZE = 80
ITEM_INSCRIPTION_OFF = BOOK_TEXT_OFF + BOOK_TEXT_SIZE
ITEM_INSCRIPTION_SIZE = ITEM_INSCRIPTION_RECORD_SIZE * 256
INSCRIPTION_OFF = ITEM_INSCRIPTION_OFF + ITEM_INSCRIPTION_SIZE
INSCRIPTION_SIZE = 544
# v164 (#4641): AcItemLinesTail (256 x 328-byte AcItemLinesRecord) beside the detail records: the rest of retail's
# examine lines (ammunition, range, a weapon's elemental bonus, salvage count, cloak, activation requirements, the
# allowed wielder and activator).
ITEM_LINES_RECORD_SIZE = 328
ITEM_LINES_OFF = INSCRIPTION_OFF + INSCRIPTION_SIZE
ITEM_LINES_SIZE = ITEM_LINES_RECORD_SIZE * 256
ORIGINAL_VIEW_SKY_OFF = ITEM_LINES_OFF + ITEM_LINES_SIZE
ORIGINAL_VIEW_SKY_SIZE = 2 * 24
ORIGINAL_VIEW_ENTITIES_OFF = ORIGINAL_VIEW_SKY_OFF + ORIGINAL_VIEW_SKY_SIZE
ORIGINAL_VIEW_ENTITIES_SIZE = 2 * (24 + 76 * 4096 + 8 * 4096 + 8 + 8 * 512 + 16)
ORIGINAL_VIEW_SKY_PARTICLES_OFF = ORIGINAL_VIEW_ENTITIES_OFF + ORIGINAL_VIEW_ENTITIES_SIZE
ORIGINAL_VIEW_SKY_PARTICLES_SIZE = 2 * (16 + 88 * 64)
ORIGINAL_VIEW_ACTOR_ROOMS_OFF = ORIGINAL_VIEW_SKY_PARTICLES_OFF + ORIGINAL_VIEW_SKY_PARTICLES_SIZE
ORIGINAL_VIEW_LANDSCAPE_RADIUS_OFF = ORIGINAL_VIEW_ACTOR_ROOMS_OFF + ORIGINAL_VIEW_ACTOR_ROOMS_SIZE
RETAIL_UI_OFF = ORIGINAL_VIEW_LANDSCAPE_RADIUS_OFF + 4
RETAIL_UI_SIZE = (16 + 2 * 64 + 32 * 16) + 32
SELECTION_USE_OFF = RETAIL_UI_OFF + RETAIL_UI_SIZE
SELECTION_USE_SIZE = 16
SPELLBOOK_OFF = SELECTION_USE_OFF + SELECTION_USE_SIZE + 4  # preserve v184 alignment
SELECTION_MANA_OFF = SPELLBOOK_OFF + SPELLBOOK_SIZE  # v186 AcSelectionMana
SELECTION_MANA_SIZE = 16
RETAIL_CHAT_HISTORY_OFF = SELECTION_MANA_OFF + SELECTION_MANA_SIZE
RETAIL_CHAT_HISTORY_SIZE = 4 + 24 + 5 * (4 + 8 * 10000)
RETAIL_CHAT_FILTERS_OFF = RETAIL_CHAT_HISTORY_OFF + RETAIL_CHAT_HISTORY_SIZE
RETAIL_CHAT_FILTERS_SIZE = 16 + 5 * 8
RETAIL_SPELL_FORMULA_SEED_OFF = RETAIL_CHAT_FILTERS_OFF + RETAIL_CHAT_FILTERS_SIZE
RETAIL_SPELL_FORMULA_SEED_SIZE = 16
RETAIL_UI_DISPLAY_OFF = RETAIL_SPELL_FORMULA_SEED_OFF + RETAIL_SPELL_FORMULA_SEED_SIZE
RETAIL_UI_DISPLAY_SIZE = 28 * 16
TOTAL = RETAIL_UI_DISPLAY_OFF + RETAIL_UI_DISPLAY_SIZE

AC_APPRAISAL_SUCCESS = 1 << 0
AC_APPRAISAL_HAS_NAME = 1 << 1
AC_APPRAISAL_HAS_ITEM_TYPE = 1 << 2
AC_APPRAISAL_HAS_VALUE = 1 << 3
AC_APPRAISAL_HAS_ENCUMBRANCE = 1 << 4
AC_APPRAISAL_HAS_WORKMANSHIP = 1 << 5
AC_APPRAISAL_HAS_ARMOR_LEVEL = 1 << 6
AC_APPRAISAL_HAS_ARMOR = 1 << 7
AC_APPRAISAL_HAS_WEAPON = 1 << 8
AC_APPRAISAL_HAS_CREATURE = 1 << 9
AC_APPRAISAL_HAS_WEAPON_DEFENSE = 1 << 10
AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES = 1 << 11
AC_APPRAISAL_HAS_LEVEL = 1 << 12
AC_APPRAISAL_HAS_EXAMINE_TEXT = 1 << 13
AC_APPRAISAL_EXAMINE_TRUNCATED = 1 << 14


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--objects", type=int, default=0, help="print up to N objects from the active frame")
    ap.add_argument("--overrides", type=int, default=0, help="print up to N texture overrides from the active frame")
    ap.add_argument("--swaps", type=int, default=0, help="print up to N part swaps from the active frame")
    ap.add_argument("--palettes", type=int, default=0, help="print up to N palette shifts from the active frame")
    ap.add_argument("--radar", type=int, default=0, help="print the radar frame and up to N contacts")
    ap.add_argument("--weather", action="store_true", help="print the client-authored weather snapshot")
    ap.add_argument("--inventory", type=int, default=0, help="print up to N player inventory items")
    ap.add_argument("--vitals", action="store_true", help="print the player vitals channel")
    ap.add_argument("--selection", action="store_true", help="print the target-selection channel")
    ap.add_argument("--ui-events", type=int, default=0,
                    help="print up to N most-recent semantic UI events")
    ap.add_argument("--action-bar", type=int, default=0,
                    help="print the action-bar header and up to N ordered spells")
    ap.add_argument("--item-shortcuts", action="store_true",
                    help="print the client-authored retail item shortcuts")
    ap.add_argument("--sky", action="store_true",
                    help="print the client-authored celestial (sun/moons) snapshot")
    args = ap.parse_args()

    # Open EXISTING-only. mmap(-1, tagname=...) would *create* the section if the
    # bridge isn't running, and access=ACCESS_READ creates it PAGE_READONLY -- which
    # then starves the writer (its MapViewOfFile(FILE_MAP_ALL_ACCESS) gets denied
    # on the pre-existing read-only object). Probe with OpenFileMapping first.
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenFileMappingW.restype = wintypes.HANDLE
    k32.OpenFileMappingW.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR)
    k32.CloseHandle.argtypes = (wintypes.HANDLE,)
    h, name = None, None
    for n in NAMES:
        h = k32.OpenFileMappingW(0x0004, False, n)  # FILE_MAP_READ
        if h:
            name = n
            break
    if not h:
        sys.exit(f"shared memory {NAMES} not found (is the bridge injected and a character in-world?)")
    # Hold the probe handle open across the mmap so the section can't be destroyed
    # and recreated read-only in between (which would re-starve the writer).
    try:
        mm = mmap.mmap(-1, TOTAL, tagname=name, access=mmap.ACCESS_READ)
    except OSError as e:
        sys.exit(f"could not open shared memory '{name}': {e}\n(is the bridge injected?)")
    finally:
        k32.CloseHandle(h)

    magic, version, active, pid, maxobj, status = struct.unpack_from("<6I", mm, 0)
    print(f"control: magic={'AC1B' if magic == MAGIC else hex(magic)} version={version} "
          f"active_buffer={active} writer_pid={pid} max_objects={maxobj} status={status}")
    if magic != MAGIC:
        print("  (magic mismatch -- bridge not initialized yet?)")
        return 1
    if version != PROTOCOL_VERSION or maxobj != MAX_OBJECTS:
        print(f"  WARNING: contract drift (this reader expects version={PROTOCOL_VERSION}, "
              f"max_objects={MAX_OBJECTS}); offsets below may be wrong")

    base = CONTROL_SIZE + (active & 1) * FRAME_SIZE
    seq, count, player, flags = struct.unpack_from("<4I", mm, base)
    (frame_index,) = struct.unpack_from("<Q", mm, base + 16)
    (override_count,) = struct.unpack_from("<I", mm, base + 64)  # AcFrameHeader.override_count
    (part_swap_count,) = struct.unpack_from("<I", mm, base + 68)  # AcFrameHeader.part_swap_count
    (pal_shift_count,) = struct.unpack_from("<I", mm, base + 72)  # AcFrameHeader.pal_shift_count
    (palette_count,) = struct.unpack_from("<I", mm, base + 76)    # AcFrameHeader.palette_count
    print(f"active frame: seq={seq} object_count={count} player=0x{player:08X} "
          f"flags={flags} frame_index={frame_index} override_count={override_count} "
          f"part_swap_count={part_swap_count} pal_shift_count={pal_shift_count} "
          f"palette_count={palette_count}")

    # AcCamera at header offset 24: origin(3f) @24, rotation(4f) @36, fov @52, mode @56, cell @60
    cx, cy, cz = struct.unpack_from("<3f", mm, base + 24)
    qw, qx, qy, qz = struct.unpack_from("<4f", mm, base + 36)
    (fov,) = struct.unpack_from("<f", mm, base + 52)
    (mode,) = struct.unpack_from("<I", mm, base + 56)
    (ccell,) = struct.unpack_from("<I", mm, base + 60)
    # AcLighting at header offset 80: game_time(d) @80, sun_dir(3f) @88,
    # sun_color/ambient_color/lflags(3I) @100, ambient_level(f) @112,
    # ambient_source_color(I) @124
    (game_time,) = struct.unpack_from("<d", mm, base + 80)
    sdx, sdy, sdz = struct.unpack_from("<3f", mm, base + 88)
    sun_col, amb_col, lflags = struct.unpack_from("<3I", mm, base + 100)
    (amb_level,) = struct.unpack_from("<f", mm, base + 112)
    (amb_source,) = struct.unpack_from("<I", mm, base + 124)
    print(f"lighting: t={game_time:.1f} sun_dir=({sdx:.3f},{sdy:.3f},{sdz:.3f}) "
          f"sun=0x{sun_col:08x} ambient=0x{amb_col:08x} "
          f"source=0x{amb_source:08x} level={amb_level:.3f} "
          f"flags=0x{lflags:x} (bit0=state bit2=ambient bit3=recompose-pending)")
    print(f"camera: origin=({cx:.2f},{cy:.2f},{cz:.2f}) "
          f"rot=({qw:.3f},{qx:.3f},{qy:.3f},{qz:.3f}) fov={fov:.1f} mode={mode} cell=0x{ccell:08X}")
    if args.weather:
        weather = struct.unpack_from("<4I6f2I", mm, base + WEATHER_OFF)
        wflags, profile, kind, epoch = weather[:4]
        rain, clouds, wind_x, wind_y, fog_near, fog_far = weather[4:10]
        fog_color = weather[10]
        print(f"weather: flags=0x{wflags:X} profile={profile} kind={kind} epoch={epoch} "
              f"rain={rain:.3f} clouds={clouds:.3f} wind=({wind_x:.3f},{wind_y:.3f}) "
              f"fog={fog_near:.1f}..{fog_far:.1f} color=0x{fog_color:08X}")
    if args.sky:
        sflags, body_count, sky_epoch, day_fraction = struct.unpack_from("<3If", mm, base + SKY_OFF)
        print(f"sky: flags=0x{sflags:X} body_count={body_count} epoch={sky_epoch} "
              f"day_fraction={day_fraction:.4f}")
        for i in range(min(body_count, MAX_CELESTIAL_BODIES)):
            off = base + SKY_OFF + 16 + i * CELESTIAL_BODY_SIZE
            gfx, heading, arc, transp = struct.unpack_from("<Ifff", mm, off)
            print(f"  body[{i}] gfx=0x{gfx:08X} heading={heading:.2f} "
                  f"arc_angle={arc:.2f} transparent={transp:.2f}")

    for i in range(min(args.objects, count)):
        off = base + FRAME_HDR + i * OBJ_SIZE
        oid, oflags, setup, cell = struct.unpack_from("<4I", mm, off)
        ox, oy, oz = struct.unpack_from("<3f", mm, off + 16)
        (anim,) = struct.unpack_from("<I", mm, off + 56)   # AcObject.anim_state (MotionTable cycle key)
        (aspeed,) = struct.unpack_from("<f", mm, off + 64)  # AcObject.anim_speed (play-rate factor, signed)
        (aseq,) = struct.unpack_from("<I", mm, off + 68)    # AcObject.action_seq (per-swing trigger counter)
        (placement,) = struct.unpack_from("<I", mm, off + 72)  # AcObject.placement_id (Placement enum)
        (aux,) = struct.unpack_from("<I", mm, off + 76)        # AcObject.aux_cmds (side<<16 | turn)
        sspeed, tspeed = struct.unpack_from("<2f", mm, off + 80)  # side_speed, turn_speed (signed)
        pdid, pframe, pfps, plow, phigh, pseq, pflags = struct.unpack_from("<IffiiII", mm, off + 88)
        material, material_flags = struct.unpack_from("<2I", mm, off + 116)
        print(f"  [{i}] id=0x{oid:08X} setup=0x{setup:08X} cell=0x{cell:08X} "
              f"pos=({ox:.2f},{oy:.2f},{oz:.2f}) anim=0x{anim:08X} aspeed={aspeed:.2f} aseq={aseq} "
              f"place={placement} aux=0x{aux:08X} side={sspeed:.2f} turn={tspeed:.2f} "
              f"play=0x{pdid:08X} frame={pframe:.3f} fps={pfps:.3f} range={plow}..{phigh} "
              f"pseq={pseq} pflags=0x{pflags:X} material={material} "
              f"material_flags=0x{material_flags:X}")

    for i in range(min(args.overrides, override_count)):
        off = base + OVR_OFF + i * OVR_SIZE
        oid, old_tex, new_tex = struct.unpack_from("<3I", mm, off)
        print(f"  override[{i}] object=0x{oid:08X} old_tex=0x{old_tex:08X} new_tex=0x{new_tex:08X}")
    for i in range(min(args.swaps, part_swap_count)):
        off = base + SWAP_OFF + i * SWAP_SIZE
        oid, part_index, gfx_did, source_iid, source_material, source_flags = (
            struct.unpack_from("<6I", mm, off)
        )
        print(f"  swap[{i}] object=0x{oid:08X} part={part_index} gfx=0x{gfx_did:08X} "
              f"source=0x{source_iid:08X} material={source_material} "
              f"source_flags=0x{source_flags:X}")
    for i in range(min(args.palettes, pal_shift_count)):
        off = base + SHIFT_OFF + i * SHIFT_SIZE
        oid, part_index, pal_index = struct.unpack_from("<3I", mm, off)
        poff = base + PAL_OFF + pal_index * PAL_SIZE
        base_did, ncol = struct.unpack_from("<2I", mm, poff)
        c0, c1 = struct.unpack_from("<2I", mm, poff + 8)
        print(f"  pal_shift[{i}] object=0x{oid:08X} part={part_index} pal={pal_index} "
              f"base=0x{base_did:08X} ncol={ncol} c0=0x{c0:08X} c1=0x{c1:08X}")
    if args.radar:
        roff = base + RADAR_OFF
        rflags, rplayer, rcount, rsource = struct.unpack_from("<4I", mm, roff)
        rrange, rheading = struct.unpack_from("<2f", mm, roff + 16)
        rew, rns = struct.unpack_from("<2f", mm, roff + 24)
        valid = "valid" if (rflags & 1) else "INVALID(unknown)"
        coords = (f"{abs(rns):.1f}{'N' if rns >= 0 else 'S'}, "
                  f"{abs(rew):.1f}{'E' if rew >= 0 else 'W'}")
        print(f"radar: flags=0x{rflags:X} ({valid}) player=0x{rplayer:08X} "
              f"contacts={rcount} source_count={rsource} range={rrange:.1f} "
              f"heading={rheading:.2f} coords={coords if rflags & 4 else 'INVALID'} "
              f"coords_enabled={bool(rflags & 8)} "
              f"(bit0=valid bit1=truncated bit2=coords_valid bit3=coords_enabled)")
        for i in range(min(args.radar, rcount, MAX_RADAR_CONTACTS)):
            off = roff + 32 + i * RADAR_CONTACT_SIZE
            oid, shape, behavior, cflags = struct.unpack_from("<4I", mm, off)
            rx, ry, rz = struct.unpack_from("<3f", mm, off + 16)
            cr, cg, cb, ca = struct.unpack_from("<4f", mm, off + 28)
            raw_name = bytes(mm[off + 44:off + 44 + RADAR_NAME_MAX])
            name = raw_name.split(b"\0", 1)[0].decode("utf-8", errors="replace")
            print(f"  radar[{i}] id=0x{oid:08X} shape={shape} behavior={behavior} "
                  f"flags=0x{cflags:X} rel=({rx:.2f},{ry:.2f},{rz:.2f}) "
                  f"rgba=({cr:.3f},{cg:.3f},{cb:.3f},{ca:.3f}) name={name!r}")
    if args.inventory:
        vseq, vcount, vplayer, vflags = struct.unpack_from("<4I", mm, INVENTORY_OFF)
        print(f"inventory: seq={vseq} count={vcount} player=0x{vplayer:08X} flags=0x{vflags:X} "
              f"(bit0=valid bit1=truncated)")
        for i in range(min(args.inventory, vcount, MAX_INVENTORY)):
            off = INVENTORY_OFF + 16 + i * INV_ITEM_SIZE
            iid, loc, itype, container = struct.unpack_from("<4I", mm, off)
            print(f"  item[{i}] iid=0x{iid:08X} wield_loc=0x{loc:08X} "
                  f"item_type=0x{itype:08X} container=0x{container:08X}")
    if args.vitals:
        vtseq, vtflags, vtplayer, _vtres = struct.unpack_from("<4I", mm, VITALS_OFF)
        hc, hm, sc, sm, mc, mm_ = struct.unpack_from("<6I", mm, VITALS_OFF + 16)
        valid = "valid" if (vtflags & 1) else "INVALID(unknown)"
        print(f"vitals: seq={vtseq} flags=0x{vtflags:X} ({valid}) player=0x{vtplayer:08X} "
              f"health={hc}/{hm} stamina={sc}/{sm} mana={mc}/{mm_}")
    iseq, iflags, ibtn = struct.unpack_from("<3I", mm, INPUT_OFF)
    iturn, ihead = struct.unpack_from("<2f", mm, INPUT_OFF + 12)
    iatkh, iatkp = struct.unpack_from("<If", mm, INPUT_OFF + 32)  # attack_height, attack_power (v21)
    iemote, iemote_seq = struct.unpack_from("<2I", mm, INPUT_OFF + 40)  # animation_emote + seq (v25)
    ispell, icast_seq = struct.unpack_from("<2I", mm, INPUT_OFF + 48)   # spell_id + cast_seq (v26)
    iselected, iselect_seq = struct.unpack_from("<2I", mm, INPUT_OFF + 56)
    ifavorite, ifavorite_seq = struct.unpack_from("<2I", mm, INPUT_OFF + 64)
    print(f"input: seq={iseq} flags={iflags} buttons=0x{ibtn:04X} "
          f"turn_rate={iturn:.3f} heading={ihead:.3f} attack_height={iatkh} attack_power={iatkp:.2f} "
          f"emote=0x{iemote:08X}/{iemote_seq} spell=0x{ispell:08X}/{icast_seq} "
          f"selected_spell=0x{iselected:08X}/{iselect_seq} "
          f"favorite_cast=0x{ifavorite:08X}/{ifavorite_seq}")
    dseq, dflags = struct.unpack_from("<2I", mm, DEBUG_OFF)
    dvals = struct.unpack_from("<9f", mm, DEBUG_OFF + 8)
    print(f"debug: seq={dseq} flags={dflags} sun_dir=({dvals[0]:.3f},{dvals[1]:.3f},{dvals[2]:.3f}) "
          f"sun=({dvals[3]:.3f},{dvals[4]:.3f},{dvals[5]:.3f}) "
          f"ambient=({dvals[6]:.3f},{dvals[7]:.3f},{dvals[8]:.3f})")
    # Teleport / load-handshake channel (v27, ADR 0012).
    tpseq, tpflags, tptele, tplb, tpcell, tpheld = struct.unpack_from("<6I", mm, TELEPORT_OFF)
    ur_lb, ur_seq = struct.unpack_from("<2I", mm, INPUT_OFF + 72)  # ue_ready_landblock + seq (v27)
    active = "ACTIVE" if (tpflags & 1) else "idle"
    mode = "portal" if (tpflags & 16) else ("world" if (tpflags & 8) else "unknown")
    print(f"teleport: seq={tpseq} flags=0x{tpflags:X} ({active}, mode={mode}) teleport_seq={tptele} "
          f"dest_lb=0x{tplb:04X} dest_cell=0x{tpcell:08X} held_ms={tpheld} | "
          f"ue_ready lb=0x{ur_lb:04X} seq={ur_seq}")
    # Selection channel (v28, ADR 0013): selected iid + name + last-known target health fraction.
    if args.selection:
        selseq, selflags, sel_iid = struct.unpack_from("<3I", mm, SELECTION_OFF)
        (sel_health,) = struct.unpack_from("<f", mm, SELECTION_OFF + 12)
        sel_name = bytes(mm[SELECTION_OFF + 16:SELECTION_OFF + 16 + SELECTION_NAME_MAX])
        sel_name = sel_name.split(b"\0", 1)[0].decode("utf-8", errors="replace")
        valid = "valid" if (selflags & 1) else "INVALID(unknown)"
        print(f"selection: seq={selseq} flags=0x{selflags:X} ({valid}) iid=0x{sel_iid:08X} "
              f"health={sel_health:.3f} name={sel_name!r} "
              f"(bit0=valid bit1=has_target bit2=health_valid)")
    # Semantic UI-event ring (v28+, ADR 0013): typed combat + appraisal + chat records.
    if args.ui_events:
        (ue_seq,) = struct.unpack_from("<I", mm, UI_EVENTS_OFF)
        count = min(ue_seq, args.ui_events, MAX_UI_EVENTS)
        first = (ue_seq - count) & 0xFFFFFFFF
        print(f"ui_events: seq={ue_seq} showing_last={count}")
        for i in range(count):
            cursor = (first + i) & 0xFFFFFFFF
            off = UI_EVENTS_OFF + 16 + (cursor % MAX_UI_EVENTS) * UI_EVENT_SIZE
            etype, eflags = struct.unpack_from("<2I", mm, off)
            if etype == 1:  # AC_UI_EVENT_COMBAT
                oid, dtype, amount = struct.unpack_from("<3I", mm, off + 8)
                (frac,) = struct.unpack_from("<f", mm, off + 20)
                (part,) = struct.unpack_from("<i", mm, off + 24)
                nm = bytes(mm[off + 32:off + 32 + UI_NAME_MAX]).split(b"\0", 1)[0]
                nm = nm.decode("utf-8", errors="replace")
                combat_text = bytes(
                    mm[off + 72:off + 72 + UI_COMBAT_TEXT_MAX]
                ).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                direction = "you->them" if (eflags & 1) else "them->you"
                if eflags & 8:
                    print(f"  [{cursor}] COMBAT_TEXT {direction} flags=0x{eflags:X} text={combat_text!r}")
                else:
                    print(f"  [{cursor}] COMBAT {direction} flags=0x{eflags:X} other=0x{oid:08X} "
                          f"dtype=0x{dtype:X} amount={amount if amount < 0x80000000 else amount - (1 << 32)} "
                          f"frac={frac:.4f} part={part} name={nm!r}")
            elif etype == 2:  # AC_UI_EVENT_APPRAISAL
                values = struct.unpack_from("<3I4i2I2i4f6I", mm, off + 8)
                (aiid, aflags, item_type, value, encumbrance, workmanship,
                 armor_level, damage_type, weapon_skill, weapon_damage,
                 weapon_time, damage_variance, damage_mod, weapon_offense,
                 weapon_defense, creature_health, creature_health_max,
                 creature_stamina, creature_stamina_max, creature_mana,
                 creature_mana_max) = values
                attributes = struct.unpack_from("<6I", mm, off + 192)
                (creature_level,) = struct.unpack_from("<i", mm, off + 216)
                armor_mods = struct.unpack_from("<8f", mm, off + 92)
                aname = bytes(
                    mm[off + 124:off + 124 + UI_APPRAISAL_NAME_MAX]
                ).split(b"\0", 1)[0].decode("utf-8", errors="replace")
                present = []
                if aflags & AC_APPRAISAL_HAS_NAME:
                    present.append("name")
                if aflags & AC_APPRAISAL_HAS_ITEM_TYPE:
                    present.append("item_type")
                if aflags & AC_APPRAISAL_HAS_VALUE:
                    present.append("value")
                if aflags & AC_APPRAISAL_HAS_ENCUMBRANCE:
                    present.append("encumbrance")
                if aflags & AC_APPRAISAL_HAS_WORKMANSHIP:
                    present.append("workmanship")
                if aflags & AC_APPRAISAL_HAS_ARMOR_LEVEL:
                    present.append("armor_level")
                if aflags & AC_APPRAISAL_HAS_ARMOR:
                    present.append("armor")
                if aflags & AC_APPRAISAL_HAS_WEAPON:
                    present.append("weapon")
                if aflags & AC_APPRAISAL_HAS_CREATURE:
                    present.append("creature")
                if aflags & AC_APPRAISAL_HAS_WEAPON_DEFENSE:
                    present.append("weapon_defense")
                if aflags & AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES:
                    present.append("creature_attributes")
                    print(f"    attributes (strength/endurance/coordination/quickness/focus/self): {attributes}")
                if aflags & AC_APPRAISAL_HAS_LEVEL:
                    present.append("level")
                    print(f"    level: {creature_level}")
                if aflags & AC_APPRAISAL_HAS_EXAMINE_TEXT:
                    # v156: kind (u8), tone (u8), label NUL, value NUL, back to back.
                    present.append("examine_text")
                    count, used = struct.unpack_from("<2I", mm, off + 220)
                    blob = bytes(mm[off + 228:off + 228 + min(used, 1880)])
                    at = 0
                    for _ in range(count):
                        label_end = blob.find(b"\0", at + 2)
                        value_end = blob.find(b"\0", label_end + 1) if label_end >= 0 else -1
                        if value_end < 0:
                            break
                        print(f"    examine kind={blob[at]} tone={blob[at + 1]} "
                              f"{blob[at + 2:label_end].decode('utf-8', 'replace')!r} "
                              f"{blob[label_end + 1:value_end].decode('utf-8', 'replace')!r}")
                        at = value_end + 1
                    if aflags & AC_APPRAISAL_EXAMINE_TRUNCATED:
                        print("    examine text truncated")
                print(f"  [{cursor}] APPRAISAL iid=0x{aiid:08X} event_flags=0x{eflags:X} "
                      f"appraisal_flags=0x{aflags:X} success={bool(aflags & AC_APPRAISAL_SUCCESS)} "
                      f"present={','.join(present) or '-'} name={aname!r}")
                print(f"    item_type=0x{item_type:08X} value={value} encumbrance={encumbrance} "
                      f"workmanship={workmanship} armor_level={armor_level}")
                print(f"    weapon: damage_type=0x{damage_type:08X} skill=0x{weapon_skill:08X} "
                      f"damage={weapon_damage} time={weapon_time} variance={damage_variance:.4f} "
                      f"mod={damage_mod:.4f} offense={weapon_offense:.4f} "
                      f"defense={weapon_defense:.4f}")
                print(f"    creature: health={creature_health}/{creature_health_max} "
                      f"stamina={creature_stamina}/{creature_stamina_max} "
                      f"mana={creature_mana}/{creature_mana_max} "
                      f"armor_mods={tuple(round(v, 4) for v in armor_mods)}")
            elif etype == 3:  # AC_UI_EVENT_CHAT
                sender, target, chat_type, secret = struct.unpack_from("<4I", mm, off + 8)
                name = bytes(mm[off + 24:off + 64]).split(b"\0", 1)[0].decode(
                    "utf-8", errors="replace")
                text = bytes(mm[off + 64:off + 64 + UI_CHAT_TEXT_MAX]).split(b"\0", 1)[0].decode(
                    "utf-8", errors="replace")
                print(f"  [{cursor}] CHAT flags=0x{eflags:X} sender=0x{sender:08X} "
                      f"target=0x{target:08X} type={chat_type} secret=0x{secret:X} "
                      f"name={name!r} text={text!r}")
            else:
                print(f"  [{cursor}] type={etype} flags=0x{eflags:X}")
    if args.action_bar:
        aseq, aflags, combat_mode, presentation, active_tab, tab_count, spell_count, source_count = (
            struct.unpack_from("<8I", mm, ACTION_BAR_OFF)
        )
        valid = "valid" if aflags & 1 else "INVALID(unknown)"
        print(f"action_bar: seq={aseq} flags=0x{aflags:X} ({valid}) mode={combat_mode} "
              f"presentation={presentation} active_tab={active_tab} tabs={tab_count} "
              f"spells={spell_count}/{source_count}")
        cflags, height, powerbar_mode, _reserved, desired, charge, requested, queued = (
            struct.unpack_from("<4I4f", mm, ACTION_BAR_OFF + 32)
        )
        print(f"  combat: flags=0x{cflags:X} height={height} powerbar_mode={powerbar_mode} "
              f"desired={desired:.3f} charge={charge:.3f} requested={requested:.3f} "
              f"queued={queued:.3f}")
        for tab in range(min(tab_count, ACTION_BAR_TAB_COUNT)):
            off = ACTION_BAR_OFF + 64 + tab * ACTION_BAR_TAB_SIZE
            first, copied, source, selected = struct.unpack_from("<4I", mm, off)
            print(f"  tab[{tab}] range={first}+{copied} source={source} "
                  f"selected=0x{selected:08X}")
        spells_off = ACTION_BAR_OFF + 64 + ACTION_BAR_TAB_SIZE * ACTION_BAR_TAB_COUNT
        for i in range(min(args.action_bar, spell_count, ACTION_BAR_MAX_SPELLS)):
            off = spells_off + i * ACTION_BAR_SPELL_SIZE
            values = struct.unpack_from("<8I3i3f", mm, off)
            spell_id, icon_id, icon_power, sflags, school, category, bitfield, target_type = values[:8]
            base_mana, power, display_order = values[8:11]
            recovery, cooldown_duration, cooldown_remaining = values[11:14]
            name = bytes(mm[off + 56:off + 120]).split(b"\0", 1)[0].decode(
                "utf-8", errors="replace")
            print(f"  spell[{i}] id=0x{spell_id:08X} icon=0x{icon_id:08X} "
                  f"level={icon_power} flags=0x{sflags:X} school={school} category={category} "
                  f"target={target_type} mana={base_mana} power={power} order={display_order} "
                  f"recovery={recovery:.2f} cooldown={cooldown_remaining:.2f}/"
                  f"{cooldown_duration:.2f} name={name!r}")
    if args.item_shortcuts:
        shortcut_header = struct.unpack_from(
            "<16I", mm, ITEM_SHORTCUT_SNAPSHOT_OFF)
        print(
            f"item_shortcuts: seq={shortcut_header[0]} "
            f"schema={shortcut_header[1]} flags=0x{shortcut_header[3]:X} "
            f"bridge_epoch={shortcut_header[4]} player_epoch={shortcut_header[5]} "
            f"player=0x{shortcut_header[6]:08X} "
            f"generation={shortcut_header[7] | shortcut_header[8] << 32} "
            f"slots={shortcut_header[9]} occupied={shortcut_header[10]}")
        for index in range(min(shortcut_header[9], ITEM_SHORTCUT_SLOT_COUNT)):
            off = ITEM_SHORTCUT_SNAPSHOT_OFF + 64 + index * ITEM_SHORTCUT_SLOT_SIZE
            slot = struct.unpack_from("<6I2f", mm, off)
            print(
                f"  shortcut[{slot[0]}] kind={slot[1]} iid=0x{slot[2]:08X} "
                f"spell=0x{slot[3]:08X} flags=0x{slot[4]:X} "
                f"cooldown={slot[7]:.2f}/{slot[6]:.2f} id={slot[5]}")
    cursor0 = struct.unpack_from("<6I2i5Ii2I", mm, CURSOR_STATE_OFF)
    if cursor0[0] % 2 == 0:
        cursor1 = struct.unpack_from("<6I2i5Ii2I", mm, CURSOR_STATE_OFF)
        if cursor0[0] == cursor1[0]:
            print(
                f"cursor: seq={cursor1[0]} bridge_epoch={cursor1[1]} "
                f"commit={cursor1[2]} tick_ms={cursor1[3]} fence={cursor1[4]} "
                f"did=0x{cursor1[5]:08X} hotspot=({cursor1[6]},{cursor1[7]}) "
                f"role={cursor1[8]} mode={cursor1[9]} flags=0x{cursor1[10]:X} "
                f"classification={cursor1[11]} application={cursor1[12]} "
                f"busy_counter={cursor1[13]}")
    mm.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
