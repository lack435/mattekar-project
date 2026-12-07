// inventory_operation_internal.h -- what the inventory_operation*.cpp units share: the
// live-verified client layout (RVAs, prologues, native prototypes), the in-flight
// operation records, the state each unit owns that another reads, and the cross-unit
// entry points. Internal to the inventory operations; the public surface is
// inventory_operation.h.
#pragma once
#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include "ac_bridge_protocol.h"
#include "inventory_operation_policy.h"

namespace InventoryOperationPrivate {
    const uint32_t IS_READY_RVA = 0x18DE80;
    const uint32_t GET_WEENIE_RVA = 0x1583F0;
    const uint32_t PLAYER_SYSTEM_RVA = 0x47119C;
    const uint32_t USE_OBJECT_RVA = 0x1898B0;
    const uint32_t PLACE_IN_BACKPACK_RVA = 0x15E5E0;
    // The toolbar's split globals the preferred placement reads (#2322; the policy header's
    // AcInventoryOperationWholeStackQuantity names the readers): the quantity, and its stack.
    const uint32_t SPLIT_QUANTITY_RVA = 0x41D7EC;
    const uint32_t SPLIT_STACK_RVA = 0x41D7F0;
    const uint32_t ATTEMPT_WIELD_RVA = 0x18E3C0;
    // CPlayerSystem::AutoWield / AutoWear, the retail paper doll's drop onto a slot (ADR 0017 s12;
    // re/offsets/inventory-wield.md). Prototypes proved first by re/tools/frida/equip_swap_probe.js:
    // thiscall, `ret 0x18` (six stack arguments) and `ret 0xc` (three), returning a bool in AL.
    const uint32_t AUTO_WIELD_RVA = 0x1617D0;
    const uint32_t AUTO_WEAR_RVA = 0x160F30;
    const uint32_t ATTEMPT_PUT_RVA = 0x18E4B0;
    const uint32_t ATTEMPT_MERGE_RVA = 0x18E5A0;
    const uint32_t ATTEMPT_SPLIT_RVA = 0x18E600;
    // ACCWeenieObject::UIAttemptSplitToContainer's entry (push esi; push 0; mov esi, ecx; call the
    // readiness check at IS_READY_RVA), read live by re/tools/frida/ground_split_probe.js, which also
    // proved the call on a ground stack (#2290): thiscall(container, place, amount), `ret 0xc`.
    const uint8_t ATTEMPT_SPLIT_PROLOGUE[] = { 0x56, 0x6A, 0x00, 0x8B, 0xF1, 0xE8, 0x76, 0xF8, 0xFF, 0xFF };
    // ACCWeenieObject fields a ground split reads (object_walk_internal.h names the same offsets).
    const uint32_t WEENIE_WCID_OFFSET = 0xA4;
    const uint32_t WEENIE_CONTAINER_OFFSET = 0xB4;
    const uint32_t WEENIE_WIELDER_OFFSET = 0xB8;
    const uint32_t WEENIE_STACK_SIZE_OFFSET = 0xF8;
    const uint32_t WEENIE_MAX_STACK_SIZE_OFFSET = 0xFC;
    // #3491: what a single object on the ground is (object_walk_internal.h's WEENIE_ITEMS_CAP, WEENIE_ITEMTYPE).
    const uint32_t WEENIE_ITEMS_CAPACITY_OFFSET = 0xC8;
    const uint32_t WEENIE_ITEM_TYPE_OFFSET = 0xD0;
    const uint32_t WEENIE_BITFIELD_OFFSET = 0x100; // PublicWeenieDesc._bitfield (object_walk_internal.h)
    const uint32_t ATTEMPT_GIVE_RVA = 0x18E450;
    const uint32_t ATTEMPT_DROP_RVA = 0x18E530;
    const uint32_t ATTEMPT_SPLIT_DROP_RVA = 0x18E680;
    const uint32_t CHECK_HOOK_STATUS_RVA = 0x187CC0;
    const uint32_t ATTEMPT_FAILED_RVA = 0x15F1B0;
    // v105: ACCWeenieObject::ServerSaysAttemptFailed, the InventoryServerSaveFailed (game event
    // 0x00A0) handler's first call (UIQueueManager::ProcessNetBlobData 0x15C04A); it raises the
    // attempt-failed notice above from inside itself (0x18FCA1). Proved live by
    // re/tools/frida/screen_text_probe.js: thiscall(this, uint code, uint flag), `ret 8`.
    const uint32_t SERVER_SAYS_ATTEMPT_FAILED_RVA = 0x18F910;
    const uint8_t SERVER_SAYS_ATTEMPT_FAILED_PROLOGUE[] = { 0x81, 0xEC, 0xB4, 0x00, 0x00, 0x00 };
    const uint32_t GET_UI_SYSTEM_RVA = 0x164D30;
      const uint32_t UI_USE_OBJECT_RVA = 0x165750;
      const uint32_t SET_TARGET_MODE_RVA = 0x1656E0;
      const uint32_t TARGET_ACQUIRED_RVA = 0x189D20;
      const uint32_t TARGET_COMPATIBLE_RVA = 0x188350;
      const uint32_t TARGETED_USAGE_CONFIRMATION_RVA = 0x167790;
    // ClientUISystem::TargetedUsageConfirmation_ManaStone, the empty mana stone's drain question
    // (ItemHolder::TargetAcquired 0x189D20). Same shape as the salvage warning: (source, target),
    // `ret 8`, ECX unused (overwritten before any read), and the same TargetedUsageCallback, so its
    // Use is the salvage warning's. Disassembled on disk (#1945).
    const uint32_t MANA_STONE_CONFIRMATION_RVA = 0x166EE0;
    const uint8_t MANA_STONE_CONFIRMATION_PROLOGUE[] = {
        0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x81, 0xEC, 0x1C, 0x01, 0x00, 0x00 };
    // ACCWeenieObject's name (an AC1Legacy PStringBase<char>), as the drain question reads it.
    const uint32_t WEENIE_NAME_OFFSET = 0x9C;
      const uint32_t CRAFT_CONFIRMATION_NOTICE_RVA = 0x2A34E0;
    const uint32_t CONFIRMATION_RESPONSE_RVA = 0x2A2030;
      const uint32_t USE_WITH_TARGET_RVA = 0x2AD3E0;
    const uint32_t INCREMENT_BUSY_COUNT_RVA = 0x165610;
    // The server's answers to a use (re/offsets/crafting-salvaging-tinkering.md; prologues and
    // ABI proved live by re/tools/frida/use_done_probe.js): all thiscall, `ret 4` / `ret 4` /
    // `ret 8`, each returning 0 in EAX.
    const uint32_t USE_DONE_RVA = 0x1656A0;
    const uint32_t WEENIE_ERROR_RVA = 0x17BBC0;
    const uint32_t WEENIE_ERROR_WITH_STRING_RVA = 0x17D960;
      const ULONGLONG OPERATION_TIMEOUT_MS = 10000u;
      const ULONGLONG CONFIRMATION_TIMEOUT_MS = 30000u;

    typedef int (__cdecl* IsInventoryReadyFn)(int quiet);
    typedef void* (__cdecl* GetWeenieFn)(uint32_t iid);
    typedef void (__cdecl* UseObjectFn)(uint32_t iid, uint32_t arg2, uint32_t skipGate);
    typedef bool (__thiscall* PlaceInBackpackFn)(void* self, uint32_t iid, bool automatic);
    typedef void (__thiscall* AttemptWieldFn)(void* self, uint32_t location);
    typedef bool (__thiscall* AutoWieldFn)(void* self, uint32_t iid, uint32_t side,
        int quiet, int unblock, int autoSort, int retry);
    typedef bool (__thiscall* AutoWearFn)(void* self, uint32_t iid, int* alreadyWorn, int quiet);
    typedef void (__thiscall* AttemptPutFn)(void* self, uint32_t container, int place);
    typedef void (__thiscall* AttemptMergeFn)(void* self, uint32_t target, int amount);
    typedef void (__thiscall* AttemptSplitFn)(void* self, uint32_t container, int place, int amount);
    typedef void (__thiscall* AttemptGiveFn)(void* self, uint32_t target, uint32_t amount);
    typedef void (__thiscall* AttemptDropFn)(void* self);
    typedef void (__thiscall* AttemptSplitDropFn)(void* self, int amount);
    // ItemHolder_CheckHookStatus is a three-argument cdecl helper, not an
    // ItemHolder method: its entry reads item/hook/reason from [esp+4/8/12]
    // and returns with a plain ret.
    typedef int (__cdecl* CheckHookStatusFn)(void* item, void* hook,
                                             uint32_t* reason);
    typedef void (__thiscall* AttemptFailedFn)(void* self, uint32_t failedIid);
    using ServerSaysAttemptFailedFn = uint32_t (__thiscall*)(void* self, uint32_t code, uint32_t flag);
    typedef void* (__cdecl* GetUiSystemFn)();
      typedef void (__thiscall* UiUseObjectFn)(void* self, uint32_t sourceIid);
      typedef void (__thiscall* SetTargetModeFn)(void* self, int mode);
      // ItemHolder::TargetAcquired is a caller-cleanup helper despite its
      // method-like name: the proved 2015 entry ends in a plain ret.
      typedef void (__cdecl* TargetAcquiredFn)(uint32_t targetIid);
      // ItemHolder::TargetCompatibleWithObject is a four-argument cdecl
      // helper. The supported client returns the compatibility bit in AL.
      typedef bool (__cdecl* TargetCompatibleFn)(
          uint32_t targetIid, uint32_t sourceIid, uint32_t arg3, uint32_t arg4);
    typedef void (__stdcall* TargetedUsageConfirmationFn)(
        uint32_t sourceIid, uint32_t targetIid);
      typedef bool (__cdecl* CraftConfirmationNoticeFn)(
          const void* text, uint32_t context);
    typedef bool (__cdecl* ConfirmationResponseFn)(
        uint32_t type, uint32_t context, uint32_t response);
    typedef bool (__cdecl* UseWithTargetFn)(uint32_t sourceIid, uint32_t targetIid);
    using IncrementBusyCountFn = void (__thiscall*)(void* self);
    using UseDoneFn = uint32_t (__thiscall*)(void* self, uint32_t etype);
    using WeenieErrorFn = uint32_t (__thiscall*)(void* self, uint32_t code);
    // The third word points at the client's AC1Legacy PStringBase; the callee owns and releases
    // that reference, so the detour forwards it untouched and never reads it.
    using WeenieErrorWithStringFn = uint32_t (__thiscall*)(void* self, uint32_t code,
        void* text);

      struct UseOnDispatchContext {
          bool active;
          bool awaitingConfirmation;
        uint32_t requestSeq;
        uint64_t requestId;
        uint32_t playerEpoch;
        uint32_t sourceIid;
        uint32_t targetIid;
        uint32_t confirmationGeneration;
        uint32_t confirmationKind;
        uint32_t serverType;
        uint32_t serverContext;
    };

    struct ActiveOperation {
        bool active;
        bool nativeBusyObserved;
        uint32_t requestSeq;
        uint64_t requestId;
        uint32_t playerEpoch;
        uint32_t action;
        uint32_t sourceIid;
        uint32_t targetIid;
        uint32_t destinationIid;
        uint32_t ordinal;
        uint32_t quantity;
        uint32_t initialSourceStack;
        uint32_t initialDestinationStack;
        uint32_t sourceWcid;
        uint32_t sourceMaxStack;
        uint64_t initialOwnedStackTotal;
        uint64_t initialGeneration;
        uint64_t initialExternalGeneration;
        uint32_t initialExternalSession;
        uint32_t initialExternalRoot;
        uint64_t initialVendorGeneration;
        uint32_t initialVendorSession;
        uint32_t initialVendorResponse;
        uint32_t initialVendorAvailable;
        uint32_t vendorCurrencyDelta;  // AcInventoryOperationVendorCurrencyDelta
        bool vendorBuy;
        bool externalSplit;
        bool groundMerge;
          bool awaitingConfirmation;
        uint32_t confirmationGeneration;
        uint32_t confirmationKind;
        uint32_t serverType;
        uint32_t serverContext;
        LONG nativeFailureSerial;
        ULONGLONG startedMs;
        // v104: the server's answer to a use-with-target (baselines taken when the use goes to
        // the server, again when an answered question resumes it).
        LONG useDoneBaseline;
        LONG weenieErrorBaseline;
        bool useDoneSeen;
        uint32_t useDoneError;
        uint32_t weenieErrorCode;
        ULONGLONG useDoneSeenMs;
        // v105: AcBridge_ReadScreenTextSeq() when the operation went to the game (again when an
        // answered question resumed it); a later screen line sets GAME_SCREEN_TEXT on the result.
        uint32_t screenTextBaseline;
        AcInventoryTerminalDelivery terminal;
    };

    // Defined in inventory_operation.cpp.
    extern AcBridgeShared* g_shared;
    extern UseOnDispatchContext g_useOnDispatch;
    extern ActiveOperation g_active;
    bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length);

    // inventory_operation_hooks.cpp: the client-notice hooks and what they capture.
    extern volatile LONG g_nativeFailureWriteLock;
    extern volatile LONG g_nativeFailureWriteSeq;
    extern volatile uint32_t g_nativeFailureIids[AC_INVENTORY_NATIVE_FAILURE_MAX];
    extern volatile uint32_t g_nativeFailureReadySeqs[AC_INVENTORY_NATIVE_FAILURE_MAX];
    extern volatile uint32_t g_nativeFailureCodes[AC_INVENTORY_NATIVE_FAILURE_MAX];
    extern volatile LONG g_useDoneSeq;
    extern volatile LONG g_useDoneError;
    extern volatile LONG g_weenieErrorSeq;
    extern volatile LONG g_weenieErrorCode;
    extern void* g_targetedUsageConfirmationTarget;
    extern void* g_craftConfirmationNoticeTarget;
    void BaselineServerAnswer(ActiveOperation& operation);
    void BestEffortClearTargetMode(
        uintptr_t base, void* ui);
    void ClearConfirmationSnapshot();

    // inventory_operation_dispatch.cpp
    AcInventoryWorldStack ReadWorldStack(uintptr_t base, uint32_t iid);
    bool ReadNativeReady(uintptr_t base);
    bool DispatchRequest(uintptr_t base, const AcInventoryExtension& ext,
                         const AcInventoryOperationMailbox& mailbox,
                         uint32_t* outError);
}
