// social_channel.h -- deterministic ADR 0034 request/reconciliation rules.
#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

static inline uint64_t AcBridge_SocialGeneration(
        const AcSocialSnapshot& snapshot) {
    return static_cast<uint64_t>(snapshot.generation_lo) |
        (static_cast<uint64_t>(snapshot.generation_hi) << 32);
}

static inline uint64_t AcBridge_SocialExpectedGeneration(
        const AcSocialOperationMailbox& request) {
    return static_cast<uint64_t>(request.expected_generation_lo) |
        (static_cast<uint64_t>(request.expected_generation_hi) << 32);
}

static inline bool AcBridge_SocialSnapshotReady(
        const AcSocialSnapshot& snapshot) {
    return snapshot.schema == AC_SOCIAL_SCHEMA &&
        snapshot.byte_size == sizeof(AcSocialSnapshot) &&
        (snapshot.flags & (AC_SOCIAL_SNAPSHOT_VALID |
            AC_SOCIAL_SNAPSHOT_COMPLETE)) ==
            (AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_SNAPSHOT_COMPLETE) &&
        snapshot.bridge_epoch != 0u && snapshot.player_epoch != 0u &&
        snapshot.player_iid != 0u &&
        AcBridge_SocialGeneration(snapshot) != 0u &&
        snapshot.member_count <= AC_FELLOWSHIP_MAX_MEMBERS;
}

static inline bool AcBridge_SocialNameValid(const char* name) {
    if (!name || name[0] == '\0') return false;
    for (uint32_t index = 1u; index < AC_SOCIAL_NAME_MAX; ++index) {
        if (name[index] == '\0') return true;
    }
    return false;
}

static inline char AcBridge_SocialAsciiFold(char value) {
    return value >= 'A' && value <= 'Z'
        ? static_cast<char>(value + ('a' - 'A')) : value;
}

static inline bool AcBridge_SocialNamesEqualFold(
        const char* left, const char* right) {
    if (!AcBridge_SocialNameValid(left) ||
        !AcBridge_SocialNameValid(right)) return false;
    for (uint32_t index = 0u; index < AC_SOCIAL_NAME_MAX; ++index) {
        const char a = AcBridge_SocialAsciiFold(left[index]);
        const char b = AcBridge_SocialAsciiFold(right[index]);
        if (a != b) return false;
        if (a == '\0') return true;
    }
    return false;
}

// #2414: how long a fellowship invitation may stay pending with no answer and no word from the
// server. ACE expires one after 30 s and says so (ConfirmationDone, which the abort-notice hook
// clears); this is the fallback for a server that says nothing, at twice that.
static const uint64_t AC_BRIDGE_FELLOWSHIP_INVITE_EXPIRY_MS = 60000u;

// #2414: a pending fellowship invitation has ended without the abort notice. A player already in
// a fellowship joined by some path (the server sends nothing once a request is answered, so an
// answer the bridge did not see left it pending forever), and an unanswered one has expired.
static inline bool AcBridge_FellowshipInvitationEnded(
        bool fellowship_present, uint64_t now_ms, uint64_t arrived_ms) {
    return fellowship_present ||
        (now_ms >= arrived_ms &&
         now_ms - arrived_ms >= AC_BRIDGE_FELLOWSHIP_INVITE_EXPIRY_MS);
}

// #2401: the server sends a fellow's vitals (FellowshipUpdateFellow) only to members whose
// fellowship panel is open, which only the retail pane reports (its visibility change calls
// CM_Fellowship::Event_UpdateRequest). Mattekar never shows that pane, so the bridge reports it
// open once per character session while the player is in a fellowship, and again after leaving
// and rejoining. A send the client refused is retried after this delay.
static const uint64_t AC_BRIDGE_FELLOWSHIP_VITALS_RETRY_MS = 2000u;

struct AcFellowshipVitalsRequest {
    uint32_t sent_player_epoch;
    uint64_t retry_at_ms;
};

static inline bool AcBridge_FellowshipVitalsRequestDue(
        AcFellowshipVitalsRequest* state, bool fellowship_present,
        uint32_t player_epoch, uint64_t now_ms) {
    if (!fellowship_present || player_epoch == 0u) {
        state->sent_player_epoch = 0u;
        state->retry_at_ms = 0u;
        return false;
    }
    return state->sent_player_epoch != player_epoch && now_ms >= state->retry_at_ms;
}

// #2455: the server WeenieErrors that refuse a pending recruit or swear (ACE: Player.FellowshipRecruit,
// Fellowship.AddFellowshipMember / AddConfirmedMember, Player.IsPledgable; the WeenieError and
// WeenieErrorWithString codes share one numbering). The recruit's are proven live
// (re/offsets/fellowship.md "Recruit refusals"); a refusal ACE words only as a chat line ("is
// already a member", "is busy") has no code and keeps the operation's timeout. 0x041D
// (YouMustBeLeaderOfFellowship) is left out: ACE sends it for openness and dismiss too, and the bridge
// already refuses a recruit by a non-leader of a closed fellowship before it goes.
static inline bool AcBridge_SocialServerRefuses(uint32_t operation, uint32_t weenie_error) {
    switch (operation) {
    case AC_SOCIAL_OPERATION_RECRUIT_FELLOW:
        switch (weenie_error) {
        case 0x0417u:  // FellowshipIgnoringRequests
        case 0x0418u:  // FellowshipSquelched
        case 0x0419u:  // FellowshipMaxDistanceExceeded
        case 0x041Au:  // FellowshipMember
        case 0x041Bu:  // FellowshipIllegalLevel
        case 0x041Cu:  // FellowshipRecruitBusy
        case 0x041Eu:  // YourFellowshipIsFull
        case 0x0518u:  // LockedFellowshipCannotRecruit_ (with the name)
            return true;
        default:
            return false;
        }
    case AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE:
        switch (weenie_error) {
        case 0x040Bu:  // YouveAlreadySwornAllegiance
        case 0x0410u:  // AllegianceIllegalLevel
        case 0x0412u:  // AllegiancePatronBusy
        case 0x04E7u:  // CannotSwearAllegianceWhileOwningMansion
        case 0x058Cu:  // OlthoiCannotJoinAllegiance
            return true;
        default:
            return false;
        }
    default:
        return false;
    }
}

// #2455: the refusal that ends a pending operation, or 0. The client's WeenieError handlers bump a
// sequence and keep the latest code; the operation took the sequence as its baseline when it went
// to the server, so an error from before that (an earlier recruit, a spell) never ends it.
static inline uint32_t AcBridge_SocialPendingRefusal(
        uint32_t operation, uint32_t baseline_seq, uint32_t current_seq,
        uint32_t latest_weenie_error) {
    return current_seq != baseline_seq &&
            AcBridge_SocialServerRefuses(operation, latest_weenie_error)
        ? latest_weenie_error : 0u;
}

// #3339: how long a recruit or swear holds the mailbox for the server's immediate refusal (already
// sworn, busy, ignoring requests, too far, full, ...), which comes back in one round trip. The other
// player's answer (FellowshipDeclined / FellowshipTimeout, AllegianceTimeout / OfferIgnored) comes
// after it, so AcBridge_SocialServerRefuses leaves those to chat: one arriving during the NEXT
// request's window must not be read as that request's refusal.
static const uint64_t AC_BRIDGE_SOCIAL_REQUEST_SENT_MS = 2000u;

// #3339: true once a recruit or swear has had its refusal window, so it ends as sent. Retail leaves
// the asker free while the other player decides: their answer (declined, ignored, timed out) shows
// in chat, and an acceptance in the fellowship or allegiance snapshot. Other operations keep their
// reconcile-or-timeout ending.
static inline bool AcBridge_SocialRequestSent(uint32_t operation, uint64_t elapsed_ms) {
    return (operation == AC_SOCIAL_OPERATION_RECRUIT_FELLOW ||
            operation == AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE) &&
        elapsed_ms >= AC_BRIDGE_SOCIAL_REQUEST_SENT_MS;
}

static inline void AcBridge_FellowshipVitalsRequestSent(
        AcFellowshipVitalsRequest* state, bool accepted,
        uint32_t player_epoch, uint64_t now_ms) {
    if (accepted) {
        state->sent_player_epoch = player_epoch;
        state->retry_at_ms = 0u;
    } else {
        state->retry_at_ms = now_ms + AC_BRIDGE_FELLOWSHIP_VITALS_RETRY_MS;
    }
}

static inline int AcBridge_SocialFindMember(
        const AcSocialSnapshot& snapshot, uint32_t object_id) {
    for (uint32_t index = 0u; index < snapshot.member_count; ++index) {
        if (snapshot.members[index].object_id == object_id) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

static inline uint32_t AcBridge_FellowshipRequestError(
        const AcSocialSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    if (!AcBridge_SocialSnapshotReady(snapshot)) {
        return AC_SOCIAL_ERROR_NATIVE_NOT_READY;
    }
    if (request.schema != AC_SOCIAL_MAILBOX_SCHEMA ||
        (request.request_id_lo == 0u && request.request_id_hi == 0u) ||
        request.operation < AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP ||
        request.operation > AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE ||
        request.value > 1u) {
        return AC_SOCIAL_ERROR_INVALID_REQUEST;
    }
    if (request.bridge_epoch != snapshot.bridge_epoch) {
        return AC_SOCIAL_ERROR_STALE_EPOCH;
    }
    if (request.player_epoch != snapshot.player_epoch ||
        request.player_iid != snapshot.player_iid) {
        return AC_SOCIAL_ERROR_STALE_PLAYER;
    }
    if (AcBridge_SocialExpectedGeneration(request) !=
        AcBridge_SocialGeneration(snapshot)) {
        return AC_SOCIAL_ERROR_STALE_GENERATION;
    }

    const bool present =
        (snapshot.flags & AC_SOCIAL_FELLOWSHIP_PRESENT) != 0u;
    const bool leader = present &&
        snapshot.leader_iid == snapshot.player_iid;
    const bool target_is_member = request.target_iid != 0u &&
        AcBridge_SocialFindMember(snapshot, request.target_iid) >= 0;
    switch (request.operation) {
    case AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP:
        return !present && request.target_iid == 0u &&
                AcBridge_SocialNameValid(request.name)
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    case AC_SOCIAL_OPERATION_RECRUIT_FELLOW:
        return present && request.target_iid != 0u &&
                request.target_iid != snapshot.player_iid &&
                !target_is_member &&
                snapshot.member_count < AC_FELLOWSHIP_MAX_MEMBERS &&
                (leader ||
                 (snapshot.fellowship_flags & AC_FELLOWSHIP_OPEN) != 0u)
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    case AC_SOCIAL_OPERATION_DISMISS_FELLOW:
    case AC_SOCIAL_OPERATION_ASSIGN_FELLOWSHIP_LEADER:
        return leader && target_is_member &&
                request.target_iid != snapshot.player_iid
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    case AC_SOCIAL_OPERATION_SET_FELLOWSHIP_OPEN:
    case AC_SOCIAL_OPERATION_DISBAND_FELLOWSHIP:
        return leader && request.target_iid == 0u
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    case AC_SOCIAL_OPERATION_QUIT_FELLOWSHIP:
        return present && request.target_iid == 0u
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    case AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE:
        return !present && request.target_iid == 0u &&
                (snapshot.flags & AC_SOCIAL_FELLOWSHIP_INVITE_PENDING) != 0u &&
                request.invite_context != 0u &&
                request.invite_context == snapshot.pending_invite_context
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    default:
        return AC_SOCIAL_ERROR_INVALID_REQUEST;
    }
}

static inline bool AcBridge_FellowshipRequestAlreadySatisfied(
        const AcSocialSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    return request.operation == AC_SOCIAL_OPERATION_SET_FELLOWSHIP_OPEN &&
        (((snapshot.fellowship_flags & AC_FELLOWSHIP_OPEN) != 0u) ==
            (request.value != 0u));
}

static inline bool AcBridge_FellowshipRequestReconciled(
        const AcSocialSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    const bool present =
        (snapshot.flags & AC_SOCIAL_FELLOWSHIP_PRESENT) != 0u;
    switch (request.operation) {
    case AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP:
        return present && strncmp(snapshot.fellowship_name, request.name,
            AC_SOCIAL_NAME_MAX) == 0;
    case AC_SOCIAL_OPERATION_RECRUIT_FELLOW:
        return present &&
            AcBridge_SocialFindMember(snapshot, request.target_iid) >= 0;
    case AC_SOCIAL_OPERATION_DISMISS_FELLOW:
        return present &&
            AcBridge_SocialFindMember(snapshot, request.target_iid) < 0;
    case AC_SOCIAL_OPERATION_ASSIGN_FELLOWSHIP_LEADER:
        return present && snapshot.leader_iid == request.target_iid;
    case AC_SOCIAL_OPERATION_SET_FELLOWSHIP_OPEN:
        return present &&
            (((snapshot.fellowship_flags & AC_FELLOWSHIP_OPEN) != 0u) ==
             (request.value != 0u));
    case AC_SOCIAL_OPERATION_QUIT_FELLOWSHIP:
    case AC_SOCIAL_OPERATION_DISBAND_FELLOWSHIP:
        return !present;
    case AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE:
        return request.value != 0u ? present :
            (snapshot.flags & AC_SOCIAL_FELLOWSHIP_INVITE_PENDING) == 0u;
    default:
        return false;
    }
}

static inline uint64_t AcBridge_AllegianceGeneration(
        const AcAllegianceSnapshot& snapshot) {
    return static_cast<uint64_t>(snapshot.generation_lo) |
        (static_cast<uint64_t>(snapshot.generation_hi) << 32);
}

static inline bool AcBridge_AllegianceSnapshotReady(
        const AcAllegianceSnapshot& snapshot) {
    const bool present = (snapshot.flags & AC_ALLEGIANCE_PRESENT) != 0u;
    return snapshot.schema == AC_ALLEGIANCE_SCHEMA &&
        snapshot.byte_size == sizeof(AcAllegianceSnapshot) &&
        (snapshot.flags & (AC_ALLEGIANCE_SNAPSHOT_VALID |
            AC_ALLEGIANCE_SNAPSHOT_COMPLETE)) ==
            (AC_ALLEGIANCE_SNAPSHOT_VALID |
             AC_ALLEGIANCE_SNAPSHOT_COMPLETE) &&
        snapshot.bridge_epoch != 0u && snapshot.player_epoch != 0u &&
        snapshot.player_iid != 0u &&
        AcBridge_AllegianceGeneration(snapshot) != 0u &&
        snapshot.vassal_count <= AC_ALLEGIANCE_MAX_VASSALS &&
        (!present || (snapshot.self.object_id == snapshot.player_iid &&
            snapshot.monarch_iid != 0u &&
            snapshot.monarch.object_id == snapshot.monarch_iid));
}

static inline int AcBridge_AllegianceFindVassal(
        const AcAllegianceSnapshot& snapshot, uint32_t object_id) {
    for (uint32_t index = 0u; index < snapshot.vassal_count; ++index) {
        if (snapshot.vassals[index].object_id == object_id) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

static inline bool AcBridge_AllegianceHasVassalName(
        const AcAllegianceSnapshot& snapshot, const char* name) {
    if (!AcBridge_SocialNameValid(name)) return false;
    for (uint32_t index = 0u; index < snapshot.vassal_count; ++index) {
        if (strncmp(snapshot.vassals[index].name, name,
                AC_SOCIAL_NAME_MAX) == 0) {
            return true;
        }
    }
    return false;
}

static inline bool AcBridge_AllegianceContainsPublishedIdentity(
        const AcAllegianceSnapshot& snapshot, uint32_t object_id) {
    return object_id != 0u &&
        (snapshot.self.object_id == object_id ||
         snapshot.monarch_iid == object_id ||
         snapshot.patron_iid == object_id ||
         AcBridge_AllegianceFindVassal(snapshot, object_id) >= 0);
}

static inline uint64_t AcBridge_FriendsGeneration(
        const AcFriendsSnapshot& snapshot) {
    return static_cast<uint64_t>(snapshot.generation_lo) |
        (static_cast<uint64_t>(snapshot.generation_hi) << 32);
}

static inline bool AcBridge_FriendsSnapshotReady(
        const AcFriendsSnapshot& snapshot) {
    return snapshot.schema == AC_FRIENDS_SCHEMA &&
        snapshot.byte_size == sizeof(AcFriendsSnapshot) &&
        (snapshot.flags & (AC_FRIENDS_SNAPSHOT_VALID |
            AC_FRIENDS_SNAPSHOT_COMPLETE)) ==
            (AC_FRIENDS_SNAPSHOT_VALID | AC_FRIENDS_SNAPSHOT_COMPLETE) &&
        snapshot.bridge_epoch != 0u && snapshot.player_epoch != 0u &&
        snapshot.player_iid != 0u &&
        AcBridge_FriendsGeneration(snapshot) != 0u &&
        snapshot.friend_count <= AC_FRIENDS_MAX_ENTRIES;
}

static inline int AcBridge_FriendsFindId(
        const AcFriendsSnapshot& snapshot, uint32_t object_id) {
    for (uint32_t index = 0u; index < snapshot.friend_count; ++index) {
        if (snapshot.entries[index].object_id == object_id) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

static inline int AcBridge_FriendsFindName(
        const AcFriendsSnapshot& snapshot, const char* name) {
    for (uint32_t index = 0u; index < snapshot.friend_count; ++index) {
        if (AcBridge_SocialNamesEqualFold(snapshot.entries[index].name, name)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

static inline uint32_t AcBridge_FriendsRequestError(
        const AcFriendsSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    if (!AcBridge_FriendsSnapshotReady(snapshot)) {
        return AC_SOCIAL_ERROR_NATIVE_NOT_READY;
    }
    if (request.schema != AC_SOCIAL_MAILBOX_SCHEMA ||
        (request.request_id_lo == 0u && request.request_id_hi == 0u) ||
        request.operation < AC_SOCIAL_OPERATION_ADD_FRIEND ||
        request.operation > AC_SOCIAL_OPERATION_REMOVE_FRIEND ||
        request.value != 0u) {
        return AC_SOCIAL_ERROR_INVALID_REQUEST;
    }
    if (request.bridge_epoch != snapshot.bridge_epoch) {
        return AC_SOCIAL_ERROR_STALE_EPOCH;
    }
    if (request.player_epoch != snapshot.player_epoch ||
        request.player_iid != snapshot.player_iid) {
        return AC_SOCIAL_ERROR_STALE_PLAYER;
    }
    if (AcBridge_SocialExpectedGeneration(request) !=
        AcBridge_FriendsGeneration(snapshot)) {
        return AC_SOCIAL_ERROR_STALE_GENERATION;
    }
    if (request.operation == AC_SOCIAL_OPERATION_ADD_FRIEND) {
        return AcBridge_SocialNameValid(request.name) &&
                snapshot.friend_count < AC_FRIENDS_MAX_ENTRIES &&
                AcBridge_FriendsFindName(snapshot, request.name) < 0
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    }
    return request.target_iid != 0u &&
            AcBridge_FriendsFindId(snapshot, request.target_iid) >= 0
        ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
}

static inline bool AcBridge_FriendsRequestReconciled(
        const AcFriendsSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    return request.operation == AC_SOCIAL_OPERATION_ADD_FRIEND
        ? AcBridge_FriendsFindName(snapshot, request.name) >= 0
        : request.operation == AC_SOCIAL_OPERATION_REMOVE_FRIEND &&
            AcBridge_FriendsFindId(snapshot, request.target_iid) < 0;
}

static inline uint64_t AcBridge_SquelchGeneration(
        const AcSquelchSnapshot& snapshot) {
    return static_cast<uint64_t>(snapshot.generation_lo) |
        (static_cast<uint64_t>(snapshot.generation_hi) << 32);
}

static inline bool AcBridge_SquelchSnapshotReady(
        const AcSquelchSnapshot& snapshot) {
    return snapshot.schema == AC_SQUELCH_SCHEMA &&
        snapshot.byte_size == sizeof(AcSquelchSnapshot) &&
        (snapshot.flags & (AC_SQUELCH_SNAPSHOT_VALID |
            AC_SQUELCH_SNAPSHOT_COMPLETE)) ==
            (AC_SQUELCH_SNAPSHOT_VALID | AC_SQUELCH_SNAPSHOT_COMPLETE) &&
        snapshot.bridge_epoch != 0u && snapshot.player_epoch != 0u &&
        snapshot.player_iid != 0u &&
        AcBridge_SquelchGeneration(snapshot) != 0u &&
        snapshot.entry_count <= AC_SQUELCH_MAX_ENTRIES;
}

static inline int AcBridge_SquelchFindName(
        const AcSquelchSnapshot& snapshot, const char* name) {
    for (uint32_t index = 0u; index < snapshot.entry_count; ++index) {
        if (AcBridge_SocialNamesEqualFold(snapshot.entries[index].name, name)) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

static inline uint32_t AcBridge_SquelchCharacterRemovalIid(
        const AcSquelchSnapshot& snapshot, const uint32_t* entry_iids,
        const char* name) {
    const int index = AcBridge_SquelchFindName(snapshot, name);
    return index >= 0 && entry_iids != nullptr &&
            (snapshot.entries[index].flags & AC_SQUELCH_ACCOUNT) == 0u
        ? entry_iids[index] : 0u;
}

static inline bool AcBridge_SquelchRequestAccountScope(
        const AcSocialOperationMailbox& request) {
    return request.operation == AC_SOCIAL_OPERATION_SQUELCH_ACCOUNT;
}

static inline uint32_t AcBridge_SquelchRequestError(
        const AcSquelchSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    if (!AcBridge_SquelchSnapshotReady(snapshot)) {
        return AC_SOCIAL_ERROR_NATIVE_NOT_READY;
    }
    if (request.schema != AC_SOCIAL_MAILBOX_SCHEMA ||
        (request.request_id_lo == 0u && request.request_id_hi == 0u) ||
        request.operation < AC_SOCIAL_OPERATION_SQUELCH_CHARACTER ||
        request.operation > AC_SOCIAL_OPERATION_REMOVE_SQUELCH ||
        request.target_iid != 0u || request.value != 0u ||
        request.invite_context != 0u ||
        !AcBridge_SocialNameValid(request.name)) {
        return AC_SOCIAL_ERROR_INVALID_REQUEST;
    }
    if (request.bridge_epoch != snapshot.bridge_epoch) {
        return AC_SOCIAL_ERROR_STALE_EPOCH;
    }
    if (request.player_epoch != snapshot.player_epoch ||
        request.player_iid != snapshot.player_iid) {
        return AC_SOCIAL_ERROR_STALE_PLAYER;
    }
    if (AcBridge_SocialExpectedGeneration(request) !=
        AcBridge_SquelchGeneration(snapshot)) {
        return AC_SOCIAL_ERROR_STALE_GENERATION;
    }
    const int existing = AcBridge_SquelchFindName(snapshot, request.name);
    if (request.operation == AC_SOCIAL_OPERATION_REMOVE_SQUELCH) {
        return existing >= 0 ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    }
    return existing >= 0 || snapshot.entry_count < AC_SQUELCH_MAX_ENTRIES
        ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
}

static inline bool AcBridge_SquelchRequestAlreadySatisfied(
        const AcSquelchSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    if (request.operation == AC_SOCIAL_OPERATION_REMOVE_SQUELCH) return false;
    const int existing = AcBridge_SquelchFindName(snapshot, request.name);
    return existing >= 0 &&
        (((snapshot.entries[existing].flags & AC_SQUELCH_ACCOUNT) != 0u) ==
         AcBridge_SquelchRequestAccountScope(request));
}

static inline bool AcBridge_SquelchRequestReconciled(
        const AcSquelchSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    const int existing = AcBridge_SquelchFindName(snapshot, request.name);
    if (request.operation == AC_SOCIAL_OPERATION_REMOVE_SQUELCH) {
        return existing < 0;
    }
    return existing >= 0 &&
        (((snapshot.entries[existing].flags & AC_SQUELCH_ACCOUNT) != 0u) ==
         AcBridge_SquelchRequestAccountScope(request));
}

static inline uint32_t AcBridge_AllegianceRequestError(
        const AcAllegianceSnapshot& snapshot,
        const AcSocialOperationMailbox& request) {
    if (!AcBridge_AllegianceSnapshotReady(snapshot)) {
        return AC_SOCIAL_ERROR_NATIVE_NOT_READY;
    }
    if (request.schema != AC_SOCIAL_MAILBOX_SCHEMA ||
        (request.request_id_lo == 0u && request.request_id_hi == 0u) ||
        request.operation < AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE ||
        request.operation > AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE ||
        request.value > 1u) {
        return AC_SOCIAL_ERROR_INVALID_REQUEST;
    }
    if (request.bridge_epoch != snapshot.bridge_epoch) {
        return AC_SOCIAL_ERROR_STALE_EPOCH;
    }
    if (request.player_epoch != snapshot.player_epoch ||
        request.player_iid != snapshot.player_iid) {
        return AC_SOCIAL_ERROR_STALE_PLAYER;
    }
    if (AcBridge_SocialExpectedGeneration(request) !=
        AcBridge_AllegianceGeneration(snapshot)) {
        return AC_SOCIAL_ERROR_STALE_GENERATION;
    }
    const bool present = (snapshot.flags & AC_ALLEGIANCE_PRESENT) != 0u;
    switch (request.operation) {
      case AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE:
          return snapshot.patron_iid == 0u && request.target_iid != 0u &&
                  request.target_iid != snapshot.player_iid &&
                  !AcBridge_AllegianceContainsPublishedIdentity(
                      snapshot, request.target_iid)
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    case AC_SOCIAL_OPERATION_BREAK_ALLEGIANCE:
        return present && snapshot.patron_iid != 0u &&
                request.target_iid == snapshot.patron_iid
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    case AC_SOCIAL_OPERATION_KICK_VASSAL:
        return present && request.target_iid != 0u &&
                AcBridge_AllegianceFindVassal(snapshot, request.target_iid) >= 0
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    case AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE:
        return request.target_iid == 0u && request.invite_context != 0u &&
                request.invite_context == snapshot.pending_swear_context &&
                (snapshot.flags & AC_ALLEGIANCE_SWEAR_INVITE_PENDING) != 0u &&
                AcBridge_SocialNameValid(request.name)
            ? AC_SOCIAL_ERROR_NONE : AC_SOCIAL_ERROR_INELIGIBLE;
    default:
        return AC_SOCIAL_ERROR_INVALID_REQUEST;
    }
}

static inline uint32_t AcBridge_SocialRequestError(
        const AcSocialSnapshot& fellowship,
        const AcAllegianceSnapshot& allegiance,
        const AcFriendsSnapshot& friends,
        const AcSquelchSnapshot& squelch,
        const AcSocialOperationMailbox& request) {
    if (request.operation >= AC_SOCIAL_OPERATION_SQUELCH_CHARACTER) {
        return AcBridge_SquelchRequestError(squelch, request);
    }
    if (request.operation >= AC_SOCIAL_OPERATION_ADD_FRIEND) {
        return AcBridge_FriendsRequestError(friends, request);
    }
    return request.operation >= AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE
        ? AcBridge_AllegianceRequestError(allegiance, request)
        : AcBridge_FellowshipRequestError(fellowship, request);
}

static inline bool AcBridge_SocialRequestAlreadySatisfied(
        const AcSocialSnapshot& fellowship,
        const AcAllegianceSnapshot&,
        const AcFriendsSnapshot&,
        const AcSquelchSnapshot& squelch,
        const AcSocialOperationMailbox& request) {
    if (request.operation >= AC_SOCIAL_OPERATION_SQUELCH_CHARACTER) {
        return AcBridge_SquelchRequestAlreadySatisfied(squelch, request);
    }
    return request.operation >= AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE
        ? false : AcBridge_FellowshipRequestAlreadySatisfied(fellowship, request);
}

static inline bool AcBridge_SocialRequestReconciled(
        const AcSocialSnapshot& fellowship,
        const AcAllegianceSnapshot& allegiance,
        const AcFriendsSnapshot& friends,
        const AcSquelchSnapshot& squelch,
        const AcSocialOperationMailbox& request) {
    if (request.operation >= AC_SOCIAL_OPERATION_SQUELCH_CHARACTER) {
        return AcBridge_SquelchRequestReconciled(squelch, request);
    }
    if (request.operation >= AC_SOCIAL_OPERATION_ADD_FRIEND) {
        return AcBridge_FriendsRequestReconciled(friends, request);
    }
    if (request.operation < AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE) {
        return AcBridge_FellowshipRequestReconciled(fellowship, request);
    }
    const bool present = (allegiance.flags & AC_ALLEGIANCE_PRESENT) != 0u;
    switch (request.operation) {
    case AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE:
        return present && allegiance.patron_iid == request.target_iid;
    case AC_SOCIAL_OPERATION_BREAK_ALLEGIANCE:
        return !present || allegiance.patron_iid == 0u;
    case AC_SOCIAL_OPERATION_KICK_VASSAL:
        return !present ||
            AcBridge_AllegianceFindVassal(allegiance, request.target_iid) < 0;
    case AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE:
        return request.value != 0u
            ? AcBridge_AllegianceHasVassalName(allegiance, request.name)
            : (allegiance.flags & AC_ALLEGIANCE_SWEAR_INVITE_PENDING) == 0u;
    default:
        return false;
    }
}

// Compatibility overloads for callers exercising only the v65-v67 families.
static inline uint32_t AcBridge_SocialRequestError(
        const AcSocialSnapshot& fellowship,
        const AcAllegianceSnapshot& allegiance,
        const AcFriendsSnapshot& friends,
        const AcSocialOperationMailbox& request) {
    const AcSquelchSnapshot squelch{};
    return AcBridge_SocialRequestError(
        fellowship, allegiance, friends, squelch, request);
}

static inline bool AcBridge_SocialRequestAlreadySatisfied(
        const AcSocialSnapshot& fellowship,
        const AcAllegianceSnapshot& allegiance,
        const AcFriendsSnapshot& friends,
        const AcSocialOperationMailbox& request) {
    const AcSquelchSnapshot squelch{};
    return AcBridge_SocialRequestAlreadySatisfied(
        fellowship, allegiance, friends, squelch, request);
}

static inline bool AcBridge_SocialRequestReconciled(
        const AcSocialSnapshot& fellowship,
        const AcAllegianceSnapshot& allegiance,
        const AcFriendsSnapshot& friends,
        const AcSocialOperationMailbox& request) {
    const AcSquelchSnapshot squelch{};
    return AcBridge_SocialRequestReconciled(
        fellowship, allegiance, friends, squelch, request);
}
