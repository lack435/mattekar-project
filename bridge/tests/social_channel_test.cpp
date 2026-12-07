#include <cassert>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "social_channel.h"

int main() {
    AcSocialSnapshot snapshot{};
    AcAllegianceSnapshot allegiance{};
    AcFriendsSnapshot friends{};
    AcSquelchSnapshot squelch{};
    snapshot.schema = AC_SOCIAL_SCHEMA;
    snapshot.byte_size = sizeof(snapshot);
    AcBridge_SocialSnapshotBegin(&snapshot);
    assert((snapshot.seq & 1u) != 0u);
    snapshot.flags = AC_SOCIAL_SNAPSHOT_VALID |
        AC_SOCIAL_SNAPSHOT_COMPLETE |
        AC_SOCIAL_FELLOWSHIP_PRESENT;
    snapshot.member_count = AC_FELLOWSHIP_MAX_MEMBERS;
    std::memcpy(snapshot.fellowship_name, "Bounded", 8u);
    AcBridge_SocialSnapshotEnd(&snapshot);
    assert(snapshot.seq != 0u && (snapshot.seq & 1u) == 0u);
    assert(snapshot.member_count == 9u);
    assert(snapshot.fellowship_name[7] == '\0');

    AcSocialOperationResultControl result{};
    AcBridge_SocialResultBegin(&result);
    assert((result.seq & 1u) != 0u);
    result.flags = AC_SOCIAL_RESULT_TERMINAL |
        AC_SOCIAL_RESULT_RECONCILED;
    AcBridge_SocialResultEnd(&result);
    assert(result.seq != 0u && (result.seq & 1u) == 0u);

    snapshot.bridge_epoch = 3u;
    snapshot.player_epoch = 7u;
    snapshot.player_iid = 0x50000001u;
    snapshot.generation_lo = 9u;
    snapshot.leader_iid = snapshot.player_iid;
    snapshot.member_count = 2u;
    snapshot.members[0].object_id = snapshot.player_iid;
    snapshot.members[1].object_id = 0x50000002u;
    AcSocialOperationMailbox request{};
    request.schema = AC_SOCIAL_MAILBOX_SCHEMA;
    request.bridge_epoch = snapshot.bridge_epoch;
    request.player_epoch = snapshot.player_epoch;
    request.player_iid = snapshot.player_iid;
    request.request_id_lo = 1u;
    request.expected_generation_lo = snapshot.generation_lo;
    request.operation = AC_SOCIAL_OPERATION_ASSIGN_FELLOWSHIP_LEADER;
    request.target_iid = snapshot.members[1].object_id;
    assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
        AC_SOCIAL_ERROR_NONE);
    snapshot.leader_iid = request.target_iid;
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, request));

    request.operation = AC_SOCIAL_OPERATION_DISMISS_FELLOW;
    request.target_iid = snapshot.player_iid;
    assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
        AC_SOCIAL_ERROR_INELIGIBLE);

    snapshot.leader_iid = snapshot.player_iid;
    snapshot.fellowship_flags = 0u;
    request.operation = AC_SOCIAL_OPERATION_SET_FELLOWSHIP_OPEN;
    request.target_iid = 0u;
    request.value = 1u;
    assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
        AC_SOCIAL_ERROR_NONE);
    assert(!AcBridge_SocialRequestAlreadySatisfied(
        snapshot, allegiance, friends, request));
    snapshot.fellowship_flags |= AC_FELLOWSHIP_OPEN;
    assert(AcBridge_SocialRequestAlreadySatisfied(
        snapshot, allegiance, friends, request));

    allegiance.schema = AC_ALLEGIANCE_SCHEMA;
    allegiance.byte_size = sizeof(allegiance);
    allegiance.flags = AC_ALLEGIANCE_SNAPSHOT_VALID |
        AC_ALLEGIANCE_SNAPSHOT_COMPLETE | AC_ALLEGIANCE_PRESENT;
    allegiance.bridge_epoch = snapshot.bridge_epoch;
    allegiance.player_epoch = snapshot.player_epoch;
    allegiance.player_iid = snapshot.player_iid;
    allegiance.generation_lo = 11u;
    allegiance.self.object_id = allegiance.player_iid;
    allegiance.monarch_iid = allegiance.player_iid;
    allegiance.monarch.object_id = allegiance.monarch_iid;
    allegiance.vassal_count = 1u;
    allegiance.vassals[0].object_id = 0x50000003u;
    request.expected_generation_lo = allegiance.generation_lo;
    request.operation = AC_SOCIAL_OPERATION_KICK_VASSAL;
    request.target_iid = allegiance.vassals[0].object_id;
    request.value = 0u;
    assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
        AC_SOCIAL_ERROR_NONE);
    allegiance.vassal_count = 0u;
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, request));

    allegiance.flags |= AC_ALLEGIANCE_PRESENT;
    allegiance.self.object_id = allegiance.player_iid;
    allegiance.monarch_iid = allegiance.player_iid;
    allegiance.monarch.object_id = allegiance.player_iid;
    request.operation = AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE;
    request.target_iid = 0x50000004u;
    assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
        AC_SOCIAL_ERROR_NONE);
    allegiance.flags |= AC_ALLEGIANCE_PRESENT;
    allegiance.self.object_id = allegiance.player_iid;
    allegiance.monarch_iid = request.target_iid;
    allegiance.monarch.object_id = request.target_iid;
    allegiance.patron_iid = request.target_iid;
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, request));
    allegiance.patron_iid = 0u;
      request.target_iid = allegiance.monarch_iid;
      assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
          AC_SOCIAL_ERROR_INELIGIBLE);
      allegiance.flags = AC_ALLEGIANCE_SNAPSHOT_VALID |
          AC_ALLEGIANCE_SNAPSHOT_COMPLETE;
      allegiance.self = AcAllegianceMember{};
      allegiance.monarch_iid = 0u;
      allegiance.monarch = AcAllegianceMember{};
      request.target_iid = allegiance.player_iid;
      assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
          AC_SOCIAL_ERROR_INELIGIBLE);

    friends.schema = AC_FRIENDS_SCHEMA;
    friends.byte_size = sizeof(friends);
    friends.flags = AC_FRIENDS_SNAPSHOT_VALID |
        AC_FRIENDS_SNAPSHOT_COMPLETE;
    friends.bridge_epoch = snapshot.bridge_epoch;
    friends.player_epoch = snapshot.player_epoch;
    friends.player_iid = snapshot.player_iid;
    friends.generation_lo = 13u;
    request.expected_generation_lo = friends.generation_lo;
    request.operation = AC_SOCIAL_OPERATION_ADD_FRIEND;
    request.target_iid = 0u;
    std::memcpy(request.name, "+Retwo", 7u);
    assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
        AC_SOCIAL_ERROR_NONE);
    friends.friend_count = 1u;
    friends.entries[0].object_id = 0x50000013u;
    friends.entries[0].flags = AC_FRIEND_ONLINE;
    std::memcpy(friends.entries[0].name, "+rEtWo", 7u);
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, request));
    assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
        AC_SOCIAL_ERROR_INELIGIBLE);

    request.operation = AC_SOCIAL_OPERATION_REMOVE_FRIEND;
    request.target_iid = friends.entries[0].object_id;
    std::memset(request.name, 0, sizeof(request.name));
    assert(AcBridge_SocialRequestError(snapshot, allegiance, friends, request) ==
        AC_SOCIAL_ERROR_NONE);
    friends.friend_count = 0u;
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, request));

    squelch.schema = AC_SQUELCH_SCHEMA;
    squelch.byte_size = sizeof(squelch);
    AcBridge_SquelchSnapshotBegin(&squelch);
    assert((squelch.seq & 1u) != 0u);
    squelch.flags = AC_SQUELCH_SNAPSHOT_VALID |
        AC_SQUELCH_SNAPSHOT_COMPLETE;
    squelch.bridge_epoch = snapshot.bridge_epoch;
    squelch.player_epoch = snapshot.player_epoch;
    squelch.player_iid = snapshot.player_iid;
    squelch.generation_lo = 17u;
    AcBridge_SquelchSnapshotEnd(&squelch);
    assert(squelch.seq != 0u && (squelch.seq & 1u) == 0u);

    request.expected_generation_lo = squelch.generation_lo;
    request.operation = AC_SOCIAL_OPERATION_SQUELCH_CHARACTER;
    request.target_iid = 0u;
    std::memcpy(request.name, "Heavy", 6u);
    assert(AcBridge_SocialRequestError(
        snapshot, allegiance, friends, squelch, request) ==
        AC_SOCIAL_ERROR_NONE);
    squelch.entry_count = 1u;
    std::memcpy(squelch.entries[0].name, "hEaVy", 6u);
    const uint32_t squelch_iids[AC_SQUELCH_MAX_ENTRIES] = {
        0x50000017u
    };
    assert(AcBridge_SquelchCharacterRemovalIid(
        squelch, squelch_iids, "Heavy") == 0x50000017u);
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, squelch, request));
    assert(AcBridge_SocialRequestAlreadySatisfied(
        snapshot, allegiance, friends, squelch, request));

    request.operation = AC_SOCIAL_OPERATION_SQUELCH_ACCOUNT;
    assert(!AcBridge_SocialRequestAlreadySatisfied(
        snapshot, allegiance, friends, squelch, request));
    squelch.entries[0].flags = AC_SQUELCH_ACCOUNT;
    assert(AcBridge_SquelchCharacterRemovalIid(
        squelch, squelch_iids, "Heavy") == 0u);
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, squelch, request));

    request.operation = AC_SOCIAL_OPERATION_REMOVE_SQUELCH;
    assert(AcBridge_SocialRequestError(
        snapshot, allegiance, friends, squelch, request) ==
        AC_SOCIAL_ERROR_NONE);
    squelch.entry_count = 0u;
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, squelch, request));

    // #2414: a fellowship invitation's answer, and when a pending one has ended.
    snapshot.flags = AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_SNAPSHOT_COMPLETE |
        AC_SOCIAL_FELLOWSHIP_INVITE_PENDING;
    snapshot.member_count = 0u;
    snapshot.leader_iid = 0u;
    snapshot.pending_invite_context = 4u;
    std::memset(request.name, 0, sizeof(request.name));
    request.expected_generation_lo = snapshot.generation_lo;
    request.operation = AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE;
    request.target_iid = 0u;
    request.value = 1u;
    request.invite_context = 4u;
    assert(AcBridge_SocialRequestError(
        snapshot, allegiance, friends, squelch, request) ==
        AC_SOCIAL_ERROR_NONE);
    request.invite_context = 3u;
    assert(AcBridge_SocialRequestError(
        snapshot, allegiance, friends, squelch, request) ==
        AC_SOCIAL_ERROR_INELIGIBLE);
    request.invite_context = 4u;
    snapshot.flags |= AC_SOCIAL_FELLOWSHIP_PRESENT;
    assert(AcBridge_SocialRequestError(
        snapshot, allegiance, friends, squelch, request) ==
        AC_SOCIAL_ERROR_INELIGIBLE);
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, squelch, request));
    snapshot.flags = AC_SOCIAL_SNAPSHOT_VALID | AC_SOCIAL_SNAPSHOT_COMPLETE;
    request.value = 0u;
    assert(AcBridge_SocialRequestError(
        snapshot, allegiance, friends, squelch, request) ==
        AC_SOCIAL_ERROR_INELIGIBLE);
    assert(AcBridge_SocialRequestReconciled(
        snapshot, allegiance, friends, squelch, request));

    assert(!AcBridge_FellowshipInvitationEnded(false, 1000u, 1000u));
    assert(!AcBridge_FellowshipInvitationEnded(
        false, 1000u + AC_BRIDGE_FELLOWSHIP_INVITE_EXPIRY_MS - 1u, 1000u));
    assert(AcBridge_FellowshipInvitationEnded(
        false, 1000u + AC_BRIDGE_FELLOWSHIP_INVITE_EXPIRY_MS, 1000u));
    assert(AcBridge_FellowshipInvitationEnded(true, 1000u, 1000u));
    assert(!AcBridge_FellowshipInvitationEnded(false, 999u, 1000u));

    // #2401: report the fellowship panel open once per session while in a fellowship.
    AcFellowshipVitalsRequest vitals{};
    assert(!AcBridge_FellowshipVitalsRequestDue(&vitals, false, 7u, 100u));
    assert(!AcBridge_FellowshipVitalsRequestDue(&vitals, true, 0u, 100u));
    assert(AcBridge_FellowshipVitalsRequestDue(&vitals, true, 7u, 100u));
    AcBridge_FellowshipVitalsRequestSent(&vitals, false, 7u, 100u);
    assert(!AcBridge_FellowshipVitalsRequestDue(
        &vitals, true, 7u, 100u + AC_BRIDGE_FELLOWSHIP_VITALS_RETRY_MS - 1u));
    assert(AcBridge_FellowshipVitalsRequestDue(
        &vitals, true, 7u, 100u + AC_BRIDGE_FELLOWSHIP_VITALS_RETRY_MS));
    AcBridge_FellowshipVitalsRequestSent(&vitals, true, 7u, 5000u);
    assert(!AcBridge_FellowshipVitalsRequestDue(&vitals, true, 7u, 9000u));
    // A new character session sends again; so does leaving and rejoining.
    assert(AcBridge_FellowshipVitalsRequestDue(&vitals, true, 8u, 9000u));
    AcBridge_FellowshipVitalsRequestSent(&vitals, true, 8u, 9000u);
    assert(!AcBridge_FellowshipVitalsRequestDue(&vitals, false, 8u, 9100u));
    assert(AcBridge_FellowshipVitalsRequestDue(&vitals, true, 8u, 9200u));

    // #2455: a refusing WeenieError after the request went ends it; one from before its baseline,
    // or one that does not refuse this operation, does not.
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 4u, 5u, 0x0417u) == 0x0417u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 5u, 5u, 0x0417u) == 0u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 4u, 5u, 0x0036u) == 0u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 4u, 6u, 0x0518u) == 0x0518u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 0xFFFFFFFFu, 0u, 0x041Eu) == 0x041Eu);
    // ACE sends "must be the leader" for openness and dismiss too: it never ends a recruit.
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 4u, 5u, 0x041Du) == 0u);
    // A fellowship refusal never ends a swear, and the reverse.
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE, 4u, 5u, 0x0417u) == 0u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE, 4u, 5u, 0x0412u) == 0x0412u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 4u, 5u, 0x0412u) == 0u);
    // #3339: the other player's answer to an earlier, already-sent request (declined, ignored, timed
    // out) lands after its window; arriving while the next recruit or swear waits, it is not that
    // request's refusal.
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 4u, 5u, 0x04DBu) == 0u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 4u, 5u, 0x04DCu) == 0u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE, 4u, 5u, 0x048Du) == 0u);
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE, 4u, 5u, 0x048Eu) == 0u);
    // Other operations keep their reconcile-or-timeout ending.
    assert(AcBridge_SocialPendingRefusal(
        AC_SOCIAL_OPERATION_DISMISS_FELLOW, 4u, 5u, 0x041Du) == 0u);

    // #3339: a recruit or swear ends as sent after its refusal window, so the other player's answer
    // never holds the mailbox; nothing else ends that way.
    assert(!AcBridge_SocialRequestSent(AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 0u));
    assert(!AcBridge_SocialRequestSent(
        AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE, AC_BRIDGE_SOCIAL_REQUEST_SENT_MS - 1u));
    assert(AcBridge_SocialRequestSent(
        AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE, AC_BRIDGE_SOCIAL_REQUEST_SENT_MS));
    assert(AcBridge_SocialRequestSent(AC_SOCIAL_OPERATION_RECRUIT_FELLOW, 35000u));
    assert(!AcBridge_SocialRequestSent(AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE, 35000u));
    assert(!AcBridge_SocialRequestSent(AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP, 35000u));
      return 0;
}
