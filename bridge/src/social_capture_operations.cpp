// social_capture_operations.cpp -- the Social operation mailbox (ADR 0034): result publication,
// target and patron eligibility, and dispatch of fellowship, allegiance, friends and
// squelch requests to the client's native senders, with the per-frame operation tick.
// Split from social_capture.cpp; the client layout, shared Social state and
// cross-unit entry points it uses are in social_capture_internal.h.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <string.h>
#include "social_capture.h"
#include "inventory_operation.h"
#include "legacy_pstring.h"
#include "social_capture_internal.h"

namespace SocialCapturePrivate {
    PendingOperation g_pending{};

    void ClearMailbox(
            AcSocialOperationMailbox* mailbox, uint32_t bridge_epoch) {
        const uint32_t accepted = mailbox->accepted_seq;
        const uint32_t ack = mailbox->terminal_ack_seq;
        memset(mailbox, 0, sizeof(*mailbox));
        mailbox->publish_seq = accepted;
        mailbox->accepted_seq = accepted;
        mailbox->terminal_ack_seq = ack;
        mailbox->schema = AC_SOCIAL_MAILBOX_SCHEMA;
        mailbox->bridge_epoch = bridge_epoch;
    }

    bool ResultSlotAvailable(const AcSocialExtension& extension) {
        return extension.result_control.result_publish_seq == 0u ||
            extension.mailbox.terminal_ack_seq ==
                extension.result_control.result_publish_seq;
    }

    void PublishResult(
            AcSocialExtension* extension,
            const AcSocialOperationMailbox& request,
            uint32_t request_seq, uint32_t native_result,
            uint32_t terminal_state, uint32_t error_code,
            uint32_t flags, uint32_t server_error) {
      AcSocialOperationResultControl& control = extension->result_control;
      const bool squelch_operation =
          request.operation >= AC_SOCIAL_OPERATION_SQUELCH_CHARACTER;
      const bool friends_operation = !squelch_operation &&
          request.operation >= AC_SOCIAL_OPERATION_ADD_FRIEND;
      const bool allegiance_operation = !squelch_operation && !friends_operation &&
          request.operation >= AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE;
        const uint32_t result_seq =
            AcBridge_InventorySeqNext(control.result_publish_seq);
        AcSocialOperationResult next{};
        next.request_seq = request_seq;
        next.request_id_lo = request.request_id_lo;
        next.request_id_hi = request.request_id_hi;
        next.submitted_bridge_epoch = request.bridge_epoch;
        next.submitted_player_epoch = request.player_epoch;
        next.submitted_player_iid = request.player_iid;
        next.submitted_generation_lo = request.expected_generation_lo;
        next.submitted_generation_hi = request.expected_generation_hi;
        next.operation = request.operation;
        next.target_iid = request.target_iid;
        next.value = request.value;
        next.invite_context = request.invite_context;
        next.terminal_state = terminal_state;
        next.error_code = error_code;
        next.native_result = native_result;
        next.server_error = server_error;
      next.observed_generation_lo = squelch_operation
          ? extension->squelch.generation_lo
          : friends_operation ? extension->friends.generation_lo
          : allegiance_operation ? extension->allegiance.generation_lo
                                 : extension->snapshot.generation_lo;
      next.observed_generation_hi = squelch_operation
          ? extension->squelch.generation_hi
          : friends_operation ? extension->friends.generation_hi
          : allegiance_operation ? extension->allegiance.generation_hi
                                 : extension->snapshot.generation_hi;
      next.flags = AC_SOCIAL_RESULT_TERMINAL | flags;
      next.observed_leader_iid = squelch_operation || friends_operation ||
          allegiance_operation
          ? 0u : extension->snapshot.leader_iid;
      next.observed_member_count = squelch_operation || friends_operation ||
          allegiance_operation
          ? 0u : extension->snapshot.member_count;

        AcBridge_SocialResultBegin(&control);
        control.schema = AC_SOCIAL_RESULT_SCHEMA;
        control.byte_size = sizeof(AcSocialOperationResult);
      control.bridge_epoch = squelch_operation
          ? extension->squelch.bridge_epoch
          : friends_operation ? extension->friends.bridge_epoch
          : allegiance_operation ? extension->allegiance.bridge_epoch
                                 : extension->snapshot.bridge_epoch;
        control.flags = next.flags;
        extension->result = next;
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(&extension->result.published_seq),
            static_cast<long>(result_seq));
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(&control.result_publish_seq),
            static_cast<long>(result_seq));
        AcBridge_SocialResultEnd(&control);

        extension->mailbox.terminal_request_seq = request_seq;
        extension->mailbox.terminal_result_seq = result_seq;
        extension->mailbox.terminal_state = terminal_state;
        extension->mailbox.error_code = error_code;
        extension->mailbox.dispatch_state = AC_SOCIAL_DISPATCH_TERMINAL;
    }

    void FinishPending(
            AcSocialExtension* extension,
            uint32_t terminal_state, uint32_t error_code,
            uint32_t flags, uint32_t server_error = 0u) {
        PublishResult(extension, g_pending.request,
            g_pending.request_seq, g_pending.native_result,
            terminal_state, error_code, flags, server_error);
        g_pending = PendingOperation{};
    }

    uint64_t TimeoutFor(uint32_t operation) {
        return operation == AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE ||
                operation == AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE
            ? INVITATION_TIMEOUT_MS : OPERATION_TIMEOUT_MS;
    }

    bool IsSelectedPlayerTarget(
            AcBridgeShared* shared, uintptr_t base, uint32_t target_iid) {
        if (!target_iid ||
            (shared->selection.flags & (AC_SEL_VALID | AC_SEL_HAS_TARGET)) !=
                (AC_SEL_VALID | AC_SEL_HAS_TARGET) ||
            shared->selection.selected_iid != target_iid) {
            return false;
        }
        __try {
            const uintptr_t object_maint =
                *reinterpret_cast<const uintptr_t*>(base + COBJECTMAINT_RVA);
            if (!object_maint) return false;
            const uintptr_t table = object_maint + OBJMAINT_WEENIE_TABLE;
            const uint32_t mask =
                *reinterpret_cast<const uint32_t*>(table + HASH_MASK);
            const uint32_t shift =
                *reinterpret_cast<const uint32_t*>(table + HASH_SHIFT);
            const uintptr_t buckets =
                *reinterpret_cast<const uintptr_t*>(table + HASH_BUCKETS);
            if (!buckets || mask == 0u || mask >= 65536u ||
                ((mask + 1u) & mask) != 0u) {
                return false;
            }
            const uint32_t bucket =
                ((target_iid >> (shift & 31u)) ^ target_iid) & mask;
            uintptr_t node = *reinterpret_cast<const uintptr_t*>(
                buckets + bucket * sizeof(uintptr_t));
            for (uint32_t guard = 0u; node && guard < 2000u; ++guard) {
                if (*reinterpret_cast<const uint32_t*>(
                        node + HASH_NODE_ID) == target_iid) {
                    return reinterpret_cast<IsPlayerFn>(
                        base + IS_PLAYER_RVA)(reinterpret_cast<void*>(node)) != 0;
                }
                node = *reinterpret_cast<const uintptr_t*>(
                    node + HASH_NODE_NEXT);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        return false;
    }

    bool IsEligibleAllegiancePatron(
            uintptr_t base, uint32_t player_iid, uint32_t target_iid) {
        __try {
            void* raw_system = reinterpret_cast<GetAllegianceSystemFn>(
                base + GET_ALLEGIANCE_SYSTEM_RVA)();
            if (!raw_system || !player_iid || !target_iid) return false;
            const uintptr_t system = reinterpret_cast<uintptr_t>(raw_system);
            const uintptr_t root =
                *reinterpret_cast<const uintptr_t*>(system + 0x1Cu);
            const uint32_t tree_count =
                *reinterpret_cast<const uint32_t*>(system + 0x20u);
            if (!root) return tree_count == 0u;
            if (tree_count == 0u ||
                tree_count > AC_ALLEGIANCE_MAX_VASSALS + 3u) {
                return false;
            }
            uintptr_t nodes[AC_ALLEGIANCE_MAX_VASSALS + 3u]{};
            uintptr_t stack[AC_ALLEGIANCE_MAX_VASSALS + 3u]{};
            uint32_t node_count = 0u;
            uint32_t stack_count = 1u;
            uintptr_t self_node = 0u;
            bool target_present = false;
            stack[0] = root;
            while (stack_count != 0u) {
                const uintptr_t node = stack[--stack_count];
                if (!node || node_count >= static_cast<uint32_t>(_countof(nodes))) {
                    return false;
                }
                for (uint32_t index = 0u; index < node_count; ++index) {
                    if (nodes[index] == node) return false;
                }
                nodes[node_count++] = node;
                const uint32_t iid =
                    *reinterpret_cast<const uint32_t*>(node + 0x14u);
                if (iid == player_iid) self_node = node;
                if (iid == target_iid) target_present = true;
                uintptr_t child =
                    *reinterpret_cast<const uintptr_t*>(node + 0x0Cu);
                while (child) {
                    if (stack_count >= static_cast<uint32_t>(_countof(stack))) {
                        return false;
                    }
                    stack[stack_count++] = child;
                    child = *reinterpret_cast<const uintptr_t*>(child + 8u);
                }
            }
            return node_count == tree_count && self_node != 0u &&
                *reinterpret_cast<const uintptr_t*>(self_node + 4u) == 0u &&
                !target_present;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool InvokeNative(
            uintptr_t base, const AcSocialOperationMailbox& request,
            uint32_t* native_result, uint32_t* error_code) {
        bool accepted = false;
        uint32_t pstring = 0u;
        bool constructed = false;
        __try {
            switch (request.operation) {
            case AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP:
                reinterpret_cast<PStringCtorFn>(base + AcBridgeLegacyPString::CTOR_RVA)(
                    &pstring, request.name);
                constructed = true;
                accepted = reinterpret_cast<FellowshipCreateFn>(
                    base + CREATE_RVA)(&pstring, request.value != 0u ? 1 : 0);
                break;
            case AC_SOCIAL_OPERATION_RECRUIT_FELLOW:
                accepted = reinterpret_cast<FellowshipIidActionFn>(
                    base + RECRUIT_RVA)(request.target_iid);
                break;
            case AC_SOCIAL_OPERATION_DISMISS_FELLOW:
                accepted = reinterpret_cast<FellowshipIidActionFn>(
                    base + DISMISS_RVA)(request.target_iid);
                break;
            case AC_SOCIAL_OPERATION_ASSIGN_FELLOWSHIP_LEADER:
                accepted = reinterpret_cast<FellowshipIidActionFn>(
                    base + ASSIGN_LEADER_RVA)(request.target_iid);
                break;
            case AC_SOCIAL_OPERATION_SET_FELLOWSHIP_OPEN:
                accepted = reinterpret_cast<FellowshipIidActionFn>(
                    base + CHANGE_OPEN_RVA)(request.value);
                break;
            case AC_SOCIAL_OPERATION_QUIT_FELLOWSHIP:
                accepted = reinterpret_cast<FellowshipIidActionFn>(
                    base + QUIT_RVA)(0u);
                break;
            case AC_SOCIAL_OPERATION_DISBAND_FELLOWSHIP:
                accepted = reinterpret_cast<FellowshipIidActionFn>(
                    base + QUIT_RVA)(1u);
                break;
            case AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE:
                accepted = reinterpret_cast<ConfirmationResponseFn>(
                    base + CONFIRMATION_RESPONSE_RVA)(
                        4u, request.invite_context,
                        request.value != 0u ? 1 : 0);
                // A false return may mean nothing was sent, so the request stays for a retry;
                // if the server took the answer anyway, joining ends it (#2414,
                // AcBridge_FellowshipInvitationEnded), else the expiry does.
                if (accepted) ClearInvitation(request.invite_context);
                break;
            case AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE:
                accepted = reinterpret_cast<FellowshipIidActionFn>(
                    base + SWEAR_ALLEGIANCE_RVA)(request.target_iid);
                break;
            case AC_SOCIAL_OPERATION_BREAK_ALLEGIANCE:
            case AC_SOCIAL_OPERATION_KICK_VASSAL:
                accepted = reinterpret_cast<FellowshipIidActionFn>(
                    base + BREAK_ALLEGIANCE_RVA)(request.target_iid);
                break;
                case AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE:
                  accepted = reinterpret_cast<ConfirmationResponseFn>(
                      base + CONFIRMATION_RESPONSE_RVA)(
                          1u, request.invite_context,
                          request.value != 0u ? 1 : 0);
                  if (accepted) {
                      ClearAllegianceInvitation(request.invite_context);
                  }
                  break;
                case AC_SOCIAL_OPERATION_ADD_FRIEND:
                    reinterpret_cast<PStringCtorFn>(base + AcBridgeLegacyPString::CTOR_RVA)(
                        &pstring, request.name);
                    constructed = true;
                    accepted = reinterpret_cast<FriendAddFn>(
                        base + ADD_FRIEND_RVA)(&pstring);
                    break;
              case AC_SOCIAL_OPERATION_REMOVE_FRIEND:
                  accepted = reinterpret_cast<FellowshipIidActionFn>(
                      base + REMOVE_FRIEND_RVA)(request.target_iid);
                  break;
              case AC_SOCIAL_OPERATION_SQUELCH_CHARACTER:
                  reinterpret_cast<PStringCtorFn>(base + AcBridgeLegacyPString::CTOR_RVA)(
                      &pstring, request.name);
                  constructed = true;
                  accepted = reinterpret_cast<CharacterSquelchFn>(
                      base + MODIFY_CHARACTER_SQUELCH_RVA)(
                          1, 0u, &pstring, 1u);
                  break;
              case AC_SOCIAL_OPERATION_SQUELCH_ACCOUNT:
                  reinterpret_cast<PStringCtorFn>(base + AcBridgeLegacyPString::CTOR_RVA)(
                      &pstring, request.name);
                  constructed = true;
                  accepted = reinterpret_cast<AccountSquelchFn>(
                      base + MODIFY_ACCOUNT_SQUELCH_RVA)(1, &pstring);
                  break;
              case AC_SOCIAL_OPERATION_REMOVE_SQUELCH: {
                  reinterpret_cast<PStringCtorFn>(base + AcBridgeLegacyPString::CTOR_RVA)(
                      &pstring, request.name);
                  constructed = true;
                  const int existing =
                      AcBridge_SquelchFindName(g_last_squelch, request.name);
                  if (existing < 0) {
                      *error_code = AC_SOCIAL_ERROR_INELIGIBLE;
                      break;
                  }
                  if ((g_last_squelch.entries[existing].flags &
                          AC_SQUELCH_ACCOUNT) != 0u) {
                      accepted = reinterpret_cast<AccountSquelchFn>(
                          base + MODIFY_ACCOUNT_SQUELCH_RVA)(0, &pstring);
                    } else {
                        const uint32_t target_iid =
                            AcBridge_SquelchCharacterRemovalIid(
                                g_last_squelch, g_last_squelch_iids,
                                request.name);
                        accepted = reinterpret_cast<CharacterSquelchFn>(
                            base + MODIFY_CHARACTER_SQUELCH_RVA)(
                                0, target_iid, &pstring, 1u);
                  }
                  break;
              }
              default:
                *error_code = AC_SOCIAL_ERROR_INVALID_REQUEST;
                break;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            *error_code = AC_SOCIAL_ERROR_NATIVE_EXCEPTION;
        }
        if (constructed) {
            __try {
                reinterpret_cast<PStringDtorFn>(base + AcBridgeLegacyPString::DTOR_RVA)(
                    &pstring);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                *error_code = AC_SOCIAL_ERROR_NATIVE_EXCEPTION;
            }
        }
        *native_result = accepted ? 1u : 0u;
        if (*error_code == AC_SOCIAL_ERROR_NONE && !accepted) {
            *error_code = AC_SOCIAL_ERROR_NATIVE_REJECTED;
        }
        return *error_code == AC_SOCIAL_ERROR_NONE;
    }
}

void AcBridge_TickSocialOperations(
        AcBridgeShared* shared, uint32_t player_iid) {
    using namespace SocialCapturePrivate;
    if (!shared || shared != g_shared || !LockInput()) return;
    AcSocialExtension& extension = shared->social_extension;

    if (extension.mailbox.terminal_result_seq != 0u &&
        extension.mailbox.terminal_ack_seq ==
            extension.mailbox.terminal_result_seq) {
        ClearMailbox(&extension.mailbox,
            extension.snapshot.bridge_epoch);
    }

      if (g_pending.active) {
          const bool squelch_operation = g_pending.request.operation >=
              AC_SOCIAL_OPERATION_SQUELCH_CHARACTER;
          const bool friends_operation = !squelch_operation &&
              g_pending.request.operation >= AC_SOCIAL_OPERATION_ADD_FRIEND;
          const bool allegiance_operation = !squelch_operation &&
              !friends_operation &&
              g_pending.request.operation >=
                  AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE;
          const uint32_t snapshot_bridge_epoch = squelch_operation
              ? extension.squelch.bridge_epoch
              : friends_operation ? extension.friends.bridge_epoch
              : allegiance_operation ? extension.allegiance.bridge_epoch
                                     : extension.snapshot.bridge_epoch;
          const uint32_t snapshot_player_epoch = squelch_operation
              ? extension.squelch.player_epoch
              : friends_operation ? extension.friends.player_epoch
              : allegiance_operation ? extension.allegiance.player_epoch
                                     : extension.snapshot.player_epoch;
          const uint32_t snapshot_player_iid = squelch_operation
              ? extension.squelch.player_iid
              : friends_operation ? extension.friends.player_iid
              : allegiance_operation ? extension.allegiance.player_iid
                                     : extension.snapshot.player_iid;
          const bool snapshot_ready = squelch_operation
              ? AcBridge_SquelchSnapshotReady(extension.squelch)
              : friends_operation ? AcBridge_FriendsSnapshotReady(extension.friends)
              : allegiance_operation
                  ? AcBridge_AllegianceSnapshotReady(extension.allegiance)
                  : AcBridge_SocialSnapshotReady(extension.snapshot);
          if (snapshot_bridge_epoch !=
                  g_pending.request.bridge_epoch) {
            FinishPending(&extension, AC_SOCIAL_TERMINAL_INDETERMINATE,
                AC_SOCIAL_ERROR_STALE_EPOCH, AC_SOCIAL_RESULT_NONE);
        } else if (!player_iid ||
              snapshot_player_epoch !=
                  g_pending.request.player_epoch ||
              snapshot_player_iid !=
                  g_pending.request.player_iid) {
            FinishPending(&extension, AC_SOCIAL_TERMINAL_INDETERMINATE,
                AC_SOCIAL_ERROR_STALE_PLAYER, AC_SOCIAL_RESULT_NONE);
          } else if (!snapshot_ready) {
            FinishPending(&extension, AC_SOCIAL_TERMINAL_INDETERMINATE,
                AC_SOCIAL_ERROR_NATIVE_NOT_READY, AC_SOCIAL_RESULT_NONE);
          } else if (AcBridge_SocialRequestReconciled(
                  extension.snapshot, extension.allegiance, extension.friends,
                  extension.squelch, g_pending.request)) {
            FinishPending(&extension, AC_SOCIAL_TERMINAL_SUCCEEDED,
                AC_SOCIAL_ERROR_NONE, AC_SOCIAL_RESULT_RECONCILED);
        } else if (const uint32_t refusal = AcBridge_SocialPendingRefusal(
                g_pending.request.operation, g_pending.weenie_error_baseline,
                AcBridge_ReadWeenieErrorSeq(), AcBridge_ReadWeenieErrorCode())) {
            // #2455: the server said no (the target ignores fellowship requests, the fellowship
            // is full, they declined, ...): end now and say why.
            FinishPending(&extension, AC_SOCIAL_TERMINAL_REJECTED,
                AC_SOCIAL_ERROR_SERVER_REFUSED, AC_SOCIAL_RESULT_NONE, refusal);
        } else if (AcBridge_SocialRequestSent(g_pending.request.operation,
                GetTickCount64() - g_pending.started_ms)) {
            // #3339: no immediate refusal, so the request is with the other player: end it as sent.
            FinishPending(&extension, AC_SOCIAL_TERMINAL_SUCCEEDED,
                AC_SOCIAL_ERROR_NONE, AC_SOCIAL_RESULT_NONE);
        } else if (GetTickCount64() - g_pending.started_ms >=
                TimeoutFor(g_pending.request.operation)) {
            FinishPending(&extension, AC_SOCIAL_TERMINAL_INDETERMINATE,
                AC_SOCIAL_ERROR_TIMEOUT, AC_SOCIAL_RESULT_NONE);
        }
        UnlockInput();
        return;
    }

    if (!ResultSlotAvailable(extension) ||
        extension.mailbox.dispatch_state != AC_SOCIAL_DISPATCH_NONE ||
        extension.mailbox.publish_seq !=
            AcBridge_InventorySeqNext(extension.mailbox.accepted_seq)) {
        UnlockInput();
        return;
    }

    const AcSocialOperationMailbox request = extension.mailbox;
    const uint32_t request_seq = request.publish_seq;
    extension.mailbox.accepted_seq = request_seq;
    extension.mailbox.dispatch_state = AC_SOCIAL_DISPATCH_ACCEPTED;
      const uint32_t request_error =
          AcBridge_SocialRequestError(
              extension.snapshot, extension.allegiance,
              extension.friends, extension.squelch, request);
    if (request_error != AC_SOCIAL_ERROR_NONE) {
        PublishResult(&extension, request, request_seq, 0u,
            request_error == AC_SOCIAL_ERROR_NATIVE_NOT_READY
                ? AC_SOCIAL_TERMINAL_UNAVAILABLE
                : AC_SOCIAL_TERMINAL_REJECTED,
            request_error, AC_SOCIAL_RESULT_NONE);
        UnlockInput();
        return;
    }
      if (AcBridge_SocialRequestAlreadySatisfied(
              extension.snapshot, extension.allegiance,
              extension.friends, extension.squelch, request)) {
        PublishResult(&extension, request, request_seq, 1u,
            AC_SOCIAL_TERMINAL_SUCCEEDED, AC_SOCIAL_ERROR_NONE,
            AC_SOCIAL_RESULT_RECONCILED);
        UnlockInput();
        return;
    }

    const HMODULE module = AcClientModule();
    uint32_t native_result = 0u;
    uint32_t weenie_error_baseline = 0u;
    uint32_t error_code = module
        ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_NATIVE_NOT_READY;
      if (module &&
          (request.operation == AC_SOCIAL_OPERATION_RECRUIT_FELLOW ||
           request.operation == AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE ||
           (request.operation == AC_SOCIAL_OPERATION_ADD_FRIEND &&
            request.target_iid != 0u)) &&
          !IsSelectedPlayerTarget(shared,
              reinterpret_cast<uintptr_t>(module), request.target_iid)) {
          error_code = AC_SOCIAL_ERROR_INELIGIBLE;
      } else if (module &&
          request.operation == AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE &&
          !IsEligibleAllegiancePatron(
              reinterpret_cast<uintptr_t>(module), player_iid,
              request.target_iid)) {
          error_code = AC_SOCIAL_ERROR_INELIGIBLE;
      } else if (module) {
        weenie_error_baseline = AcBridge_ReadWeenieErrorSeq();
        InvokeNative(reinterpret_cast<uintptr_t>(module), request,
            &native_result, &error_code);
    }
    if (error_code != AC_SOCIAL_ERROR_NONE) {
        PublishResult(&extension, request, request_seq, native_result,
            error_code == AC_SOCIAL_ERROR_NATIVE_NOT_READY
                ? AC_SOCIAL_TERMINAL_UNAVAILABLE
                : error_code == AC_SOCIAL_ERROR_NATIVE_EXCEPTION
                    ? AC_SOCIAL_TERMINAL_INDETERMINATE
                    : AC_SOCIAL_TERMINAL_REJECTED,
            error_code, AC_SOCIAL_RESULT_NONE);
    } else {
        extension.mailbox.dispatch_state = AC_SOCIAL_DISPATCH_NATIVE;
        g_pending.active = true;
        g_pending.request = request;
        g_pending.request_seq = request_seq;
        g_pending.native_result = native_result;
        g_pending.started_ms = GetTickCount64();
        g_pending.weenie_error_baseline = weenie_error_baseline;
    }
    UnlockInput();
}
