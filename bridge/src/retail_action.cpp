// retail_action.cpp -- the v154 retail input actions (#3698).
//
// UE asks the client to run one of retail's own keymap actions (SelectionNextMonster, MovementRunLock, USE, ...).
// A key press ends in CInputManager_WIN32::FireInputEvent building an InputEvent for the action and the input map
// that bound it, with that map's registered callback, and calling
//
//   CInputManager::SendActionToListeners  RVA 0x31440  thiscall void(InputEvent*)  (ret 4)
//
// which calls the callback's OnAction (CPlayerSystem, ACCmdInterp, ClientUISystem, ...) and, when that does not
// take it, the generic action handlers. The bridge does the same for each queued request: it finds the map's
// callback in CInputManager::m_inputMapList and builds the event as FireInputEvent does. All of it was proven live
// by the #3698 Frida probes (re/offsets/retail-input-actions.md). Before the first call the dispatch's prologue is
// compared with the probe's bytes; a mismatch turns the channel off (UNAVAILABLE), and so does any fault
// (FAULTED), so a wrong address is never called twice.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>

#include "retail_action.h"
#include "retail_action_channel.h"

static const uint32_t RETAIL_ACTION_SEND_TO_LISTENERS_RVA = 0x31440; // CInputManager::SendActionToListeners
static const uint32_t RETAIL_ACTION_INPUT_MANAGER_RVA = 0x437FF4;    // global CInputManager*
static const uint32_t RETAIL_ACTION_PLAYER_OBJ_RVA = 0x444D68;       // CPhysicsObj* player (null out of world)
static const uint32_t RETAIL_ACTION_MAP_LIST_HEAD = 0x70;            // CInputManager::m_inputMapList._head
static const uint32_t RETAIL_ACTION_MAX_MAPS = 64;                   // the client registers about 16

namespace {
    enum RetailActionAvailability { RETAIL_ACTION_UNCHECKED, RETAIL_ACTION_ON, RETAIL_ACTION_OFF };
}

static RetailActionCursor g_retailActionCursor;
static RetailActionAvailability g_retailActionAvailability = RETAIL_ACTION_UNCHECKED;

// Any fault reading the client turns the channel off, as a fault in the dispatch does.
static void RetailActionFault() {
    g_retailActionAvailability = RETAIL_ACTION_OFF;
}

static bool RetailActionPlayerInWorld(uintptr_t base) {
    __try { return *reinterpret_cast<void**>(base + RETAIL_ACTION_PLAYER_OBJ_RVA) != nullptr; }
    __except (EXCEPTION_EXECUTE_HANDLER) { RetailActionFault(); return false; }
}

static bool RetailActionPrologueReadMatches(uintptr_t base) {
    uint8_t bytes[sizeof(AC_RETAIL_ACTION_DISPATCH_PROLOGUE)] = {};
    __try {
        const uint8_t* code = reinterpret_cast<const uint8_t*>(base + RETAIL_ACTION_SEND_TO_LISTENERS_RVA);
        for (size_t i = 0; i < sizeof(bytes); ++i) bytes[i] = code[i];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return AcBridge_RetailActionPrologueMatches(bytes, sizeof(bytes));
}

// Whether the channel may call the client; the prologue is checked once, on the first request.
static bool RetailActionAvailable(uintptr_t base) {
    if (g_retailActionAvailability == RETAIL_ACTION_UNCHECKED) {
        g_retailActionAvailability = RetailActionPrologueReadMatches(base) ? RETAIL_ACTION_ON : RETAIL_ACTION_OFF;
    }
    return g_retailActionAvailability == RETAIL_ACTION_ON;
}

// The callback registered for MapId (an InputMapEntry node is {map id, callback, priority, next, prev}), or 0.
static uint32_t RetailActionFindCallback(uintptr_t inputManager, uint32_t mapId) {
    __try {
        uintptr_t node = *reinterpret_cast<const uintptr_t*>(inputManager + RETAIL_ACTION_MAP_LIST_HEAD);
        for (uint32_t i = 0; node != 0 && i < RETAIL_ACTION_MAX_MAPS; ++i) {
            if (*reinterpret_cast<const uint32_t*>(node) == mapId) {
                return *reinterpret_cast<const uint32_t*>(node + 4);
            }
            node = *reinterpret_cast<const uintptr_t*>(node + 12);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        RetailActionFault();
    }
    return 0u;
}

// SendActionToListeners through an explicit ESP save/restore (the frida-probe skill's porting rule: the prototype
// is the probe's, and Frida restores ESP around its calls, which would hide a wrong cleanup).
static bool RetailActionSafeDispatch(uintptr_t fn, uintptr_t inputManager, void* event) {
    __try {
        volatile uint32_t savedEsp = 0;
        __asm {
            mov  savedEsp, esp
            push event
            mov  ecx, inputManager
            call fn
            mov  esp, savedEsp
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uint32_t RetailActionRun(uintptr_t base, const AcRetailActionRequest& request) {
    const bool wasOff = g_retailActionAvailability == RETAIL_ACTION_OFF;
    const bool inWorld = RetailActionPlayerInWorld(base);
    if (!wasOff && g_retailActionAvailability == RETAIL_ACTION_OFF) return AC_RETAIL_ACTION_RESULT_FAULTED;
    uint32_t result = AcBridge_RetailActionPrecheck(request.action, inWorld, RetailActionAvailable(base));
    if (result != AC_RETAIL_ACTION_RESULT_NONE) return result;
    uintptr_t inputManager = 0;
    __try { inputManager = *reinterpret_cast<const uintptr_t*>(base + RETAIL_ACTION_INPUT_MANAGER_RVA); }
    __except (EXCEPTION_EXECUTE_HANDLER) { RetailActionFault(); return AC_RETAIL_ACTION_RESULT_FAULTED; }
    if (!inputManager) return AC_RETAIL_ACTION_RESULT_NOT_IN_WORLD;
    const uint32_t callback = RetailActionFindCallback(inputManager, request.input_map);
    if (g_retailActionAvailability == RETAIL_ACTION_OFF) return AC_RETAIL_ACTION_RESULT_FAULTED;
    if (!callback) return AC_RETAIL_ACTION_RESULT_NO_INPUT_MAP;
    alignas(8) AcRetailInputEvent event = AcBridge_MakeRetailInputEvent(request, callback);
    if (!RetailActionSafeDispatch(base + RETAIL_ACTION_SEND_TO_LISTENERS_RVA, inputManager, &event)) {
        RetailActionFault();
        return AC_RETAIL_ACTION_RESULT_FAULTED;
    }
    return AC_RETAIL_ACTION_RESULT_DISPATCHED;
}

void AcBridge_ApplyRetailActions(AcBridgeShared* shared) {
    if (!shared) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
    if (!base) return;
    AcRetailActionTransport* transport = &shared->retail_actions;
    const uint32_t write = *reinterpret_cast<volatile uint32_t*>(&transport->write_seq);
    _ReadWriteBarrier(); // the entries after the seq that published them
    uint32_t skipped = 0;
    const uint32_t pending = g_retailActionCursor.Begin(write, &skipped);
    transport->refused += skipped;
    for (uint32_t i = 0; i < pending; ++i) {
        const AcRetailActionRequest request = transport->entries[g_retailActionCursor.Next()];
        const uint32_t result = RetailActionRun(base, request);
        transport->last_action = request.action;
        transport->last_result = result;
        if (result == AC_RETAIL_ACTION_RESULT_DISPATCHED) ++transport->dispatched;
        else ++transport->refused;
    }
    transport->bridge_epoch = shared->inventory_extension.header.bridge_epoch;
    _ReadWriteBarrier(); // the results before the slots are handed back
    _InterlockedExchange(reinterpret_cast<volatile long*>(&transport->read_seq),
                         static_cast<long>(g_retailActionCursor.read));
}
