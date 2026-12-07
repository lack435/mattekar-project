#pragma once
#include <stdint.h>
#include "ac_bridge_protocol.h"

// Production policy for the v112 spell-favorite editing channel (ADR 0035 P1, #2191), its v116
// tab selection (#2227), its v119 append to another tab (#2196) and its v133 place on any tab with an
// optional source tab (#2590), kept free of
// Win32 and game calls so bridge/tests/spell_favorite_channel_test.cpp exercises the same decisions
// the bridge makes. The native side (action_bar_capture.cpp AcBridge_TickSpellFavoriteOperations)
// reads the request through its seqlock, reads the open tab, asks SpellFavoritePlan what to do,
// makes at most one native call, re-reads the tab and asks SpellFavoritePostCheck what happened.

// The request's sequence. The first stable (even) sequence seen only LATCHES, so a request left in
// shared memory by an earlier bridge or UE session is never replayed at attach; an odd sequence is
// a write in progress and is ignored; each later change is one request, answered exactly once.
struct SpellFavoriteChannel {
    uint32_t last_seq;
    bool initialized;

    SpellFavoriteChannel() : last_seq(0), initialized(false) {}

    void Reset() { initialized = false; }

    bool Consume(uint32_t seq) {
        if (seq & 1u) return false;
        if (!initialized) {
            last_seq = seq;
            initialized = true;
            return false;
        }
        if (seq == last_seq) return false;
        last_seq = seq;
        return true;
    }
};

// What the bridge sees when it answers a request.
struct SpellFavoriteState {
    bool available;          // the feature is on: prologues matched and no call has faulted
    bool in_world;
    bool spell_presentation; // magic stance with the spell bar shown, and its open tab readable
    uint32_t active_tab;     // the open tab (meaningful only with spell_presentation)
    const uint32_t* ids;     // the open tab's favorites, in order
    uint32_t count;
    int learned;             // PLACE: 1 learned, 0 not learned, -1 the spellbook could not be read
};

// The answer before any call. result NONE means "make the native call"; then native_position is
// the position to pass, and expected_index / expected_count are what the tab must show afterwards.
struct SpellFavoritePlanResult {
    uint32_t result;
    uint32_t native_position;
    int32_t expected_index;  // PLACE: the spell's index afterwards; REMOVE: -1
    uint32_t expected_count;
    int32_t current_index;   // the spell's index before (-1 = absent)
};

static inline int32_t AcSpellFavorite_IndexOf(const uint32_t* ids, uint32_t count, uint32_t spell_id) {
    if (!ids) return -1;
    for (uint32_t index = 0; index < count; ++index) {
        if (ids[index] == spell_id) return static_cast<int32_t>(index);
    }
    return -1;
}

static inline uint32_t AcSpellFavorite_Occurrences(const uint32_t* ids, uint32_t count, uint32_t spell_id) {
    uint32_t found = 0;
    if (!ids) return 0;
    for (uint32_t index = 0; index < count; ++index) {
        if (ids[index] == spell_id) ++found;
    }
    return found;
}

// Retail semantics (gmSpellcastingUI::AddSpellShortcut -> SpellCastSubMenu::AddFavorite, proven
// live in re/offsets/action-bar.md "Editing favorites"): insert before position; position == count
// appends; a spell already in the tab is removed first, so an old index below position lands at
// position - 1. A move onto the spell's own place changes nothing and is answered UNCHANGED.
static inline SpellFavoritePlanResult AcSpellFavorite_Plan(uint32_t op, uint32_t spell_id, uint32_t tab,
                                                           uint32_t position, uint32_t expected_tab_count,
                                                           const SpellFavoriteState& state) {
    SpellFavoritePlanResult plan{};
    plan.result = AC_SPELL_FAVORITE_RESULT_NONE;
    plan.expected_index = -1;
    plan.current_index = -1;
    plan.expected_count = state.count;
    if ((op != AC_SPELL_FAVORITE_OP_PLACE && op != AC_SPELL_FAVORITE_OP_REMOVE) || spell_id == 0 ||
        tab >= AC_ACTION_BAR_TAB_COUNT) {
        plan.result = AC_SPELL_FAVORITE_RESULT_INVALID;
        return plan;
    }
    if (!state.available) {
        plan.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
        return plan;
    }
    if (!state.in_world) {
        plan.result = AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD;
        return plan;
    }
    if (!state.spell_presentation || tab != state.active_tab || state.count != expected_tab_count ||
        (state.count && !state.ids)) {
        plan.result = AC_SPELL_FAVORITE_RESULT_STALE;
        return plan;
    }
    plan.current_index = AcSpellFavorite_IndexOf(state.ids, state.count, spell_id);
    if (op == AC_SPELL_FAVORITE_OP_REMOVE) {
        if (plan.current_index < 0) {
            plan.result = AC_SPELL_FAVORITE_RESULT_NOT_IN_TAB;
            return plan;
        }
        plan.expected_count = state.count - 1u;
        return plan;
    }
    if (position > state.count) {
        plan.result = AC_SPELL_FAVORITE_RESULT_INVALID;
        return plan;
    }
    if (state.learned == 0) {
        plan.result = AC_SPELL_FAVORITE_RESULT_NOT_LEARNED;
        return plan;
    }
    if (state.learned < 0) {
        plan.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
        return plan;
    }
    const bool moves = plan.current_index >= 0;
    plan.expected_index = static_cast<int32_t>(position);
    if (moves && static_cast<uint32_t>(plan.current_index) < position) --plan.expected_index;
    if (moves && plan.expected_index == plan.current_index) {
        plan.result = AC_SPELL_FAVORITE_RESULT_UNCHANGED;
        return plan;
    }
    plan.expected_count = moves ? state.count : state.count + 1u;
    plan.native_position = position;
    return plan;
}

// SELECT_TAB (v116, #2227): open `tab` the way a click on retail's tab number does
// (re/offsets/action-bar.md "Selecting a tab"). result NONE means "make the call". Out of magic
// stance it is STALE: retail's tab keys do nothing there and the bar is hidden. The tab already open
// is UNCHANGED, with nothing called. Uses only available, in_world, spell_presentation, active_tab.
static inline uint32_t AcSpellTab_Plan(uint32_t tab, const SpellFavoriteState& state) {
    if (tab >= AC_ACTION_BAR_TAB_COUNT) return AC_SPELL_FAVORITE_RESULT_INVALID;
    if (!state.available) return AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
    if (!state.in_world) return AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD;
    if (!state.spell_presentation) return AC_SPELL_FAVORITE_RESULT_STALE;
    if (tab == state.active_tab) return AC_SPELL_FAVORITE_RESULT_UNCHANGED;
    return AC_SPELL_FAVORITE_RESULT_NONE;
}

// After the SELECT_TAB call: APPLIED only when OpenTab said it opened a tab and the open tab now
// reads back as `tab`; anything else is FAULTED and the bridge stops selecting tabs.
static inline uint32_t AcSpellTab_PostCheck(uint32_t tab, bool opened, bool readable, uint32_t open_tab) {
    return opened && readable && open_tab == tab ? AC_SPELL_FAVORITE_RESULT_APPLIED
                                                 : AC_SPELL_FAVORITE_RESULT_FAULTED;
}

// The tab button id OpenTab takes for tab 0..7 (gmSpellcastingUI::GetNextTabID, RVA 0x0C6400), or 0.
static inline uint32_t AcSpellTab_ButtonId(uint32_t tab) {
    if (tab < 7u) return 0x100000A3u + tab;
    return tab == 7u ? 0x100005C2u : 0u;
}

// APPEND_TO_TAB (v119, #2196): append spell_id to `tab`, a tab other than the open one, as a drop on
// that tab's number does in retail (SpellCastSubMenu::AddFavorite(spell, -1, true) on its submenu;
// re/offsets/action-bar.md "Dropping on a tab number"). Here state.ids / state.count are the TARGET
// tab's favorites; active_tab is the open tab. result NONE means "make the call" (native_position is
// unused: the call passes -1); then the target must hold the spell exactly once, last, at count + 1.
// The open tab is STALE (UE drops there through PLACE); a spell already on the target is
// ALREADY_IN_TAB (retail would move it to the end; the bar refuses instead).
static inline SpellFavoritePlanResult AcSpellFavorite_PlanAppend(uint32_t spell_id, uint32_t tab,
                                                                 uint32_t expected_tab_count,
                                                                 const SpellFavoriteState& state) {
    SpellFavoritePlanResult plan{};
    plan.result = AC_SPELL_FAVORITE_RESULT_NONE;
    plan.expected_index = -1;
    plan.current_index = -1;
    plan.expected_count = state.count;
    if (spell_id == 0 || tab >= AC_ACTION_BAR_TAB_COUNT) {
        plan.result = AC_SPELL_FAVORITE_RESULT_INVALID;
        return plan;
    }
    if (!state.available) {
        plan.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
        return plan;
    }
    if (!state.in_world) {
        plan.result = AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD;
        return plan;
    }
    if (!state.spell_presentation || tab == state.active_tab || state.count != expected_tab_count ||
        (state.count && !state.ids)) {
        plan.result = AC_SPELL_FAVORITE_RESULT_STALE;
        return plan;
    }
    plan.current_index = AcSpellFavorite_IndexOf(state.ids, state.count, spell_id);
    if (plan.current_index >= 0) {
        plan.result = AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB;
        return plan;
    }
    if (state.learned == 0) {
        plan.result = AC_SPELL_FAVORITE_RESULT_NOT_LEARNED;
        return plan;
    }
    if (state.learned < 0) {
        plan.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
        return plan;
    }
    plan.expected_index = static_cast<int32_t>(state.count);
    plan.expected_count = state.count + 1u;
    plan.native_position = 0xFFFFFFFFu;
    return plan;
}

// After the APPEND_TO_TAB call: APPLIED only when the target holds the spell once, last, at the
// planned count, and the open tab is still the one open before with its count unchanged.
static inline uint32_t AcSpellFavorite_PostCheckAppend(uint32_t spell_id, const SpellFavoritePlanResult& plan,
                                                       const uint32_t* ids, uint32_t count, bool readable,
                                                       bool open_tab_unchanged) {
    if (!open_tab_unchanged) return AC_SPELL_FAVORITE_RESULT_FAULTED;
    if (!readable || count != plan.expected_count || (count && !ids)) return AC_SPELL_FAVORITE_RESULT_FAULTED;
    return AcSpellFavorite_Occurrences(ids, count, spell_id) == 1 &&
        AcSpellFavorite_IndexOf(ids, count, spell_id) == plan.expected_index
        ? AC_SPELL_FAVORITE_RESULT_APPLIED : AC_SPELL_FAVORITE_RESULT_FAULTED;
}

// After the call: APPLIED only when the tab shows exactly what the plan expected (PLACE: the spell
// exactly once, at expected_index; REMOVE: the spell gone), with the expected count. Anything else
// is FAULTED: the client did something this channel does not model, so the bridge stops editing.
static inline uint32_t AcSpellFavorite_PostCheck(uint32_t op, uint32_t spell_id, const SpellFavoritePlanResult& plan,
                                                 const uint32_t* ids, uint32_t count, bool readable) {
    if (!readable || count != plan.expected_count || (count && !ids)) return AC_SPELL_FAVORITE_RESULT_FAULTED;
    const uint32_t occurrences = AcSpellFavorite_Occurrences(ids, count, spell_id);
    if (op == AC_SPELL_FAVORITE_OP_REMOVE) {
        return occurrences == 0 ? AC_SPELL_FAVORITE_RESULT_APPLIED : AC_SPELL_FAVORITE_RESULT_FAULTED;
    }
    return occurrences == 1 && AcSpellFavorite_IndexOf(ids, count, spell_id) == plan.expected_index
        ? AC_SPELL_FAVORITE_RESULT_APPLIED : AC_SPELL_FAVORITE_RESULT_FAULTED;
}

// PLACE_IN_TAB (v133, #2590): the Split spell bar's edit on a tab that need not be open
// (re/offsets/action-bar.md "Split spell bars"): AddFavorite(&subMenus[tab], spell, position, true),
// optionally after RemoveSpellFromMenu on a source tab in the same EndScene. The target's list
// arrives in `target` (state.ids / count / active_tab / flags as usual); the source's list, when there
// is one, in source_ids / source_count. result NONE means "make the calls": remove from the source
// first when has_source, then AddFavorite at target.native_position (the clamped position).
struct SpellFavoritePlaceInTabPlan {
    SpellFavoritePlanResult target;  // the target tab: index and count afterwards, native position
    bool has_source;
    uint32_t source_tab;
    int32_t source_index;            // the spell's index on the source before (-1 = absent)
    uint32_t source_expected_count;  // the source's count afterwards
};

static inline SpellFavoritePlaceInTabPlan AcSpellFavorite_PlanPlaceInTab(
    uint32_t spell_id, uint32_t tab, uint32_t position, uint32_t expected_tab_count, uint32_t source_tab_plus_one,
    const SpellFavoriteState& target, const uint32_t* source_ids, uint32_t source_count, bool source_readable) {
    SpellFavoritePlaceInTabPlan plan{};
    plan.target.result = AC_SPELL_FAVORITE_RESULT_NONE;
    plan.target.expected_index = -1;
    plan.target.current_index = -1;
    plan.target.expected_count = target.count;
    plan.has_source = source_tab_plus_one != 0;
    plan.source_tab = plan.has_source ? source_tab_plus_one - 1u : 0u;
    plan.source_index = -1;
    plan.source_expected_count = source_count;
    if (spell_id == 0 || tab >= AC_ACTION_BAR_TAB_COUNT ||
        (plan.has_source && (plan.source_tab >= AC_ACTION_BAR_TAB_COUNT || plan.source_tab == tab))) {
        plan.target.result = AC_SPELL_FAVORITE_RESULT_INVALID;
        return plan;
    }
    if (!target.available) {
        plan.target.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
        return plan;
    }
    if (!target.in_world) {
        plan.target.result = AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD;
        return plan;
    }
    if (!target.spell_presentation || target.count != expected_tab_count || (target.count && !target.ids) ||
        (plan.has_source && (!source_readable || (source_count && !source_ids)))) {
        plan.target.result = AC_SPELL_FAVORITE_RESULT_STALE;
        return plan;
    }
    plan.target.current_index = AcSpellFavorite_IndexOf(target.ids, target.count, spell_id);
    if (plan.has_source) {
        plan.source_index = AcSpellFavorite_IndexOf(source_ids, source_count, spell_id);
        if (plan.source_index < 0) {
            plan.target.result = AC_SPELL_FAVORITE_RESULT_NOT_IN_TAB;
            return plan;
        }
        if (plan.target.current_index >= 0) {
            plan.target.result = AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB;
            return plan;
        }
    }
    if (target.learned == 0) {
        plan.target.result = AC_SPELL_FAVORITE_RESULT_NOT_LEARNED;
        return plan;
    }
    if (target.learned < 0) {
        plan.target.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
        return plan;
    }
    // ACE clamps a position past the end to an append; the bridge clamps it the same way, so the
    // client list and the server list agree.
    const uint32_t clamped = position > target.count ? target.count : position;
    const bool moves = plan.target.current_index >= 0;
    plan.target.expected_index = static_cast<int32_t>(clamped);
    if (moves && static_cast<uint32_t>(plan.target.current_index) < clamped) --plan.target.expected_index;
    if (moves && plan.target.expected_index == plan.target.current_index) {
        plan.target.result = AC_SPELL_FAVORITE_RESULT_UNCHANGED;
        return plan;
    }
    plan.target.expected_count = moves ? target.count : target.count + 1u;
    plan.target.native_position = clamped;
    if (plan.has_source) plan.source_expected_count = source_count - 1u;
    return plan;
}

// After the PLACE_IN_TAB calls: APPLIED only when the target holds the spell once at the planned index
// and count, the source (when there is one) no longer holds it and lost exactly one, and the open tab
// is still the one open before. Anything else is FAULTED and the bridge stops placing.
static inline uint32_t AcSpellFavorite_PostCheckPlaceInTab(uint32_t spell_id, const SpellFavoritePlaceInTabPlan& plan,
                                                           const uint32_t* ids, uint32_t count, bool readable,
                                                           const uint32_t* source_ids, uint32_t source_count,
                                                           bool source_readable, bool open_tab_unchanged) {
    if (!open_tab_unchanged || !readable || count != plan.target.expected_count || (count && !ids)) {
        return AC_SPELL_FAVORITE_RESULT_FAULTED;
    }
    if (AcSpellFavorite_Occurrences(ids, count, spell_id) != 1 ||
        AcSpellFavorite_IndexOf(ids, count, spell_id) != plan.target.expected_index) {
        return AC_SPELL_FAVORITE_RESULT_FAULTED;
    }
    if (plan.has_source &&
        (!source_readable || source_count != plan.source_expected_count || (source_count && !source_ids) ||
         AcSpellFavorite_Occurrences(source_ids, source_count, spell_id) != 0)) {
        return AC_SPELL_FAVORITE_RESULT_FAULTED;
    }
    return AC_SPELL_FAVORITE_RESULT_APPLIED;
}
