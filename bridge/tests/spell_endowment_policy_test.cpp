#include <cassert>
#include <cstdint>

#include "ac_bridge_protocol.h"
#include "spell_endowment_policy.h"

int main() {
    const uint32_t wand = 0x80002F75u;
    AcSpellEndowmentFacts facts{};
    facts.bSpellBar = true;
    facts.BridgeEpoch = 2u;
    facts.ItemIid = wand;
    facts.OpenTab = 3u;

    AcSpellEndowmentRequest request{};
    request.schema = AC_SPELL_ENDOWMENT_SCHEMA;
    request.bridge_epoch = 2u;
    request.item_iid = wand;

    // CAST names the endowment item only; the open tab does not matter.
    request.operation = AC_SPELL_ENDOWMENT_OP_CAST;
    request.tab = 0u;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_NONE);
    // SELECT acts on the open tab, as retail's click does.
    request.operation = AC_SPELL_ENDOWMENT_OP_SELECT;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_NOT_OPEN_TAB);
    request.tab = 3u;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_NONE);

    // Another caster wielded since (or none): the request is stale, never a use of another item.
    facts.ItemIid = 0x80002F76u;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_STALE);
    facts.ItemIid = 0u;
    request.item_iid = 0u;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_STALE);
    facts.ItemIid = wand;
    request.item_iid = wand;

    // Out of magic stance (no spell bar) nothing is called.
    facts.bSpellBar = false;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_UNAVAILABLE);
    facts.bSpellBar = true;

    // Another bridge's request, an unknown operation.
    request.bridge_epoch = 3u;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_STALE);
    request.bridge_epoch = 2u;
    request.schema = 0u;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_STALE);
    request.schema = AC_SPELL_ENDOWMENT_SCHEMA;
    request.operation = AC_SPELL_ENDOWMENT_OP_NONE;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_UNKNOWN_OP);
    request.operation = 9u;
    assert(AcSpellEndowment_CheckRequest(request, facts) == AC_SPELL_ENDOWMENT_REFUSAL_UNKNOWN_OP);

    // selected_tabs: one bit per tab whose selection is the endowment; none without one.
    bool selected[AC_ACTION_BAR_TAB_COUNT]{};
    assert(AcSpellEndowment_SelectedTabs(selected, wand) == 0u);
    selected[0] = true;
    selected[7] = true;
    assert(AcSpellEndowment_SelectedTabs(selected, wand) == 0x81u);
    assert(AcSpellEndowment_SelectedTabs(selected, 0u) == 0u);
    return 0;
}
