#include <cassert>
#include <cstdint>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "combat_text_wire.h"
#include "inscription_policy.h"

// An item the player carries, inscribable, nobody else's.
static AcInscriptionItemState Item() {
    AcInscriptionItemState Value{};
    Value.bKnown = true;
    Value.bInscribable = true;
    Value.bOwned = true;
    return Value;
}

int main() {
    // Retail's editable rule: inscribable and carried, and no scribe or the player is the scribe (case folds as
    // _stricmp does; a byte past ASCII must match exactly).
    assert(AcInscription_MayEdit(true, true, "", "Aerin"));
    assert(AcInscription_MayEdit(true, true, "aERIN", "Aerin"));
    assert(!AcInscription_MayEdit(true, true, "Aerin the Bold", "Aerin"));
    assert(!AcInscription_MayEdit(true, true, "Brannoc", "Aerin"));
    assert(!AcInscription_MayEdit(false, true, "", "Aerin"));
    assert(!AcInscription_MayEdit(true, false, "", "Aerin"));
    // A scribe with no player name read is someone else's.
    assert(!AcInscription_MayEdit(true, true, "Aerin", ""));
    assert(AcInscription_NamesMatch("\xC3\xA9lan", "\xC3\xA9LAN"));
    assert(!AcInscription_NamesMatch("\xC3\xA9lan", "\xC3\x89lan"));

    // A request counts only for this bridge; then the text; then the item, most basic first.
    AcInscriptionTransport request{};
    request.bridge_epoch = 4u;
    request.iid = 0x80000123u;
    request.text_length = 5u;
    memcpy(request.text, "Mine.", 5u);
    assert(AcInscription_CheckRequest(request, 4u, Item()) == AC_INSCRIPTION_REFUSAL_NONE);
    assert(AcInscription_CheckRequest(request, 5u, Item()) == AC_INSCRIPTION_REFUSAL_STALE);
    assert(AcInscription_CheckRequest(request, 0u, Item()) == AC_INSCRIPTION_REFUSAL_STALE);

    // Empty text erases; a NUL inside the text, or a length past the buffer, is refused.
    request.text_length = 0u;
    assert(AcInscription_CheckRequest(request, 4u, Item()) == AC_INSCRIPTION_REFUSAL_NONE);
    request.text_length = 5u;
    request.text[2] = '\0';
    assert(AcInscription_CheckRequest(request, 4u, Item()) == AC_INSCRIPTION_REFUSAL_BAD_TEXT);
    request.text[2] = 'n';
    request.text_length = AC_INSCRIPTION_TEXT_MAX;
    assert(AcInscription_CheckRequest(request, 4u, Item()) == AC_INSCRIPTION_REFUSAL_BAD_TEXT);
    request.text_length = 5u;

    AcInscriptionItemState item = Item();
    item.bKnown = false;
    assert(AcInscription_CheckRequest(request, 4u, item) == AC_INSCRIPTION_REFUSAL_NO_ITEM);
    request.iid = 0u;
    assert(AcInscription_CheckRequest(request, 4u, Item()) == AC_INSCRIPTION_REFUSAL_NO_ITEM);
    request.iid = 0x80000123u;
    item = Item();
    item.bInscribable = false;
    item.bOwned = false;
    assert(AcInscription_CheckRequest(request, 4u, item) == AC_INSCRIPTION_REFUSAL_NOT_INSCRIBABLE);
    item = Item();
    item.bOwned = false;
    assert(AcInscription_CheckRequest(request, 4u, item) == AC_INSCRIPTION_REFUSAL_NOT_OWNED);
    item = Item();
    item.bOtherScribe = true;
    assert(AcInscription_CheckRequest(request, 4u, item) == AC_INSCRIPTION_REFUSAL_OTHER_SCRIBE);

    // The detail text's UTF-8: a whole copy is told apart from a cut one, also when accents make the copy longer
    // than its source.
    char out[8] = {};
    const char accented[] = "\xE9\xE9\xE9\xE9";  // four e-acute in Windows-1252: 8 UTF-8 bytes
    const uint32_t written = AcCombatTextWire::CopyCp1252ToUtf8(accented, 4u, out, sizeof(out));
    assert(written == 6u);
    assert(AcCombatTextWire::Cp1252Utf8Length(accented, 4u) == 8u);
    assert(AcCombatTextWire::Cp1252Utf8Length("abc", 3u) == 3u);
    assert(AcCombatTextWire::Cp1252Utf8Length("\x80", 1u) == 3u);  // the euro sign
    assert(AcCombatTextWire::Cp1252Utf8Length("ab\0cd", 5u) == 2u);
    return 0;
}
