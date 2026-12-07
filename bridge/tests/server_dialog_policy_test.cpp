#include <cassert>
#include <cstdint>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "ac_server_dialog_policy.h"

static AcServerDialogSnapshot g_snapshot{};

// The entry with Serial wherever its slot is (null once overwritten).
static const AcServerDialogEntry* Find(const AcServerDialogSnapshot& snapshot, uint32_t serial) {
    for (uint32_t i = 0u; i < AC_SERVER_DIALOG_MAX; ++i) {
        if (snapshot.entries[i].serial == serial) return &snapshot.entries[i];
    }
    return nullptr;
}

int main() {
    AcServerDialogSnapshot& snapshot = g_snapshot;

    // A popup is published closed (nothing to answer), a question open, each with its own serial.
    const char welcome[] = "Welcome to Asheron's Call!";
    const uint32_t notice = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_NOTICE, 0u, 0u,
        welcome, static_cast<uint32_t>(strlen(welcome)));
    assert(notice == 1u && snapshot.latest_serial == 1u);
    assert(snapshot.entries[0].flags == 0u);
    assert(snapshot.entries[0].text_length == strlen(welcome));
    assert(strcmp(snapshot.entries[0].text, welcome) == 0);
    assert(!AcServerDialog_FindOpen(snapshot, notice));

    const char barber[] = "There will be no refund once you hop in the barber's chair.";
    const uint32_t question = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 7u, 0x1234u,
        barber, static_cast<uint32_t>(strlen(barber)));
    assert(question == 2u);
    AcServerDialogEntry* open = AcServerDialog_FindOpen(snapshot, question);
    assert(open && open->server_type == 7u && open->server_context == 0x1234u);

    // The server's withdrawal names its question; another context or type leaves it open.
    assert(AcServerDialog_Close(snapshot, 7u, 0x9999u) == 0u);
    assert(AcServerDialog_Close(snapshot, 4u, 0x1234u) == 0u);
    assert(AcServerDialog_Close(snapshot, 7u, 0x1234u) == 1u);
    assert(!AcServerDialog_FindOpen(snapshot, question));

    // Context 0 withdraws every question of the type.
    const uint32_t second = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 7u, 0x55u, "Sure?", 5u);
    assert(AcServerDialog_Close(snapshot, 7u, 0u) == 1u && !AcServerDialog_FindOpen(snapshot, second));

    // A newer question closes an older one still open (the client keeps one at a time).
    const uint32_t older = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 7u, 0x60u, "A?", 2u);
    const uint32_t newer = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 7u, 0x61u, "B?", 2u);
    assert(!AcServerDialog_FindOpen(snapshot, older) && AcServerDialog_FindOpen(snapshot, newer));

    // Popups never push out the open question: the ring reuses the oldest popup's slot instead.
    for (uint32_t i = 0u; i < AC_SERVER_DIALOG_MAX * 2u; ++i) {
        AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_NOTICE, 0u, 0u, "hint", 4u);
    }
    assert(AcServerDialog_FindOpen(snapshot, newer));
    assert(Find(snapshot, snapshot.latest_serial) && Find(snapshot, snapshot.latest_serial - 2u));
    assert(!Find(snapshot, snapshot.latest_serial - 3u)); // three popups and the question fill the four slots

    // A closed question's slot is reused like any other.
    assert(AcServerDialog_Close(snapshot, 7u, 0x61u) == 1u);
    for (uint32_t i = 0u; i < AC_SERVER_DIALOG_MAX; ++i) {
        AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_NOTICE, 0u, 0u, "hint", 4u);
    }
    assert(!Find(snapshot, newer));

    // Leaving the world closes every open question.
    const uint32_t pending = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 7u, 0x70u, "C?", 2u);
    assert(AcServerDialog_CloseAll(snapshot) == 1u && !AcServerDialog_FindOpen(snapshot, pending));

    // A text longer than the entry is cut, terminated and flagged; a missing text publishes empty.
    static char longText[AC_SERVER_DIALOG_TEXT_MAX + 40];
    memset(longText, 'x', sizeof(longText));
    const uint32_t cut = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_NOTICE, 0u, 0u,
        longText, static_cast<uint32_t>(sizeof(longText)));
    const AcServerDialogEntry& cutEntry = *Find(snapshot, cut);
    assert(cutEntry.text_length == AC_SERVER_DIALOG_TEXT_MAX - 1u);
    assert(cutEntry.text[AC_SERVER_DIALOG_TEXT_MAX - 1u] == '\0');
    assert((cutEntry.flags & AC_SERVER_DIALOG_ENTRY_TEXT_TRUNCATED) != 0u);
    const uint32_t empty = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_NOTICE, 0u, 0u, nullptr, 9u);
    assert(Find(snapshot, empty)->text_length == 0u);
    assert(Find(snapshot, empty)->flags == 0u);

    // An answer counts only for this bridge's epoch, with a Yes or a No.
    AcServerDialogResponse response{};
    response.schema = AC_SERVER_DIALOG_SCHEMA;
    response.bridge_epoch = 3u;
    response.decision = AC_SERVER_DIALOG_DECISION_YES;
    assert(AcServerDialog_IsAnswer(response, 3u));
    assert(!AcServerDialog_IsAnswer(response, 4u));
    response.decision = AC_SERVER_DIALOG_DECISION_NONE;
    assert(!AcServerDialog_IsAnswer(response, 3u));
    response.decision = AC_SERVER_DIALOG_DECISION_NO;
    response.schema = 0u;
    assert(!AcServerDialog_IsAnswer(response, 3u));

    // v149: the client's own question opens like the server's, and neither kind closes the other.
    const uint32_t die = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, 0u, 5u,
        "Do you really want to kill your character?", 42u);
    AcServerDialogEntry* client = AcServerDialog_FindOpen(snapshot, die);
    assert(client && client->kind == AC_SERVER_DIALOG_KIND_CLIENT_YES_NO && client->server_context == 5u);
    const uint32_t offer = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 7u, 0x80u, "D?", 2u);
    assert(AcServerDialog_FindOpen(snapshot, die) && AcServerDialog_FindOpen(snapshot, offer));
    const uint32_t house = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, 0u, 6u, "E?", 2u);
    assert(AcServerDialog_FindOpen(snapshot, offer) && AcServerDialog_FindOpen(snapshot, house));
    // The server's withdrawal leaves a client question with the same context number open, and the
    // client's close names its own kind and context.
    assert(AcServerDialog_Close(snapshot, 0u, 5u) == 0u && AcServerDialog_FindOpen(snapshot, die));
    assert(AcServerDialog_CloseOfKind(snapshot, AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, 0u, 5u) == 1u);
    assert(!AcServerDialog_FindOpen(snapshot, die) && AcServerDialog_FindOpen(snapshot, house));
    assert(AcServerDialog_CloseAll(snapshot) == 2u);

    // #3327: server questions of different confirmation types (an augmentation's 6, the barber's 7) stand
    // apart; a new one closes only an older one of its own type.
    const uint32_t augment = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 6u, 0x90u, "F?", 2u);
    const uint32_t barberOffer = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 7u, 0x91u, "G?", 2u);
    assert(AcServerDialog_FindOpen(snapshot, augment) && AcServerDialog_FindOpen(snapshot, barberOffer));
    const uint32_t augmentAgain = AcServerDialog_Append(snapshot, AC_SERVER_DIALOG_KIND_YES_NO, 6u, 0x92u, "H?", 2u);
    assert(!AcServerDialog_FindOpen(snapshot, augment) && AcServerDialog_FindOpen(snapshot, augmentAgain) &&
           AcServerDialog_FindOpen(snapshot, barberOffer));
    assert(AcServerDialog_Close(snapshot, 6u, 0x92u) == 1u && AcServerDialog_FindOpen(snapshot, barberOffer));
    return 0;
}
