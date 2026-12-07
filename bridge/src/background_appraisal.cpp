// background_appraisal.cpp -- the v98 background-appraisal channel (ADR 0046 P3-14b).
//
// UE's inventory appraises owned items in the background, one at a time. Today's EXAMINE verb
// (input_apply.cpp ApplyObjectCommand) calls SetSelectedObject first, moving the player's target,
// and rides the coalescing use_seq mailbox shared with world clicks. This channel calls the leaf
// that examine funnels into instead:
//
//   CM_Item::Event_Appraise  RVA 0x2A94A0  cdecl bool(uint iid)
//
// It packs GameAction 0xC8 (IdentifyObject) with the iid and sends it. Proven live with
// re/tools/frida/appraise_direct_probe.js: the function ends in a bare `ret` and its caller in
// gmExaminationUI::RecvNotice_ExamineObject cleans one argument (`add esp, 4`); it returned 1,
// the selected-object global was unchanged across the call and after the answer, the UI busy
// count stayed 0, and the answer arrived through the existing SetAppraiseInfo capture.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>

#include "appraisal_channel.h"
#include "background_appraisal.h"

namespace {
    const uint32_t EVENT_APPRAISE_RVA = 0x2A94A0; // CM_Item::Event_Appraise (cdecl bool(uint))
    const uint32_t PLAYER_OBJ_RVA     = 0x444D68; // CPhysicsObj** player_object (null out of world)

    typedef bool (__cdecl* EventAppraiseFn)(uint32_t iid);

    AppraisalChannel g_channel;
    DWORD g_mcpTargetUseMs = 0;
    bool  g_mcpTargetUsed = false;

    uintptr_t ModBase() { return reinterpret_cast<uintptr_t>(AcClientModule()); }

    bool PlayerInWorld(uintptr_t base) {
        __try { return *reinterpret_cast<void**>(base + PLAYER_OBJ_RVA) != nullptr; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    // POD-only so __try is legal; a fault is answered, never rethrown into the client.
    uint32_t CallEventAppraise(uintptr_t base, uint32_t iid) {
        __try {
            const bool sent = reinterpret_cast<EventAppraiseFn>(base + EVENT_APPRAISE_RVA)(iid);
            return AcBridge_AppraisalCallResult(sent);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return AC_APPRAISAL_ACK_FAULTED;
        }
    }
}

void AcBridge_NoteMcpAppraisalTargetUse() {
    g_mcpTargetUseMs = GetTickCount();
    g_mcpTargetUsed = true;
}

void AcBridge_ApplyBackgroundAppraisal(AcBridgeShared* shared) {
    if (!shared) return;
    const uintptr_t base = ModBase();
    if (!base) return;

    const uint64_t request = static_cast<uint64_t>(_InterlockedCompareExchange64(
        reinterpret_cast<volatile __int64*>(&shared->appraisal_request.iid), 0, 0));
    uint32_t seq = 0, iid = 0;
    if (!g_channel.Consume(request, &seq, &iid)) return;

    const bool mcpHold = AcBridge_AppraisalMcpHoldActive(GetTickCount(), g_mcpTargetUseMs, g_mcpTargetUsed);
    uint32_t result = AcBridge_AppraisalPrecheck(iid, PlayerInWorld(base), mcpHold);
    if (result == AC_APPRAISAL_ACK_NONE) result = CallEventAppraise(base, iid);

    AcAppraisalAck* ack = &shared->appraisal_ack;
    AcBridge_AppraisalAckBegin(ack);
    ack->bridge_epoch = shared->inventory_extension.header.bridge_epoch;
    ack->request_seq = seq;
    ack->iid = iid;
    ack->result = result;
    AcBridge_AppraisalAckEnd(ack);
}
