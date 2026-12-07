// social_capture.cpp -- ADR 0034 authoritative Social capture and semantic actions.
//
// The operation mailbox and the state gathers live in social_capture_operations.cpp and
// social_capture_gather.cpp; this file owns the published Social state, the invitation
// hooks, equivalence and publication, and the remaining public entry points.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "social_capture.h"
#include "social_capture_internal.h"
#include "social_channel.h"
#include "server_dialog.h"

namespace SocialCapturePrivate {
    AcBridgeShared* g_shared = nullptr;
    HANDLE g_input_mutex = nullptr;
    AcSocialSnapshot g_last{};
    AcAllegianceSnapshot g_last_allegiance{};
    AcFriendsSnapshot g_last_friends{};
    AcSquelchSnapshot g_last_squelch{};
    uint32_t g_last_squelch_iids[AC_SQUELCH_MAX_ENTRIES]{};
    bool g_ever_published = false;
    bool g_allegiance_ever_published = false;
    bool g_friends_ever_published = false;
    bool g_squelch_ever_published = false;
    uint64_t g_generation = 0u;
    uint64_t g_allegiance_generation = 0u;
    uint64_t g_friends_generation = 0u;
    uint64_t g_squelch_generation = 0u;
    AcFellowshipVitalsRequest g_fellowship_vitals_request{};
    CRITICAL_SECTION g_invitation_lock;
    bool g_invitation_lock_initialized = false;
    bool g_invitation_pending = false;
    uint32_t g_invitation_context = 0u;
    uint32_t g_invitation_player_epoch = 0u;
    uint64_t g_invitation_arrived_ms = 0u;
    char g_inviter_name[AC_SOCIAL_NAME_MAX]{};
    bool g_allegiance_invitation_pending = false;
    uint32_t g_allegiance_invitation_context = 0u;
    uint32_t g_allegiance_invitation_player_epoch = 0u;
    char g_allegiance_inviter_name[AC_SOCIAL_NAME_MAX]{};
    FellowshipRequestNoticeFn g_original_request_notice = nullptr;
    AbortConfirmationNoticeFn g_original_abort_notice = nullptr;
    FellowshipRequestNoticeFn g_original_allegiance_request_notice = nullptr;
    void* g_request_notice_hook = nullptr;
    void* g_abort_notice_hook = nullptr;
    void* g_allegiance_request_notice_hook = nullptr;


    void Split64(uint64_t value, uint32_t* low, uint32_t* high) {
        *low = static_cast<uint32_t>(value);
        *high = static_cast<uint32_t>(value >> 32);
    }

    bool LockInput() {
        if (!g_input_mutex) return false;
        const DWORD wait = WaitForSingleObject(g_input_mutex, 0u);
        return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    }

    void UnlockInput() {
        if (g_input_mutex) ReleaseMutex(g_input_mutex);
    }

    void ClearInvitation(uint32_t matching_context) {
        if (!g_invitation_lock_initialized) return;
        EnterCriticalSection(&g_invitation_lock);
        if (!matching_context || matching_context == g_invitation_context) {
            g_invitation_pending = false;
            g_invitation_context = 0u;
            g_invitation_player_epoch = 0u;
            g_invitation_arrived_ms = 0u;
            memset(g_inviter_name, 0, sizeof(g_inviter_name));
        }
        LeaveCriticalSection(&g_invitation_lock);
    }

    void ClearAllegianceInvitation(uint32_t matching_context) {
        if (!g_invitation_lock_initialized) return;
        EnterCriticalSection(&g_invitation_lock);
        if (!matching_context ||
            matching_context == g_allegiance_invitation_context) {
            g_allegiance_invitation_pending = false;
            g_allegiance_invitation_context = 0u;
            g_allegiance_invitation_player_epoch = 0u;
            memset(g_allegiance_inviter_name, 0,
                sizeof(g_allegiance_inviter_name));
        }
        LeaveCriticalSection(&g_invitation_lock);
    }

    bool __cdecl HookedFellowshipRequestNotice(
            void* inviter_name, uint32_t context) {
        const bool result = g_original_request_notice
            ? g_original_request_notice(inviter_name, context) : false;
        char copied[AC_SOCIAL_NAME_MAX]{};
        bool valid = false;
        __try {
            valid = context != 0u && inviter_name && CopyLegacyString(
                reinterpret_cast<uintptr_t>(inviter_name), copied);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            valid = false;
        }
        if (valid && g_invitation_lock_initialized) {
            EnterCriticalSection(&g_invitation_lock);
            g_invitation_pending = true;
            g_invitation_context = context;
            g_invitation_player_epoch = 0u;
            g_invitation_arrived_ms = GetTickCount64();
            memcpy(g_inviter_name, copied, sizeof(g_inviter_name));
            LeaveCriticalSection(&g_invitation_lock);
        }
        return result;
    }

    bool __cdecl HookedAllegianceRequestNotice(
            void* inviter_name, uint32_t context) {
        const bool result = g_original_allegiance_request_notice
            ? g_original_allegiance_request_notice(inviter_name, context) : false;
        char copied[AC_SOCIAL_NAME_MAX]{};
        bool valid = false;
        __try {
            valid = context != 0u && inviter_name && CopyLegacyString(
                reinterpret_cast<uintptr_t>(inviter_name), copied);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            valid = false;
        }
        if (valid && g_invitation_lock_initialized) {
            EnterCriticalSection(&g_invitation_lock);
            g_allegiance_invitation_pending = true;
            g_allegiance_invitation_context = context;
            g_allegiance_invitation_player_epoch = 0u;
            memcpy(g_allegiance_inviter_name, copied,
                sizeof(g_allegiance_inviter_name));
            LeaveCriticalSection(&g_invitation_lock);
        }
        return result;
    }

    bool __cdecl HookedAbortConfirmationNotice(
            int confirmation_type, uint32_t context) {
        const bool result = g_original_abort_notice
            ? g_original_abort_notice(confirmation_type, context) : false;
        // ConfirmationDone (ACE's 30 s expiry) names the request it ends; zero ends any.
        if (confirmation_type == 4) ClearInvitation(context);
        if (confirmation_type == 1) ClearAllegianceInvitation(context);
        // v138: this detour owns the one abort hook; the server dialogs' yes/no ends here too.
        AcBridge_ServerDialogConfirmationEnded(static_cast<uint32_t>(confirmation_type), context);
        return result;
    }

    bool Equivalent(
            const AcSocialSnapshot& left,
            const AcSocialSnapshot& right) {
        AcSocialSnapshot a = left;
        AcSocialSnapshot b = right;
        a.seq = b.seq = 0u;
        a.generation_lo = b.generation_lo = 0u;
        a.generation_hi = b.generation_hi = 0u;
        a.observed_frame_lo = b.observed_frame_lo = 0u;
        a.observed_frame_hi = b.observed_frame_hi = 0u;
        return memcmp(&a, &b, sizeof(a)) == 0;
    }

      bool AllegianceEquivalent(
            const AcAllegianceSnapshot& left,
            const AcAllegianceSnapshot& right) {
        AcAllegianceSnapshot a = left;
        AcAllegianceSnapshot b = right;
        a.seq = b.seq = 0u;
        a.generation_lo = b.generation_lo = 0u;
        a.generation_hi = b.generation_hi = 0u;
        a.observed_frame_lo = b.observed_frame_lo = 0u;
        a.observed_frame_hi = b.observed_frame_hi = 0u;
          return memcmp(&a, &b, sizeof(a)) == 0;
      }

    bool FriendsEquivalent(
              const AcFriendsSnapshot& left,
              const AcFriendsSnapshot& right) {
          AcFriendsSnapshot a = left;
          AcFriendsSnapshot b = right;
          a.seq = b.seq = 0u;
          a.generation_lo = b.generation_lo = 0u;
          a.generation_hi = b.generation_hi = 0u;
          a.observed_frame_lo = b.observed_frame_lo = 0u;
          a.observed_frame_hi = b.observed_frame_hi = 0u;
        return memcmp(&a, &b, sizeof(a)) == 0;
    }

    bool SquelchEquivalent(
            const AcSquelchSnapshot& left,
            const AcSquelchSnapshot& right) {
        AcSquelchSnapshot a = left;
        AcSquelchSnapshot b = right;
        a.seq = b.seq = 0u;
        a.generation_lo = b.generation_lo = 0u;
        a.generation_hi = b.generation_hi = 0u;
        a.observed_frame_lo = b.observed_frame_lo = 0u;
        a.observed_frame_hi = b.observed_frame_hi = 0u;
        return memcmp(&a, &b, sizeof(a)) == 0;
    }

      void ScrubFellowshipCapture(AcSocialSnapshot* out) {
          const uint32_t schema = out->schema;
          const uint32_t byte_size = out->byte_size;
          const uint32_t bridge_epoch = out->bridge_epoch;
          const uint32_t player_epoch = out->player_epoch;
          const uint32_t player_iid = out->player_iid;
          *out = AcSocialSnapshot{};
          out->schema = schema;
          out->byte_size = byte_size;
          out->bridge_epoch = bridge_epoch;
          out->player_epoch = player_epoch;
          out->player_iid = player_iid;
      }

      void ScrubAllegianceCapture(AcAllegianceSnapshot* out) {
          const uint32_t schema = out->schema;
          const uint32_t byte_size = out->byte_size;
          const uint32_t bridge_epoch = out->bridge_epoch;
          const uint32_t player_epoch = out->player_epoch;
          const uint32_t player_iid = out->player_iid;
          *out = AcAllegianceSnapshot{};
          out->schema = schema;
          out->byte_size = byte_size;
          out->bridge_epoch = bridge_epoch;
          out->player_epoch = player_epoch;
          out->player_iid = player_iid;
      }

    void ScrubFriendsCapture(AcFriendsSnapshot* out) {
          const uint32_t schema = out->schema;
          const uint32_t byte_size = out->byte_size;
          const uint32_t bridge_epoch = out->bridge_epoch;
          const uint32_t player_epoch = out->player_epoch;
          const uint32_t player_iid = out->player_iid;
          *out = AcFriendsSnapshot{};
          out->schema = schema;
          out->byte_size = byte_size;
          out->bridge_epoch = bridge_epoch;
          out->player_epoch = player_epoch;
        out->player_iid = player_iid;
    }

    void ScrubSquelchCapture(AcSquelchSnapshot* out) {
        const uint32_t schema = out->schema;
        const uint32_t byte_size = out->byte_size;
        const uint32_t bridge_epoch = out->bridge_epoch;
        const uint32_t player_epoch = out->player_epoch;
        const uint32_t player_iid = out->player_iid;
        *out = AcSquelchSnapshot{};
        out->schema = schema;
        out->byte_size = byte_size;
        out->bridge_epoch = bridge_epoch;
        out->player_epoch = player_epoch;
        out->player_iid = player_iid;
    }

      void PublishAllegiance(
            AcBridgeShared* shared, AcAllegianceSnapshot* value,
            uint64_t observed_frame) {
        if (g_allegiance_ever_published &&
            AllegianceEquivalent(*value, g_last_allegiance)) return;
        ++g_allegiance_generation;
        if (!g_allegiance_generation) ++g_allegiance_generation;
        Split64(g_allegiance_generation,
            &value->generation_lo, &value->generation_hi);
        Split64(observed_frame,
            &value->observed_frame_lo, &value->observed_frame_hi);
        AcAllegianceSnapshot& destination =
            shared->social_extension.allegiance;
        const uint32_t sequence = destination.seq;
        AcBridge_AllegianceSnapshotBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_AllegianceSnapshotEnd(&destination);
        g_last_allegiance = *value;
          g_allegiance_ever_published = true;
      }

    void PublishFriends(
              AcBridgeShared* shared, AcFriendsSnapshot* value,
              uint64_t observed_frame) {
          if (g_friends_ever_published &&
              FriendsEquivalent(*value, g_last_friends)) return;
          ++g_friends_generation;
          if (!g_friends_generation) ++g_friends_generation;
          Split64(g_friends_generation,
              &value->generation_lo, &value->generation_hi);
          Split64(observed_frame,
              &value->observed_frame_lo, &value->observed_frame_hi);
          AcFriendsSnapshot& destination = shared->social_extension.friends;
          const uint32_t sequence = destination.seq;
          AcBridge_FriendsSnapshotBegin(&destination);
          memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
              reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
              sizeof(*value) - sizeof(uint32_t));
          destination.seq = sequence + 1u;
          AcBridge_FriendsSnapshotEnd(&destination);
          g_last_friends = *value;
        g_friends_ever_published = true;
    }

    void PublishSquelch(
            AcBridgeShared* shared, AcSquelchSnapshot* value,
            const uint32_t* entry_iids, uint64_t observed_frame) {
        memcpy(g_last_squelch_iids, entry_iids,
            sizeof(g_last_squelch_iids));
        if (g_squelch_ever_published &&
            SquelchEquivalent(*value, g_last_squelch)) return;
        ++g_squelch_generation;
        if (!g_squelch_generation) ++g_squelch_generation;
        Split64(g_squelch_generation,
            &value->generation_lo, &value->generation_hi);
        Split64(observed_frame,
            &value->observed_frame_lo, &value->observed_frame_hi);
        AcSquelchSnapshot& destination = shared->social_extension.squelch;
        const uint32_t sequence = destination.seq;
        AcBridge_SquelchSnapshotBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_SquelchSnapshotEnd(&destination);
        g_last_squelch = *value;
        g_squelch_ever_published = true;
    }

    void Publish(
            AcBridgeShared* shared, AcSocialSnapshot* value,
            uint64_t observed_frame) {
        if (g_ever_published && Equivalent(*value, g_last)) return;
        ++g_generation;
        if (!g_generation) ++g_generation;
        Split64(g_generation, &value->generation_lo, &value->generation_hi);
        Split64(observed_frame,
            &value->observed_frame_lo, &value->observed_frame_hi);

        AcSocialSnapshot& destination = shared->social_extension.snapshot;
        const uint32_t sequence = destination.seq;
        AcBridge_SocialSnapshotBegin(&destination);
        memcpy(
            reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_SocialSnapshotEnd(&destination);
        g_last = *value;
        g_ever_published = true;
    }
}

void AcBridge_SocialInitialize(
        AcBridgeShared* shared, HANDLE input_mutex) {
    using namespace SocialCapturePrivate;
    g_shared = nullptr;
    g_input_mutex = input_mutex;
    g_last = AcSocialSnapshot{};
    g_last_allegiance = AcAllegianceSnapshot{};
    g_last_friends = AcFriendsSnapshot{};
    g_last_squelch = AcSquelchSnapshot{};
    memset(g_last_squelch_iids, 0, sizeof(g_last_squelch_iids));
    g_ever_published = false;
    g_allegiance_ever_published = false;
    g_friends_ever_published = false;
    g_squelch_ever_published = false;
    g_generation = 0u;
    g_allegiance_generation = 0u;
    g_friends_generation = 0u;
    g_squelch_generation = 0u;
    g_allegiance_title_cache_count = 0u;
    g_pending = PendingOperation{};
    if (!g_invitation_lock_initialized) {
        InitializeCriticalSection(&g_invitation_lock);
        g_invitation_lock_initialized = true;
    }
    ClearInvitation();
    ClearAllegianceInvitation();
    if (!shared || !input_mutex) return;
    const DWORD wait = WaitForSingleObject(input_mutex, 2000u);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        g_input_mutex = nullptr;
        return;
    }

    AcSocialExtension& extension = shared->social_extension;
      const bool current =
          extension.snapshot.schema == AC_SOCIAL_SCHEMA &&
          extension.snapshot.byte_size == sizeof(AcSocialSnapshot) &&
            extension.allegiance.schema == AC_ALLEGIANCE_SCHEMA &&
            extension.allegiance.byte_size == sizeof(AcAllegianceSnapshot) &&
          extension.friends.schema == AC_FRIENDS_SCHEMA &&
          extension.friends.byte_size == sizeof(AcFriendsSnapshot) &&
          extension.squelch.schema == AC_SQUELCH_SCHEMA &&
          extension.squelch.byte_size == sizeof(AcSquelchSnapshot) &&
        extension.mailbox.schema == AC_SOCIAL_MAILBOX_SCHEMA &&
        extension.result_control.schema == AC_SOCIAL_RESULT_SCHEMA &&
        extension.result_control.byte_size == sizeof(AcSocialOperationResult);
    const bool retained_terminal = current &&
        extension.mailbox.dispatch_state == AC_SOCIAL_DISPATCH_TERMINAL &&
        extension.mailbox.terminal_result_seq != 0u &&
        extension.mailbox.terminal_result_seq ==
            extension.result_control.result_publish_seq &&
        extension.result.published_seq ==
            extension.result_control.result_publish_seq &&
        extension.mailbox.terminal_ack_seq !=
            extension.result_control.result_publish_seq;
    const bool abandoned = current && !retained_terminal &&
        (extension.mailbox.dispatch_state == AC_SOCIAL_DISPATCH_ACCEPTED ||
         extension.mailbox.dispatch_state == AC_SOCIAL_DISPATCH_NATIVE) &&
        extension.mailbox.publish_seq != 0u;
      const AcSocialSnapshot old_snapshot = extension.snapshot;
      const AcAllegianceSnapshot old_allegiance = extension.allegiance;
    const AcFriendsSnapshot old_friends = extension.friends;
    const AcSquelchSnapshot old_squelch = extension.squelch;
    const AcSocialOperationMailbox old_mailbox = extension.mailbox;
    const AcSocialOperationResultControl old_control =
        extension.result_control;
    const AcSocialOperationResult old_result = extension.result;
    const uint32_t bridge_epoch =
        shared->inventory_extension.header.bridge_epoch != 0u
            ? shared->inventory_extension.header.bridge_epoch : 1u;

    memset(&extension, 0, sizeof(extension));
    extension.snapshot.seq = current ? old_snapshot.seq & ~1u : 0u;
    extension.snapshot.schema = AC_SOCIAL_SCHEMA;
    extension.snapshot.byte_size = sizeof(AcSocialSnapshot);
      extension.snapshot.bridge_epoch = bridge_epoch;
      extension.allegiance.seq = current ? old_allegiance.seq & ~1u : 0u;
      extension.allegiance.schema = AC_ALLEGIANCE_SCHEMA;
      extension.allegiance.byte_size = sizeof(AcAllegianceSnapshot);
      extension.allegiance.bridge_epoch = bridge_epoch;
      extension.friends.seq = current ? old_friends.seq & ~1u : 0u;
      extension.friends.schema = AC_FRIENDS_SCHEMA;
      extension.friends.byte_size = sizeof(AcFriendsSnapshot);
    extension.friends.bridge_epoch = bridge_epoch;
    extension.squelch.seq = current ? old_squelch.seq & ~1u : 0u;
    extension.squelch.schema = AC_SQUELCH_SCHEMA;
    extension.squelch.byte_size = sizeof(AcSquelchSnapshot);
    extension.squelch.bridge_epoch = bridge_epoch;
    extension.mailbox.schema = AC_SOCIAL_MAILBOX_SCHEMA;
    extension.mailbox.bridge_epoch = bridge_epoch;
    extension.result_control.schema = AC_SOCIAL_RESULT_SCHEMA;
    extension.result_control.byte_size = sizeof(AcSocialOperationResult);
    extension.result_control.bridge_epoch = bridge_epoch;
    if (retained_terminal) {
        extension.mailbox = old_mailbox;
        extension.result_control = old_control;
        extension.result = old_result;
    } else if (abandoned) {
        extension.mailbox = old_mailbox;
        extension.result_control.result_publish_seq =
            old_control.result_publish_seq;
        PublishResult(&extension, old_mailbox, old_mailbox.publish_seq, 0u,
            AC_SOCIAL_TERMINAL_INDETERMINATE,
            AC_SOCIAL_ERROR_STALE_EPOCH, AC_SOCIAL_RESULT_NONE);
    } else if (current) {
        extension.mailbox.publish_seq = old_mailbox.accepted_seq;
        extension.mailbox.accepted_seq = old_mailbox.accepted_seq;
        extension.mailbox.terminal_ack_seq = old_control.result_publish_seq;
        extension.result_control.result_publish_seq =
            old_control.result_publish_seq;
    }
    g_shared = shared;
    ReleaseMutex(input_mutex);
}

void AcBridge_SocialShutdown() {
    using namespace SocialCapturePrivate;
    g_shared = nullptr;
    g_input_mutex = nullptr;
    g_last = AcSocialSnapshot{};
    g_last_allegiance = AcAllegianceSnapshot{};
    g_last_friends = AcFriendsSnapshot{};
    g_last_squelch = AcSquelchSnapshot{};
    memset(g_last_squelch_iids, 0, sizeof(g_last_squelch_iids));
    g_ever_published = false;
    g_allegiance_ever_published = false;
    g_friends_ever_published = false;
    g_squelch_ever_published = false;
    g_generation = 0u;
    g_allegiance_generation = 0u;
    g_friends_generation = 0u;
    g_squelch_generation = 0u;
    g_allegiance_title_cache_count = 0u;
    g_pending = PendingOperation{};
    ClearInvitation();
    ClearAllegianceInvitation();
}

void AcBridge_UpdateSocial(
        AcBridgeShared* shared, uint32_t player_iid,
        uint64_t observed_frame) {
    using namespace SocialCapturePrivate;
    if (!shared || shared != g_shared) return;
      AcSocialSnapshot value{};
      AcAllegianceSnapshot allegiance{};
      AcFriendsSnapshot friends{};
      AcSquelchSnapshot squelch{};
      uint32_t squelch_iids[AC_SQUELCH_MAX_ENTRIES]{};
    value.schema = AC_SOCIAL_SCHEMA;
    value.byte_size = sizeof(AcSocialSnapshot);
    value.bridge_epoch = shared->inventory_extension.header.bridge_epoch;
    value.player_epoch =
        shared->inventory_extension.inventory.header.player_epoch;
    value.player_iid = player_iid;
    allegiance.schema = AC_ALLEGIANCE_SCHEMA;
    allegiance.byte_size = sizeof(AcAllegianceSnapshot);
    allegiance.bridge_epoch = value.bridge_epoch;
    allegiance.player_epoch = value.player_epoch;
      allegiance.player_iid = player_iid;
      friends.schema = AC_FRIENDS_SCHEMA;
      friends.byte_size = sizeof(AcFriendsSnapshot);
      friends.bridge_epoch = value.bridge_epoch;
      friends.player_epoch = value.player_epoch;
      friends.player_iid = player_iid;
      squelch.schema = AC_SQUELCH_SCHEMA;
      squelch.byte_size = sizeof(AcSquelchSnapshot);
      squelch.bridge_epoch = value.bridge_epoch;
      squelch.player_epoch = value.player_epoch;
      squelch.player_iid = player_iid;
    if (player_iid && value.bridge_epoch && value.player_epoch) {
        __try {
            const uintptr_t base = reinterpret_cast<uintptr_t>(
                GetModuleHandleW(nullptr));
              if (base && GatherFellowship(base, &value)) {
                  value.flags |= AC_SOCIAL_SNAPSHOT_VALID |
                      AC_SOCIAL_SNAPSHOT_COMPLETE;
              } else {
                  ScrubFellowshipCapture(&value);
              }
          } __except (EXCEPTION_EXECUTE_HANDLER) {
              ScrubFellowshipCapture(&value);
        }
      }
      if (player_iid && friends.bridge_epoch && friends.player_epoch) {
          __try {
              const uintptr_t base = reinterpret_cast<uintptr_t>(
                  GetModuleHandleW(nullptr));
              if (base && GatherFriends(base, &friends)) {
                  friends.flags |= AC_FRIENDS_SNAPSHOT_VALID |
                      AC_FRIENDS_SNAPSHOT_COMPLETE;
              } else {
                  ScrubFriendsCapture(&friends);
              }
          } __except (EXCEPTION_EXECUTE_HANDLER) {
              ScrubFriendsCapture(&friends);
          }
      }
      if (player_iid && squelch.bridge_epoch && squelch.player_epoch) {
          __try {
              const uintptr_t base = reinterpret_cast<uintptr_t>(
                  GetModuleHandleW(nullptr));
              if (base && GatherSquelch(base, &squelch, squelch_iids)) {
                  squelch.flags |= AC_SQUELCH_SNAPSHOT_VALID |
                      AC_SQUELCH_SNAPSHOT_COMPLETE;
              } else {
                  ScrubSquelchCapture(&squelch);
              }
          } __except (EXCEPTION_EXECUTE_HANDLER) {
              ScrubSquelchCapture(&squelch);
          }
      }
      if (player_iid && allegiance.bridge_epoch && allegiance.player_epoch) {
          __try {
              const uintptr_t base = reinterpret_cast<uintptr_t>(
                  GetModuleHandleW(nullptr));
                if (base && GatherAllegiance(base, player_iid, &allegiance)) {
                    allegiance.flags |= AC_ALLEGIANCE_SNAPSHOT_VALID |
                        AC_ALLEGIANCE_SNAPSHOT_COMPLETE;
                } else {
                    ScrubAllegianceCapture(&allegiance);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                ScrubAllegianceCapture(&allegiance);
            }
      }
      if (!player_iid) {
          ClearInvitation();
          ClearAllegianceInvitation();
      } else if (g_invitation_lock_initialized) {
        EnterCriticalSection(&g_invitation_lock);
        const bool fellowship_present =
            (value.flags & (AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_FELLOWSHIP_PRESENT)) ==
                (AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_FELLOWSHIP_PRESENT);
        if (g_invitation_pending &&
            ((g_invitation_player_epoch != 0u &&
              g_invitation_player_epoch != value.player_epoch) ||
             AcBridge_FellowshipInvitationEnded(fellowship_present,
                 GetTickCount64(), g_invitation_arrived_ms))) {
            g_invitation_pending = false;
            g_invitation_context = 0u;
            g_invitation_player_epoch = 0u;
            g_invitation_arrived_ms = 0u;
            memset(g_inviter_name, 0, sizeof(g_inviter_name));
        } else if (g_invitation_pending) {
            g_invitation_player_epoch = value.player_epoch;
            value.flags |= AC_SOCIAL_FELLOWSHIP_INVITE_PENDING;
            value.pending_invite_context = g_invitation_context;
            memcpy(value.pending_inviter_name, g_inviter_name,
                sizeof(value.pending_inviter_name));
        }
          LeaveCriticalSection(&g_invitation_lock);
      }
      if (player_iid && g_invitation_lock_initialized) {
          EnterCriticalSection(&g_invitation_lock);
          if (g_allegiance_invitation_pending &&
              g_allegiance_invitation_player_epoch != 0u &&
              g_allegiance_invitation_player_epoch != allegiance.player_epoch) {
              g_allegiance_invitation_pending = false;
              g_allegiance_invitation_context = 0u;
              g_allegiance_invitation_player_epoch = 0u;
              memset(g_allegiance_inviter_name, 0,
                  sizeof(g_allegiance_inviter_name));
          } else if (g_allegiance_invitation_pending) {
              g_allegiance_invitation_player_epoch = allegiance.player_epoch;
              allegiance.flags |= AC_ALLEGIANCE_SWEAR_INVITE_PENDING;
              allegiance.pending_swear_context =
                  g_allegiance_invitation_context;
              memcpy(allegiance.pending_swearer_name,
                  g_allegiance_inviter_name,
                  sizeof(allegiance.pending_swearer_name));
          }
          LeaveCriticalSection(&g_invitation_lock);
      }
      // #2401: keep the server sending fellow vitals (see AcBridge_FellowshipVitalsRequestDue).
      {
          const bool in_fellowship =
              (value.flags & (AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_FELLOWSHIP_PRESENT)) ==
                  (AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_FELLOWSHIP_PRESENT);
          const uint64_t now_ms = GetTickCount64();
          if (AcBridge_FellowshipVitalsRequestDue(&g_fellowship_vitals_request,
                  player_iid != 0u && in_fellowship, value.player_epoch, now_ms)) {
              bool accepted = false;
              __try {
                  const uintptr_t base = reinterpret_cast<uintptr_t>(
                      GetModuleHandleW(nullptr));
                  accepted = base && reinterpret_cast<FellowshipUpdateRequestFn>(
                      base + FELLOWSHIP_UPDATE_REQUEST_RVA)(1);
              } __except (EXCEPTION_EXECUTE_HANDLER) {
                  accepted = false;
              }
              AcBridge_FellowshipVitalsRequestSent(&g_fellowship_vitals_request,
                  accepted, value.player_epoch, now_ms);
          }
      }
      Publish(shared, &value, observed_frame);
      PublishAllegiance(shared, &allegiance, observed_frame);
      PublishFriends(shared, &friends, observed_frame);
      PublishSquelch(shared, &squelch, squelch_iids, observed_frame);
}

bool AcBridge_InstallSocialHooks() {
    using namespace SocialCapturePrivate;
    HMODULE module = AcClientModule();
    if (!module || !g_invitation_lock_initialized) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    void* request_target = reinterpret_cast<void*>(
        base + FELLOWSHIP_REQUEST_NOTICE_RVA);
      void* abort_target = reinterpret_cast<void*>(
          base + ABORT_CONFIRMATION_NOTICE_RVA);
      void* allegiance_request_target = reinterpret_cast<void*>(
          base + ALLEGIANCE_REQUEST_NOTICE_RVA);
    if (MH_CreateHook(request_target,
            reinterpret_cast<void*>(&HookedFellowshipRequestNotice),
            reinterpret_cast<void**>(&g_original_request_notice)) == MH_OK &&
        MH_EnableHook(request_target) == MH_OK) {
        g_request_notice_hook = request_target;
    }
      if (MH_CreateHook(abort_target,
            reinterpret_cast<void*>(&HookedAbortConfirmationNotice),
            reinterpret_cast<void**>(&g_original_abort_notice)) == MH_OK &&
        MH_EnableHook(abort_target) == MH_OK) {
          g_abort_notice_hook = abort_target;
      }
      if (MH_CreateHook(allegiance_request_target,
              reinterpret_cast<void*>(&HookedAllegianceRequestNotice),
              reinterpret_cast<void**>(&g_original_allegiance_request_notice)) ==
                  MH_OK &&
          MH_EnableHook(allegiance_request_target) == MH_OK) {
          g_allegiance_request_notice_hook = allegiance_request_target;
      }
      return g_request_notice_hook != nullptr &&
          g_abort_notice_hook != nullptr &&
          g_allegiance_request_notice_hook != nullptr;
}

bool AcBridge_RemoveSocialHooks() {
    using namespace SocialCapturePrivate;
    bool removedAll = true;
    if (g_request_notice_hook) {
        const MH_STATUS removed = MH_RemoveHook(g_request_notice_hook);
        if (removed == MH_OK || removed == MH_ERROR_NOT_CREATED) {
            g_request_notice_hook = nullptr;
            g_original_request_notice = nullptr;
        } else {
            removedAll = false;
        }
    }
    if (g_abort_notice_hook) {
        const MH_STATUS removed = MH_RemoveHook(g_abort_notice_hook);
        if (removed == MH_OK || removed == MH_ERROR_NOT_CREATED) {
            g_abort_notice_hook = nullptr;
            g_original_abort_notice = nullptr;
        } else {
            removedAll = false;
        }
    }
    if (g_allegiance_request_notice_hook) {
        const MH_STATUS removed = MH_RemoveHook(g_allegiance_request_notice_hook);
        if (removed == MH_OK || removed == MH_ERROR_NOT_CREATED) {
            g_allegiance_request_notice_hook = nullptr;
            g_original_allegiance_request_notice = nullptr;
        } else {
            removedAll = false;
        }
    }
    if (removedAll) {
        ClearInvitation();
        ClearAllegianceInvitation();
    }
    return removedAll;
}
