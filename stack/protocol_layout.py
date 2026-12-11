"""Protocol layout constants for the AC bridge MCP server.

Mirror of shared/include/ac_bridge_protocol.h -- keep in sync. LAYOUT_VERSION
here is the value the harness mirror-check reads; the reader modules and the
server facade all pull these constants via `from protocol_layout import *`.
Split out of ac_mcp_server.py; no behavior change.
"""
import struct


# ---- contract layout (mirror ac_bridge_protocol.h; keep in sync) ----
# AC_BRIDGE_SHMEM_NAME (Global, cross-session) then the Local\ fallback the bridge
# uses when it lacks SeCreateGlobalPrivilege. Try Global first.
MAGIC = 0x42434131            # 'AC1B'
# LAYOUT_VERSION is the exact supported wire layout. Section discovery finds the
# running bridge, but an unverified version must not be decoded: v96 expands each
# AcObject and moves every frame tail and shared channel after both buffers.
# Verified through v54: v54 appends the payload-free logoff pair to AcInput, which moves
# every channel after it (all derived from INPUT_SIZE below, so no offset is hand-written);
# v53 adds only AcTeleport flag semantics and moves no field;
# v52 appends the ADR 0017 P8 item shortcut extension;
# v51 appends the ADR 0020 deletion request;
# v50 appends the ADR 0020 creation extension;
# v49 appends the ADR 0020 pre-world extension;
# v48 extends AcObject and AcPartSwap with material identity
# and assigns authoritative inventory slot namespaces while retaining the v47
# ADR 0018 character extension;
# v46 activates Give/Drop and assigns inventory rarity;
# v45 adds the staged vendor transaction mailbox;
# v44 activates the read-only vendor session channel;
# v43 gives external containers a dedicated session header;
# v42 assigns an inventory-node reserved word to UI effects;
# v41 appends the ADR 0017 inventory extension after every v40 field;
# v40 appends AcWeather after AcRadarFrame inside each frame;
# v39 extends AcObject with the authoritative playback cursor;
# v36 changes AcLighting semantics and its reserved word only;
# v24 (AC_IN_SIT), v25 (animation_emote/_seq) and v26 (spell_id/cast_seq)
# only touch AcInput; v27 (the load-handshake ue_ready pair in AcInput + the appended
# AcTeleport channel, ADR 0012) and v28 (the appended AcSelection + AcUiEvents channels,
# ADR 0013) are likewise additive-after-buffers[2]. V29 widens the appraisal payload and
# AcUiEvent stride in that appended ring. V31 appends AcRadarFrame inside each
# double-buffered frame, shifting all later channels; the offsets below include it.
# V32 assigns the radar header's former reserved words to coordinate floats without
# changing any size or offset. V33 appends the independently seqlocked AcActionBar;
# v34 expands AcInput and AcActionBarSpell for native selection and icon power;
# v35 appends the desired-power input pair and extends AcActionBar with AcCombatBar.
# V36 assigns AcLighting's former reserved word to the authored ambient color and
# corrects lighting-flag semantics without changing any size or offset.
# V37 adds AC_OBJ_LIGHTS_ACTIVE without changing any size or offset. V38 adds
# AC_OBJ_STATIC_PLACEMENT with the same ABI-preserving flag semantics. V39 widens
# AcObject with the exact CSequence playback cursor and therefore moves frame tails.
# V60 adds the ADR 0017 P9b1 item-detail channel + use_seq echo. V61 (ADR 0025 P2)
# tail-appends the audio blocks (AcSoundEvents ring + AcAudioRequest + AcAudioControl)
# without moving any prior offset. V63 tail-appends the ADR 0026 retail map snapshot;
# v65 tail-appends the ADR 0034 Social extension; v66 expands its tail with Allegiance;
# v67 appends the independent Friends snapshot; v68 appends Squelch; v69 appends
# the ADR 0035 learned-spell and active-effect snapshot; v70 appends ADR 0037
# Contracts; v71 appends ADR 0036 native title state/actions; v72 appends ADR 0037
# Contract Abandon state/actions; v73 appends ADR 0038 Housing state; v74 expands
# that tail with the contextual marker profile and serialized purchase/maintenance;
# v75 adds authoritative housing-storage classification and exact deposits; v76 adds
# authoritative housing-access state and typed management actions;
# v77 adds snapshot-bound bulk housing management and abandonment actions;
# v78 classifies active housing hooks and adds exact hook placement; v79 adds
# authoritative empty-hook visibility state and its typed management action; v80
# appends the independently seqlocked ADR 0039 link-status snapshot; v81 appends
# the passive ADR 0040 UST session snapshot; v82 adds crafting player-option
# descriptors without changing the shared layout; v83 appends the bounded salvage
# request/result transport; v84 appends translated use-on confirmations; v85 adds
# paired particle census snapshots and an executed-operation event ring; v86/v87 add
# static-particle emitter and cell eligibility; v88 adds verbatim combat flavor/death text;
# v89 admits client-authored PBM_JUMP in the existing action-bar power-meter payload;
# v90 appends the MCP-owned in-world action mailbox (AcActionExtension, ADR 0043);
# v97 tail-appends the retail selection indicator (AcSelectionIndicator);
# v98 tail-appends the background-appraisal request and ack (ADR 0046 P3-14b);
# v99 adds the paper-doll EQUIP_SLOT inventory action without changing the layout;
# v100 adds the VENDOR_CLOSE inventory action without changing the layout;
# v101 appends the vendor unit value to each vendor item;
# v102 carries the player heritage group and aetheria bits in reserved inventory header words;
# v103 carries the client day fraction in AcSky's former reserved word (offset 12, #1832);
# v104 carries item units (structure / max_structure, node words 28-29, META_STRUCTURE) and
# the server's refusal code on an inventory operation result (native_error, word 20);
# v105 adds the UI-ring SYSTEM_TEXT record (type 4: chat_type, text at +16) and the
# GAME_SCREEN_TEXT result flag without changing the layout;
# v106 names the target-mode hover question (mailbox words 29-31) and its answer (results
# header words 7-10) out of reserved space without changing the layout;
# v107 names the item-detail record's former _reserved[24] (retail's remaining examine lines,
# #1915) and appends AcCharacterBuffSplit (each stat's helpful/harmful split, #1926);
# v108 publishes more chat types as SYSTEM_TEXT records (the channels, rooms, emotes, help,
# appraisal, spell words, sent-tell echo) without changing the layout;
# v109 widens the UI ring's chat, system-text and combat-text fields to 2048 bytes (AcUiEvent
# 192 -> 2120 bytes, every later channel moves) and publishes the combat chat types as SYSTEM_TEXT;
# v110 widens the typed chat command to 2048 bytes (AcInput 360 -> 2152 and the action mailbox
# 584 -> 2376; every later channel moves) and names AcUiCombat's reserved word attack_conditions;
# v111 appends the owner name to the housing marker profile (AcHousingProfileSnapshot 2400 -> 2464;
# every later channel moves, #2086);
# v112 appends the spell-favorite editing request and ack (AcSpellFavoriteRequest 32 +
# AcSpellFavoriteAck 48 after the buff split, #2191);
# v113 adds the housing boot actions (management schema 4) without changing the layout (#2115).
# v114 carries a resisted spell's retail line on its evasion record, no layout change (#2174).
# v115 appends the world-tooltip name query (AcWorldNameRequest 16 + AcWorldNameAck 96 after
# the spell-favorite ack, #2199).
# v116 opens a spell tab through the v112 favorite request (SELECT_TAB), no layout change (#2227).
# v117 appends the paired item-examine tail (#2002).
# v118 appends a room line's speaker to the SYSTEM_TEXT record (AC_UI_SYSTEM_TEXT_SPEAKER; iid,
# UTF-8 byte span and name after the text, inside the 2112-byte union: AcUiEvent stays 2120, #2226).
# v119 appends a spell to another tab through the v112 favorite request (APPEND_TO_TAB, result
# ALREADY_IN_TAB), no layout change (#2196).
# v120 fills a room line's speaker_iid with the real sender id (OnSendToRoom), no layout change (#2261).
# v121 appends six creature attributes to AcUiAppraisal (184 -> 208, event stride unchanged; #2212).
# v122 adds the SPLIT_FROM_WORLD inventory action (part of a ground stack into a pack), no layout change (#2290).
# v123 lets SPLIT_FROM_WORLD take part of a stack in the open external container, no layout change (#2300).
# v124 publishes an emote line's actor as its system-text speaker, no layout change (#2330).
# v125 appends the scarab level to each AcMagicSpell (300 -> 304); every channel after the magic
# snapshot moves (#2334).
# v126 adds AC_UI_EVENT_VITAL_CHANGE (5) inside the UI-event union and the drained-vital combat flags
# (no layout change; #2341 S3, #2376).
# v127 makes the magic snapshot's reserved word observed_client_ms (the client clock its countdowns were
# taken at) under AC_MAGIC_OBSERVED_TIME_VALID (no layout change; #2370).
# v128 appends the nameplate roster (AcNameplateFrame x2 after the examine tail, paired to the world
# buffer by frame_index; every v127 offset unchanged; #2340).
# v129 fills a spell hit's damage_type from its verb and other_iid from its projectile, on the hit and
# the killer's line (no layout change; #2409).
# v130 ends a recruit or swear the server refused with a WeenieError at once, the code in the Social
# result's server_error (was _reserved; no layout change; #2455).
# v131 adds player option 14 (Vivid Targeting Indicator) to the writable allowlist, so the option snapshot's
# supported_lo gains bit 14 (no layout change; #2398).
# v132 makes item shortcut slot 0 an ordinary shortcut (retail's key 1) that publishes an ITEM, not the
# inventory alias v52 assumed (no layout change; #2585).
# v133 adds PLACE_IN_TAB (op 5) to the v112 favorite request: any tab at a position, with an optional
# source tab (the request's first reserved word, source_tab_plus_one) removed first in the same frame
# (no layout change; #2590).
# v134 appends the play-script-type ring (AcScriptTypeEvents after the nameplate roster; every v133 offset
# unchanged): 128 x {object_id, script_type, f32 speed, client_ms}, store-then-bump like the v20 ring (#2345 S2).
# v135 names an inventory node's former word 30 cooldown_id (META_COOLDOWN, 1 << 10) and appends the active item
# cooldowns (AcItemCooldowns after the script-type ring; every v134 offset unchanged): {seq, flags, player_iid,
# count} then 32 x {cooldown_id, f32 duration, f32 remaining, _reserved}, seqlocked (#2679).
# v136 appends AcClientDisplayRequest after the item cooldowns (every v135 offset unchanged): {seq, width, height,
# _reserved}, UE's viewport in physical pixels, from which the bridge sizes the in-world client (#2836).
# v137 adds AC_ACTION_OP_SET_WEATHER_DAY_GROUP to the action mailbox; its weather_day_group is the
# former _reserved[0] (no layout change; #2871).
# v138 appends AcServerDialogTransport after the client display request (every v137 offset unchanged): the server's
# popups and yes/no questions, a seqlocked 32-byte header + 4 x 544-byte entries, then UE's 32-byte answer (#2902).
# v139 appends AcBarberExtension after the server dialogs (every v138 offset unchanged): the barber session (64 bytes)
# and UE's request (64 bytes); retail's barber page also publishes through the creation catalog and state (#2903).
# v140 names an inventory node's former word 31 clothing_priority (META_CLOTHING_PRIORITY, 1 << 11): the item's
# PublicWeenieDesc._priority, its coverage layers (no layout change; #2914).
# v141 lets SPLIT_FROM_WORLD take a whole stack, a put into the pack (no layout change; #2942).
# v142 appends AcRetailCameraOverride after the barber (every v141 offset unchanged): UE's retail camera request
# {seq, flags, objcell_id, f32 origin[3], f32 rotation[4], f32 vertical_fov, _reserved} and the bridge's status
# {seq, state, request_seq, held_frames}, both seqlocked (#2892 P3).
# v143 lets the retail camera override work indoors: the bridge resolves the pose's EnvCell (no layout change; #2892 P3).
# v144 appends AcTradeExtension after the retail camera override (every v143 offset unchanged): the secure trade
# session {seq, schema, flags, bridge_epoch, session_generation, partner_iid, self_count, partner_count,
# last_request_seq, last_result, last_refusal, _reserved[5], partner_name[64], 2 x 128 inventory nodes} and UE's
# request {publish_seq, accepted_seq, schema, bridge_epoch, session_generation, operation, target_iid,
# _reserved[9]} (#3019).
# v145 appends the appraisal's creature level (AcUiAppraisal.creature_level, AC_APPRAISAL_HAS_LEVEL; 208 -> 212 inside
# the UI-event union, so the stride is unchanged).
# v146 appends AcSpellEndowmentExtension after the trade session (every v145 offset unchanged): the spell-bar
# endowment state {seq, schema, flags, bridge_epoch, item_iid, selected_tabs, last_request_seq, last_result,
# last_refusal, _reserved[3], one AcActionBarSpell} and UE's request {publish_seq, accepted_seq, schema,
# bridge_epoch, operation, tab, item_iid, _reserved} (#3209).
# v147 appends AcMiniGameExtension after the spell-bar endowment (every v146 offset unchanged): the chess board session
# {seq, schema, flags, bridge_epoch, game_id, state, i32 team, i32 side_to_move, game_generation, last_request_seq,
# last_result, last_refusal, i32 last_move_code, outcome, outcome_game_id, outcome_generation, piece_icons[12], _reserved[4],
# board[64]} and UE's request {publish_seq, accepted_seq, schema, bridge_epoch, game_generation, operation, from_x,
# from_y, to_x, to_y, stalemate, _reserved[5]} (#3225).
# v148 (#3311): the character header's former _reserved[0..2] are vitae (f32), vitae_cp_pool and vitae_cp_threshold
# with AC_CHARACTER_SNAPSHOT_VITAE (1 << 5); no layout change.
# v149: AC_SERVER_DIALOG_KIND_CLIENT_YES_NO (3) in the dialog ring; no layout change.
# v150 (#3327): server_dialogs yes/no entries also carry confirmation types 2, 3 and 6; no layout change.
# v151 appends AcPlayerMoveTo after the chess board (every v150 offset unchanged): the player's move-to {seq, schema,
# flags, bridge_epoch, movement_type, object_id, stalled_ms, fail_progress_count, end_generation, end_reason,
# end_object_id, end_movement_type, still_ms, _reserved[3]}; the bridge cancels a stalled one (#3449).
# v152 appends AcWorldNameArt after the player move-to (every v151 offset unchanged): the world-name answer's icon
# {seq, bridge_epoch, request_seq, iid, icon_did, underlay_icon_did, overlay_icon_did, _reserved} (#3490).
# v153 names AcWorldNameArt's last word weenie_bitfield (was _reserved; no layout change): the answered weenie's
# PublicWeenieDesc._bitfield, whose stuck bit keeps a drag from starting on a portal or a chest (#3516).
# v154 appends AcRetailActionTransport after the world-name art (every v153 offset unchanged): UE's ring of retail
# input actions {write_seq, read_seq, bridge_epoch, last_action, last_result, dispatched, refused, _reserved,
# entries[16] x {action, input_map, flags, _reserved}} the bridge runs through the client's own dispatch (#3698).
# v155 adds AC_LEGACY_CONTROL_HIDE_CLIENT_UI (1 << 2) to the Original View control flags (no layout change):
# Original View without the original client's own UI, for the cinematic clean feed (#2892).
# v156 appends the examine panel's words to the appraisal (AcUiAppraisal examine_count, examine_bytes,
# examine_text[1880], AC_APPRAISAL_HAS_EXAMINE_TEXT; 212 -> 2100 inside the UI-event union, so the stride is
# unchanged): retail's player and creature examine lines (#3804).
# v157 appends AcItemUseTail after the retail input actions (every v156 offset unchanged): the use lines
# of retail's item examine panel, one record per item-detail slot (#3832).
# v158: the action bar's combat and spell parts publish independently (no layout change): a VALID bar
# may lack SPELLS_VALID or COMBAT_VALID, its fields then zero (#3990).
# v159 appends AcBookExtension after the item-use tail (every v158 offset unchanged): retail's book window, the
# book's iid, title and pages, and UE's page turn / close request (#3987).
# v160 appends AcBookText after the book (every v159 offset unchanged): the text a SET_PAGE_TEXT request puts
# into retail's page field; a page turn past the last page adds one (#3987).
# v161 appends AcItemInscriptionTail and AcInscriptionTransport after the book text (every v160 offset unchanged):
# an item's scribe and whether this player may inscribe it, and UE's inscription for it; the detail record's
# text is UTF-8 (#4010).
# v162: a part swap is the applied GfxObj against the Setup default and names the GfxObj drawn at close range,
# never the client's distance LOD (no layout change; #4601).
# v163: the item-use record's former _reserved words carry a portal's PortalBitmask and an item's remaining
# lifespan (no layout change).
# v164 appends AcItemLinesTail after the inscription request (every v163 offset unchanged): the rest of retail's
# item examine lines (#4641).
# v165: retail's Olthoi garble of a speech or tell publishes as a system-text record of chat type 0x02/0x03
# with its speaker, in place of the chat record (no layout change; #4694).
# v166: a particle CREATE event carries the PhysicsScript that created the emitter (AcParticleEvent.script_id, the
# former _pad; no layout change; #4742 S2).
# v167: AcInput.ue_fast_portal (the former _logoff_reserved; no layout change): UE asks the bridge to end the
# client's fixed portal-space timers for the teleport in flight (the Dungeon Atlas's fast travel).
# v168: AC_OBJ_IS_PORTAL, AC_OBJ_IS_LIFESTONE and AC_OBJ_IS_SWITCH object flags for the dungeon map's landmarks
# (ADR 0058; no layout change).
# v169: AC_OBJ_IS_MISSILE object flag: an object in flight (a spell's projectile, an arrow, a thrown weapon), which is
# neither a fixture nor something lying loose to pick up (no layout change; #4742).
# v170: the bridge sets AC_OBJ_IS_ITEM (what could be picked up, by its weenie; never SOLID) (no layout change;
# #4883).
# v171: AC_OBJ_IS_VENDOR object flag (BF_VENDOR): the world map's seen vendors (no layout change; ADR 0026).
# v172 appends the two Original View sky snapshots, paired to the world buffers under their seqlocks.
# All v171 offsets are preserved.
# v173 adds the retail object texture detail choice to the world frame flags.
# v174 appends the Original View entity snapshots with all v173 offsets preserved.
# v175 records physics timing in the separate v2 shadow ring.
# v176 adds door room registrations to the Original View entity snapshots.
# v177 records a resident animation startup snapshot in the separate v3 shadow ring.
# v178 retains fixed-function fog in the Original View entity snapshots.
# v179 appends Original View sky particles.
# v180 appends Original View actor room memberships.
# v181 appends the live Original View landscape distance preference.
# v182 appends the retail UI layout extension (#5387).
# v183 appends selection-use metadata under the existing selection seqlock (#5453).
# v184 adds the radar's black-fog contact blanking flag.
# v185 appends live spellbook settings and requests.
# v186 appends the selected item's mana under the selection seqlock (#5403).
# v187 adds Display Timestamps to the writable player-option mask.
# v188 expands the writable player-option mask for the combat panel.
# v190 appends retained retail chat history.
# v191 adds spell-target eligibility flags to the selection channel.
# v192 appends effective retail chat filters under the layout seqlock.
# v193 appends the retail spell formula seed.
# v194 adds the Contracts repeatable flag to the journal channel.
# v195 appends the retail UI window display rows under the layout seqlock.
# v196 adds the post-pick rejection flag to each world object.
# v197 widens the writable player-option mask to every Options > Character option.
# v198 adds the loose-ground source flag to the exact stack merge request.
# v199 publishes the player's gender and PK status in the inventory snapshot header.
LAYOUT_VERSION = 199
# Section discovery: the version lives IN the section name, so a reader must know it to open
# the section. We DISCOVER it by enumerating the Windows object namespace and matching
# AC1Bridge.State.v<N> by pattern (enumerate_state_sections) -- so any version the bridge
# publishes is found with no edit and no MCP restart, and with no version ceiling at all.
# SCAN_VERSIONS below is only a FALLBACK probe range for the (unexpected) case where
# namespace enumeration is unavailable; each probe is a cheap OpenFileMapping that returns
# immediately when the name is absent. Decoupled from LAYOUT_VERSION on purpose.
SCAN_VERSIONS = range(1, LAYOUT_VERSION + 1)  # inclusive of the current layout version
NAME_TEMPLATE = "{scope}\\AC1Bridge.State.v{version}"
NAME = "AC1Bridge.State.v<N>"  # label for error messages (version discovered at runtime)
# Several clients on one machine (#4238): instance n > 0 appends ".i<n>" to the section and input
# mutex names (AcBridge_InstanceName). These tools read this checkout's instance: AC_BRIDGE_INSTANCE
# (AC_BRIDGE_INSTANCE_ENV) when set, else the checkout's BridgeInstance setting
# (checkout_settings.py), else 0 -- the only one a single checkout uses.
INSTANCE_ENV = "AC_BRIDGE_INSTANCE"
MAX_INSTANCES = 16


def instance_name_suffix(instance):
    """'' for bridge instance 0, else '.i<n>' (AcBridge_InstanceName)."""
    return "" if instance == 0 else f".i{int(instance)}"


def instance_suffix():
    """The name suffix of this checkout's bridge instance (checkout_settings.bridge_instance).
    Raises ValueError for an AC_BRIDGE_INSTANCE the bridge would not accept (AcBridge_ParseInstance)."""
    import checkout_settings
    return instance_name_suffix(checkout_settings.bridge_instance())
MAX_OBJECTS = 8192
OBJ = 128                     # AcObject (v96: +weenie_class_id)
MAX_OVERRIDES = 8192
OVR = 12                      # AcTextureOverride: object_id, old_tex, new_tex
MAX_PART_SWAPS = 8192
SWAP = 24                     # AcPartSwap: mesh swap + source item/material provenance
MAX_PAL_SHIFTS = 2048
SHIFT = 12                    # AcPalShift: object_id, part_index, palette_index
MAX_PALETTES = 256   # v64: raised from 64 (crowded-scene palette overflow)
PAL_MAX_COLORS = 2048
PAL = 8 + 4 * PAL_MAX_COLORS  # AcPalette: base_did, num_colors, colors[2048]
FRAME_HDR = 128               # AcFrameHeader (v12: +AcLighting at offset 80)
OVR_OFF = FRAME_HDR + OBJ * MAX_OBJECTS   # overrides[] follow objects[] in each frame
SWAP_OFF = OVR_OFF + OVR * MAX_OVERRIDES  # part_swaps[] follow overrides[]
SHIFT_OFF = SWAP_OFF + SWAP * MAX_PART_SWAPS  # pal_shifts[] follow part_swaps[]
PAL_OFF = SHIFT_OFF + SHIFT * MAX_PAL_SHIFTS  # palettes[] follow pal_shifts[]
RADAR_OFF = PAL_OFF + PAL * MAX_PALETTES      # AcRadarFrame follows palettes[]
MAX_RADAR_CONTACTS = 512
RADAR_NAME_MAX = 64
RADAR_CONTACT = 108
RADAR_SIZE = 32 + RADAR_CONTACT * MAX_RADAR_CONTACTS
WEATHER_OFF = RADAR_OFF + RADAR_SIZE
WEATHER_SIZE = 48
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
MAX_PARTICLE_CELLS = 8192
PARTICLE_CELL_STATE_SIZE = 8
PARTICLE_CELL_FRAME_HEADER_SIZE = 16
PARTICLE_CELL_FRAME_OFF = PARTICLE_VISUAL_FRAME_OFF + PARTICLE_VISUAL_FRAME_SIZE
PARTICLE_CELL_FRAME_SIZE = PARTICLE_CELL_FRAME_HEADER_SIZE + MAX_PARTICLE_CELLS * PARTICLE_CELL_STATE_SIZE
SKY_OFF = PARTICLE_CELL_FRAME_OFF + PARTICLE_CELL_FRAME_SIZE  # AcSky appended in v94 (#1437)
MAX_CELESTIAL_BODIES = 8
CELESTIAL_BODY_SIZE = 16                    # AcCelestialBody: gfx_id + heading + arc_angle + transparent
SKY_SIZE = 16 + CELESTIAL_BODY_SIZE * MAX_CELESTIAL_BODIES  # AcSky header(16) + bodies[8]
FRAME = SKY_OFF + SKY_SIZE
CONTROL = 32

# ---- appended semantic channels (after the two double-buffered frames) ----
# These mirror bridge/tools/shmem_read.py EXACTLY. The --selftest cross-check
# (_assert_layout_matches_shmem_read) imports that module and asserts the offsets here
# agree, so the two Python mirrors can't drift apart unnoticed (and the chained
# INVENTORY_OFF/TOTAL catch an intermediate-struct size change). The AUTHORITATIVE
# contract is still shared/include/ac_bridge_protocol.h -- a coordinated wrong edit to
# both mirrors, or a header change, would pass the cross-check, so keep all three in sync.
# Unlike the frame region, each channel is a single self-seqed struct at an ABSOLUTE
# offset (NOT double-buffered), so channel reads index the offset directly with no
# active-buffer base. Offsets chain from INPUT_OFF (right after buffers[1]).
CHAT_COMMAND_MAX = 2048                      # AC_CHAT_COMMAND_MAX, incl NUL (v110; was 256)
INPUT_SIZE = 104 + CHAT_COMMAND_MAX          # AcInput 2152 (v110: chat_command widened; v54: logoff)
INPUT_OFF = CONTROL + 2 * FRAME              # AcInput appended after buffers[]
DEBUG_SIZE = 96                              # AcDebugControl (v13)
DEBUG_OFF = INPUT_OFF + INPUT_SIZE
OVERLAY_MAX_W = 1920
OVERLAY_MAX_H = 1080
OVERLAY_SIZE = 32 + OVERLAY_MAX_W * OVERLAY_MAX_H * 4  # AcOverlay hdr + BGRA pixels
OVERLAY_OFF = DEBUG_OFF + DEBUG_SIZE
MAX_MARKERS = 256
MARKER_SIZE = 152
MARKER_STRUCT = struct.Struct("<4I4f3f2I4f4If64s")
MARKERS_SIZE = 16 + MARKER_SIZE * MAX_MARKERS
MARKERS_OFF = OVERLAY_OFF + OVERLAY_SIZE
MAX_SCRIPT_EVENTS = 256
SCRIPT_EVENT_SIZE = 8
SCRIPT_EVENTS_SIZE = 16 + SCRIPT_EVENT_SIZE * MAX_SCRIPT_EVENTS
SCRIPT_EVENTS_OFF = MARKERS_OFF + MARKERS_SIZE
MAX_INVENTORY = 256
INV_ITEM_SIZE = 16                           # AcInventoryItem: iid, wield_loc, item_type, container
INVENTORY_SIZE = 16 + INV_ITEM_SIZE * MAX_INVENTORY
INVENTORY_OFF = SCRIPT_EVENTS_OFF + SCRIPT_EVENTS_SIZE  # AcInventory appended in v22
INVENTORY_META_RARITY = 1 << 8
INVENTORY_META_STRUCTURE = 1 << 9  # v104: node words 28-29 hold structure / max_structure
INVENTORY_META_COOLDOWN = 1 << 10  # v135: node word 30 holds cooldown_id (#2679)
INVENTORY_META_CLOTHING_PRIORITY = 1 << 11  # v140: node word 31 holds clothing_priority (#2914)
VITALS_SIZE = 16 + 3 * 8                      # AcVitals: 16-byte hdr + 3 x AcVitalPair(cur,max)
VITALS_OFF = INVENTORY_OFF + INVENTORY_SIZE   # AcVitals appended in v23
TELEPORT_SIZE = 32                            # AcTeleport (seq,flags,teleport_seq,dest_lb,dest_cell,held,
                                              # client_warp,_res[1]) -- client_warp took a _reserved word,
                                              # so the size is unchanged and this stayed layout-compatible
TELEPORT_OFF = VITALS_OFF + VITALS_SIZE       # AcTeleport appended in v27 (ADR 0012)
SELECTION_NAME_MAX = 64
SELECTION_SIZE = 16 + SELECTION_NAME_MAX      # AcSelection: 16-byte hdr + name[64]
SELECTION_OFF = TELEPORT_OFF + TELEPORT_SIZE  # AcSelection appended in v28 (ADR 0013)
MAX_UI_EVENTS = 256
UI_NAME_MAX = 40
UI_COMBAT_TEXT_MAX = 2048                     # v109: was 120
UI_CHAT_NAME_MAX = 40
UI_CHAT_TEXT_MAX = 2048                       # v109: was 128
UI_SYSTEM_TEXT_MAX = 2048                     # v109: was 176
# v118: AcUiSystemText's speaker fields, offsets within the event (the payload starts at +8).
UI_SYSTEM_TEXT_SPEAKER_OFF = 8 + 8 + UI_SYSTEM_TEXT_MAX   # speaker_iid, then u16 offset, u16 length
UI_SYSTEM_TEXT_SPEAKER_NAME_OFF = UI_SYSTEM_TEXT_SPEAKER_OFF + 8
# v126: AC_UI_EVENT_VITAL_CHANGE's AcUiVitalChange (vital, amount, name[UI_NAME_MAX]) and its AcUiVital ids.
UI_VITAL_CHANGE_SIZE = 8 + UI_NAME_MAX
VITAL_NAMES = {1: "health", 2: "stamina", 3: "mana"}
UI_APPRAISAL_NAME_MAX = 64
UI_APPRAISAL_SIZE = 2100                     # AcUiAppraisal: structured examine result
UI_EVENT_SIZE = 2120                          # AcUiEvent: type, flags, 2112-byte discriminated union (v109)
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
# v102 player-snapshot-only flags: header words 23/24 hold HeritageGroup / AetheriaBitfield,
# each meaningful only behind its bit (zero never stands in for unknown).
INVENTORY_SNAPSHOT_HERITAGE_KNOWN = 1 << 5
INVENTORY_SNAPSHOT_AETHERIA_KNOWN = 1 << 6
# v199: header words 25/26 hold Gender (STypeInt 113) / an AcPlayerKillerStatus, each behind its bit.
INVENTORY_SNAPSHOT_GENDER_KNOWN = 1 << 7
INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN = 1 << 8
INVENTORY_SNAPSHOT_KNOWN_FLAGS = (1 << 9) - 1
GENDER_NAMES = {1: "Male", 2: "Female"}
PLAYER_KILLER_STATUS_NAMES = {1: "Non-Player Killer", 2: "Player Killer", 3: "Player Killer Lite"}
# ACE HeritageGroup names (Source/ACE.Entity/Enum/HeritageGroup.cs).
HERITAGE_GROUP_NAMES = {
    1: "Aluvian", 2: "Gharundim", 3: "Sho", 4: "Viamontian", 5: "Shadowbound",
    6: "Gearknight", 7: "Tumerok", 8: "Lugian", 9: "Empyrean", 10: "Penumbraen",
    11: "Undead", 12: "Olthoi", 13: "OlthoiAcid",
}
EXTERNAL_MAX_NODES = 4096
EXTERNAL_MAX_DIRECT = 512
EXTERNAL_SNAPSHOT_HEADER_SIZE = 192
EXTERNAL_SNAPSHOT_SIZE = EXTERNAL_SNAPSHOT_HEADER_SIZE + INVENTORY_NODE_SIZE * EXTERNAL_MAX_NODES
VENDOR_ITEM_SIZE = 132
VENDOR_MAX_ITEMS = 4096
VENDOR_SNAPSHOT_HEADER_SIZE = 256
VENDOR_SNAPSHOT_SIZE = VENDOR_SNAPSHOT_HEADER_SIZE + VENDOR_ITEM_SIZE * VENDOR_MAX_ITEMS
ITEM_DETAIL_RECORD_SIZE = 1024
ITEM_DETAIL_MAX = 256
ITEM_DETAIL_SNAPSHOT_SIZE = 64 + ITEM_DETAIL_RECORD_SIZE * ITEM_DETAIL_MAX
INVENTORY_MAILBOX_SIZE = 256 + 16 * VENDOR_MAX_ITEMS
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
PREWORLD_EXTENSION_MAGIC = 0x30575041
PREWORLD_EXTENSION_SCHEMA = 3
PREWORLD_EXTENSION_HEADER_SIZE = 48
PREWORLD_IDENTITY_SIZE = 160
PREWORLD_MAX_IDENTITIES = 32
PREWORLD_SNAPSHOT_SIZE = 5216
PREWORLD_MAILBOX_SIZE = 64
PREWORLD_RESULT_CONTROL_SIZE = 32
PREWORLD_RESULT_SIZE = 64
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
PREWORLD_CREATION_EXTENSION_SIZE = 533960
PREWORLD_EXTENSION_SIZE = 539464
PREWORLD_EXTENSION_OFF = CHARACTER_EXTENSION_OFF + CHARACTER_EXTENSION_SIZE
PREWORLD_SNAPSHOT_OFF = PREWORLD_EXTENSION_OFF + PREWORLD_EXTENSION_HEADER_SIZE
PREWORLD_MAILBOX_OFF = PREWORLD_SNAPSHOT_OFF + PREWORLD_SNAPSHOT_SIZE
PREWORLD_RESULT_CONTROL_OFF = PREWORLD_MAILBOX_OFF + PREWORLD_MAILBOX_SIZE
PREWORLD_RESULT_OFF = PREWORLD_RESULT_CONTROL_OFF + PREWORLD_RESULT_CONTROL_SIZE
PREWORLD_CREATION_OFF = PREWORLD_RESULT_OFF + PREWORLD_RESULT_SIZE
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
ITEM_SHORTCUT_SNAPSHOT_KNOWN_FLAGS = (1 << 0) | (1 << 1)
ITEM_SHORTCUT_KNOWN_FLAGS = (1 << 0) | (1 << 1) | (1 << 2) | (1 << 3)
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
PLAYER_OPTION_COUNT = 53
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
# v60, ADR 0017 P9b1: bridge-owned echo for AcInput::use_seq (bridge writes, readers read).
USE_SEQ_STATUS_SIZE = 32
USE_SEQ_STATUS_OFF = CURSOR_STATE_OFF + CURSOR_STATE_SIZE
PREWORLD_OPERATION_NAMES = {
    "select": 1,
    "enter": 2,
    "shutdown": 3,
    "begin_create": 4,
    "apply_proposal": 5,
    "randomize": 6,
    "submit_create": 7,
    "confirm_unused_attributes": 8,
    "cancel_create": 9,
    "delete": 10,
}
PREWORLD_PROPOSAL_OPERATIONS = frozenset((5, 7, 8))
PREWORLD_DESTRUCTIVE_CREATION_OPERATIONS = frozenset((7, 8))
# ADR 0020 SELECT/ENTER availability bits + identity eligibility flag (mirror
# ac_bridge_protocol.h). ENTER performs the native SelectCharacter + EnterGame,
# so one ENTER is the whole login handshake -- there is no separate select step.
PREWORLD_AVAILABLE_SELECT = 1 << 0
PREWORLD_AVAILABLE_ENTER = 1 << 1
PREWORLD_IDENTITY_ENTER_ELIGIBLE = 1 << 2
# AcPreWorldDispatchState (mirror ac_bridge_protocol.h). A published terminal
# leaves the mailbox in DISPATCH_TERMINAL; the bridge (and recovery, on a
# re-inject) both stamp that state, and only the bridge retires it back to
# DISPATCH_NONE once the consumer acknowledges the result.
PREWORLD_DISPATCH_NONE = 0
PREWORLD_DISPATCH_TERMINAL = 3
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
MAGIC_SPELL_SIZE = 304
MAGIC_MAX_SPELLS = 4608
MAGIC_EFFECT_SIZE = 48
MAGIC_MAX_EFFECTS = 512
MAGIC_SNAPSHOT_SIZE = 1425472
MAGIC_EXTENSION_OFF = SOCIAL_EXTENSION_OFF + SOCIAL_EXTENSION_SIZE
MAGIC_EFFECTS_REL_OFF = 1400896
JOURNAL_CONTRACT_SIZE = 952
JOURNAL_MAX_CONTRACTS = 100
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
CONTRACT_ACTION_EXTENSION_SIZE = (CONTRACT_ACTION_STATE_SIZE +
                                  CONTRACT_ACTION_MAILBOX_SIZE)
CONTRACT_ACTION_EXTENSION_OFF = TITLE_EXTENSION_OFF + TITLE_EXTENSION_SIZE
CONTRACT_ACTION_STATE_OFF = CONTRACT_ACTION_EXTENSION_OFF
CONTRACT_ACTION_MAILBOX_OFF = (CONTRACT_ACTION_STATE_OFF +
                               CONTRACT_ACTION_STATE_SIZE)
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
# Map the WHOLE region (through the last appended channel), not just CONTROL + 2 frames
# -- otherwise the channel bytes are outside the view and unreadable (the old bug).
PARTICLE_EVENTS_OFF = CRAFTING_CONFIRMATION_OFF + CRAFTING_CONFIRMATION_SIZE
# AcActionExtension (v90, ADR 0043): MCP-owned in-world action mailbox. mailbox(2376)
# + result_control(32) + result(64) == 2472 (v110; 680 before), appended after the v85 particle ring.
ACTION_MAILBOX_SIZE = 64 + CHAT_COMMAND_MAX + 260 + 4  # header + chat + capture path + pad
ACTION_RESULT_CONTROL_SIZE = 32
ACTION_RESULT_SIZE = 64
ACTION_EXTENSION_SIZE = ACTION_MAILBOX_SIZE + ACTION_RESULT_CONTROL_SIZE + ACTION_RESULT_SIZE
ACTION_EXTENSION_OFF = PARTICLE_EVENTS_OFF + PARTICLE_EVENTS_SIZE
ACTION_MAILBOX_OFF = ACTION_EXTENSION_OFF
ACTION_RESULT_CONTROL_OFF = ACTION_MAILBOX_OFF + ACTION_MAILBOX_SIZE
ACTION_RESULT_OFF = ACTION_RESULT_CONTROL_OFF + ACTION_RESULT_CONTROL_SIZE
ANIMATION_MAX_PARTS = 128
ANIMATION_MAX_POSES = 4096
ANIMATION_PART_FRAME_SIZE = 32 + MAX_OBJECTS * 32 + ANIMATION_MAX_POSES * 32
ANIMATION_PARTS_OFF = ACTION_EXTENSION_OFF + ACTION_EXTENSION_SIZE
TRANSLUCENCY_MAX_OBJECTS = 256
TRANSLUCENCY_FRAME_SIZE = 16 + TRANSLUCENCY_MAX_OBJECTS * 20
TRANSLUCENCY_OFF = ANIMATION_PARTS_OFF + 2 * ANIMATION_PART_FRAME_SIZE
# v95 child attachments (issue #1504): AcAttachmentFrame x2 after the translucency frames.
ATTACHMENT_MAX_RECORDS = 256
ATTACHMENT_RECORD_SIZE = 44
ATTACHMENT_FRAME_SIZE = 16 + ATTACHMENT_MAX_RECORDS * ATTACHMENT_RECORD_SIZE
ATTACHMENTS_OFF = TRANSLUCENCY_OFF + 2 * TRANSLUCENCY_FRAME_SIZE
# v97 selection indicator: seq, flags, target_iid, color_rgba[4], sphere_center[3],
# sphere_radius, _reserved (48 bytes) after the attachment frames.
SELECTION_INDICATOR_SIZE = 48
SELECTION_INDICATOR_OFF = ATTACHMENTS_OFF + 2 * ATTACHMENT_FRAME_SIZE
SELECTION_INDICATOR_STRUCT = struct.Struct("<3I4f3ffI")
AC_SELECTION_INDICATOR_VALID = 1 << 0
AC_SELECTION_INDICATOR_DISPLAY_ON = 1 << 1
AC_SELECTION_INDICATOR_HAS_TARGET = 1 << 2
# v98 background appraisal (ADR 0046 P3-14b): the UE-written AcAppraisalRequest {iid, seq,
# _reserved[2]} then the bridge-written, seqlocked AcAppraisalAck {seq, bridge_epoch,
# request_seq, iid, result, _reserved[3]} after the selection indicator.
APPRAISAL_REQUEST_SIZE = 16
APPRAISAL_REQUEST_OFF = SELECTION_INDICATOR_OFF + SELECTION_INDICATOR_SIZE
APPRAISAL_REQUEST_STRUCT = struct.Struct("<4I")
APPRAISAL_ACK_SIZE = 32
APPRAISAL_ACK_OFF = APPRAISAL_REQUEST_OFF + APPRAISAL_REQUEST_SIZE
APPRAISAL_ACK_STRUCT = struct.Struct("<8I")
# AcAppraisalAckResult
APPRAISAL_ACK_RESULTS = {0: "none", 1: "sent", 2: "send_failed", 3: "not_in_world",
                         4: "invalid", 5: "faulted", 6: "deferred"}
# v107 (#1926): AcCharacterBuffSplit after the ack. Header {seq, schema, flags, player_iid,
# player_epoch, generation_lo, generation_hi, primary_count, vital_count, skill_count,
# enchantment_count, sweep_microseconds, _reserved[4]} then 6 + 3 + 64 records of
# {id, flags, i32 neutral_value, i32 helpful_delta, i32 harmful_delta} and a 4-byte tail.
BUFF_SPLIT_OFF = APPRAISAL_ACK_OFF + APPRAISAL_ACK_SIZE
BUFF_SPLIT_SIZE = 1528
BUFF_SPLIT_HEADER_STRUCT = struct.Struct("<16I")
BUFF_SPLIT_RECORD_STRUCT = struct.Struct("<2I3i")
BUFF_SPLIT_PRIMARIES_OFF = 64
BUFF_SPLIT_VITALS_OFF = BUFF_SPLIT_PRIMARIES_OFF + 6 * BUFF_SPLIT_RECORD_STRUCT.size
BUFF_SPLIT_SKILLS_OFF = BUFF_SPLIT_VITALS_OFF + 3 * BUFF_SPLIT_RECORD_STRUCT.size
BUFF_SPLIT_SCHEMA = 1
AC_CHARACTER_BUFF_SPLIT_VALID = 1 << 0
AC_CHARACTER_BUFF_SPLIT_DISABLED = 1 << 1
AC_CHARACTER_BUFF_SPLIT_OVERFLOW = 1 << 2
AC_CHARACTER_BUFF_SPLIT_UNKNOWN_SPELL = 1 << 3
AC_CHARACTER_BUFF_SPLIT_RECORD_VALID = 1 << 0
AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT = 1 << 1
# v112 (#2191): the UE-written, seqlocked AcSpellFavoriteRequest {seq, op, spell_id, tab, position,
# expected_tab_count, source_tab_plus_one (v133), _reserved} then the bridge-written, seqlocked AcSpellFavoriteAck {seq,
# bridge_epoch, request_seq, op, spell_id, tab, position, result, i32 observed_index,
# observed_count, _reserved[2]} after the buff split.
SPELL_FAVORITE_REQUEST_SIZE = 32
SPELL_FAVORITE_REQUEST_OFF = BUFF_SPLIT_OFF + BUFF_SPLIT_SIZE
SPELL_FAVORITE_REQUEST_STRUCT = struct.Struct("<8I")
SPELL_FAVORITE_ACK_SIZE = 48
SPELL_FAVORITE_ACK_OFF = SPELL_FAVORITE_REQUEST_OFF + SPELL_FAVORITE_REQUEST_SIZE
SPELL_FAVORITE_ACK_STRUCT = struct.Struct("<8IiI2I")
# AcSpellFavoriteOp / AcSpellFavoriteResult
SPELL_FAVORITE_OPS = {0: "none", 1: "place", 2: "remove", 3: "select_tab", 4: "append_to_tab",
                      5: "place_in_tab"}
SPELL_FAVORITE_RESULTS = {0: "none", 1: "applied", 2: "stale", 3: "not_learned", 4: "not_in_tab",
                          5: "invalid", 6: "not_in_world", 7: "unchanged", 8: "faulted",
                          9: "unavailable", 10: "already_in_tab"}
# v115 (#2199): the UE-written atomic {iid, seq, _reserved[2]} AcWorldNameRequest then the
# bridge-written, seqlocked AcWorldNameAck {seq, bridge_epoch, request_seq, iid, result, item_type,
# _reserved[2], char name[64]} after the spell-favorite ack.
WORLD_NAME_REQUEST_SIZE = 16
WORLD_NAME_REQUEST_OFF = SPELL_FAVORITE_ACK_OFF + SPELL_FAVORITE_ACK_SIZE
WORLD_NAME_REQUEST_STRUCT = struct.Struct("<4I")
WORLD_NAME_ACK_SIZE = 96
WORLD_NAME_ACK_OFF = WORLD_NAME_REQUEST_OFF + WORLD_NAME_REQUEST_SIZE
WORLD_NAME_ACK_STRUCT = struct.Struct("<8I64s")
WORLD_NAME_NAME_MAX = 64
# AcWorldNameResult
WORLD_NAME_RESULTS = {0: "none", 1: "named", 2: "unknown", 3: "not_in_world", 4: "invalid",
                      5: "unavailable", 6: "faulted"}
# v117: same slots and seqlock as item details; all earlier offsets remain fixed.
ITEM_EXAMINE_OFF = WORLD_NAME_ACK_OFF + WORLD_NAME_ACK_SIZE
ITEM_EXAMINE_RECORD_SIZE = 1544
ITEM_EXAMINE_SIZE = ITEM_EXAMINE_RECORD_SIZE * 256
# v128 (#2340): AcNameplateFrame x2 {u64 frame_index, count, flags, candidate_count, f32 max_range,
# _reserved[2]} then 64 x AcNameplateEntry {object_id, flags, f32 distance, _reserved, char name[64]},
# one per world buffer under that buffer's seqlock (like the attachment frames).
NAMEPLATE_MAX_ENTRIES = 64
NAMEPLATE_NAME_MAX = 64
NAMEPLATE_ENTRY_SIZE = 80
NAMEPLATE_FRAME_HEADER_SIZE = 32
NAMEPLATE_FRAME_SIZE = NAMEPLATE_FRAME_HEADER_SIZE + NAMEPLATE_MAX_ENTRIES * NAMEPLATE_ENTRY_SIZE
NAMEPLATES_OFF = ITEM_EXAMINE_OFF + ITEM_EXAMINE_SIZE
NAMEPLATE_FRAME_HEADER_STRUCT = struct.Struct("<QIIIf2I")
NAMEPLATE_ENTRY_STRUCT = struct.Struct("<IIfI64s")
AC_NAMEPLATE_FRAME_VALID = 1 << 0
AC_NAMEPLATE_FRAME_TRUNCATED = 1 << 1
AC_NAMEPLATE_RELATION_VALID = 1 << 0
AC_NAMEPLATE_ATTACKABLE = 1 << 1
AC_NAMEPLATE_PLAYER = 1 << 2
AC_NAMEPLATE_NAME_VALID = 1 << 3
# v134 (#2345 S2): AcScriptTypeEvents {seq, _reserved[3]} then 128 x AcScriptTypeEvent {object_id,
# script_type (PScriptType), f32 speed, client_ms}: SmartBox::HandlePlayScriptType's handled calls, QUEUED skipped.
MAX_SCRIPT_TYPE_EVENTS = 128
SCRIPT_TYPE_EVENT_SIZE = 16
SCRIPT_TYPE_EVENTS_SIZE = 16 + SCRIPT_TYPE_EVENT_SIZE * MAX_SCRIPT_TYPE_EVENTS
SCRIPT_TYPE_EVENTS_OFF = NAMEPLATES_OFF + 2 * NAMEPLATE_FRAME_SIZE
SCRIPT_TYPE_EVENT_STRUCT = struct.Struct("<IIfI")
# v135 (#2679): AcItemCooldowns {seq, flags, player_iid, count} then 32 x AcItemCooldown {cooldown_id,
# f32 duration, f32 remaining, _reserved}: the player's running item cooldown groups, seqlocked.
ITEM_COOLDOWN_MAX = 32
ITEM_COOLDOWN_SIZE = 16
ITEM_COOLDOWNS_SIZE = 16 + ITEM_COOLDOWN_SIZE * ITEM_COOLDOWN_MAX
ITEM_COOLDOWNS_OFF = SCRIPT_TYPE_EVENTS_OFF + SCRIPT_TYPE_EVENTS_SIZE
ITEM_COOLDOWN_STRUCT = struct.Struct("<IffI")
AC_ITEM_COOLDOWNS_VALID = 1 << 0
AC_ITEM_COOLDOWNS_TRUNCATED = 1 << 1
# v136 (#2836): AcClientDisplayRequest {seq, width, height, _reserved}, UE -> bridge, seqlocked.
CLIENT_DISPLAY_SIZE = 16
CLIENT_DISPLAY_OFF = ITEM_COOLDOWNS_OFF + ITEM_COOLDOWNS_SIZE
# v138 (#2902): AcServerDialogTransport {snapshot: seq, schema, flags, bridge_epoch, latest_serial, 3 reserved,
# 4 x {serial, kind, flags, server_type, server_context, text_length, answer_refusals, reserved, char[512]};
# response: 8 words}.
SERVER_DIALOG_TEXT_MAX = 512
SERVER_DIALOG_MAX = 4
SERVER_DIALOG_ENTRY_SIZE = 32 + SERVER_DIALOG_TEXT_MAX
SERVER_DIALOG_SNAPSHOT_SIZE = 32 + SERVER_DIALOG_MAX * SERVER_DIALOG_ENTRY_SIZE
SERVER_DIALOG_RESPONSE_SIZE = 32
SERVER_DIALOG_SIZE = SERVER_DIALOG_SNAPSHOT_SIZE + SERVER_DIALOG_RESPONSE_SIZE
SERVER_DIALOG_OFF = CLIENT_DISPLAY_OFF + CLIENT_DISPLAY_SIZE
# v139 (#2903): AcBarberExtension {session: 16 words; request: 16 words}.
BARBER_SIZE = 128
BARBER_OFF = SERVER_DIALOG_OFF + SERVER_DIALOG_SIZE
# v142 (#2892 P3): AcRetailCameraOverride {request: 12 words; status: 4 words}.
RETAIL_CAMERA_REQUEST_SIZE = 48
RETAIL_CAMERA_SIZE = 64
RETAIL_CAMERA_OFF = BARBER_OFF + BARBER_SIZE
RETAIL_CAMERA_STATUS_OFF = RETAIL_CAMERA_OFF + RETAIL_CAMERA_REQUEST_SIZE
RETAIL_CAMERA_REQUEST_STRUCT = struct.Struct("<III3f4ffI")
RETAIL_CAMERA_STATUS_STRUCT = struct.Struct("<IIII")
AC_RETAIL_CAMERA_ENABLED = 1 << 0
RETAIL_CAMERA_STATES = {0: "idle", 1: "holding", 2: "refused_pose", 3: "refused_indoor", 4: "unavailable"}
# v144 (#3019): AcTradeExtension {session: 32 words + 2 x 128 inventory nodes; request: 16 words}.
AC_TRADE_MAX_ITEMS = 128
TRADE_SESSION_HEADER_SIZE = 128
TRADE_SESSION_SIZE = TRADE_SESSION_HEADER_SIZE + 2 * AC_TRADE_MAX_ITEMS * 192
TRADE_REQUEST_SIZE = 64
TRADE_SIZE = TRADE_SESSION_SIZE + TRADE_REQUEST_SIZE
TRADE_OFF = RETAIL_CAMERA_OFF + RETAIL_CAMERA_SIZE
TRADE_REQUEST_OFF = TRADE_OFF + TRADE_SESSION_SIZE
TRADE_SESSION_STRUCT = struct.Struct("<16I64s")
TRADE_REQUEST_STRUCT = struct.Struct("<16I")
AC_TRADE_SESSION_VALID = 1 << 0
AC_TRADE_SESSION_OPEN = 1 << 1
AC_TRADE_SESSION_INITIATOR = 1 << 2
AC_TRADE_SESSION_ACCEPTED = 1 << 3
AC_TRADE_SESSION_PARTNER_ACCEPTED = 1 << 4
AC_TRADE_SESSION_SELF_OVERFLOW = 1 << 5
AC_TRADE_SESSION_PARTNER_OVERFLOW = 1 << 6
TRADE_OPERATIONS = {"open": 1, "add": 2, "accept": 3, "decline": 4, "reset": 5, "close": 6}
TRADE_RESULTS = {0: "none", 1: "sent", 2: "refused"}
TRADE_REFUSALS = {0: "none", 1: "stale", 2: "unavailable", 3: "not_trading", 4: "already_trading",
                  5: "not_peace", 6: "bad_target", 7: "not_carried", 8: "already_added", 9: "list_full",
                  10: "unknown_op", 11: "overflow"}
# v146 (#3209): AcSpellEndowmentExtension {state: 12 words + one AcActionBarSpell; request: 8 words}.
SPELL_ENDOWMENT_STATE_SIZE = 48 + ACTION_BAR_SPELL_SIZE
SPELL_ENDOWMENT_REQUEST_SIZE = 32
SPELL_ENDOWMENT_SIZE = SPELL_ENDOWMENT_STATE_SIZE + SPELL_ENDOWMENT_REQUEST_SIZE
SPELL_ENDOWMENT_OFF = TRADE_OFF + TRADE_SIZE
SPELL_ENDOWMENT_REQUEST_OFF = SPELL_ENDOWMENT_OFF + SPELL_ENDOWMENT_STATE_SIZE
SPELL_ENDOWMENT_STATE_STRUCT = struct.Struct("<12I")
SPELL_ENDOWMENT_REQUEST_STRUCT = struct.Struct("<8I")
AC_SPELL_ENDOWMENT_VALID = 1 << 0
AC_SPELL_ENDOWMENT_PRESENT = 1 << 1
SPELL_ENDOWMENT_OPERATIONS = {"select": 1, "cast": 2}
SPELL_ENDOWMENT_RESULTS = {0: "none", 1: "sent", 2: "refused"}
SPELL_ENDOWMENT_REFUSALS = {0: "none", 1: "stale", 2: "unavailable", 3: "not_open_tab", 4: "unknown_op"}
# v147 (#3225): AcMiniGameExtension {session: 32 words (12 piece icons) + 64 board bytes; request: 16 words}.
MINIGAME_SESSION_SIZE = 192
MINIGAME_REQUEST_SIZE = 64
MINIGAME_SIZE = MINIGAME_SESSION_SIZE + MINIGAME_REQUEST_SIZE
MINIGAME_OFF = SPELL_ENDOWMENT_OFF + SPELL_ENDOWMENT_SIZE
MINIGAME_REQUEST_OFF = MINIGAME_OFF + MINIGAME_SESSION_SIZE
MINIGAME_SESSION_STRUCT = struct.Struct("<6I2i4Ii3I12I4I64s")
MINIGAME_REQUEST_STRUCT = struct.Struct("<16I")
AC_MINIGAME_SCHEMA = 1
AC_MINIGAME_SESSION_VALID = 1 << 0
AC_MINIGAME_SESSION_SHOWN = 1 << 1
AC_MINIGAME_SESSION_IN_GAME = 1 << 2
AC_MINIGAME_SESSION_STALEMATE_OFFERED = 1 << 3
AC_MINIGAME_SESSION_CHECK = 1 << 4
AC_MINIGAME_PIECE_KIND_MASK = 7
AC_MINIGAME_PIECE_TEAM_ONE = 8
MINIGAME_STATES = {0: "not_playing", 1: "joining", 2: "waiting_to_start", 3: "my_turn", 4: "moving",
                   5: "opponent_turn"}
MINIGAME_PIECES = {0: "", 1: "pawn", 2: "rook", 3: "knight", 4: "bishop", 5: "queen", 6: "king"}
MINIGAME_OPERATIONS = {"move": 1, "stalemate": 2, "resign": 3, "close": 4}
MINIGAME_RESULTS = {0: "none", 1: "sent", 2: "refused"}
MINIGAME_REFUSALS = {0: "none", 1: "stale", 2: "unavailable", 3: "not_playing", 4: "not_your_turn",
                     5: "off_board", 6: "not_your_piece", 7: "illegal_move", 8: "unknown_op"}
MINIGAME_OUTCOMES = {0: "none", 1: "won", 2: "lost", 3: "stalemate", 4: "ended", 5: "resigned",
                     6: "join_refused"}
# v151 (#3449): AcPlayerMoveTo, 16 words.
PLAYER_MOVE_TO_SIZE = 64
PLAYER_MOVE_TO_OFF = MINIGAME_OFF + MINIGAME_SIZE
PLAYER_MOVE_TO_STRUCT = struct.Struct("<16I")
AC_PLAYER_MOVE_TO_SCHEMA = 1
AC_PLAYER_MOVE_TO_STALL_MS = 3000
AC_PLAYER_MOVE_TO_VALID = 1 << 0
AC_PLAYER_MOVE_TO_ACTIVE = 1 << 1
PLAYER_MOVE_TO_ENDS = {0: "none", 1: "ended", 2: "blocked", 3: "replaced"}
# v152 (#3490): AcWorldNameArt, 8 words.
WORLD_NAME_ART_SIZE = 32
WORLD_NAME_ART_OFF = PLAYER_MOVE_TO_OFF + PLAYER_MOVE_TO_SIZE
# v154 (#3698): AcRetailActionTransport, an 8-word header then 16 x {action, input_map, flags, _reserved}.
RETAIL_ACTION_RING = 16
RETAIL_ACTIONS_SIZE = 32 + 16 * RETAIL_ACTION_RING
RETAIL_ACTIONS_OFF = WORLD_NAME_ART_OFF + WORLD_NAME_ART_SIZE
RETAIL_ACTIONS_HEADER_STRUCT = struct.Struct("<8I")
RETAIL_ACTION_RESULTS = {0: "none", 1: "dispatched", 2: "not_in_world", 3: "no_input_map", 4: "unavailable",
                         5: "faulted", 6: "invalid"}
# v157 (#3832): AcItemUseTail, one 880-byte AcItemUseRecord per item-detail slot (AC_ITEM_DETAIL_MAX).
ITEM_USE_RECORD_SIZE = 880
ITEM_USE_OFF = RETAIL_ACTIONS_OFF + RETAIL_ACTIONS_SIZE
ITEM_USE_SIZE = ITEM_USE_RECORD_SIZE * 256
# v159 (#3987): AcBookExtension {session: 16 words, title[128], scribe_name[64], 100 x AcBookPage; request: 8 words}.
# AcBookPage is {flags, author_id, text_length, _reserved, author[64], text[2048]}.
AC_BOOK_SCHEMA = 1
AC_BOOK_MAX_PAGES = 100
AC_BOOK_PAGE_TEXT_MAX = 2048
AC_BOOK_AUTHOR_MAX = 64
AC_BOOK_TITLE_MAX = 128
BOOK_PAGE_SIZE = 16 + AC_BOOK_AUTHOR_MAX + AC_BOOK_PAGE_TEXT_MAX
BOOK_SESSION_HEADER_SIZE = 64 + AC_BOOK_TITLE_MAX + AC_BOOK_AUTHOR_MAX
BOOK_SESSION_SIZE = BOOK_SESSION_HEADER_SIZE + BOOK_PAGE_SIZE * AC_BOOK_MAX_PAGES
BOOK_REQUEST_SIZE = 32
BOOK_SIZE = BOOK_SESSION_SIZE + BOOK_REQUEST_SIZE
BOOK_OFF = ITEM_USE_OFF + ITEM_USE_SIZE
BOOK_REQUEST_OFF = BOOK_OFF + BOOK_SESSION_SIZE
BOOK_SESSION_STRUCT = struct.Struct("<10Ii5I")
BOOK_PAGE_STRUCT = struct.Struct("<4I")
BOOK_REQUEST_STRUCT = struct.Struct("<6IiI")
AC_BOOK_VALID = 1 << 0
AC_BOOK_OPEN = 1 << 1
AC_BOOK_SHOWN = 1 << 2
AC_BOOK_TRUNCATED = 1 << 3
AC_BOOK_REQUEST_PENDING = 1 << 4
BOOK_FLAGS = {AC_BOOK_VALID: "valid", AC_BOOK_OPEN: "open", AC_BOOK_SHOWN: "shown",
              AC_BOOK_TRUNCATED: "truncated", AC_BOOK_REQUEST_PENDING: "request_pending"}
AC_BOOK_PAGE_TEXT_INCLUDED = 1 << 0
AC_BOOK_PAGE_EDITABLE = 1 << 1
AC_BOOK_PAGE_TEXT_TRUNCATED = 1 << 2
AC_BOOK_PAGE_AUTHOR_TRUNCATED = 1 << 3
BOOK_PAGE_FLAGS = {AC_BOOK_PAGE_TEXT_INCLUDED: "text_included", AC_BOOK_PAGE_EDITABLE: "editable",
                   AC_BOOK_PAGE_TEXT_TRUNCATED: "text_truncated", AC_BOOK_PAGE_AUTHOR_TRUNCATED: "author_truncated"}
BOOK_OPERATIONS = {"show_page": 1, "close": 2, "set_page_text": 3}
BOOK_RESULTS = {0: "none", 1: "done", 2: "refused"}
BOOK_REFUSALS = {0: "none", 1: "stale", 2: "unavailable", 3: "not_open", 4: "no_page", 5: "unknown_op",
                 6: "not_editable", 7: "not_shown", 8: "pending", 9: "bad_text"}
# v160 (#3987): AcBookText {text_length, _reserved[3], text[2048]}, UE's page edit text (Windows-1252).
BOOK_TEXT_OFF = BOOK_OFF + BOOK_SIZE
BOOK_TEXT_SIZE = 16 + AC_BOOK_PAGE_TEXT_MAX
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
ORIGINAL_VIEW_ACTOR_ROOMS_SIZE = 2 * (8 + 8 * 512)
ORIGINAL_VIEW_LANDSCAPE_RADIUS_OFF = ORIGINAL_VIEW_ACTOR_ROOMS_OFF + ORIGINAL_VIEW_ACTOR_ROOMS_SIZE
RETAIL_UI_OFF = ORIGINAL_VIEW_LANDSCAPE_RADIUS_OFF + 4
RETAIL_UI_SIZE = (16 + 2 * 64 + 32 * 16) + 32
SELECTION_USE_OFF = RETAIL_UI_OFF + RETAIL_UI_SIZE
SELECTION_USE_SIZE = 16
SPELLBOOK_OFF = SELECTION_USE_OFF + SELECTION_USE_SIZE + 4  # preserve v184 alignment
SPELLBOOK_SIZE = 40 + 8 * 256 + 40  # snapshot header, levels, request
SELECTION_MANA_OFF = SPELLBOOK_OFF + SPELLBOOK_SIZE  # v186 AcSelectionMana
SELECTION_MANA_SIZE = 16
AC_SEL_MANA_VALID = 1 << 0
RETAIL_CHAT_HISTORY_OFF = SELECTION_MANA_OFF + SELECTION_MANA_SIZE
RETAIL_CHAT_HISTORY_SIZE = 4 + 24 + 5 * (4 + 8 * 10000)
RETAIL_CHAT_FILTERS_OFF = RETAIL_CHAT_HISTORY_OFF + RETAIL_CHAT_HISTORY_SIZE
RETAIL_CHAT_FILTERS_SIZE = 16 + 5 * 8
RETAIL_SPELL_FORMULA_SEED_OFF = RETAIL_CHAT_FILTERS_OFF + RETAIL_CHAT_FILTERS_SIZE
RETAIL_SPELL_FORMULA_SEED_SIZE = 16
RETAIL_UI_DISPLAY_OFF = RETAIL_SPELL_FORMULA_SEED_OFF + RETAIL_SPELL_FORMULA_SEED_SIZE
RETAIL_UI_DISPLAY_SIZE = 28 * 16
TOTAL = RETAIL_UI_DISPLAY_OFF + RETAIL_UI_DISPLAY_SIZE

# v61 audio: AcAudioControlFlags / AcAudioMode / AcAudioFaultCode (ac_bridge_protocol.h).
AC_AUDIO_HOOKS_INSTALLED = 1 << 0
AC_AUDIO_SUPPRESSED      = 1 << 1
AC_AUDIO_RING_DRAINED    = 1 << 2
AC_AUDIO_GATES_NEUTRAL   = 1 << 3
AC_AUDIO_EGRESS_CLEAN    = 1 << 4
AC_AUDIO_EMITTING        = 1 << 5
AC_AUDIO_FAULT           = 1 << 6
AC_AUDIO_READY_REPLAY = (AC_AUDIO_HOOKS_INSTALLED | AC_AUDIO_SUPPRESSED |
                         AC_AUDIO_RING_DRAINED | AC_AUDIO_GATES_NEUTRAL)
AC_AUDIO_READY_EMITTING = (AC_AUDIO_HOOKS_INSTALLED | AC_AUDIO_GATES_NEUTRAL |
                           AC_AUDIO_EMITTING)
AC_AUDIO_MODE_REPLAY   = 0
AC_AUDIO_MODE_EMITTING = 1
AC_AUDIO_MODE_REJECTED = 0xFFFFFFFF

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
AC_APPRAISAL_HAS_EXAMINE_TEXT = 1 << 13   # v156: examine_text holds examine_count entries
AC_APPRAISAL_EXAMINE_TRUNCATED = 1 << 14  # v156: the panel wrote more than examine_text holds

# v156 (#3804): AcUiAppraisal.examine_text, the words retail's player or creature examine panel set: entries
# packed back to back as kind (u8), tone (u8), label NUL, value NUL (AcUiExamineEntryKind / AcUiExamineTone).
UI_EXAMINE_TEXT_MAX = 1880
UI_EXAMINE_KIND = {1: "title", 2: "heritage", 3: "profession", 4: "pk_status", 5: "allegiance",
                   6: "species", 7: "line"}


def decode_examine_text(blob, count):
    """The packed examine_text entries as dicts {kind, tone, label, value}; stops at a malformed entry."""
    entries = []
    at = 0
    for _ in range(count):
        if at + 2 > len(blob):
            break
        kind, tone = blob[at], blob[at + 1]
        label_end = blob.find(b"\0", at + 2)
        value_end = blob.find(b"\0", label_end + 1) if label_end >= 0 else -1
        if value_end < 0:
            break
        entries.append({"kind": UI_EXAMINE_KIND.get(kind, kind), "tone": tone,
                        "label": blob[at + 2:label_end].decode("utf-8", errors="replace"),
                        "value": blob[label_end + 1:value_end].decode("utf-8", errors="replace")})
        at = value_end + 1
    return entries


OBJ_FLAG = {1: "player", 2: "creature", 4: "item", 8: "door", 16: "visible", 32: "solid",
            64: "nodraw", 128: "lights_active", 256: "static_placement",
            512: "house_hook", 1024: "house_hook_empty", 2048: "house_hook_owned",
            4096: "portal", 8192: "lifestone", 16384: "switch", 32768: "missile", 65536: "vendor"}
FRAME_FLAG = {1: "truncated", 2: "in_world", 4: "overrides_truncated",
              8: "part_swaps_truncated", 16: "palettes_truncated", 32: "standard_object_textures"}
AC_FRAME_IN_WORLD = 1 << 1
