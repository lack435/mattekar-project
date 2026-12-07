// server_dialog.cpp -- v138 (#2902): the server's popups (Communication_PopUpString) and yes/no
// questions (Character_ConfirmationRequest type 7; #3327: also types 2, 3 and 6, the skill,
// attribute and augmentation questions) published for UE, and UE's answer sent back through the
// client's own ConfirmationResponse. The client still shows its own dialog, in the
// hidden window, exactly as before: the detours only copy what it was handed. v149 (#3326): the
// client's own yes/no questions too (client_dialog.cpp finds, reads and answers them), each
// published while the client shows it.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "client_dialog.h"
#include "server_dialog.h"
#include "ac_server_dialog_policy.h"

// ClientCommunicationSystem::Handle_Communication__PopUpString, thiscall(this, PStringBase<char>*),
// `ret 4` (CM_Communication_DispatchUI_PopUpString 0x6A5E00 unpacks the one string and calls it).
static const uint32_t POPUP_STRING_RVA = 0x180B90u;
static const uint8_t POPUP_STRING_PROLOGUE[] = {
    0x81, 0xEC, 0x14, 0x01, 0x00, 0x00, 0x56, 0x57, 0x8D, 0x8C, 0x24, 0x8C, 0x00, 0x00, 0x00 };
// The server's questions, each a CM_Character::SendNotice_*_ConfirmationRequest: a static cdecl
// fanout (PStringBase<char>*, uint context), plain `ret`, the same shape as the craft notice the
// inventory capture hooks (0x2A34E0); each prologue's push names its notice id. gmGamePlayUI shows
// types 2, 3 and 6 with " Continue?" after the server's words (its RecvNotice_* handlers), type 7
// as the server sent it.
struct FServerQuestionHook {
    uint32_t rva;
    uint8_t prologue[12];
    uint32_t confirmationType;
    bool continueSuffix;
    const char* name;
};
static const uint32_t SERVER_QUESTION_HOOKS = 4u;
static const FServerQuestionHook QUESTION_HOOKS[SERVER_QUESTION_HOOKS] = {
    {0x2A37F0u, {0xE8, 0x1B, 0x70, 0xDD, 0xFF, 0x8B, 0x10, 0x68, 0x7A, 0xD2, 0x4D, 0x00}, 7u, false,
     "SendNotice_YesNo_ConfirmationRequest"},
    {0x2A3380u, {0xE8, 0x8B, 0x74, 0xDD, 0xFF, 0x8B, 0x10, 0x68, 0x09, 0xD2, 0x4D, 0x00}, 2u, true,
     "SendNotice_AlterSkill_ConfirmationRequest"},
    {0x2A3320u, {0xE8, 0xEB, 0x74, 0xDD, 0xFF, 0x8B, 0x10, 0x68, 0x0A, 0xD2, 0x4D, 0x00}, 3u, true,
     "SendNotice_AlterAttribute_ConfirmationRequest"},
    {0x2A33E0u, {0xE8, 0x2B, 0x74, 0xDD, 0xFF, 0x8B, 0x10, 0x68, 0x0B, 0xD2, 0x4D, 0x00}, 6u, true,
     "SendNotice_Augmentation_ConfirmationRequest"},
};
// CM_Character::Event_ConfirmationResponse, cdecl(type, context, response): what retail's own
// dialog sends, and what the craft and fellowship answers send.
static const uint32_t CONFIRMATION_RESPONSE_RVA = 0x2A2030u;

using PopUpStringFn = uint32_t (__thiscall*)(void* self, void* text);
using QuestionNoticeFn = bool (__cdecl*)(void* text, uint32_t context);
using ConfirmationResponseFn = bool (__cdecl*)(uint32_t type, uint32_t context, uint32_t response);

static AcBridgeShared* g_shared = nullptr;
static HANDLE g_input_mutex = nullptr;
static PopUpStringFn g_original_popup = nullptr;
static QuestionNoticeFn g_original_questions[SERVER_QUESTION_HOOKS] = {};
static void* g_popup_hook = nullptr;
static void* g_question_hooks[SERVER_QUESTION_HOOKS] = {};
static bool g_in_world = false;
// v149: the client question published now (its dialog context), 0 for none.
static uint32_t g_client_context = 0u;

static bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length) {
    __try {
        return memcmp(reinterpret_cast<const void*>(at), signature, length) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Copy an AC1Legacy PStringBase<char> (one word -> ref buffer: length incl. NUL at +0x08,
// text at +0x14) into out, cut to capacity. outFullLength is the string's own length.
static bool CopyClientText(const void* field, char* out, uint32_t capacity, uint32_t* outFullLength) {
    *outFullLength = 0u;
    out[0] = '\0';
    if (!field) return false;
    __try {
        const uint8_t* buffer = *reinterpret_cast<const uint8_t* const*>(field);
        if (!buffer) return false;
        const uint32_t stored = *reinterpret_cast<const uint32_t*>(buffer + 8u);
        if (stored < 1u || stored > 65536u) return false;
        const uint32_t full = stored - 1u;
        const uint32_t length = full < capacity - 1u ? full : capacity - 1u;
        memcpy(out, buffer + 0x14u, length);
        out[length] = '\0';
        *outFullLength = full;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = '\0';
        return false;
    }
}

static uint32_t BridgeEpoch() {
    return g_shared ? g_shared->inventory_extension.header.bridge_epoch : 0u;
}

static void BeginWrite(AcServerDialogSnapshot& snapshot) {
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&snapshot.seq));
    _ReadWriteBarrier();
}

static void EndWrite(AcServerDialogSnapshot& snapshot) {
    _ReadWriteBarrier();
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&snapshot.seq));
}

// Publish text (copied holds one byte past an entry's text, so a longer one is flagged as cut).
static void PublishText(uint32_t kind, uint32_t serverType, uint32_t serverContext, const char* copied,
                        uint32_t fullLength, uint32_t copiedCapacity) {
    if (!g_shared) return;
    AcServerDialogSnapshot& snapshot = g_shared->server_dialogs.snapshot;
    BeginWrite(snapshot);
    snapshot.bridge_epoch = BridgeEpoch();
    AcServerDialog_Append(snapshot, kind, serverType, serverContext, copied,
        fullLength < copiedCapacity - 1u ? fullLength : copiedCapacity - 1u);
    EndWrite(snapshot);
}

static void Publish(uint32_t kind, uint32_t serverType, uint32_t serverContext, const void* text) {
    char copied[AC_SERVER_DIALOG_TEXT_MAX + 1]{};
    uint32_t fullLength = 0u;
    CopyClientText(text, copied, sizeof(copied), &fullLength);
    PublishText(kind, serverType, serverContext, copied, fullLength, sizeof(copied));
}

// v149: follow the client's shown question. One it stops showing (answered here or in the client,
// closed by its owner, replaced by the next in its queue) closes; a newly shown one is published.
static void TrackClientQuestion() {
    const uint32_t shown = AcBridge_ShownClientDialog();
    if (shown == g_client_context) return;
    AcServerDialogSnapshot& snapshot = g_shared->server_dialogs.snapshot;
    if (g_client_context != 0u) {
        BeginWrite(snapshot);
        AcServerDialog_CloseOfKind(snapshot, AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, 0u, g_client_context);
        EndWrite(snapshot);
    }
    g_client_context = 0u;
    if (shown == 0u) return;
    char text[AC_SERVER_DIALOG_TEXT_MAX + 1]{};
    uint32_t fullLength = 0u;
    // A question with no words can't be answered sensibly: leave it unpublished and read again next tick.
    if (!AcBridge_ReadClientDialogText(shown, text, sizeof(text), &fullLength)) return;
    g_client_context = shown;
    PublishText(AC_SERVER_DIALOG_KIND_CLIENT_YES_NO, 0u, shown, text, fullLength, sizeof(text));
}

static uint32_t __fastcall HookedPopUpString(void* self, void*, void* text) {
    // A new character's welcome arrives with the player, possibly before this frame's tick sees it in
    // world, so a popup is published whenever it comes; retail shows its own dialog regardless.
    Publish(AC_SERVER_DIALOG_KIND_NOTICE, 0u, 0u, text);
    PopUpStringFn original = g_original_popup;
    return original ? original(self, text) : 0u;
}

// One detour per question notice (each needs its own trampoline); HookIndex names its QUESTION_HOOKS entry.
template <uint32_t HookIndex>
static bool __cdecl HookedQuestionNotice(void* text, uint32_t context) {
    const FServerQuestionHook& hook = QUESTION_HOOKS[HookIndex];
    if (context != 0u) {
        char copied[AC_SERVER_DIALOG_TEXT_MAX + 1]{};
        uint32_t fullLength = 0u;
        CopyClientText(text, copied, sizeof(copied), &fullLength);
        if (hook.continueSuffix) {
            // As retail's dialog reads: the server's words, then " Continue?".
            static const char SUFFIX[] = " Continue?";
            const uint32_t length = static_cast<uint32_t>(strlen(copied));
            const uint32_t room = static_cast<uint32_t>(sizeof(copied)) - 1u - length;
            const uint32_t added = room < sizeof(SUFFIX) - 1u ? room : static_cast<uint32_t>(sizeof(SUFFIX)) - 1u;
            memcpy(copied + length, SUFFIX, added);
            copied[length + added] = '\0';
            fullLength += static_cast<uint32_t>(sizeof(SUFFIX)) - 1u;
        }
        PublishText(AC_SERVER_DIALOG_KIND_YES_NO, hook.confirmationType, context, copied, fullLength, sizeof(copied));
    }
    const QuestionNoticeFn original = g_original_questions[HookIndex];
    return original ? original(text, context) : false;
}

static void* const QUESTION_DETOURS[SERVER_QUESTION_HOOKS] = {
    reinterpret_cast<void*>(&HookedQuestionNotice<0u>),
    reinterpret_cast<void*>(&HookedQuestionNotice<1u>),
    reinterpret_cast<void*>(&HookedQuestionNotice<2u>),
    reinterpret_cast<void*>(&HookedQuestionNotice<3u>),
};

static bool IsServerQuestionType(uint32_t confirmationType) {
    for (const FServerQuestionHook& hook : QUESTION_HOOKS) {
        if (hook.confirmationType == confirmationType) return true;
    }
    return false;
}

static bool InstallOne(uintptr_t base, uint32_t rva, const uint8_t* prologue, size_t prologueLength,
                       void* detour, void** original, void** target, const char* name) {
    if (*target) return true;
    void* address = reinterpret_cast<void*>(base + rva);
    if (!PrologueMatches(base + rva, prologue, prologueLength)) {
        OutputDebugStringA("acbridge: server dialog hook prologue mismatch; not hooked: ");
        OutputDebugStringA(name);
        OutputDebugStringA("\n");
        return false;
    }
    if (MH_CreateHook(address, detour, original) != MH_OK || MH_EnableHook(address) != MH_OK) {
        MH_RemoveHook(address);
        *original = nullptr;
        return false;
    }
    *target = address;
    return true;
}

static bool RemoveOne(void** target, void** original) {
    if (!*target) return true;
    const MH_STATUS removed = MH_RemoveHook(*target);
    if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
    *target = nullptr;
    *original = nullptr;
    return true;
}

// Take UE's answer, if one is waiting: ack it, then send it when it is for an open question of
// this bridge. A stale or unknown answer is acked and dropped.
static void ConsumeResponse() {
    if (!g_input_mutex) return;
    const DWORD locked = WaitForSingleObject(g_input_mutex, 0);
    if (locked != WAIT_OBJECT_0 && locked != WAIT_ABANDONED) return;
    AcServerDialogResponse& channel = g_shared->server_dialogs.response;
    if (channel.publish_seq == channel.accepted_seq) {
        ReleaseMutex(g_input_mutex);
        return;
    }
    const AcServerDialogResponse response = channel;
    channel.accepted_seq = channel.publish_seq;
    ReleaseMutex(g_input_mutex);
    if (!AcServerDialog_IsAnswer(response, BridgeEpoch())) return;

    AcServerDialogSnapshot& snapshot = g_shared->server_dialogs.snapshot;
    AcServerDialogEntry* entry = AcServerDialog_FindOpen(snapshot, response.serial);
    if (!entry) return;
    HMODULE module = AcClientModule();
    bool sent = false;
    if (entry->kind == AC_SERVER_DIALOG_KIND_CLIENT_YES_NO) {
        // The client's own question: its Yes or No, pressed on the dialog it shows.
        sent = AcBridge_AnswerClientDialog(entry->server_context,
            response.decision == AC_SERVER_DIALOG_DECISION_YES);
    } else if (module) {
        __try {
            sent = reinterpret_cast<ConfirmationResponseFn>(
                reinterpret_cast<uintptr_t>(module) + CONFIRMATION_RESPONSE_RVA)(
                    entry->server_type, entry->server_context,
                    response.decision == AC_SERVER_DIALOG_DECISION_YES ? 1u : 0u);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            sent = false;
        }
    }
    BeginWrite(snapshot);
    if (sent) {
        AcServerDialog_CloseOfKind(snapshot, entry->kind, entry->server_type, entry->server_context);
    } else {
        // Nothing may have gone: the question stays open and the reader, seeing the count rise, asks again.
        ++entry->answer_refusals;
    }
    EndWrite(snapshot);
}

void AcBridge_ServerDialogInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_in_world = false;
    g_client_context = 0u;
    if (!shared) return;
    AcServerDialogSnapshot& snapshot = shared->server_dialogs.snapshot;
    BeginWrite(snapshot);
    const uint32_t seq = snapshot.seq;
    // A reinjected bridge numbers on from the last one, so its dialogs are newer than any a reader
    // has seen even if the epoch repeats (the old bridge's dialogs go with it).
    const uint32_t latest = snapshot.schema == AC_SERVER_DIALOG_SCHEMA ? snapshot.latest_serial : 0u;
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.seq = seq;
    snapshot.latest_serial = latest;
    snapshot.schema = AC_SERVER_DIALOG_SCHEMA;
    bool hooked = g_popup_hook != nullptr;
    for (void* hook : g_question_hooks) {
        hooked = hooked || hook != nullptr;
    }
    snapshot.flags = hooked ? AC_SERVER_DIALOG_VALID : AC_SERVER_DIALOG_NONE;
    snapshot.bridge_epoch = BridgeEpoch();
    EndWrite(snapshot);
    // An answer written for an earlier bridge is never sent by this one.
    const DWORD locked = input_mutex ? WaitForSingleObject(input_mutex, 1000u) : WAIT_FAILED;
    if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
        AcServerDialogResponse& response = shared->server_dialogs.response;
        response.schema = AC_SERVER_DIALOG_SCHEMA;
        response.accepted_seq = response.publish_seq;
        ReleaseMutex(input_mutex);
    }
}

void AcBridge_ServerDialogShutdown() {
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_TickServerDialogs(AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared) return;
    AcServerDialogSnapshot& snapshot = shared->server_dialogs.snapshot;
    const bool inWorld = player_iid != 0u;
    if (g_in_world && !inWorld) {
        // The questions end with the session (the server forgets them on logout).
        BeginWrite(snapshot);
        AcServerDialog_CloseAll(snapshot);
        EndWrite(snapshot);
        g_client_context = 0u;
    }
    g_in_world = inWorld;
    ConsumeResponse();
    if (inWorld) TrackClientQuestion();
}

void AcBridge_ServerDialogConfirmationEnded(uint32_t confirmation_type, uint32_t context) {
    if (!g_shared || !IsServerQuestionType(confirmation_type)) return;
    AcServerDialogSnapshot& snapshot = g_shared->server_dialogs.snapshot;
    BeginWrite(snapshot);
    AcServerDialog_Close(snapshot, confirmation_type, context);
    EndWrite(snapshot);
}

bool AcBridge_InstallServerDialogHooks() {
    HMODULE module = AcClientModule();
    if (!module || !g_shared) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    const bool popup = InstallOne(base, POPUP_STRING_RVA, POPUP_STRING_PROLOGUE,
        sizeof(POPUP_STRING_PROLOGUE), reinterpret_cast<void*>(&HookedPopUpString),
        reinterpret_cast<void**>(&g_original_popup), &g_popup_hook, "Handle_Communication__PopUpString");
    bool questions = true;
    bool anyQuestion = false;
    for (uint32_t index = 0u; index < SERVER_QUESTION_HOOKS; ++index) {
        const FServerQuestionHook& hook = QUESTION_HOOKS[index];
        const bool installed = InstallOne(base, hook.rva, hook.prologue, sizeof(hook.prologue),
            QUESTION_DETOURS[index], reinterpret_cast<void**>(&g_original_questions[index]),
            &g_question_hooks[index], hook.name);
        questions = questions && installed;
        anyQuestion = anyQuestion || installed;
    }
    const bool client = AcBridge_InstallClientDialogHook();
    AcServerDialogSnapshot& snapshot = g_shared->server_dialogs.snapshot;
    BeginWrite(snapshot);
    snapshot.flags = (popup || anyQuestion || client) ? AC_SERVER_DIALOG_VALID : AC_SERVER_DIALOG_NONE;
    EndWrite(snapshot);
    return popup && questions && client;
}

bool AcBridge_RemoveServerDialogHooks() {
    const bool popup = RemoveOne(&g_popup_hook, reinterpret_cast<void**>(&g_original_popup));
    bool questions = true;
    for (uint32_t index = 0u; index < SERVER_QUESTION_HOOKS; ++index) {
        questions = RemoveOne(&g_question_hooks[index], reinterpret_cast<void**>(&g_original_questions[index])) &&
            questions;
    }
    const bool client = AcBridge_RemoveClientDialogHook();
    g_client_context = 0u;
    if (popup && questions && client && g_shared) {
        AcServerDialogSnapshot& snapshot = g_shared->server_dialogs.snapshot;
        BeginWrite(snapshot);
        AcServerDialog_CloseAll(snapshot);
        snapshot.flags = AC_SERVER_DIALOG_NONE;
        EndWrite(snapshot);
    }
    return popup && questions && client;
}
