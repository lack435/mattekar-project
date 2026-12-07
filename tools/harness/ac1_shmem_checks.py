"""ac1_shmem offline validators (check_*) over the journal dataclasses."""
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


def check_lighting(lighting: "Lighting") -> list[str]:
    """Structural lighting invariants from the protocol contract (ac_bridge_protocol.h):
    sun_direction is TO-sun and non-unit (its length is the intensity, live mid-day
    ~0.635); sun_color is ARGB packed writer-side with A=0xFF; ambient_color is
    acclient's final flat world-ambient term. SmartBox source color and level are
    carried independently when AC_LIGHTING_AMBIENT_VALID is set. Returns
    human-readable errors (empty = OK)."""
    errors: list[str] = []
    if not math.isfinite(lighting.game_time) or lighting.game_time < 0.0:
        errors.append(f"lighting game_time {lighting.game_time!r} is not a valid clock value")
    if lighting.flags & ~AC_LIGHTING_KNOWN_FLAGS:
        errors.append(f"lighting flags 0x{lighting.flags:08X} set unknown bits")
    if any(not math.isfinite(v) for v in lighting.sun_dir):
        errors.append(f"lighting sun_dir {lighting.sun_dir} is not finite")
    elif lighting.flags & AC_LIGHTING_STATE_VALID:
        # No lower bound: the intensity decays toward zero at dusk/night while
        # state remains valid, including an exactly zero sun at night.
        intensity = math.sqrt(sum(v * v for v in lighting.sun_dir))
        if intensity > 100.0:
            errors.append(
                f"lighting sun intensity {intensity:.6f} outside plausible range "
                "(client scales the to-sun vector; live mid-day is ~0.635)"
            )
        if (lighting.sun_color >> 24) & 0xFF != 0xFF:
            errors.append(
                f"lighting sun_color 0x{lighting.sun_color:08X} alpha is not 0xFF "
                "(writer packs clamped floats with A=0xFF)"
            )
        if (lighting.ambient_color >> 24) & 0xFF != 0xFF:
            errors.append(
                f"lighting ambient_color 0x{lighting.ambient_color:08X} alpha is not 0xFF"
            )
    if lighting.flags & AC_LIGHTING_RECOMPOSE_PENDING and not (
        lighting.flags & AC_LIGHTING_STATE_VALID
    ):
        errors.append("lighting recompose-pending flag requires a valid lighting state")
    if lighting.flags & AC_LIGHTING_AMBIENT_VALID:
        if not lighting.flags & AC_LIGHTING_STATE_VALID:
            errors.append("lighting authored ambient requires a valid lighting state")
        if not (math.isfinite(lighting.ambient_level) and 0.0 <= lighting.ambient_level <= 1.0):
            errors.append(
                f"lighting ambient_level {lighting.ambient_level!r} outside SmartBox 0..1"
            )
        if (lighting.ambient_source_color >> 24) & 0xFF != 0xFF:
            errors.append(
                f"lighting ambient_source_color 0x{lighting.ambient_source_color:08X} "
                "alpha is not 0xFF"
            )
        if math.isfinite(lighting.ambient_level):
            for shift, name in ((16, "red"), (8, "green"), (0, "blue")):
                source = (lighting.ambient_source_color >> shift) & 0xFF
                composed = (lighting.ambient_color >> shift) & 0xFF
                expected = int(source * lighting.ambient_level + 0.5)
                if abs(composed - expected) > 1:
                    errors.append(
                        f"lighting flat ambient {name}={composed} does not match "
                        f"source {source} * level {lighting.ambient_level:.6f} "
                        f"(expected {expected})"
                    )
    return errors


def object_stance(anim_state: int) -> int:
    return (anim_state >> 16) & 0xFFFF


def check_overlay_dims(width: int, height: int, pitch: int, nbytes: int) -> list[str]:
    """Overlay contract checks shared by the live reader, fixture validation,
    and the synthetic publisher. Returns human-readable errors (empty = OK)."""
    errors: list[str] = []
    if width > OVERLAY_MAX_W or height > OVERLAY_MAX_H:
        errors.append(f"overlay dimensions exceed contract: {width}x{height}")
    if width and pitch < width * 4:
        errors.append(f"overlay pitch {pitch} is smaller than width*4 ({width * 4})")
    need = pitch * height
    if need > OVERLAY_MAX_BYTES:
        errors.append(f"overlay payload {need} exceeds {OVERLAY_MAX_BYTES} bytes")
    if nbytes != need:
        errors.append(f"overlay has {nbytes} pixel bytes, expected {need}")
    return errors


def check_vitals(vitals: "Vitals") -> list[str]:
    """Structural vitals invariants from the protocol contract (ac_bridge_protocol.h):
    when INVALID (pre-world / char-select / fault) the payload is "unknown" and must not
    be presented, so we only assert structure. When VALID, each vital is a (current, max)
    pair with current <= max and a fill fraction clamped to [0,1] (max == 0 is a
    no-valid-bar case a reader must guard). Returns human-readable errors (empty = OK)."""
    errors: list[str] = []
    if vitals.flags & ~AC_VITALS_VALID:
        errors.append(f"vitals flags 0x{vitals.flags:08X} set unknown bits")
    if not vitals.valid:
        # Unknown: a well-behaved bridge zeroes the payload on the invalid publish, but
        # readers must not interpret the numbers regardless, so nothing else to assert.
        return errors
    if vitals.player_iid == 0:
        errors.append("vitals VALID but player_iid is 0")
    for name, pair in (("health", vitals.health), ("stamina", vitals.stamina), ("mana", vitals.mana)):
        cur, mx = pair
        if mx > 0 and cur > mx:
            errors.append(f"vitals {name} current {cur} exceeds max {mx}")
    return errors


def check_teleport(teleport: "Teleport") -> list[str]:
    """Structural teleport/load-handshake invariants from the protocol contract
    (ac_bridge_protocol.h, AcTeleport, v27). AC_TP_ACTIVE means the bridge is currently
    withholding the client's load-complete ack, so a valid destination landblock must be
    known for UE's ue_ready match to release it; while inactive the fields may be zero
    (nothing in flight). Returns human-readable errors (empty = OK)."""
    errors: list[str] = []
    if teleport.flags & ~AC_TP_KNOWN_FLAGS:
        errors.append(f"teleport flags 0x{teleport.flags:08X} set unknown bits")
    if teleport.client_in_portal_space and not teleport.client_mode_valid:
        errors.append("teleport CLIENT_PORTAL set without CLIENT_MODE_VALID")
    if teleport.active and teleport.dest_landblock == 0:
        errors.append("teleport ACTIVE but dest_landblock is 0 (ue_ready could never match)")
    # client_warp is meaningful only under its flag; the bridge zeroes it otherwise. This is a CONTRACT
    # check, not a guard against a bad m_fViewDistFOV read: the bridge clamps to [0,1] before publishing, so
    # a misread arrives as a plausible in-range value and sails through here -- only a writer that breaks
    # the contract (or shmem corruption) trips it. Cheap, and it pins the range the UE side relies on.
    if teleport.client_warp_valid and not (0.0 <= teleport.client_warp <= 1.0):
        errors.append(f"teleport client_warp {teleport.client_warp} outside [0,1] while AC_TP_CLIENT_WARP set")
    return errors


def check_selection(selection: "Selection") -> list[str]:
    """Structural selection invariants from the protocol contract (ac_bridge_protocol.h):
    when INVALID (pre-world / fault) the payload is "unknown" and must not be presented, so we
    only assert structure. When VALID, HAS_TARGET must agree with a nonzero selected_iid, health
    only rides on a target, and a present health fraction is clamped to [0,1]. Returns
    human-readable errors (empty = OK)."""
    errors: list[str] = []
    if selection.flags & ~AC_SEL_KNOWN_FLAGS:
        errors.append(f"selection flags 0x{selection.flags:08X} set unknown bits")
    if not selection.valid:
        # Unknown: readers present nothing regardless of the numbers, so nothing to assert.
        return errors
    if selection.has_target and selection.selected_iid == 0:
        errors.append("selection HAS_TARGET set but selected_iid is 0")
    if not selection.has_target and selection.selected_iid != 0:
        errors.append(f"selection selected_iid 0x{selection.selected_iid:08X} nonzero but HAS_TARGET clear")
    if selection.health_valid and not selection.has_target:
        errors.append("selection HEALTH_VALID set without HAS_TARGET")
    if selection.health_valid and not (
        math.isfinite(selection.health_fraction) and 0.0 <= selection.health_fraction <= 1.0
    ):
        errors.append(
            f"selection health_fraction {selection.health_fraction!r} outside [0,1]"
        )
    return errors


def check_radar(radar: "RadarFrame") -> list[str]:
    """Structural native-radar invariants from protocol v32. INVALID means the
    retail semantic source was unavailable and its payload must not be used."""
    errors: list[str] = []
    if radar.flags & ~AC_RADAR_KNOWN_FLAGS:
        errors.append(f"radar flags 0x{radar.flags:08X} set unknown bits")
    if len(radar.contacts) > MAX_RADAR_CONTACTS:
        errors.append(
            f"radar contact count {len(radar.contacts)} exceeds {MAX_RADAR_CONTACTS}"
        )
    if not radar.valid:
        return errors
    if radar.player_object_id == 0:
        errors.append("radar VALID but player_object_id is 0")
    if radar.source_count < len(radar.contacts):
        errors.append(
            f"radar source_count {radar.source_count} smaller than visible contact count "
            f"{len(radar.contacts)}"
        )
    if not (math.isfinite(radar.range) and radar.range >= 1.0):
        errors.append(f"radar range {radar.range!r} is not finite or below 1")
    if not math.isfinite(radar.heading_degrees):
        errors.append(f"radar heading {radar.heading_degrees!r} is not finite")
    if radar.coordinates_valid and not radar.coordinates_enabled:
        errors.append("radar coordinates VALID but CoordinatesOnRadar is disabled")
    if radar.coordinates_valid and not (
        math.isfinite(radar.coordinate_east_west) and
        math.isfinite(radar.coordinate_north_south)
    ):
        errors.append(
            "radar coordinate values are not both finite while coordinates are VALID"
        )
    visible2 = (radar.range - 1.0) ** 2
    selected = 0
    for index, contact in enumerate(radar.contacts):
        if contact.flags & ~AC_RADAR_CONTACT_KNOWN_FLAGS:
            errors.append(
                f"radar contact {index} flags 0x{contact.flags:08X} set unknown bits"
            )
        selected += int(contact.selected)
        if contact.object_id == 0:
            errors.append(f"radar contact {index} object_id is 0")
        if any(not math.isfinite(v) for v in contact.relative):
            errors.append(f"radar contact {index} relative position is not finite")
        elif contact.relative[0] ** 2 + contact.relative[1] ** 2 >= visible2:
            errors.append(
                f"radar contact {index} violates strict (range-1)^2 visibility test"
            )
        if any(not math.isfinite(v) or v < 0.0 or v > 1.0 for v in contact.color_rgba):
            errors.append(f"radar contact {index} RGBA is outside finite [0,1]")
    if selected > 1:
        errors.append(f"radar has {selected} selected contacts; expected at most one")
    return errors


def check_weather(weather: "Weather") -> list[str]:
    """Structural invariants for the v40 client-authored weather snapshot."""
    errors: list[str] = []
    if weather.flags & ~AC_WEATHER_KNOWN_FLAGS:
        errors.append(f"weather flags 0x{weather.flags:08X} set unknown bits")
    if not weather.valid:
        return errors
    if weather.kind not in (AC_WEATHER_KIND_CLEAR, AC_WEATHER_KIND_CLOUDY,
                            AC_WEATHER_KIND_RAIN):
        errors.append(f"weather kind {weather.kind} is unknown")
    for name, value in (("rain_intensity", weather.rain_intensity),
                        ("cloud_coverage", weather.cloud_coverage)):
        if not math.isfinite(value) or not 0.0 <= value <= 1.0:
            errors.append(f"weather {name} {value!r} outside finite [0,1]")
    if any(not math.isfinite(v) for v in (weather.wind_x, weather.wind_y,
                                           weather.fog_near, weather.fog_far)):
        errors.append("weather wind/fog payload contains a non-finite value")
    if weather.fog_near < 0.0 or weather.fog_far < weather.fog_near:
        errors.append(
            f"weather fog range {weather.fog_near}..{weather.fog_far} is invalid"
        )
    if weather.kind != AC_WEATHER_KIND_RAIN and weather.rain_intensity != 0.0:
        errors.append("non-rain weather carries nonzero rain_intensity")
    if weather.storm_capable and weather.kind == AC_WEATHER_KIND_CLEAR:
        errors.append("weather STORM_CAPABLE set for a clear kind")
    return errors


def check_action_bar(action_bar: "ActionBarFrame") -> list[str]:
    """Structural invariants for the client-authored v35 action-bar snapshot."""
    errors: list[str] = []
    if action_bar.flags & ~AC_ACTION_BAR_KNOWN_FLAGS:
        errors.append(f"action bar flags 0x{action_bar.flags:08X} set unknown bits")
    if len(action_bar.tabs) > ACTION_BAR_TAB_COUNT:
        errors.append(f"action bar has {len(action_bar.tabs)} tabs; max is {ACTION_BAR_TAB_COUNT}")
    if len(action_bar.spells) > ACTION_BAR_MAX_SPELLS:
        errors.append(
            f"action bar has {len(action_bar.spells)} spells; max is {ACTION_BAR_MAX_SPELLS}"
        )
    if not action_bar.valid:
        return errors
    expected = {
        1: AC_ACTION_BAR_PRESENTATION_NONE,
        2: AC_ACTION_BAR_PRESENTATION_MELEE,
        4: AC_ACTION_BAR_PRESENTATION_MISSILE,
        8: AC_ACTION_BAR_PRESENTATION_SPELL,
    }
    if action_bar.combat_mode not in expected:
        errors.append(f"action bar combat_mode {action_bar.combat_mode} is unknown")
    elif action_bar.presentation != expected[action_bar.combat_mode]:
        errors.append(
            f"action bar mode {action_bar.combat_mode} disagrees with presentation "
            f"{action_bar.presentation}"
        )
    combat_expected = action_bar.presentation in (
        AC_ACTION_BAR_PRESENTATION_MELEE, AC_ACTION_BAR_PRESENTATION_MISSILE
    ) or action_bar.combat.power_bar_mode == AC_POWER_BAR_JUMP
    # #3990: each part reads on its own, so either may be missing; a combat part only where one belongs.
    if action_bar.combat_valid and not combat_expected:
        errors.append(
            f"action bar combat bar is valid in presentation {action_bar.presentation}"
        )
    combat = action_bar.combat
    if action_bar.combat_valid:
        if combat.flags & ~AC_COMBAT_BAR_KNOWN_FLAGS:
            errors.append(f"combat bar flags 0x{combat.flags:08X} set unknown bits")
        valid_heights = (AC_ATK_HEIGHT_HIGH, AC_ATK_HEIGHT_MEDIUM, AC_ATK_HEIGHT_LOW)
        if combat.power_bar_mode == AC_POWER_BAR_JUMP:
            valid_heights += (AC_ATK_HEIGHT_UNDEF,)
        if combat.attack_height not in valid_heights:
            errors.append(f"combat bar attack height {combat.attack_height} is invalid")
        if combat.power_bar_mode not in (0, 1, 2, 3):
            errors.append(f"combat bar power mode {combat.power_bar_mode} is invalid")
        powers = (combat.desired_power, combat.charge_power,
                  combat.requested_power, combat.queued_power)
        if any(not math.isfinite(value) or value < 0.0 or value > 1.0 for value in powers):
            errors.append("combat bar powers are outside finite [0,1]")
    elif combat != CombatBar():
        errors.append("combat bar payload is nonzero without COMBAT_VALID")
    if not action_bar.spells_valid:
        if (action_bar.truncated or action_bar.active_tab or action_bar.tabs or action_bar.spells or
                action_bar.source_spell_count):
            errors.append("action bar spell payload is nonzero without SPELLS_VALID")
        return errors
    if len(action_bar.tabs) != ACTION_BAR_TAB_COUNT:
        errors.append(
            f"action bar SPELLS_VALID with {len(action_bar.tabs)} tabs; expected "
            f"{ACTION_BAR_TAB_COUNT}"
        )
    if not 0 <= action_bar.active_tab < ACTION_BAR_TAB_COUNT:
        errors.append(f"action bar active_tab {action_bar.active_tab} outside [0,7]")
    if action_bar.source_spell_count < len(action_bar.spells):
        errors.append(
            f"action bar source count {action_bar.source_spell_count} below copied count "
            f"{len(action_bar.spells)}"
        )
    loss = action_bar.source_spell_count > len(action_bar.spells)
    if loss != action_bar.truncated:
        errors.append(
            f"action bar truncation flag {action_bar.truncated} disagrees with source/copied "
            f"{action_bar.source_spell_count}/{len(action_bar.spells)}"
        )
    cursor = 0
    source_total = 0
    for index, tab in enumerate(action_bar.tabs):
        if tab.first_spell != cursor:
            errors.append(
                f"action bar tab {index} starts at {tab.first_spell}; expected contiguous {cursor}"
            )
        if tab.copied_count > tab.source_count:
            errors.append(
                f"action bar tab {index} copied {tab.copied_count} exceeds source {tab.source_count}"
            )
        end = tab.first_spell + tab.copied_count
        if end > len(action_bar.spells):
            errors.append(f"action bar tab {index} range ends at {end} beyond copied spells")
        elif (tab.selected_spell_id and tab.copied_count == tab.source_count and
              tab.selected_spell_id not in {
            spell.spell_id for spell in action_bar.spells[tab.first_spell:end]
        }):
            errors.append(
                f"action bar tab {index} selected spell 0x{tab.selected_spell_id:08X} "
                "is not a copied favorite"
            )
        cursor = end
        source_total += tab.source_count
    if cursor != len(action_bar.spells):
        errors.append(f"action bar tab ranges cover {cursor} spells; copied {len(action_bar.spells)}")
    if source_total != action_bar.source_spell_count:
        errors.append(
            f"action bar tab source total {source_total} != header {action_bar.source_spell_count}"
        )
    for index, spell in enumerate(action_bar.spells):
        if spell.spell_id == 0:
            errors.append(f"action bar spell {index} has zero id")
        if spell.flags & ~AC_ACTION_SPELL_KNOWN_FLAGS:
            errors.append(f"action bar spell {index} flags 0x{spell.flags:08X} set unknown bits")
        if not 0 <= spell.icon_power_level <= 10:
            errors.append(
                f"action bar spell {index} icon power {spell.icon_power_level} outside [0,10]"
            )
        if spell.metadata_valid and not spell.name:
            errors.append(f"action bar spell {index} metadata is valid but name is empty")
        if spell.metadata_valid and spell.icon_id >> 24 != 0x06:
            errors.append(
                f"action bar spell {index} icon 0x{spell.icon_id:08X} is not a 0x06 texture DID"
            )
        floats = (spell.recovery_interval, spell.cooldown_duration, spell.cooldown_remaining)
        if any(not math.isfinite(value) or value < 0.0 for value in floats):
            errors.append(f"action bar spell {index} has invalid recovery/cooldown values {floats}")
        if spell.cooldown_active and not (
            spell.cooldown_duration > 0.0 and
            0.0 < spell.cooldown_remaining <= spell.cooldown_duration
        ):
            errors.append(
                f"action bar spell {index} COOLDOWN_ACTIVE with "
                f"{spell.cooldown_remaining}/{spell.cooldown_duration}"
            )
        if not spell.cooldown_active and (
            spell.cooldown_duration != 0.0 or spell.cooldown_remaining != 0.0
        ):
            errors.append(f"action bar spell {index} has cooldown values without ACTIVE")
    return errors


def check_ui_events(frame: "UiEventsFrame") -> list[str]:
    """Structural UI-event ring invariants: the retained tail's first_seq matches seq - count,
    the count is within the ring, and each typed record is self-consistent (COMBAT carries a
    combat payload with a clamped health fraction and no damage on an evasion, or verbatim retail
    prose with no fabricated damage fields; APPRAISAL carries a flagged structured payload). Unknown
    future types are tolerated (forward-compatible); a
    published NONE slot is not. Returns human-readable errors (empty = OK)."""
    errors: list[str] = []
    if len(frame.events) > MAX_UI_EVENTS:
        errors.append(f"ui event count {len(frame.events)} exceeds {MAX_UI_EVENTS}")
    expected_first = (frame.seq - len(frame.events)) & 0xFFFFFFFF
    if frame.first_seq != expected_first:
        errors.append(f"ui events first_seq {frame.first_seq} != expected {expected_first}")
    for index, event in enumerate(frame.events):
        if event.type == AC_UI_EVENT_NONE:
            errors.append(f"ui event {index} has NONE type (published slot must be typed)")
        elif event.type == AC_UI_EVENT_COMBAT:
            if event.flags & ~AC_UI_COMBAT_KNOWN_FLAGS:
                errors.append(f"ui event {index} combat flags 0x{event.flags:08X} set unknown bits")
            combat = event.combat
            if combat is None:
                errors.append(f"ui event {index} is COMBAT but carries no combat payload")
                continue
            if not (math.isfinite(combat.health_fraction) and 0.0 <= combat.health_fraction <= 1.0):
                errors.append(
                    f"ui event {index} combat health_fraction {combat.health_fraction!r} outside [0,1]"
                )
            if event.evasion and (
                combat.amount != 0
                or combat.damage_type != 0
                or combat.health_fraction != 0.0
                or combat.hit_part not in (0, -1)
            ):
                errors.append(
                    f"ui event {index} is EVASION but carries damage "
                    f"(amount={combat.amount}, damage_type=0x{combat.damage_type:X}, "
                    f"health_fraction={combat.health_fraction!r}, hit_part={combat.hit_part})"
                )
            if event.combat_text:
                if not combat.text:
                    errors.append(f"ui event {index} is COMBAT_TEXT but text is empty")
                if (combat.other_iid != 0 or combat.damage_type != 0 or combat.amount != 0
                        or combat.health_fraction != 0.0 or combat.hit_part not in (0, -1)
                        or combat.name):
                    errors.append(
                        f"ui event {index} is COMBAT_TEXT but carries structured damage fields")
        elif event.type == AC_UI_EVENT_APPRAISAL:
            appraisal = event.appraisal
            if appraisal is None or appraisal.iid == 0:
                errors.append(f"ui event {index} is APPRAISAL but has no/zero iid")
                continue
            if event.flags != 0:
                errors.append(
                    f"ui event {index} appraisal event flags 0x{event.flags:08X} must be 0"
                )
            if appraisal.flags & ~AC_APPRAISAL_KNOWN_FLAGS:
                errors.append(
                    f"ui event {index} appraisal flags 0x{appraisal.flags:08X} set unknown bits"
                )
            if len(appraisal.armor_mods) != AC_UI_ARMOR_MOD_COUNT:
                errors.append(
                    f"ui event {index} appraisal armor_mods has {len(appraisal.armor_mods)} "
                    f"values, expected {AC_UI_ARMOR_MOD_COUNT}"
                )
            elif appraisal.has_armor and not all(
                math.isfinite(mod) for mod in appraisal.armor_mods
            ):
                errors.append(f"ui event {index} appraisal armor_mods contains non-finite values")
            if appraisal.has_name:
                if not appraisal.name:
                    errors.append(f"ui event {index} appraisal HAS_NAME set but name is empty")
                if "\0" in appraisal.name:
                    errors.append(f"ui event {index} appraisal name contains NUL")
                if len(appraisal.name.encode("utf-8")) >= UI_APPRAISAL_NAME_MAX:
                    errors.append(
                        f"ui event {index} appraisal name does not fit "
                        f"{UI_APPRAISAL_NAME_MAX - 1} UTF-8 bytes"
                    )
            present_floats = []
            if appraisal.has_weapon:
                present_floats.extend((
                    ("damage_variance", appraisal.damage_variance),
                    ("damage_mod", appraisal.damage_mod),
                    ("weapon_offense", appraisal.weapon_offense),
                ))
            if appraisal.has_weapon_defense:
                present_floats.append(("weapon_defense", appraisal.weapon_defense))
            for label, value in present_floats:
                if not math.isfinite(value):
                    errors.append(
                        f"ui event {index} appraisal {label} {value!r} is non-finite"
                    )
            if appraisal.has_creature:
                for label, current, maximum in (
                    ("health", appraisal.creature_health, appraisal.creature_health_max),
                    ("stamina", appraisal.creature_stamina, appraisal.creature_stamina_max),
                    ("mana", appraisal.creature_mana, appraisal.creature_mana_max),
                ):
                    if current > maximum:
                        errors.append(
                            f"ui event {index} appraisal creature {label} {current}/{maximum} "
                            "has current above max"
                        )
        elif event.type == AC_UI_EVENT_CHAT:
            chat = event.chat
            if chat is None:
                errors.append(f"ui event {index} is CHAT but carries no chat payload")
                continue
            if event.flags & ~AC_UI_CHAT_KNOWN_FLAGS:
                errors.append(f"ui event {index} chat flags 0x{event.flags:08X} set unknown bits")
            if not chat.text:
                errors.append(f"ui event {index} chat text is empty")
            if len(chat.sender_name.encode("utf-8")) >= UI_CHAT_NAME_MAX:
                errors.append(f"ui event {index} chat sender name exceeds wire field")
            if len(chat.text.encode("utf-8")) >= UI_CHAT_TEXT_MAX:
                errors.append(f"ui event {index} chat text exceeds wire field")
        elif event.type == AC_UI_EVENT_VITAL_CHANGE:
            vital_change = event.vital_change
            if vital_change is None:
                errors.append(f"ui event {index} is VITAL_CHANGE but carries no payload")
                continue
            if event.flags & ~AC_UI_VITAL_CHANGE_KNOWN_FLAGS:
                errors.append(f"ui event {index} vital-change flags 0x{event.flags:08X} set unknown bits")
            if vital_change.vital not in (AC_UI_VITAL_HEALTH, AC_UI_VITAL_STAMINA, AC_UI_VITAL_MANA):
                errors.append(f"ui event {index} vital-change vital {vital_change.vital} is not a vital")
            if vital_change.amount < 0:
                errors.append(f"ui event {index} vital-change amount {vital_change.amount} is negative")
            if len(vital_change.name.encode("utf-8")) >= UI_NAME_MAX:
                errors.append(f"ui event {index} vital-change name exceeds wire field")
    return errors
