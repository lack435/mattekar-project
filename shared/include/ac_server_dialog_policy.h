// Shared rules for the server-dialog snapshot used by the bridge and native session.
#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

// A dialog that takes an answer: the server's yes/no or (v149) the client's own.
inline bool AcServerDialog_IsQuestion(uint32_t Kind) {
    return Kind == AC_SERVER_DIALOG_KIND_YES_NO || Kind == AC_SERVER_DIALOG_KIND_CLIENT_YES_NO;
}

// The slot a new dialog takes: an empty one, else the oldest that is not an open question, so popups
// never push out a question still owed its answer while there is a closed slot.
template<typename SnapshotType>
inline uint32_t AcServerDialog_FreeSlot(const SnapshotType& Snapshot) {
    constexpr uint32_t SlotCount = sizeof(Snapshot.entries) / sizeof(Snapshot.entries[0]);
    uint32_t Chosen = SlotCount;
    for (uint32_t Index = 0u; Index < SlotCount; ++Index) {
        const AcServerDialogEntry& Entry = Snapshot.entries[Index];
        if (Entry.serial == 0u) return Index;
        if ((Entry.flags & AC_SERVER_DIALOG_ENTRY_OPEN) != 0u) continue;
        if (Chosen == SlotCount || Entry.serial < Snapshot.entries[Chosen].serial) Chosen = Index;
    }
    return Chosen != SlotCount ? Chosen : 0u;
}

// The entry with Serial while it is still in the ring and still waiting for its answer; null once
// it was answered, withdrawn, closed by a newer question or overwritten.
template<typename SnapshotType>
inline AcServerDialogEntry* AcServerDialog_FindOpen(SnapshotType& Snapshot, uint32_t Serial) {
    if (Serial == 0u) return nullptr;
    for (AcServerDialogEntry& Entry : Snapshot.entries) {
        if (Entry.serial == Serial && AcServerDialog_IsQuestion(Entry.kind) &&
            (Entry.flags & AC_SERVER_DIALOG_ENTRY_OPEN) != 0u) return &Entry;
    }
    return nullptr;
}

// Close the open questions of Kind the server withdrew (ConfirmationDone) or the client stopped
// showing: those of ServerType with ServerContext, or every one of ServerType when ServerContext is
// 0. Returns how many closed.
template<typename SnapshotType>
inline uint32_t AcServerDialog_CloseOfKind(SnapshotType& Snapshot, uint32_t Kind,
                                           uint32_t ServerType, uint32_t ServerContext) {
    uint32_t Closed = 0u;
    for (AcServerDialogEntry& Entry : Snapshot.entries) {
        if (Entry.kind == Kind &&
            (Entry.flags & AC_SERVER_DIALOG_ENTRY_OPEN) != 0u && Entry.server_type == ServerType &&
            (ServerContext == 0u || Entry.server_context == ServerContext)) {
            Entry.flags &= ~static_cast<uint32_t>(AC_SERVER_DIALOG_ENTRY_OPEN);
            ++Closed;
        }
    }
    return Closed;
}

// The server's questions (AcServerDialog_CloseOfKind for KIND_YES_NO).
template<typename SnapshotType>
inline uint32_t AcServerDialog_Close(SnapshotType& Snapshot, uint32_t ServerType,
                                     uint32_t ServerContext) {
    return AcServerDialog_CloseOfKind(Snapshot, AC_SERVER_DIALOG_KIND_YES_NO, ServerType, ServerContext);
}

// Close every open question (the player left the world, or the bridge is going). Returns how many.
inline uint32_t AcServerDialog_CloseAll(AcServerDialogSnapshot& Snapshot) {
    uint32_t Closed = 0u;
    for (uint32_t Index = 0u; Index < AC_SERVER_DIALOG_MAX; ++Index) {
        AcServerDialogEntry& Entry = Snapshot.entries[Index];
        if ((Entry.flags & AC_SERVER_DIALOG_ENTRY_OPEN) != 0u) {
            Entry.flags &= ~static_cast<uint32_t>(AC_SERVER_DIALOG_ENTRY_OPEN);
            ++Closed;
        }
    }
    return Closed;
}

// Publish a dialog as the newest entry and return its serial. Text holds TextLength bytes (it
// need not be terminated). A longer text than the entry holds is cut and flagged. A new server
// question closes the older open question of the same type. The caller closes its own client questions.
template<typename SnapshotType>
inline uint32_t AcServerDialog_Append(SnapshotType& Snapshot, uint32_t Kind,
                                      uint32_t ServerType, uint32_t ServerContext,
                                      const char* Text, uint32_t TextLength) {
    if (Kind == AC_SERVER_DIALOG_KIND_YES_NO) {
        AcServerDialog_CloseOfKind(Snapshot, AC_SERVER_DIALOG_KIND_YES_NO, ServerType, 0u);
    }
    uint32_t Serial = Snapshot.latest_serial + 1u;
    if (Serial == 0u) Serial = 1u;
    AcServerDialogEntry& Entry = Snapshot.entries[AcServerDialog_FreeSlot(Snapshot)];
    memset(&Entry, 0, sizeof(Entry));
    const uint32_t Capacity = AC_SERVER_DIALOG_TEXT_MAX - 1u;
    const uint32_t Length = Text ? (TextLength < Capacity ? TextLength : Capacity) : 0u;
    if (Length) memcpy(Entry.text, Text, Length);
    Entry.serial = Serial;
    Entry.kind = Kind;
    Entry.server_type = ServerType;
    Entry.server_context = ServerContext;
    Entry.text_length = Length;
    Entry.flags = (AcServerDialog_IsQuestion(Kind) ? AC_SERVER_DIALOG_ENTRY_OPEN : 0u) |
        (Text && TextLength > Length ? AC_SERVER_DIALOG_ENTRY_TEXT_TRUNCATED : 0u);
    Snapshot.latest_serial = Serial;
    return Serial;
}

// The response holds an answer for this bridge: its schema, its epoch and a Yes or a No.
inline bool AcServerDialog_IsAnswer(const AcServerDialogResponse& Response, uint32_t BridgeEpoch) {
    return Response.schema == AC_SERVER_DIALOG_SCHEMA && Response.bridge_epoch == BridgeEpoch &&
        (Response.decision == AC_SERVER_DIALOG_DECISION_YES ||
         Response.decision == AC_SERVER_DIALOG_DECISION_NO);
}
