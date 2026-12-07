#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// The action bar's three parts read independently (#3990). The bar itself (the combat panel, the
// combat mode and the pane it shows) decides AC_ACTION_BAR_VALID; the melee/missile power meter
// (or the jump bar) decides COMBAT_VALID; the spell bar (the open tab, the eight favorite lists,
// their metadata and cooldowns) decides SPELLS_VALID. A spell bar that does not read never hides
// the combat bar, and the reverse: a character without magic still gets an attack-power bar.
//
// Each gather reports why a part did not read as one of these, so the bridge log can name it.
typedef enum AcActionBarCheck {
    AC_ACTION_BAR_CHECK_OK = 0,
    // The bar.
    AC_ACTION_BAR_CHECK_PANEL,           // gmCombatPanel and its combat/spell children not found
    AC_ACTION_BAR_CHECK_COMBAT_SYSTEM,   // ClientCombatSystem missing or unreadable
    AC_ACTION_BAR_CHECK_PRESENTATION,    // the combat mode disagrees with the pane shown
    AC_ACTION_BAR_CHECK_FAULT,           // an access fault while reading
    // Either part.
    AC_ACTION_BAR_CHECK_PLAYER_SYSTEM,   // ClientPlayerSystem missing
    // The combat part.
    AC_ACTION_BAR_CHECK_COMBAT_STATE,    // the power meter's height, mode or powers out of range
    // The spell part.
    AC_ACTION_BAR_CHECK_MAGIC_SYSTEM,    // ClientMagicSystem missing
    AC_ACTION_BAR_CHECK_SPELL_UI,        // gmSpellcastingUI or its tab view unreadable
    AC_ACTION_BAR_CHECK_SPELL_TAB,       // the tab view has no spell tab selected
    AC_ACTION_BAR_CHECK_FAVORITES,       // a favorites list disagrees with its submenu or does not walk
    AC_ACTION_BAR_CHECK_METADATA,        // the spell table does not read a favorite
    AC_ACTION_BAR_CHECK_COOLDOWNS,       // the player's weenie or its cooldown list does not read
    AC_ACTION_BAR_CHECK_COUNT
} AcActionBarCheck;

static inline const char* AcActionBar_CheckName(int check)
{
    switch (check) {
    case AC_ACTION_BAR_CHECK_OK: return "ok";
    case AC_ACTION_BAR_CHECK_PANEL: return "combat panel not found";
    case AC_ACTION_BAR_CHECK_COMBAT_SYSTEM: return "combat system unreadable";
    case AC_ACTION_BAR_CHECK_PRESENTATION: return "combat mode disagrees with the pane shown";
    case AC_ACTION_BAR_CHECK_FAULT: return "access fault";
    case AC_ACTION_BAR_CHECK_PLAYER_SYSTEM: return "player system missing";
    case AC_ACTION_BAR_CHECK_COMBAT_STATE: return "power meter out of range";
    case AC_ACTION_BAR_CHECK_MAGIC_SYSTEM: return "magic system missing";
    case AC_ACTION_BAR_CHECK_SPELL_UI: return "spell bar unreadable";
    case AC_ACTION_BAR_CHECK_SPELL_TAB: return "no spell tab selected";
    case AC_ACTION_BAR_CHECK_FAVORITES: return "favorites list does not match its tab";
    case AC_ACTION_BAR_CHECK_METADATA: return "spell metadata unreadable";
    case AC_ACTION_BAR_CHECK_COOLDOWNS: return "spell cooldowns unreadable";
    default: return "unknown";
    }
}

// One gather's outcome per part. `combat` is OK when the combat part was not wanted (no melee or
// missile pane and no jump bar), so only a wanted part that failed reads as a failure.
typedef struct AcActionBarChecks {
    uint8_t bar;
    uint8_t combat;
    uint8_t spells;
} AcActionBarChecks;

// The published flags for one gather. Nothing is valid unless the bar read. TRUNCATED belongs to
// the spell part and is kept only with it.
static inline uint32_t AcActionBar_Flags(const AcActionBarChecks* checks, int combatWanted, int truncated)
{
    if (checks->bar != AC_ACTION_BAR_CHECK_OK) return AC_ACTION_BAR_NONE;
    uint32_t flags = AC_ACTION_BAR_VALID;
    if (combatWanted && checks->combat == AC_ACTION_BAR_CHECK_OK) flags |= AC_ACTION_BAR_COMBAT_VALID;
    if (checks->spells == AC_ACTION_BAR_CHECK_OK) {
        flags |= AC_ACTION_BAR_SPELLS_VALID;
        if (truncated) flags |= AC_ACTION_BAR_TRUNCATED;
    }
    return flags;
}

// Log once per change, not once per frame: a part that stays unreadable is one line, and so is
// its recovery. A part that flaps would still be a line per flip, so the session stops after
// AC_ACTION_BAR_DIAG_MAX_LINES and says so once.
#define AC_ACTION_BAR_DIAG_MAX_LINES 64u

typedef struct AcActionBarDiagState {
    AcActionBarChecks last; // zero-initialized: every part OK, so a clean first read logs nothing
    uint32_t lines;
} AcActionBarDiagState;

enum AcActionBarDiagStep {
    AC_ACTION_BAR_DIAG_QUIET = 0,
    AC_ACTION_BAR_DIAG_LOG = 1,     // log `checks`
    AC_ACTION_BAR_DIAG_LAST = 2,    // log `checks` and say no further changes are logged
};

static inline int AcActionBarDiag_Step(AcActionBarDiagState* state, const AcActionBarChecks* checks)
{
    if (checks->bar == state->last.bar && checks->combat == state->last.combat &&
        checks->spells == state->last.spells) return AC_ACTION_BAR_DIAG_QUIET;
    state->last = *checks;
    if (state->lines >= AC_ACTION_BAR_DIAG_MAX_LINES) return AC_ACTION_BAR_DIAG_QUIET;
    ++state->lines;
    return state->lines == AC_ACTION_BAR_DIAG_MAX_LINES ? AC_ACTION_BAR_DIAG_LAST : AC_ACTION_BAR_DIAG_LOG;
}
