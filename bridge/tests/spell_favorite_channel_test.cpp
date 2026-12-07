// spell_favorite_channel_test.cpp -- v112 spell-favorite editing policy (ADR 0035 P1, #2191), the
// v116 tab selection (#2227), the v119 append to another tab (#2196) and the v133 place on any tab
// with an optional source tab (#2590).
#include "spell_favorite_channel.h"

static SpellFavoriteState Open(const uint32_t* ids, uint32_t count) {
    SpellFavoriteState state{};
    state.available = true;
    state.in_world = true;
    state.spell_presentation = true;
    state.active_tab = 0;
    state.ids = ids;
    state.count = count;
    state.learned = 1;
    return state;
}

static uint32_t Result(uint32_t op, uint32_t spell, uint32_t tab, uint32_t position, uint32_t expected,
                       const SpellFavoriteState& state) {
    return AcSpellFavorite_Plan(op, spell, tab, position, expected, state).result;
}

int main() {
    const uint32_t PLACE = AC_SPELL_FAVORITE_OP_PLACE;
    const uint32_t REMOVE = AC_SPELL_FAVORITE_OP_REMOVE;

    // Latching: attach only latches, an odd (in-progress) sequence is ignored, each change is one
    // request, answered once.
    SpellFavoriteChannel channel;
    if (channel.Consume(3)) return 1;      // odd at attach: not even latched
    if (channel.Consume(4)) return 2;      // first stable sequence latches
    if (channel.Consume(4)) return 3;      // unchanged
    if (channel.Consume(5)) return 4;      // a write in progress
    if (!channel.Consume(6)) return 5;     // a new request
    if (channel.Consume(6)) return 6;      // exactly once
    channel.Reset();
    if (channel.Consume(8)) return 7;      // a reset re-latches

    const uint32_t tab[] = {10, 20, 30, 40};
    const SpellFavoriteState open = Open(tab, 4);

    // Each refusal, in order: a malformed request, the feature off, no player, a stale snapshot.
    if (Result(0, 50, 0, 0, 4, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 10;
    if (Result(PLACE, 0, 0, 0, 4, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 11;
    if (Result(PLACE, 50, 8, 0, 4, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 12;
    SpellFavoriteState off = open;
    off.available = false;
    if (Result(PLACE, 50, 0, 0, 4, off) != AC_SPELL_FAVORITE_RESULT_UNAVAILABLE) return 13;
    SpellFavoriteState away = open;
    away.in_world = false;
    if (Result(PLACE, 50, 0, 0, 4, away) != AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD) return 14;
    SpellFavoriteState peace = open;
    peace.spell_presentation = false;
    if (Result(PLACE, 50, 0, 0, 4, peace) != AC_SPELL_FAVORITE_RESULT_STALE) return 15;
    if (Result(PLACE, 50, 1, 0, 4, open) != AC_SPELL_FAVORITE_RESULT_STALE) return 16;  // not the open tab
    if (Result(PLACE, 50, 0, 0, 3, open) != AC_SPELL_FAVORITE_RESULT_STALE) return 17;  // count moved
    if (Result(PLACE, 50, 0, 5, 4, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 18; // past the end
    SpellFavoriteState unlearned = open;
    unlearned.learned = 0;
    if (Result(PLACE, 50, 0, 0, 4, unlearned) != AC_SPELL_FAVORITE_RESULT_NOT_LEARNED) return 19;
    unlearned.learned = -1;
    if (Result(PLACE, 50, 0, 0, 4, unlearned) != AC_SPELL_FAVORITE_RESULT_UNAVAILABLE) return 20;
    if (Result(REMOVE, 50, 0, 0, 4, open) != AC_SPELL_FAVORITE_RESULT_NOT_IN_TAB) return 21;
    // A removal needs no learned check (an unlearned favorite can still be cleared).
    if (Result(REMOVE, 20, 0, 0, 4, unlearned) != AC_SPELL_FAVORITE_RESULT_NONE) return 22;

    // A new spell: insert before position, position == count appends.
    SpellFavoritePlanResult plan = AcSpellFavorite_Plan(PLACE, 50, 0, 2, 4, open);
    if (plan.result != AC_SPELL_FAVORITE_RESULT_NONE || plan.native_position != 2 ||
        plan.expected_index != 2 || plan.expected_count != 5) return 30;
    plan = AcSpellFavorite_Plan(PLACE, 50, 0, 4, 4, open);
    if (plan.result != AC_SPELL_FAVORITE_RESULT_NONE || plan.expected_index != 4 || plan.expected_count != 5)
        return 31;
    // An empty tab takes its first spell at 0.
    plan = AcSpellFavorite_Plan(PLACE, 50, 0, 0, 0, Open(nullptr, 0));
    if (plan.result != AC_SPELL_FAVORITE_RESULT_NONE || plan.expected_index != 0 || plan.expected_count != 1)
        return 32;

    // A move: an old index below position lands at position - 1 (the live probe: 0 -> 3 lands at 2).
    plan = AcSpellFavorite_Plan(PLACE, 10, 0, 3, 4, open);
    if (plan.result != AC_SPELL_FAVORITE_RESULT_NONE || plan.expected_index != 2 || plan.expected_count != 4)
        return 40;
    plan = AcSpellFavorite_Plan(PLACE, 40, 0, 1, 4, open);  // moving left needs no adjustment
    if (plan.result != AC_SPELL_FAVORITE_RESULT_NONE || plan.expected_index != 1) return 41;
    plan = AcSpellFavorite_Plan(PLACE, 10, 0, 4, 4, open);  // move to the end
    if (plan.result != AC_SPELL_FAVORITE_RESULT_NONE || plan.expected_index != 3) return 42;
    // Onto its own place (before itself, or before its neighbour): nothing to do.
    if (Result(PLACE, 20, 0, 1, 4, open) != AC_SPELL_FAVORITE_RESULT_UNCHANGED) return 43;
    if (Result(PLACE, 20, 0, 2, 4, open) != AC_SPELL_FAVORITE_RESULT_UNCHANGED) return 44;
    if (Result(PLACE, 40, 0, 4, 4, open) != AC_SPELL_FAVORITE_RESULT_UNCHANGED) return 45;

    // The post-check: APPLIED only for exactly the expected list.
    plan = AcSpellFavorite_Plan(PLACE, 10, 0, 3, 4, open);
    const uint32_t moved[] = {20, 30, 10, 40};
    if (AcSpellFavorite_PostCheck(PLACE, 10, plan, moved, 4, true) != AC_SPELL_FAVORITE_RESULT_APPLIED) return 50;
    const uint32_t wrongPlace[] = {20, 10, 30, 40};
    if (AcSpellFavorite_PostCheck(PLACE, 10, plan, wrongPlace, 4, true) != AC_SPELL_FAVORITE_RESULT_FAULTED)
        return 51;
    const uint32_t twice[] = {10, 20, 30, 10, 40};
    if (AcSpellFavorite_PostCheck(PLACE, 10, plan, twice, 5, true) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 52;
    if (AcSpellFavorite_PostCheck(PLACE, 10, plan, moved, 4, false) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 53;
    plan = AcSpellFavorite_Plan(REMOVE, 20, 0, 0, 4, open);
    const uint32_t removed[] = {10, 30, 40};
    if (AcSpellFavorite_PostCheck(REMOVE, 20, plan, removed, 3, true) != AC_SPELL_FAVORITE_RESULT_APPLIED) return 54;
    if (AcSpellFavorite_PostCheck(REMOVE, 20, plan, tab, 4, true) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 55;

    // v116 SELECT_TAB (#2227). The edit planner never takes it, so the tick must route it here.
    const uint32_t SELECT = AC_SPELL_FAVORITE_OP_SELECT_TAB;
    if (Result(SELECT, 0, 3, 0, 0, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 60;
    if (AcSpellTab_Plan(3, open) != AC_SPELL_FAVORITE_RESULT_NONE) return 61;    // make the call
    if (AcSpellTab_Plan(7, open) != AC_SPELL_FAVORITE_RESULT_NONE) return 62;    // the last tab
    if (AcSpellTab_Plan(8, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 63; // out of range
    if (AcSpellTab_Plan(0xFFFFFFFFu, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 64;
    if (AcSpellTab_Plan(0, open) != AC_SPELL_FAVORITE_RESULT_UNCHANGED) return 65; // already open
    if (AcSpellTab_Plan(3, off) != AC_SPELL_FAVORITE_RESULT_UNAVAILABLE) return 66;
    if (AcSpellTab_Plan(3, away) != AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD) return 67;
    if (AcSpellTab_Plan(3, peace) != AC_SPELL_FAVORITE_RESULT_STALE) return 68;  // out of magic stance
    // An out-of-range tab is refused before anything else is read.
    if (AcSpellTab_Plan(9, peace) != AC_SPELL_FAVORITE_RESULT_INVALID) return 69;
    // Applied only when OpenTab opened a tab and the open tab reads back as asked.
    if (AcSpellTab_PostCheck(3, true, true, 3) != AC_SPELL_FAVORITE_RESULT_APPLIED) return 70;
    if (AcSpellTab_PostCheck(3, false, true, 3) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 71;
    if (AcSpellTab_PostCheck(3, true, false, 3) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 72;
    if (AcSpellTab_PostCheck(3, true, true, 0) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 73;
    // Button ids, as GetNextTabID's table and the live probe gave them.
    if (AcSpellTab_ButtonId(0) != 0x100000A3u || AcSpellTab_ButtonId(6) != 0x100000A9u ||
        AcSpellTab_ButtonId(7) != 0x100005C2u || AcSpellTab_ButtonId(8) != 0u) return 74;

    // v119 APPEND_TO_TAB (#2196). The state's ids are the TARGET tab's; tab 0 is open. The edit
    // planner never takes it either, so the tick must route it to its own planner.
    const uint32_t APPEND = AC_SPELL_FAVORITE_OP_APPEND_TO_TAB;
    if (Result(APPEND, 50, 2, 0, 4, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 80;
    const uint32_t target[] = {60, 70};
    SpellFavoriteState onTarget = Open(target, 2);
    plan = AcSpellFavorite_PlanAppend(50, 2, 2, onTarget);
    if (plan.result != AC_SPELL_FAVORITE_RESULT_NONE || plan.native_position != 0xFFFFFFFFu ||
        plan.expected_index != 2 || plan.expected_count != 3) return 81;   // appended, last
    plan = AcSpellFavorite_PlanAppend(50, 2, 0, Open(nullptr, 0));
    if (plan.result != AC_SPELL_FAVORITE_RESULT_NONE || plan.expected_index != 0 || plan.expected_count != 1)
        return 82;   // an empty tab takes it first
    if (AcSpellFavorite_PlanAppend(50, 0, 2, onTarget).result != AC_SPELL_FAVORITE_RESULT_STALE) return 83; // open tab
    if (AcSpellFavorite_PlanAppend(50, 2, 3, onTarget).result != AC_SPELL_FAVORITE_RESULT_STALE) return 84; // moved
    if (AcSpellFavorite_PlanAppend(70, 2, 2, onTarget).result != AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB) return 85;
    if (AcSpellFavorite_PlanAppend(0, 2, 2, onTarget).result != AC_SPELL_FAVORITE_RESULT_INVALID) return 86;
    if (AcSpellFavorite_PlanAppend(50, 8, 2, onTarget).result != AC_SPELL_FAVORITE_RESULT_INVALID) return 87;
    SpellFavoriteState targetOff = onTarget;
    targetOff.available = false;
    if (AcSpellFavorite_PlanAppend(50, 2, 2, targetOff).result != AC_SPELL_FAVORITE_RESULT_UNAVAILABLE) return 88;
    SpellFavoriteState targetAway = onTarget;
    targetAway.in_world = false;
    if (AcSpellFavorite_PlanAppend(50, 2, 2, targetAway).result != AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD) return 89;
    SpellFavoriteState targetPeace = onTarget;
    targetPeace.spell_presentation = false;
    if (AcSpellFavorite_PlanAppend(50, 2, 2, targetPeace).result != AC_SPELL_FAVORITE_RESULT_STALE) return 90;
    SpellFavoriteState targetUnlearned = onTarget;
    targetUnlearned.learned = 0;
    if (AcSpellFavorite_PlanAppend(50, 2, 2, targetUnlearned).result != AC_SPELL_FAVORITE_RESULT_NOT_LEARNED) return 91;
    targetUnlearned.learned = -1;
    if (AcSpellFavorite_PlanAppend(50, 2, 2, targetUnlearned).result != AC_SPELL_FAVORITE_RESULT_UNAVAILABLE) return 92;
    // A duplicate is refused before the learned check: it needs no spellbook.
    targetUnlearned.learned = 0;
    if (AcSpellFavorite_PlanAppend(60, 2, 2, targetUnlearned).result != AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB) return 93;
    // The post-check: the spell once, last; and the open tab untouched.
    plan = AcSpellFavorite_PlanAppend(50, 2, 2, onTarget);
    const uint32_t appended[] = {60, 70, 50};
    if (AcSpellFavorite_PostCheckAppend(50, plan, appended, 3, true, true) != AC_SPELL_FAVORITE_RESULT_APPLIED) return 94;
    if (AcSpellFavorite_PostCheckAppend(50, plan, appended, 3, true, false) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 95;
    const uint32_t first[] = {50, 60, 70};
    if (AcSpellFavorite_PostCheckAppend(50, plan, first, 3, true, true) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 96;
    if (AcSpellFavorite_PostCheckAppend(50, plan, target, 2, true, true) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 97;
    if (AcSpellFavorite_PostCheckAppend(50, plan, appended, 3, false, true) != AC_SPELL_FAVORITE_RESULT_FAULTED) return 98;

    // v133 PLACE_IN_TAB (#2590). The state's ids are the TARGET tab's (tab 2 here, closed; tab 0 open).
    // The edit planner never takes it, so the tick must route it to its own planner.
    const uint32_t PLACE_IN = AC_SPELL_FAVORITE_OP_PLACE_IN_TAB;
    if (Result(PLACE_IN, 50, 2, 0, 2, open) != AC_SPELL_FAVORITE_RESULT_INVALID) return 100;
    const uint32_t source[] = {80, 50, 90};
    // A closed tab at an explicit position, no source: inserted there, no tab switch needed.
    SpellFavoritePlaceInTabPlan placed = AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 0, onTarget, nullptr, 0, false);
    if (placed.target.result != AC_SPELL_FAVORITE_RESULT_NONE || placed.has_source ||
        placed.target.native_position != 1 || placed.target.expected_index != 1 ||
        placed.target.expected_count != 3) return 101;
    // The open tab is a valid target too (the call does not care which tab is open).
    placed = AcSpellFavorite_PlanPlaceInTab(50, 0, 0, 4, 0, open, nullptr, 0, false);
    if (placed.target.result != AC_SPELL_FAVORITE_RESULT_NONE || placed.target.expected_index != 0) return 102;
    // Position clamping: past the end appends (ACE clamps the same way).
    placed = AcSpellFavorite_PlanPlaceInTab(50, 2, 99, 2, 0, onTarget, nullptr, 0, false);
    if (placed.target.result != AC_SPELL_FAVORITE_RESULT_NONE || placed.target.native_position != 2 ||
        placed.target.expected_index != 2) return 103;
    placed = AcSpellFavorite_PlanPlaceInTab(50, 2, 0xFFFFFFFFu, 0, 0, Open(nullptr, 0), nullptr, 0, false);
    if (placed.target.result != AC_SPELL_FAVORITE_RESULT_NONE || placed.target.native_position != 0 ||
        placed.target.expected_count != 1) return 104;
    // No source and the target holds it: a move inside the target (PLACE's index rule).
    placed = AcSpellFavorite_PlanPlaceInTab(60, 2, 2, 2, 0, onTarget, nullptr, 0, false);
    if (placed.target.result != AC_SPELL_FAVORITE_RESULT_NONE || placed.target.expected_index != 1 ||
        placed.target.expected_count != 2) return 105;
    if (AcSpellFavorite_PlanPlaceInTab(60, 2, 0, 2, 0, onTarget, nullptr, 0, false).target.result !=
        AC_SPELL_FAVORITE_RESULT_UNCHANGED) return 106;
    // A cross-tab move: source tab 5 (plus one = 6) loses it, the target gains it at the position.
    placed = AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 6, onTarget, source, 3, true);
    if (placed.target.result != AC_SPELL_FAVORITE_RESULT_NONE || !placed.has_source || placed.source_tab != 5 ||
        placed.source_index != 1 || placed.source_expected_count != 2 || placed.target.expected_index != 1 ||
        placed.target.expected_count != 3) return 107;
    // Refusals, all before anything is called (so before the source's remove).
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 3, onTarget, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_INVALID) return 108;   // source == target
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 9, onTarget, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_INVALID) return 109;   // source out of range
    if (AcSpellFavorite_PlanPlaceInTab(0, 2, 1, 2, 0, onTarget, nullptr, 0, false).target.result !=
        AC_SPELL_FAVORITE_RESULT_INVALID) return 110;
    if (AcSpellFavorite_PlanPlaceInTab(50, 8, 1, 2, 0, onTarget, nullptr, 0, false).target.result !=
        AC_SPELL_FAVORITE_RESULT_INVALID) return 111;
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 6, targetOff, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_UNAVAILABLE) return 112;
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 6, targetAway, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_NOT_IN_WORLD) return 113;
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 6, targetPeace, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_STALE) return 114;    // out of magic stance
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 3, 6, onTarget, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_STALE) return 115;    // the target's count moved
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 6, onTarget, source, 3, false).target.result !=
        AC_SPELL_FAVORITE_RESULT_STALE) return 116;    // the source could not be read
    if (AcSpellFavorite_PlanPlaceInTab(55, 2, 1, 2, 6, onTarget, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_NOT_IN_TAB) return 117;  // not on the source
    const uint32_t sourceWithTarget[] = {60, 90};
    if (AcSpellFavorite_PlanPlaceInTab(60, 2, 0, 2, 6, onTarget, sourceWithTarget, 2, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB) return 118;  // the target already holds it
    SpellFavoriteState placeUnlearned = onTarget;
    placeUnlearned.learned = 0;
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 6, placeUnlearned, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_NOT_LEARNED) return 119;
    placeUnlearned.learned = -1;
    if (AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 6, placeUnlearned, source, 3, true).target.result !=
        AC_SPELL_FAVORITE_RESULT_UNAVAILABLE) return 120;
    // The post-check: the target holds it once at the index, the source lost exactly it, the open tab
    // did not move.
    placed = AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 6, onTarget, source, 3, true);
    const uint32_t targetAfter[] = {60, 50, 70};
    const uint32_t sourceAfter[] = {80, 90};
    if (AcSpellFavorite_PostCheckPlaceInTab(50, placed, targetAfter, 3, true, sourceAfter, 2, true, true) !=
        AC_SPELL_FAVORITE_RESULT_APPLIED) return 121;
    if (AcSpellFavorite_PostCheckPlaceInTab(50, placed, targetAfter, 3, true, sourceAfter, 2, true, false) !=
        AC_SPELL_FAVORITE_RESULT_FAULTED) return 122;  // the open tab moved
    if (AcSpellFavorite_PostCheckPlaceInTab(50, placed, targetAfter, 3, true, source, 3, true, true) !=
        AC_SPELL_FAVORITE_RESULT_FAULTED) return 123;  // the source kept it
    if (AcSpellFavorite_PostCheckPlaceInTab(50, placed, targetAfter, 3, true, sourceAfter, 2, false, true) !=
        AC_SPELL_FAVORITE_RESULT_FAULTED) return 124;  // the source unreadable
    if (AcSpellFavorite_PostCheckPlaceInTab(50, placed, appended, 3, true, sourceAfter, 2, true, true) !=
        AC_SPELL_FAVORITE_RESULT_FAULTED) return 125;  // the wrong index on the target
    if (AcSpellFavorite_PostCheckPlaceInTab(50, placed, target, 2, true, sourceAfter, 2, true, true) !=
        AC_SPELL_FAVORITE_RESULT_FAULTED) return 126;  // the target never gained it
    // Without a source the source lists are not consulted.
    placed = AcSpellFavorite_PlanPlaceInTab(50, 2, 1, 2, 0, onTarget, nullptr, 0, false);
    if (AcSpellFavorite_PostCheckPlaceInTab(50, placed, targetAfter, 3, true, nullptr, 0, false, true) !=
        AC_SPELL_FAVORITE_RESULT_APPLIED) return 127;
    return 0;
}
