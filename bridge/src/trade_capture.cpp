// trade_capture.cpp -- v144 (#3019): retail's secure trade (re/offsets/trade.md). ClientTradeSystem, the
// singleton at 0x0087174C, owns one Trade with both lists and both acceptance flags; the server's echoes
// keep it current and drive the client's own (hidden) trade window. Between frames the bridge publishes
// it (polled) and applies UE's request through ClientTradeSystem's calls, which only send: the session
// changes when the server answers, exactly as for a click in retail's window. Four leaf detours on the
// server's trade events: it voids both acceptances when an item goes on (AddToTrade, or TradeFailure for
// a refused one) and with ClearTradeAcceptance, but retail's client un-marks them only in its own window
// and leaves the Trade's flags set, so the bridge clears them with each; and RegisterTrade counts each
// trade, so a close and reopen with the same partner between two polls is still a new session. They run
// on the render thread and are removed under the eject park (re/offsets/trade.md).

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "object_walk_internal.h"
#include "present_hook.h"
#include "trade_capture.h"
#include "trade_policy.h"

using namespace ObjectWalkPrivate;

// ClientTradeSystem (VAs - 0x400000; live-verified 2026-10-12, re/offsets/trade.md).
static const uint32_t TRADE_SYSTEM_GLOBAL_RVA = 0x47174Cu;  // ClientTradeSystem*
static const uint32_t SYSTEM_TRADE = 0x10u;                  // Trade* m_pTrade
static const uint32_t SYSTEM_INITIATOR = 0x14u;              // m_iidTradeInitiator
static const uint32_t SYSTEM_PARTNER = 0x18u;                // m_iidTradePartner (0: no trade open)
// Trade: two PackableList<ContentProfile> {vtable, head, tail, count} and the flags.
static const uint32_t TRADE_SELF_LIST = 0x04u;
static const uint32_t TRADE_PARTNER_LIST = 0x14u;
static const uint32_t LIST_HEAD = 0x04u;
static const uint32_t TRADE_ACCEPTED = 0x38u;
static const uint32_t TRADE_PARTNER_ACCEPTED = 0x3Cu;
// PackableLLNode<ContentProfile>: {ContentProfile {vtable, m_iid, m_uContainerProperties}, next, prev}.
static const uint32_t NODE_IID = 0x04u;
static const uint32_t NODE_CONTAINER = 0x08u;
static const uint32_t NODE_NEXT = 0x0Cu;
// Retail caps a Trade list at 0x1A0A entries (Trade::AddItem); a longer walk is a broken list.
static const uint32_t LIST_WALK_LIMIT = 0x1A0Au;
static const uint32_t SMARTBOX_PLAYER_IID = 0xF4u;

// ClientTradeSystem's calls, all __thiscall with callee cleanup (re/offsets/trade.md).
static const uint32_t ADD_RVA = 0x16E780u;      // AddItemToSelfTradeList(iid, slot), ret 8
static const uint8_t ADD_PROLOGUE[] = { 0x8B, 0x44, 0x24, 0x08, 0x8B, 0x4C, 0x24, 0x04 };
static const uint32_t ACCEPT_RVA = 0x16E7A0u;   // AcceptTrade(), ret
static const uint8_t ACCEPT_PROLOGUE[] = { 0x8B, 0x41, 0x10, 0xC7, 0x40, 0x38, 0x01, 0x00 };
static const uint32_t DECLINE_RVA = 0x16E7C0u;  // DeclineTrade(), ret
static const uint8_t DECLINE_PROLOGUE[] = { 0x8B, 0x41, 0x10, 0xC7, 0x40, 0x38, 0x00, 0x00 };
static const uint32_t RESET_RVA = 0x16E7D0u;    // ResetTrade(): jmp CM_Trade::Event_ResetTrade
static const uint8_t RESET_PROLOGUE[] = { 0xE9, 0x5B, 0xFB, 0x13, 0x00 };
static const uint32_t CLOSE_RVA = 0x16E7E0u;    // CloseTradeNegotiations(): jmp CM_Trade::Event_CloseTradeNegotiations
static const uint8_t CLOSE_PROLOGUE[] = { 0xE9, 0x5B, 0xF9, 0x13, 0x00 };
static const uint32_t OPEN_RVA = 0x16EC90u;     // AttemptToOpenTradeNegotiations(target) -> bool, ret 4
static const uint8_t OPEN_PROLOGUE[] = { 0x81, 0xEC, 0x94, 0x00, 0x00, 0x00, 0xE8, 0x75 };
static const uint32_t IS_OWNED_RVA = 0x18DF90u; // ACCWeenieObject::IsOwnedByPlayer() -> int
static const uint8_t IS_OWNED_PROLOGUE[] = { 0xA1, 0x58, 0xDA, 0x83, 0x00, 0x8B, 0x80, 0xF4 };
static const uint32_t GET_SYSTEM_RVA = 0x16E6B0u; // ClientTradeSystem::GetTradeSystem: mov eax, [global]; ret
static const uint8_t GET_SYSTEM_PROLOGUE[] = { 0xA1, 0x4C, 0x17, 0x87, 0x00, 0xC3 };
// The server's trade events: three void both acceptances, though none of their handlers clears the Trade's
// flags, and RegisterTrade opens each trade (re/offsets/trade.md; prologues and ret sizes live 2026-10-12).
// All thiscall, callee cleans.
static const uint32_t RECV_REGISTER_RVA = 0x16EE00u; // Handle_Trade_Recv_RegisterTrade(initiator, partner, stamp), ret 0x10
static const uint8_t RECV_REGISTER_PROLOGUE[] = { 0x8B, 0x44, 0x24, 0x04, 0x56, 0x8B, 0xF1, 0x8B };
static const uint32_t RECV_ADD_RVA = 0x16EF90u;      // Handle_Trade_Recv_AddToTrade(iid, side, slot), ret 0xC
static const uint8_t RECV_ADD_PROLOGUE[] = { 0x53, 0x8B, 0x5C, 0x24, 0x0C, 0x83, 0xFB, 0x01 };
static const uint32_t RECV_FAILURE_RVA = 0x16E740u;  // Handle_Trade_Recv_TradeFailure(iid, reason), ret 8
static const uint8_t RECV_FAILURE_PROLOGUE[] = { 0x8B, 0x49, 0x10, 0x56, 0x8B, 0x74, 0x24, 0x08 };
static const uint32_t CLEAR_ACCEPTANCE_RVA = 0x16E770u; // Handle_Trade_Recv_ClearTradeAcceptance(), ret
static const uint8_t CLEAR_ACCEPTANCE_PROLOGUE[] = { 0xE8, 0xFB, 0xFC, 0x13, 0x00, 0x33, 0xC0, 0xC3 };

using AddFn = void(__thiscall*)(void* system, uint32_t iid, int32_t slot);
using VoidFn = void(__thiscall*)(void* system);
using OpenFn = bool(__thiscall*)(void* system, uint32_t target);
using IsOwnedFn = int(__thiscall*)(void* weenie);
// The stamp is a double: passed through as two dwords.
using RecvRegisterFn = uint32_t(__thiscall*)(void* system, uint32_t initiator, uint32_t partner, uint32_t stampLow,
                                             uint32_t stampHigh);
using RecvAddFn = uint32_t(__thiscall*)(void* system, uint32_t iid, uint32_t side, uint32_t slot);
using RecvFailureFn = uint32_t(__thiscall*)(void* system, uint32_t iid, uint32_t reason);
using ClearAcceptanceFn = uint32_t(__thiscall*)(void* system);

static AcBridgeShared* g_shared = nullptr;
static HANDLE g_input_mutex = nullptr;
static uintptr_t g_base = 0u;
static bool g_calls_ok = false;
static uint32_t g_generation = 0u;
static uint32_t g_previous_partner = 0u;
static uint32_t g_previous_registrations = 0u;
static AcTradeSession g_value{};  // the session being built (49 KB: kept off the client's stack)
static AcTradeSession g_last{};
static bool g_published = false;
static RecvRegisterFn g_original_register = nullptr;
static RecvAddFn g_original_add = nullptr;
static RecvFailureFn g_original_failure = nullptr;
static ClearAcceptanceFn g_original_clear = nullptr;
static void* g_register_hook = nullptr;
static void* g_add_hook = nullptr;
static void* g_failure_hook = nullptr;
static void* g_clear_hook = nullptr;
// RegisterTrade events seen (the render thread writes it; the tick reads it on the same thread).
static volatile LONG g_registrations = 0;
// Leaf-detour bookkeeping for removal under the eject park (client_weather.cpp's rule).
static volatile LONG g_active_depth = 0;
static volatile LONG g_foreign_thread_seen = 0;
static volatile LONG g_unattributed_thread_id = 0;

static bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length) {
    __try {
        return memcmp(reinterpret_cast<const void*>(at), signature, length) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The server voided both acceptances (ACE does as an item goes on, whichever side, and refused or not).
// Retail's client un-marks them only in its trade window and leaves the Trade's flags set, so a partner's
// acceptance the server dropped would still be published. Clear them with it: the session then says what
// the server holds.
static void ClearAcceptances(void* system) {
    __try {
        if (const uintptr_t trade = system ? U32(reinterpret_cast<uintptr_t>(system) + SYSTEM_TRADE) : 0u) {
            *reinterpret_cast<volatile uint32_t*>(trade + TRADE_ACCEPTED) = 0u;
            *reinterpret_cast<volatile uint32_t*>(trade + TRADE_PARTNER_ACCEPTED) = 0u;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void EnterDetour() {
    InterlockedIncrement(&g_active_depth);
    const LONG threadId = static_cast<LONG>(GetCurrentThreadId());
    const DWORD renderThreadId = AcBridge_GetRenderThreadId();
    if (renderThreadId == 0u) {
        const LONG first = InterlockedCompareExchange(&g_unattributed_thread_id, threadId, 0);
        if (first != 0 && first != threadId) {
            InterlockedExchange(&g_foreign_thread_seen, 1);
        }
    } else if (threadId != static_cast<LONG>(renderThreadId)) {
        InterlockedExchange(&g_foreign_thread_seen, 1);
    }
}

static uint32_t __fastcall HookedRecvRegister(void* system, void* edx, uint32_t initiator, uint32_t partner,
                                              uint32_t stampLow, uint32_t stampHigh) {
    (void)edx;
    uint32_t result = 0u;
    EnterDetour();
    __try {
        InterlockedIncrement(&g_registrations);
        if (const RecvRegisterFn original = g_original_register) {
            result = original(system, initiator, partner, stampLow, stampHigh);
        }
    } __finally {
        InterlockedDecrement(&g_active_depth);
    }
    return result;
}

static uint32_t __fastcall HookedRecvAdd(void* system, void* edx, uint32_t iid, uint32_t side, uint32_t slot) {
    (void)edx;
    uint32_t result = 0u;
    EnterDetour();
    __try {
        ClearAcceptances(system);
        if (const RecvAddFn original = g_original_add) {
            result = original(system, iid, side, slot);
        }
    } __finally {
        InterlockedDecrement(&g_active_depth);
    }
    return result;
}

static uint32_t __fastcall HookedRecvFailure(void* system, void* edx, uint32_t iid, uint32_t reason) {
    (void)edx;
    uint32_t result = 0u;
    EnterDetour();
    __try {
        ClearAcceptances(system);
        if (const RecvFailureFn original = g_original_failure) {
            result = original(system, iid, reason);
        }
    } __finally {
        InterlockedDecrement(&g_active_depth);
    }
    return result;
}

static uint32_t __fastcall HookedClearAcceptance(void* system, void* edx) {
    (void)edx;
    uint32_t result = 0u;
    EnterDetour();
    __try {
        ClearAcceptances(system);
        if (const ClearAcceptanceFn original = g_original_clear) {
            result = original(system);
        }
    } __finally {
        InterlockedDecrement(&g_active_depth);
    }
    return result;
}

// One prologue-checked detour; false (nothing left hooked at target) when it cannot install.
static bool InstallDetour(uint32_t rva, const uint8_t* prologue, size_t length, void* detour, void** outOriginal,
                          void** outHook) {
    if (*outHook) {
        return true;
    }
    void* target = reinterpret_cast<void*>(g_base + rva);
    if (!PrologueMatches(g_base + rva, prologue, length)) {
        return false;
    }
    if (MH_CreateHook(target, detour, outOriginal) != MH_OK || MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        *outOriginal = nullptr;
        return false;
    }
    *outHook = target;
    return true;
}

static bool RemoveDetour(void** hook, void** original) {
    if (*hook) {
        const MH_STATUS removed = MH_RemoveHook(*hook);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) {
            return false;
        }
        *hook = nullptr;
        *original = nullptr;
    }
    return true;
}

static bool RemoveDetours() {
    g_calls_ok = false;
    return RemoveDetour(&g_register_hook, reinterpret_cast<void**>(&g_original_register)) &&
        RemoveDetour(&g_add_hook, reinterpret_cast<void**>(&g_original_add)) &&
        RemoveDetour(&g_failure_hook, reinterpret_cast<void**>(&g_original_failure)) &&
        RemoveDetour(&g_clear_hook, reinterpret_cast<void**>(&g_original_clear));
}

static uint32_t BridgeEpoch() {
    return g_shared ? g_shared->inventory_extension.header.bridge_epoch : 0u;
}

// One Trade list into published nodes, in its order; true when it held more than fit.
static bool GatherList(uintptr_t objMaint, uintptr_t list, AcInventoryNode* out, uint32_t* outCount) {
    *outCount = 0u;
    uint32_t walked = 0u;
    for (uintptr_t node = U32(list + LIST_HEAD); node; node = U32(node + NODE_NEXT)) {
        if (++walked > LIST_WALK_LIMIT) {
            return true;
        }
        if (*outCount >= AC_TRADE_MAX_ITEMS) {
            return true;
        }
        AcInventoryNode& entry = out[(*outCount)++];
        entry.iid = U32(node + NODE_IID);
        entry.ordinal = *outCount - 1u;
        entry.slot_kind = U32(node + NODE_CONTAINER) ? AC_INVENTORY_SLOT_CONTAINER : AC_INVENTORY_SLOT_ITEM;
        if (const uintptr_t weenie = WeenieLookup(objMaint, entry.iid)) {
            InventoryCopyMetadata(g_base, weenie, &entry);
        }
    }
    return false;
}

static bool OnEitherList(const AcTradeSession& session, uint32_t iid) {
    for (uint32_t index = 0u; index < session.self_count; ++index) {
        if (session.self_items[index].iid == iid) {
            return true;
        }
    }
    for (uint32_t index = 0u; index < session.partner_count; ++index) {
        if (session.partner_items[index].iid == iid) {
            return true;
        }
    }
    return false;
}

// Applies one current request; the result is what the client did with it (the session follows the echo).
static uint32_t ApplyRequest(uintptr_t system, uintptr_t objMaint, uint32_t playerIid,
                             const AcTradeSession& session, const AcTradeRequest& request,
                             uint32_t* outRefusal) {
    void* const self = reinterpret_cast<void*>(system);
    switch (request.operation) {
    case AC_TRADE_OP_OPEN: {
        const bool bKnown = request.target_iid && WeenieLookup(objMaint, request.target_iid) != 0u;
        *outRefusal = AcTrade_CheckOpen(request.target_iid, playerIid, bKnown, session.partner_iid);
        if (*outRefusal != AC_TRADE_REFUSAL_NONE) {
            return AC_TRADE_RESULT_REFUSED;
        }
        // Retail's own peace-mode check: outside it the client says so and sends nothing.
        if (!reinterpret_cast<OpenFn>(g_base + OPEN_RVA)(self, request.target_iid)) {
            *outRefusal = AC_TRADE_REFUSAL_NOT_PEACE;
            return AC_TRADE_RESULT_REFUSED;
        }
        return AC_TRADE_RESULT_SENT;
    }
    case AC_TRADE_OP_ADD: {
        AcTradeAddFacts facts{};
        const uintptr_t weenie = request.target_iid ? WeenieLookup(objMaint, request.target_iid) : 0u;
        facts.bKnown = weenie != 0u;
        facts.bCarried = weenie && reinterpret_cast<IsOwnedFn>(g_base + IS_OWNED_RVA)(
            reinterpret_cast<void*>(weenie)) != 0;
        facts.bOnEitherList = OnEitherList(session, request.target_iid);
        facts.SelfCount = session.self_count;
        *outRefusal = AcTrade_CheckAdd(request.target_iid, facts);
        if (*outRefusal != AC_TRADE_REFUSAL_NONE) {
            return AC_TRADE_RESULT_REFUSED;
        }
        // The slot is the list position retail's window inserts at; the end of the list.
        reinterpret_cast<AddFn>(g_base + ADD_RVA)(self, request.target_iid,
            static_cast<int32_t>(session.self_count));
        return AC_TRADE_RESULT_SENT;
    }
    case AC_TRADE_OP_ACCEPT:
        // The lists as gathered this tick: never accept what no reader can show.
        *outRefusal = AcTrade_CheckAccept(session.flags);
        if (*outRefusal != AC_TRADE_REFUSAL_NONE) {
            return AC_TRADE_RESULT_REFUSED;
        }
        reinterpret_cast<VoidFn>(g_base + ACCEPT_RVA)(self);
        return AC_TRADE_RESULT_SENT;
    case AC_TRADE_OP_DECLINE:
        reinterpret_cast<VoidFn>(g_base + DECLINE_RVA)(self);
        return AC_TRADE_RESULT_SENT;
    case AC_TRADE_OP_RESET:
        reinterpret_cast<VoidFn>(g_base + RESET_RVA)(self);
        return AC_TRADE_RESULT_SENT;
    case AC_TRADE_OP_CLOSE:
        reinterpret_cast<VoidFn>(g_base + CLOSE_RVA)(self);
        return AC_TRADE_RESULT_SENT;
    default:
        *outRefusal = AC_TRADE_REFUSAL_UNKNOWN_OP;
        return AC_TRADE_RESULT_REFUSED;
    }
}

static void Publish(const AcTradeSession& value) {
    AcTradeSession& session = g_shared->trade.session;
    if (g_published && memcmp(reinterpret_cast<const uint8_t*>(&value) + 4,
                              reinterpret_cast<const uint8_t*>(&g_last) + 4, sizeof(value) - 4) == 0) {
        return;
    }
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&session.seq));
    _ReadWriteBarrier();
    memcpy(reinterpret_cast<uint8_t*>(&session) + 4, reinterpret_cast<const uint8_t*>(&value) + 4,
           sizeof(session) - 4);
    _ReadWriteBarrier();
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&session.seq));
    g_last = value;
    g_published = true;
}

void AcBridge_TradeInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    g_generation = 0u;
    g_previous_partner = 0u;
    g_published = false;
    g_last = AcTradeSession{};
    if (!shared) {
        return;
    }
    // A request written for an earlier bridge is never applied by this one.
    const DWORD locked = input_mutex ? WaitForSingleObject(input_mutex, 1000u) : WAIT_FAILED;
    if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
        AcTradeRequest& request = shared->trade.request;
        request.schema = AC_TRADE_SCHEMA;
        request.accepted_seq = request.publish_seq;
        ReleaseMutex(input_mutex);
    }
}

void AcBridge_TradeShutdown() {
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_TickTrade(AcBridgeShared* shared) {
    if (!shared || shared != g_shared || !g_base) {
        return;
    }
    AcTradeSession& value = g_value;
    memset(&value, 0, sizeof(value));
    value.schema = AC_TRADE_SCHEMA;
    value.bridge_epoch = BridgeEpoch();
    value.last_request_seq = g_last.last_request_seq;
    value.last_result = g_last.last_result;
    value.last_refusal = g_last.last_refusal;
    __try {
        const uintptr_t system = g_calls_ok ? U32(g_base + TRADE_SYSTEM_GLOBAL_RVA) : 0u;
        const uintptr_t trade = system ? U32(system + SYSTEM_TRADE) : 0u;
        const uintptr_t smartBox = U32(g_base + SMARTBOX_RVA);
        const uint32_t playerIid = smartBox ? U32(smartBox + SMARTBOX_PLAYER_IID) : 0u;
        const uintptr_t objMaint = U32(g_base + COBJECTMAINT_RVA);
        const bool bUsable = system && trade && playerIid && objMaint;
        if (bUsable) {
            value.flags |= AC_TRADE_SESSION_VALID;
            // Open only while ClientTradeSystem names a partner: the Trade keeps a stale partner and
            // status after a close (re/offsets/trade.md).
            const uint32_t partner = U32(system + SYSTEM_PARTNER);
            const uint32_t registrations = static_cast<uint32_t>(InterlockedCompareExchange(&g_registrations, 0, 0));
            g_generation = AcTrade_NextGeneration(g_generation, g_previous_partner, partner, g_previous_registrations,
                                                  registrations);
            g_previous_partner = partner;
            g_previous_registrations = registrations;
            value.session_generation = g_generation;
            if (partner) {
                value.flags |= AC_TRADE_SESSION_OPEN;
                value.partner_iid = partner;
                if (U32(system + SYSTEM_INITIATOR) == playerIid) {
                    value.flags |= AC_TRADE_SESSION_INITIATOR;
                }
                if (U32(trade + TRADE_ACCEPTED)) {
                    value.flags |= AC_TRADE_SESSION_ACCEPTED;
                }
                if (U32(trade + TRADE_PARTNER_ACCEPTED)) {
                    value.flags |= AC_TRADE_SESSION_PARTNER_ACCEPTED;
                }
                if (GatherList(objMaint, trade + TRADE_SELF_LIST, value.self_items, &value.self_count)) {
                    value.flags |= AC_TRADE_SESSION_SELF_OVERFLOW;
                }
                if (GatherList(objMaint, trade + TRADE_PARTNER_LIST, value.partner_items, &value.partner_count)) {
                    value.flags |= AC_TRADE_SESSION_PARTNER_OVERFLOW;
                }
                if (const uintptr_t partnerWeenie = WeenieLookup(objMaint, partner)) {
                    AcInventoryNode named{};
                    InventoryCopyMetadata(g_base, partnerWeenie, &named);
                    memcpy(value.partner_name, named.name, sizeof(value.partner_name));
                }
            }
        } else {
            value.session_generation = g_generation;
        }
        // UE's request: acked whatever it is; applied only when it is current.
        const DWORD locked = g_input_mutex ? WaitForSingleObject(g_input_mutex, 0) : WAIT_FAILED;
        if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
            AcTradeRequest& channel = shared->trade.request;
            const bool bPending = channel.publish_seq != channel.accepted_seq;
            const AcTradeRequest request = channel;
            if (bPending) {
                channel.accepted_seq = channel.publish_seq;
            }
            ReleaseMutex(g_input_mutex);
            if (bPending) {
                uint32_t refusal = bUsable
                    ? AcTrade_CheckRequest(request, value.bridge_epoch, value.session_generation, value.partner_iid)
                    : static_cast<uint32_t>(AC_TRADE_REFUSAL_UNAVAILABLE);
                uint32_t result = AC_TRADE_RESULT_REFUSED;
                if (refusal == AC_TRADE_REFUSAL_NONE) {
                    result = ApplyRequest(system, objMaint, playerIid, value, request, &refusal);
                }
                value.last_request_seq = request.publish_seq;
                value.last_result = result;
                value.last_refusal = result == AC_TRADE_RESULT_REFUSED ? refusal : AC_TRADE_REFUSAL_NONE;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        value.flags = AC_TRADE_SESSION_NONE;
        value.partner_iid = 0u;
        value.self_count = 0u;
        value.partner_count = 0u;
    }
    Publish(value);
}

bool AcBridge_InstallTrade() {
    if (!g_base || !g_shared) {
        return false;
    }
    g_calls_ok =
        PrologueMatches(g_base + GET_SYSTEM_RVA, GET_SYSTEM_PROLOGUE, sizeof(GET_SYSTEM_PROLOGUE)) &&
        PrologueMatches(g_base + ADD_RVA, ADD_PROLOGUE, sizeof(ADD_PROLOGUE)) &&
        PrologueMatches(g_base + ACCEPT_RVA, ACCEPT_PROLOGUE, sizeof(ACCEPT_PROLOGUE)) &&
        PrologueMatches(g_base + DECLINE_RVA, DECLINE_PROLOGUE, sizeof(DECLINE_PROLOGUE)) &&
        PrologueMatches(g_base + RESET_RVA, RESET_PROLOGUE, sizeof(RESET_PROLOGUE)) &&
        PrologueMatches(g_base + CLOSE_RVA, CLOSE_PROLOGUE, sizeof(CLOSE_PROLOGUE)) &&
        PrologueMatches(g_base + OPEN_RVA, OPEN_PROLOGUE, sizeof(OPEN_PROLOGUE)) &&
        PrologueMatches(g_base + IS_OWNED_RVA, IS_OWNED_PROLOGUE, sizeof(IS_OWNED_PROLOGUE));
    if (!g_calls_ok) {
        OutputDebugStringA("acbridge: trade call prologue mismatch; trade stays in the client\n");
        return false;
    }
    // Without these a published acceptance or session could be stale: trade then stays in the client.
    const bool bHooked =
        InstallDetour(RECV_REGISTER_RVA, RECV_REGISTER_PROLOGUE, sizeof(RECV_REGISTER_PROLOGUE),
                      reinterpret_cast<void*>(&HookedRecvRegister), reinterpret_cast<void**>(&g_original_register),
                      &g_register_hook) &&
        InstallDetour(RECV_ADD_RVA, RECV_ADD_PROLOGUE, sizeof(RECV_ADD_PROLOGUE),
                      reinterpret_cast<void*>(&HookedRecvAdd), reinterpret_cast<void**>(&g_original_add), &g_add_hook) &&
        InstallDetour(RECV_FAILURE_RVA, RECV_FAILURE_PROLOGUE, sizeof(RECV_FAILURE_PROLOGUE),
                      reinterpret_cast<void*>(&HookedRecvFailure), reinterpret_cast<void**>(&g_original_failure),
                      &g_failure_hook) &&
        InstallDetour(CLEAR_ACCEPTANCE_RVA, CLEAR_ACCEPTANCE_PROLOGUE, sizeof(CLEAR_ACCEPTANCE_PROLOGUE),
                      reinterpret_cast<void*>(&HookedClearAcceptance), reinterpret_cast<void**>(&g_original_clear),
                      &g_clear_hook);
    if (!bHooked) {
        g_calls_ok = false;
        RemoveDetours();
        OutputDebugStringA("acbridge: trade acceptance events not hooked; trade stays in the client\n");
        return false;
    }
    return true;
}

bool AcBridge_RemoveTradeHooks(DWORD renderThreadId) {
    const LONG unattributed = InterlockedCompareExchange(&g_unattributed_thread_id, 0, 0);
    if (renderThreadId == 0u || InterlockedCompareExchange(&g_active_depth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_foreign_thread_seen, 0, 0) != 0 ||
        (unattributed != 0 && unattributed != static_cast<LONG>(renderThreadId))) {
        return false;
    }
    return RemoveDetours();
}
