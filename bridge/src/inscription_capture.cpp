// inscription_capture.cpp -- v161 (#4010): an item's inscription (re/offsets/item-examine-panel.md "Inscription").
// Retail's examine panel shows an inscription field only for an item whose PublicWeenieDesc is inscribable
// (ItemExamineUI::SetInscription), makes it editable by SetInscriptionEditableState's rule, and sends the field's text
// when it loses focus (HandleInscriptionLosingFocus -> CM_Writing::Event_SetInscription). The panel is hidden with the
// rest of the client, so the appraisal hook publishes the same facts beside each detail record, and UE's request is
// sent through the same CM_Writing call. The server checks it again and answers nothing.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>

#include "inscription_capture.h"
#include "hook_profile.h"
#include "combat_text_wire.h"
#include "inscription_policy.h"
#include "legacy_pstring.h"
#include "object_walk.h"

// VAs - 0x400000 (re/offsets/item-examine-panel.md "Inscription").
static const uint32_t SET_INSCRIPTION_RVA = 0x2AA810u;  // CM_Writing::Event_SetInscription(iid, PStringBase<char>*), cdecl
static const uint8_t SET_INSCRIPTION_PROLOGUE[] = { 0x83, 0xEC, 0x0C, 0x53, 0x56, 0x57, 0xE8 };
static const uint32_t GET_WEENIE_RVA = 0x1583F0u;       // ClientObjMaintSystem::GetWeenieObject(iid), cdecl
static const uint8_t GET_WEENIE_PROLOGUE[] = { 0x8B, 0x0D, 0xDC, 0x2A, 0x84, 0x00, 0x85, 0xC9 };
static const uint32_t IS_OWNED_RVA = 0x18DF90u;         // ACCWeenieObject::IsOwnedByPlayer() -> int, thiscall
static const uint8_t IS_OWNED_PROLOGUE[] = { 0xA1, 0x58, 0xDA, 0x83, 0x00, 0x8B, 0x80, 0xF4 };
static const uint8_t LEGACY_CTOR_PROLOGUE[] = { 0x56, 0x8B, 0x74, 0x24, 0x08, 0x85, 0xF6, 0x57 };
static const uint8_t LEGACY_DTOR_PROLOGUE[] = { 0x56, 0x8B, 0x31, 0x8D, 0x46, 0x04, 0x50, 0xFF };
static const uint32_t APPRAISAL_INQ_STRING_RVA = 0x1B4A00u;  // AppraisalProfile::InqString(id, PStringBase<char>*)
static const uint32_t PROP_STRING_SCRIBE_NAME = 8u;          // id 7 is the inscription, the detail record's text
static const uint32_t SMARTBOX_RVA = 0x43DA58u;
static const uint32_t SMARTBOX_PLAYER_ID = 0xF4u;
static const uint32_t NAME_SINGULAR = 0u;
// AC1Legacy::PStringBase<char>'s ref buffer: refcount +0x04, length (with the NUL) +0x08, text +0x14.
static const uint32_t PSTRING_REFCOUNT = 0x04u;
static const uint32_t PSTRING_LENGTH = 0x08u;
static const uint32_t PSTRING_TEXT = 0x14u;

using SetInscriptionFn = bool (__cdecl*)(uint32_t iid, void* text);
using GetWeenieFn = void* (__cdecl*)(uint32_t iid);
using IsOwnedFn = int (__thiscall*)(void* weenie);
using InqStringFn = int (__thiscall*)(void* profile, uint32_t id, uintptr_t* text);
using PStringCtorFn = void (__thiscall*)(void* slot, const char* text);
using PStringDtorFn = void (__thiscall*)(void* slot);

static AcBridgeShared* g_shared = nullptr;
static HANDLE g_input_mutex = nullptr;
static uintptr_t g_base = 0u;
static bool g_calls_ok = false;
// The request's text, NUL-terminated for the client's string constructor.
static char g_text[AC_INSCRIPTION_TEXT_MAX] = {};

static bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length) {
    __try {
        return memcmp(reinterpret_cast<const void*>(at), signature, length) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uintptr_t ClientBase() {
    return g_base ? g_base : reinterpret_cast<uintptr_t>(AcClientModule());
}

// Whether the player carries the item, by the client's own test. False without a weenie or on a fault.
static bool IsOwned(uintptr_t base, uint32_t iid, bool* bOutKnown) {
    *bOutKnown = false;
    __try {
        void* const weenie = reinterpret_cast<GetWeenieFn>(base + GET_WEENIE_RVA)(iid);
        if (!weenie) {
            return false;
        }
        *bOutKnown = true;
        return reinterpret_cast<IsOwnedFn>(base + IS_OWNED_RVA)(weenie) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *bOutKnown = false;
        return false;
    }
}

// The player's name as the client holds it (Windows-1252), converted to UTF-8 so it compares with a published scribe.
static void ReadPlayerName(uintptr_t base, char* out, uint32_t capacity) {
    out[0] = '\0';
    uint32_t playerId = 0u;
    __try {
        const uintptr_t smartBox = *reinterpret_cast<const uint32_t*>(base + SMARTBOX_RVA);
        playerId = smartBox ? *reinterpret_cast<const uint32_t*>(smartBox + SMARTBOX_PLAYER_ID) : 0u;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        playerId = 0u;
    }
    char raw[AC_ITEM_INSCRIPTION_NAME_MAX] = {};
    if (playerId && AcBridge_ReadWeenieName(playerId, NAME_SINGULAR, nullptr, raw, sizeof(raw)) == AC_WEENIE_READ_OK) {
        AcCombatTextWire::CopyCp1252ToUtf8(raw, static_cast<uint32_t>(strlen(raw)), out, capacity);
    }
}

// String 8 into the record as UTF-8. The profile's string keeps a reference of its own, so the release never frees it.
static void ReadScribeName(uintptr_t base, void* profile, AcItemInscriptionRecord* record) {
    volatile LONG seed[2] = { 0, 0x40000000 };
    uintptr_t buffer = reinterpret_cast<uintptr_t>(seed);
    __try {
        if (reinterpret_cast<InqStringFn>(base + APPRAISAL_INQ_STRING_RVA)(profile, PROP_STRING_SCRIBE_NAME, &buffer) &&
            buffer != reinterpret_cast<uintptr_t>(seed)) {
            const uint32_t length = *reinterpret_cast<const uint32_t*>(buffer + PSTRING_LENGTH);
            const uint32_t payload = length ? length - 1u : 0u;
            const char* const text = reinterpret_cast<const char*>(buffer + PSTRING_TEXT);
            const uint32_t written =
                AcCombatTextWire::CopyCp1252ToUtf8(text, payload, record->scribe_name, AC_ITEM_INSCRIPTION_NAME_MAX);
            if (AcCombatTextWire::Cp1252Utf8Length(text, payload) > written) {
                record->flags |= AC_ITEM_INSCRIPTION_SCRIBE_TRUNCATED;
            }
        }
    } __finally {
        if (buffer != reinterpret_cast<uintptr_t>(seed) &&
            InterlockedDecrement(reinterpret_cast<volatile LONG*>(buffer + PSTRING_REFCOUNT)) == 0) {
            void** table = *reinterpret_cast<void***>(buffer);
            reinterpret_cast<void(__thiscall*)(void*, int)>(table[0])(reinterpret_cast<void*>(buffer), 1);
        }
    }
}

void AcBridge_FillItemInscription(uint32_t iid, void* profile, AcItemInscriptionRecord* record) {
    *record = AcItemInscriptionRecord{};
    record->iid = iid;
    const uintptr_t base = ClientBase();
    if (!profile || !base) {
        return;
    }
    __try {
        ReadScribeName(base, profile, record);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        memset(record->scribe_name, 0, sizeof(record->scribe_name));
    }
    uint32_t bitfield = 0u;
    AcBridge_ReadWeenieBitfield(iid, &bitfield);
    // A hook shows its hooked item's field: retail asks the hook profile instead (hook_profile.h).
    AcHookProfile hook;
    const bool bInscribable = ReadHookProfile(iid, profile, &hook) ? (hook.flags & HOOK_PROFILE_INSCRIBABLE) != 0u
                                                                   : (bitfield & AC_INSCRIPTION_WEENIE_INSCRIBABLE) != 0u;
    if (hook.bFaulted) {
        return;  // unread: no field and no edit
    }
    bool bKnown = false;
    const bool bOwned = IsOwned(base, iid, &bKnown);
    char player[AC_ITEM_INSCRIPTION_NAME_MAX] = {};
    ReadPlayerName(base, player, sizeof(player));
    record->flags |= AC_ITEM_INSCRIPTION_READ;
    if (bInscribable) {
        record->flags |= AC_ITEM_INSCRIPTION_INSCRIBABLE;
    }
    if (AcInscription_MayEdit(bInscribable, bOwned, record->scribe_name, player)) {
        record->flags |= AC_ITEM_INSCRIPTION_EDITABLE;
    }
    if (record->scribe_name[0] != '\0' && player[0] != '\0' && AcInscription_NamesMatch(record->scribe_name, player)) {
        record->flags |= AC_ITEM_INSCRIPTION_SCRIBE_IS_PLAYER;
    }
}

// Whether the item's last published appraisal names a scribe who is not the player.
static bool HasOtherScribe(const AcBridgeShared& shared, uint32_t iid, const char* player) {
    const AcItemDetailSnapshot& details = shared.inventory_extension.details;
    const uint32_t count = details.count < AC_ITEM_DETAIL_MAX ? details.count : AC_ITEM_DETAIL_MAX;
    for (uint32_t slot = 0u; slot < count; ++slot) {
        const AcItemInscriptionRecord& record = shared.item_inscription.records[slot];
        if (details.records[slot].iid != iid || record.iid != iid ||
            record.detail_generation != details.records[slot].detail_generation ||
            (record.flags & AC_ITEM_INSCRIPTION_READ) == 0u) {
            continue;
        }
        return record.scribe_name[0] != '\0' &&
               (player[0] == '\0' || !AcInscription_NamesMatch(record.scribe_name, player));
    }
    return false;
}

// Sends g_text for the item. False when the client did not send it; a fault passes to the caller after the string is
// released.
static bool SendInscription(uint32_t iid) {
    uint32_t pstring = 0u;
    bool bConstructed = false;
    bool bSent = false;
    __try {
        reinterpret_cast<PStringCtorFn>(g_base + AcBridgeLegacyPString::CTOR_RVA)(&pstring, g_text);
        bConstructed = true;
        bSent = reinterpret_cast<SetInscriptionFn>(g_base + SET_INSCRIPTION_RVA)(iid, &pstring);
    } __finally {
        if (bConstructed) {
            reinterpret_cast<PStringDtorFn>(g_base + AcBridgeLegacyPString::DTOR_RVA)(&pstring);
        }
    }
    return bSent;
}

static void Answer(AcInscriptionTransport& channel, uint32_t seq, uint32_t iid, uint32_t refusal) {
    channel.result = refusal == AC_INSCRIPTION_REFUSAL_NONE ? AC_INSCRIPTION_RESULT_SENT : AC_INSCRIPTION_RESULT_REFUSED;
    channel.refusal = refusal;
    channel.answered_iid = iid;
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&channel.answered_seq), static_cast<LONG>(seq));
}

// The item's state, then the send. A fault in the client's calls refuses UNAVAILABLE.
static uint32_t CheckAndSend(const AcBridgeShared& shared, const AcInscriptionTransport& request) {
    uint32_t refusal = AC_INSCRIPTION_REFUSAL_UNAVAILABLE;
    __try {
        AcInscriptionItemState item{};
        item.bOwned = IsOwned(g_base, request.iid, &item.bKnown);
        uint32_t bitfield = 0u;
        AcBridge_ReadWeenieBitfield(request.iid, &bitfield);
        item.bInscribable = (bitfield & AC_INSCRIPTION_WEENIE_INSCRIBABLE) != 0u;
        char player[AC_ITEM_INSCRIPTION_NAME_MAX] = {};
        ReadPlayerName(g_base, player, sizeof(player));
        item.bOtherScribe = HasOtherScribe(shared, request.iid, player);
        refusal = AcInscription_CheckRequest(request, shared.inventory_extension.header.bridge_epoch, item);
        if (refusal == AC_INSCRIPTION_REFUSAL_NONE) {
            memcpy(g_text, request.text, request.text_length);
            g_text[request.text_length] = '\0';
            if (!SendInscription(request.iid)) {
                refusal = AC_INSCRIPTION_REFUSAL_NOT_SENT;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        refusal = AC_INSCRIPTION_REFUSAL_UNAVAILABLE;
    }
    return refusal;
}

void AcBridge_InscriptionInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    g_calls_ok = false;
    memset(g_text, 0, sizeof(g_text));
    if (!shared) {
        return;
    }
    // A request written for an earlier bridge is never sent by this one: answer it stale.
    const DWORD locked = input_mutex ? WaitForSingleObject(input_mutex, 1000u) : WAIT_FAILED;
    if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
        AcInscriptionTransport& channel = shared->inscription;
        if (channel.publish_seq != channel.answered_seq) {
            Answer(channel, channel.publish_seq, channel.iid, AC_INSCRIPTION_REFUSAL_STALE);
        }
        ReleaseMutex(input_mutex);
    }
}

void AcBridge_InscriptionShutdown() {
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

bool AcBridge_InstallInscription() {
    if (!g_base || !g_shared) {
        return false;
    }
    g_calls_ok =
        PrologueMatches(g_base + SET_INSCRIPTION_RVA, SET_INSCRIPTION_PROLOGUE, sizeof(SET_INSCRIPTION_PROLOGUE)) &&
        PrologueMatches(g_base + GET_WEENIE_RVA, GET_WEENIE_PROLOGUE, sizeof(GET_WEENIE_PROLOGUE)) &&
        PrologueMatches(g_base + IS_OWNED_RVA, IS_OWNED_PROLOGUE, sizeof(IS_OWNED_PROLOGUE)) &&
        PrologueMatches(g_base + AcBridgeLegacyPString::CTOR_RVA, LEGACY_CTOR_PROLOGUE, sizeof(LEGACY_CTOR_PROLOGUE)) &&
        PrologueMatches(g_base + AcBridgeLegacyPString::DTOR_RVA, LEGACY_DTOR_PROLOGUE, sizeof(LEGACY_DTOR_PROLOGUE));
    return g_calls_ok;
}

void AcBridge_TickInscription(AcBridgeShared* shared) {
    if (!shared || shared != g_shared || !g_base) {
        return;
    }
    const DWORD locked = g_input_mutex ? WaitForSingleObject(g_input_mutex, 0) : WAIT_FAILED;
    if (locked != WAIT_OBJECT_0 && locked != WAIT_ABANDONED) {
        return;
    }
    AcInscriptionTransport& channel = shared->inscription;
    const uint32_t seq = channel.publish_seq;
    if (seq == channel.answered_seq) {
        ReleaseMutex(g_input_mutex);
        return;
    }
    MemoryBarrier();
    AcInscriptionTransport request{};
    request.publish_seq = seq;
    request.bridge_epoch = channel.bridge_epoch;
    request.iid = channel.iid;
    request.text_length = channel.text_length;
    memcpy(request.text, channel.text, sizeof(request.text));
    ReleaseMutex(g_input_mutex);

    // A fault in the client's calls is caught here, so the request is always answered, and only once.
    uint32_t refusal = AC_INSCRIPTION_REFUSAL_UNAVAILABLE;
    if (g_calls_ok) {
        refusal = CheckAndSend(*shared, request);
    }
    // The bridge is the answer half's only writer; UE reads answered_seq last.
    Answer(channel, seq, request.iid, refusal);
}
