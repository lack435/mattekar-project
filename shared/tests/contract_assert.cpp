// Compile-only test: including the contract triggers its static_assert layout
// checks. CI compiles this for BOTH x86 and x64 so the shared-memory ABI is
// proven identical across the bridge (32-bit) / UE+MCP (64-bit) boundary.
#include "ac_bridge_protocol.h"
// The shared journal PRODUCER core, compiled here for both arches so the rules the
// x86 bridge and the x64 UE writer must agree on are proven to compile identically.
#include "ac_cursor_cert_producer.h"
// The OS-free cursor-artwork fingerprint, compiled here so the C hash is proven to
// match the checked-in known vector (and thus the Python mirror) on both arches.
#include "ac_cursor_fingerprint.h"
// The native session <-> x86 Decal sidecar contracts (action pipe and overlay section).
#include "ac_decal_action_channel.h"
#include "ac_decal_overlay.h"

int main() {
    // Touch the helpers so they are type-checked too (not just the structs).
    AcBridgeShared s = {};
    s.spellbook.request.operation = AC_SPELLBOOK_SET_FILTER;
    s.spellbook.request.id = 1u;
    s.spellbook.request.value = 1;
    (void)AcSpellbook_ValidRequest(&s.spellbook.request);
    s.spellbook.snapshot.filters = AcSpellbook_ApplyFilter(
        s.spellbook.snapshot.filters, s.spellbook.request.id, s.spellbook.request.value);
    s.control.active_index = 0;
    AcBridgeFrame* back = AcBridge_WriterBack(&s);
    (void)back;
    // Exercise v24 sit and the v25/v26 one-shot helpers so all compile paths type-check.
    s.input.buttons = AC_IN_SIT;
    (void)AcBridge_RequestAnimationEmote(&s, AC_ANIMATION_EMOTE_NOD);
    (void)AcBridge_RequestSpellCast(&s, 0x00000006u); // v26 one-shot cast channel
    (void)AcBridge_RequestSpellSelection(&s, 0x00000031u); // v34 native favorite selection
    (void)AcBridge_RequestFavoriteSpellCast(&s, 0x00000031u); // v34 correlated select+cast
    (void)AcBridge_RequestAttackPower(&s, 0.5f); // v35 client-owned combat slider
    AcBridge_VitalsBegin(&s.vitals);
    s.vitals.flags = AC_VITALS_VALID;
    s.vitals.health.current = 100;
    s.vitals.health.max = 110;
    AcBridge_VitalsEnd(&s.vitals);
    // v27 teleport/load-handshake channel + readiness helper.
    AcBridge_PublishReady(&s, 0xA9B4u);
    AcBridge_TeleportBegin(&s.teleport);
    s.teleport.flags = AC_TP_ACTIVE;
    s.teleport.dest_landblock = 0x016Cu;
    AcBridge_TeleportEnd(&s.teleport);
    // v29 ADR 0013 UI channels: selection snapshot + structured semantic UI-event ring.
    AcBridge_SelectionBegin(&s.selection);
    s.selection.flags = AC_SEL_VALID | AC_SEL_HAS_TARGET | AC_SEL_HEALTH_VALID;
    s.selection.selected_iid = 0x80000002u;
    s.selection.health_fraction = 0.5f;
    AcBridge_SelectionEnd(&s.selection);
    AcUiEvent ev;
    ev.type = AC_UI_EVENT_COMBAT;
    ev.flags = AC_UI_COMBAT_OUTGOING | AC_UI_COMBAT_CRITICAL;
    ev.u.combat.other_iid = 0x80000002u;
    ev.u.combat.damage_type = 0x2u; // PIERCE_DAMAGE_TYPE (DAMAGE_TYPE mask; see re/chorizite)
    ev.u.combat.amount = 9;
    ev.u.combat.health_fraction = 0.2143f;
    ev.u.combat.hit_part = -1;
    AcBridge_UiEventsPush(&s.ui_events, &ev);
    ev.type = AC_UI_EVENT_APPRAISAL;
    ev.flags = 0;
    ev.u.appraisal.iid = 0x80000002u;
    ev.u.appraisal.flags = AC_APPRAISAL_SUCCESS | AC_APPRAISAL_HAS_NAME
                         | AC_APPRAISAL_HAS_ARMOR_LEVEL;
    ev.u.appraisal.armor_level = 30;
    AcBridge_UiEventsPush(&s.ui_events, &ev);
    // v35 ADR 0013 action-bar channel (v34 spells + v35 combat child).
    AcBridge_ActionBarBegin(&s.action_bar);
    s.action_bar.flags = AC_ACTION_BAR_VALID | AC_ACTION_BAR_SPELLS_VALID;
    s.action_bar.combat_mode = 8;
    s.action_bar.presentation = AC_ACTION_BAR_PRESENTATION_SPELL;
    s.action_bar.active_tab = 0;
    s.action_bar.tab_count = AC_ACTION_BAR_TAB_COUNT;
    s.action_bar.spell_count = 1;
    s.action_bar.source_spell_count = 1;
    s.action_bar.tabs[0].copied_count = 1;
    s.action_bar.tabs[0].source_count = 1;
    s.action_bar.spells[0].spell_id = 0x31;
    s.action_bar.spells[0].icon_id = 0x060029C7;
    s.action_bar.spells[0].icon_power_level = 1;
    AcBridge_ActionBarEnd(&s.action_bar);
    AcBridge_ActionBarBegin(&s.action_bar);
    s.action_bar.flags = AC_ACTION_BAR_VALID | AC_ACTION_BAR_SPELLS_VALID |
                         AC_ACTION_BAR_COMBAT_VALID;
    s.action_bar.combat_mode = 2;
    s.action_bar.presentation = AC_ACTION_BAR_PRESENTATION_MELEE;
    s.action_bar.combat.flags = AC_COMBAT_BAR_BUILDING |
                                AC_COMBAT_BAR_USE_CHARGE_OPTION;
    s.action_bar.combat.attack_height = AC_ATK_HEIGHT_MEDIUM;
    s.action_bar.combat.power_bar_mode = 1;
    s.action_bar.combat.desired_power = 0.5f;
    s.action_bar.combat.charge_power = 0.7f;
    AcBridge_ActionBarEnd(&s.action_bar);
    // v40 ADR 0015 client-authored weather snapshot.
    s.buffers[0].weather.flags = AC_WEATHER_VALID | AC_WEATHER_ENABLED |
                                 AC_WEATHER_STORM_CAPABLE;
    s.buffers[0].weather.day_group_index = 3;
    s.buffers[0].weather.kind = AC_WEATHER_KIND_RAIN;
    s.buffers[0].weather.rain_intensity = 0.95f;
    // ADR 0024 cursor-conformance journal ABI (a separate runner mapping). Touch the
    // small control/event records so their layout is type-checked here too; the full
    // AcCursorCertJournal is ~384 KiB and is never stack-allocated.
    AcCursorCertControl cert = {};
    cert.magic = AC_CURSOR_CERT_MAGIC;
    cert.version = AC_CURSOR_CERT_PROTOCOL_VERSION;
    cert.producer_count = AC_CURSOR_CERT_PRODUCER_COUNT;
    cert.ring_capacity = AC_CURSOR_CERT_RING_CAPACITY;
    cert.event_size = (uint32_t)sizeof(AcCursorCertEvent);
    AcCursorCertEvent cert_event = {};
    cert_event.boundary = AC_CURSOR_CERT_BOUNDARY_CLIENT;
    cert_event.producer = AC_CURSOR_CERT_PRODUCER_BRIDGE;
    cert_event.phase = AC_CURSOR_CERT_PHASE_ACTION;
    cert_event.event_flags = AC_CURSOR_CERT_EVENT_SYNTHETIC;
    cert_event.mode = AC_CURSOR_MODE_COMBAT;
    cert_event.cursor_type = AC_CURSOR_CERT_WIN32_KIND_CUSTOM;
    cert_event.repeat_count = 1u;
    // Touch the WIN32-boundary fields + validity flags so their layout is type-
    // checked on both arches (they are unused/zero at the UE boundary today).
    cert_event.fingerprint = 0ull;
    cert_event.owner_window = 0ull;
    cert_event.event_flags |= AC_CURSOR_CERT_EVENT_WIN32_FINGERPRINT_VALID;
    cert_event.event_flags |= AC_CURSOR_CERT_EVENT_WIN32_SHOWING_VALID;
    cert_event.event_flags |= AC_CURSOR_CERT_EVENT_WIN32_RESOLVER_HIDDEN;
    // Ownership sub-flags live in the reserved ownership_flags slot.
    cert_event.ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_ORIGINAL_VIEW;
    cert_event.ownership_flags |= AC_CURSOR_CERT_OWNERSHIP_SAMPLE_VALID;
    (void)cert;
    (void)cert_event;
    // Type-check the producer core on this arch. Attached to a null journal it is
    // inert by contract, which is exactly what makes it safe to exercise here: no
    // mapping exists in a compile-only test.
    AcCursorCertWriter producer;
    producer.Attach(nullptr, AC_CURSOR_CERT_PRODUCER_UE, 0u, 1u);
    if (producer.Attached()) return 1;
    if (producer.Begin(AC_CURSOR_CERT_BOUNDARY_UE, 1u) != nullptr) return 1;
    // A null-journal Commit records nothing: DROPPED, not a coalesced/opened success.
    if (producer.Commit(1u) != AC_CURSOR_CERT_COMMIT_DROPPED) return 1;
    unsigned int gen = 0xDEADBEEFu;
    if (producer.CurrentGeneration(gen)) return 1;  // not attached -> false, gen untouched
    if (gen != 0xDEADBEEFu) return 1;
    unsigned int gen2 = 0xDEADBEEFu, phase2 = 0xFEEDBEEFu;
    if (producer.CurrentGenerationAndPhase(gen2, phase2)) return 1;  // not attached -> false
    if (gen2 != 0xDEADBEEFu || phase2 != 0xFEEDBEEFu) return 1;      // outs untouched
    producer.Flush(1u);
    producer.Detach();
    if (!AcCursorCert_ControlIsJoinable(&cert, cert.token_hash)) return 1;
    // Type-check the fingerprint signature on both arches (this file is compile-only
    // in CI). The VALUE-vs-known-vector assertion is in the runnable
    // shared/tests/cursor_fingerprint_test.cpp, which CI compiles AND executes.
    {
        const unsigned char mask[4] = { 0x00u, 0x11u, 0x22u, 0x33u };
        volatile uint64_t fp =
            AcCursorFingerprint_Hash(0u, 0u, 0u, 32u, 64u, mask, 4u, 0, 0u);
        (void)fp;
    }
    return 0;
}
