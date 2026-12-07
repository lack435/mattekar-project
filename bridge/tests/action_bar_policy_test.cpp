#include <cassert>
#include <cstdint>
#include <cstring>

#include "action_bar_policy.h"

static AcActionBarChecks Checks(int bar, int combat, int spells) {
    AcActionBarChecks checks = {};
    checks.bar = static_cast<uint8_t>(bar);
    checks.combat = static_cast<uint8_t>(combat);
    checks.spells = static_cast<uint8_t>(spells);
    return checks;
}

int main() {
    const int Ok = AC_ACTION_BAR_CHECK_OK;
    const uint32_t Valid = AC_ACTION_BAR_VALID;
    const uint32_t Combat = AC_ACTION_BAR_COMBAT_VALID;
    const uint32_t Spells = AC_ACTION_BAR_SPELLS_VALID;
    const uint32_t Truncated = AC_ACTION_BAR_TRUNCATED;

    // Everything read: melee keeps both parts; peace (no combat wanted) has spells only.
    AcActionBarChecks all = Checks(Ok, Ok, Ok);
    assert(AcActionBar_Flags(&all, 1, 0) == (Valid | Combat | Spells));
    assert(AcActionBar_Flags(&all, 0, 0) == (Valid | Spells));
    assert(AcActionBar_Flags(&all, 1, 1) == (Valid | Combat | Spells | Truncated));

    // #3990: a melee character whose spell bar does not read keeps the combat bar.
    for (int spells = AC_ACTION_BAR_CHECK_PLAYER_SYSTEM; spells < AC_ACTION_BAR_CHECK_COUNT; ++spells) {
        AcActionBarChecks noSpells = Checks(Ok, Ok, spells);
        assert(AcActionBar_Flags(&noSpells, 1, 0) == (Valid | Combat));
        // TRUNCATED belongs to the spell part.
        assert(AcActionBar_Flags(&noSpells, 1, 1) == (Valid | Combat));
        // The jump bar in peace mode is the combat part too.
        assert(AcActionBar_Flags(&noSpells, 0, 0) == Valid);
    }

    // And the reverse: a power meter that does not read keeps the spell bar.
    AcActionBarChecks noCombat = Checks(Ok, AC_ACTION_BAR_CHECK_COMBAT_STATE, Ok);
    assert(AcActionBar_Flags(&noCombat, 1, 0) == (Valid | Spells));

    // No bar, nothing valid, whatever the parts say.
    for (int bar = AC_ACTION_BAR_CHECK_PANEL; bar <= AC_ACTION_BAR_CHECK_FAULT; ++bar) {
        AcActionBarChecks noBar = Checks(bar, Ok, Ok);
        assert(AcActionBar_Flags(&noBar, 1, 1) == AC_ACTION_BAR_NONE);
    }

    // Every check has a name of its own for the log.
    for (int check = 0; check < AC_ACTION_BAR_CHECK_COUNT; ++check) {
        assert(std::strcmp(AcActionBar_CheckName(check), "unknown") != 0);
        for (int other = 0; other < check; ++other) {
            assert(std::strcmp(AcActionBar_CheckName(check), AcActionBar_CheckName(other)) != 0);
        }
    }
    assert(std::strcmp(AcActionBar_CheckName(AC_ACTION_BAR_CHECK_COUNT), "unknown") == 0);

    // The log: a clean first read is quiet, a failure and its recovery are a line each, a steady
    // state is quiet.
    AcActionBarDiagState diag = {};
    assert(AcActionBarDiag_Step(&diag, &all) == AC_ACTION_BAR_DIAG_QUIET);
    AcActionBarChecks tab = Checks(Ok, Ok, AC_ACTION_BAR_CHECK_SPELL_TAB);
    assert(AcActionBarDiag_Step(&diag, &tab) == AC_ACTION_BAR_DIAG_LOG);
    assert(AcActionBarDiag_Step(&diag, &tab) == AC_ACTION_BAR_DIAG_QUIET);
    AcActionBarChecks cooldowns = Checks(Ok, Ok, AC_ACTION_BAR_CHECK_COOLDOWNS);
    assert(AcActionBarDiag_Step(&diag, &cooldowns) == AC_ACTION_BAR_DIAG_LOG);
    assert(AcActionBarDiag_Step(&diag, &all) == AC_ACTION_BAR_DIAG_LOG);
    assert(diag.lines == 3u);

    // A part that flaps stops logging at the cap, and the last line says so.
    diag = {};
    int last = 0;
    for (uint32_t i = 0; i < 2u * AC_ACTION_BAR_DIAG_MAX_LINES; ++i) {
        const int step = AcActionBarDiag_Step(&diag, (i % 2u) ? &all : &tab);
        if (i + 1u < AC_ACTION_BAR_DIAG_MAX_LINES) {
            assert(step == AC_ACTION_BAR_DIAG_LOG);
        } else if (i + 1u == AC_ACTION_BAR_DIAG_MAX_LINES) {
            assert(step == AC_ACTION_BAR_DIAG_LAST);
            last = 1;
        } else {
            assert(step == AC_ACTION_BAR_DIAG_QUIET);
        }
    }
    assert(last == 1 && diag.lines == AC_ACTION_BAR_DIAG_MAX_LINES);
    return 0;
}
