#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "housing_access_policy.h"

namespace {

void U16(std::vector<uint8_t>& packet, uint16_t value) {
    packet.push_back(static_cast<uint8_t>(value));
    packet.push_back(static_cast<uint8_t>(value >> 8u));
}

void U32(std::vector<uint8_t>& packet, uint32_t value) {
    for (uint32_t shift = 0u; shift < 32u; shift += 8u)
        packet.push_back(static_cast<uint8_t>(value >> shift));
}

void String16(std::vector<uint8_t>& packet, const std::string& value) {
    U16(packet, static_cast<uint16_t>(value.size()));
    packet.insert(packet.end(), value.begin(), value.end());
    while ((packet.size() & 3u) != 0u) packet.push_back(0u);
}

std::vector<uint8_t> Packet(uint32_t bitmask, uint32_t guests,
        uint32_t buckets = 64u, const std::string& first_name = "Rethree",
        uint32_t roommates = 0u, uint32_t first_iid = 0x50000000u) {
    std::vector<uint8_t> packet;
    U32(packet, 0x0257u);
    U32(packet, 0x10000002u);
    U32(packet, bitmask);
    U32(packet, 0u);
    U32(packet, (buckets << 16u) | guests);
    for (uint32_t index = 0u; index < guests; ++index) {
        U32(packet, index == 0u ? first_iid : 0x50000000u + index);
        U32(packet, index == 0u ? 1u : 0u);
        String16(packet, index == 0u ? first_name : "Guest");
    }
    U32(packet, roommates);
    for (uint32_t index = 0u; index < roommates; ++index)
        U32(packet, 0x50001000u + index);
    return packet;
}

void TestHarQueryLedger() {
    using AcHousingAccessPolicy::HarQueryLedger;
    // A bridge query, then its reply: the reply is the bridge's (quiet).
    HarQueryLedger ledger{};
    assert(ledger.OnQuerySent(1000u) == 1u);
    assert(ledger.OnReply(1200u));
    // Nothing outstanding: a player-typed guest list is not the bridge's.
    assert(!ledger.OnReply(1300u));
    assert(ledger.OrdinalsTrusted(1300u));

    // A query never answered (the house went away) is forgotten after the window, so it
    // cannot swallow a later player-typed list.
    HarQueryLedger expired{};
    expired.OnQuerySent(1000u);
    assert(!expired.OnReply(1000u + HarQueryLedger::WINDOW_MS + 1u));
    assert(expired.outstanding == 0u);
    // ... and a new query after the window does not count the stale one.
    expired.OnQuerySent(50000u);
    const uint64_t drop_ms = 50000u + HarQueryLedger::WINDOW_MS + 1u;
    assert(expired.OnQuerySent(drop_ms) == 1u);
    // A forgotten query's reply could still turn up and shift the count: ordinals are not
    // trusted for a while after the drop, then are again.
    assert(!expired.OrdinalsTrusted(drop_ms));
    assert(!expired.OrdinalsTrusted(drop_ms + HarQueryLedger::DROP_DISTRUST_MS));
    assert(expired.OrdinalsTrusted(drop_ms + HarQueryLedger::DROP_DISTRUST_MS + 1u));

    // Two bridge queries, then a player query: exactly the first two replies are quiet.
    HarQueryLedger two{};
    assert(two.OnQuerySent(1000u) == 1u);
    assert(two.OnQuerySent(1100u) == 2u);
    assert(two.OnReply(1300u));
    assert(two.OnReply(1350u));
    assert(!two.OnReply(1400u));
    assert(two.OrdinalsTrusted(1400u));

    // A query the client refused to send is withdrawn.
    HarQueryLedger refused{};
    refused.OnQuerySent(1000u);
    refused.OnQueryNotSent();
    assert(!refused.OnReply(1100u));
}

void TestAccessMutationVerdict() {
    using AcHousingAccessPolicy::AccessMutationFollowUp;
    using AcHousingAccessPolicy::AccessMutationVerdict;
    const uint64_t delay = AccessMutationFollowUp::RequeryDelayMs(0u);
    // The waits back off: 0.5 s, 1 s, then 2 s.
    assert(AccessMutationFollowUp::RequeryDelayMs(0u) == 500u);
    assert(AccessMutationFollowUp::RequeryDelayMs(1u) == 1000u);
    assert(AccessMutationFollowUp::RequeryDelayMs(2u) == 2000u);
    // Decide arguments after the time: reconciled newer HAR, ordinal trusted, target reply
    // seen, parsed, and whether it shows the requested state.

    // A newer HAR that reconciles is success, whichever reply carried it.
    AccessMutationFollowUp at_once{};
    assert(at_once.Decide(1000u, true, true, false, false, false) ==
        AccessMutationVerdict::Succeeded);

    // A named add ACE applied but answered before its save landed: the first reply is
    // unchanged, so the bridge asks again (never a refusal), and the second reconciles.
    AccessMutationFollowUp late{};
    assert(late.Decide(1000u, false, true, true, true, false) ==
        AccessMutationVerdict::Pending);
    assert(!late.TakeDueRequery(1000u + delay - 1u));
    // The judged reply is not judged again while the re-query waits.
    assert(late.Decide(1000u + delay - 1u, false, true, true, true, false) ==
        AccessMutationVerdict::Pending);
    assert(late.TakeDueRequery(1000u + delay));
    assert(!late.TakeDueRequery(1000u + delay));
    // The re-query's answer has not come yet.
    assert(late.Decide(1000u + delay + 10u, false, true, false, false, false) ==
        AccessMutationVerdict::Pending);
    assert(late.Decide(1000u + delay + 200u, true, true, true, true, true) ==
        AccessMutationVerdict::Succeeded);

    // A bad name never changes the house: every answer in the window stays unchanged, and
    // only the last one refuses, a few seconds in, well before the 15 s deadline.
    AccessMutationFollowUp bad{};
    uint64_t now = 1000u;
    for (uint32_t index = 0u; index < AccessMutationFollowUp::MAX_REQUERIES; ++index) {
        assert(bad.Decide(now, false, true, true, true, false) ==
            AccessMutationVerdict::Pending);
        now += AccessMutationFollowUp::RequeryDelayMs(index);
        assert(!bad.TakeDueRequery(now - 1u));
        assert(bad.TakeDueRequery(now));
        now += 100u;
    }
    assert(bad.Decide(now, false, true, true, true, false) ==
        AccessMutationVerdict::Refused);
    assert(now - 1000u < 5000u);

    // No target reply yet (an unchanged idle-poll reply in flight before ours, or silence)
    // stays pending until the deadline, and schedules nothing.
    AccessMutationFollowUp silent{};
    assert(silent.Decide(1000u, false, true, false, false, false) ==
        AccessMutationVerdict::Pending);
    assert(!silent.TakeDueRequery(1000u + 10u * delay));
    // An ordinal that may have shifted (a forgotten query's late reply) is not trusted.
    assert(silent.Decide(1000u, false, false, true, true, false) ==
        AccessMutationVerdict::Pending);
    // A target reply that did not parse says nothing about the state.
    assert(silent.Decide(1000u, false, true, true, false, false) ==
        AccessMutationVerdict::Pending);
    // The target reply shows the state although no newer generation was published (it was
    // already so): not a refusal; the deadline decides.
    assert(silent.Decide(1000u, false, true, true, true, true) ==
        AccessMutationVerdict::Pending);
    assert(!silent.TakeDueRequery(1000u + 10u * delay));
}

void TestRequeryRepliesAreQuiet() {
    using AcHousingAccessPolicy::HarQueryLedger;
    // The post-action query and its re-query are both bridge queries: both answers are
    // quiet, and a player-typed list afterwards is not.
    HarQueryLedger ledger{};
    assert(ledger.OnQuerySent(1000u) == 1u);
    assert(ledger.OnReply(1100u));
    assert(ledger.OnQuerySent(1850u) == 1u);
    assert(ledger.OnReply(1950u));
    assert(!ledger.OnReply(3000u));
    // A re-query sent while an idle poll is still outstanding answers second.
    HarQueryLedger poll{};
    assert(poll.OnQuerySent(1000u) == 1u);
    assert(poll.OnQuerySent(1200u) == 2u);
    assert(poll.OnReply(1300u));
    assert(poll.OnReply(1400u));
    assert(!poll.OnReply(1500u));
}

void TestBootRequestShape() {
    using AcHousingAccessPolicy::ManagementRequestShapeValid;
    char empty[AC_HOUSING_GUEST_NAME_MAX] = {};
    char name[AC_HOUSING_GUEST_NAME_MAX] = "Rethree";
    // Boot one player: a name and no value.
    assert(ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_PLAYER, 7u, name, 0u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_PLAYER, 0u, empty, 0u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_PLAYER, 6u, name, 0u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_PLAYER, 7u, name, 1u));
    char unterminated[AC_HOUSING_GUEST_NAME_MAX];
    memset(unterminated, 'A', sizeof(unterminated));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_PLAYER,
        AC_HOUSING_GUEST_NAME_MAX, unterminated, 0u));
    // Boot everyone: neither a name nor a value.
    assert(ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_ALL, 0u, empty, 0u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_ALL, 7u, name, 0u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_ALL, 0u, name, 0u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_BOOT_ALL, 0u, empty, 1u));
    // The existing actions keep their rules.
    assert(ManagementRequestShapeValid(AC_HOUSING_ACTION_ADD_GUEST, 7u, name, 0u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_ADD_GUEST, 0u, empty, 0u));
    assert(ManagementRequestShapeValid(AC_HOUSING_ACTION_SET_OPEN, 0u, empty, 1u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_SET_OPEN, 0u, empty, 2u));
    assert(ManagementRequestShapeValid(AC_HOUSING_ACTION_RECALL_HOUSE, 0u, empty, 5u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_ABANDON, 0u, empty, 1u));
    assert(!ManagementRequestShapeValid(AC_HOUSING_ACTION_REMOVE_ALL_GUESTS, 0u, empty, 1u));

    // A boot finishes on native acceptance, like a recall; the access mutations do not.
    assert(AcHousingAccessPolicy::CompletesOnNativeAcceptance(AC_HOUSING_ACTION_BOOT_PLAYER));
    assert(AcHousingAccessPolicy::CompletesOnNativeAcceptance(AC_HOUSING_ACTION_BOOT_ALL));
    assert(AcHousingAccessPolicy::CompletesOnNativeAcceptance(AC_HOUSING_ACTION_RECALL_HOUSE));
    assert(!AcHousingAccessPolicy::CompletesOnNativeAcceptance(AC_HOUSING_ACTION_ADD_GUEST));
    assert(!AcHousingAccessPolicy::CompletesOnNativeAcceptance(
        AC_HOUSING_ACTION_REMOVE_ALL_GUESTS));
}

} // namespace

int main() {
    TestBootRequestShape();
	assert(AcHousingAccessPolicy::HookVisibilityFromCounts(0u, 0u, 0u) ==
		AC_HOUSING_HOOK_VISIBILITY_UNKNOWN);
	assert(AcHousingAccessPolicy::HookVisibilityFromCounts(2u, 2u, 0u) ==
		AC_HOUSING_HOOK_VISIBILITY_VISIBLE);
	assert(AcHousingAccessPolicy::HookVisibilityFromCounts(2u, 0u, 2u) ==
		AC_HOUSING_HOOK_VISIBILITY_HIDDEN);
	assert(AcHousingAccessPolicy::HookVisibilityFromCounts(2u, 1u, 1u) ==
		AC_HOUSING_HOOK_VISIBILITY_MIXED);
	assert(AcHousingAccessPolicy::HookVisibilityFromCounts(2u, 1u, 0u) ==
		AC_HOUSING_HOOK_VISIBILITY_UNKNOWN);
	AcHousingSnapshot housing{};
	housing.hook_visibility = AC_HOUSING_HOOK_VISIBILITY_HIDDEN;
	assert(AcHousingAccessPolicy::HookVisibilityReconciled(0u, housing));
	assert(!AcHousingAccessPolicy::HookVisibilityReconciled(1u, housing));
	housing.hook_visibility = AC_HOUSING_HOOK_VISIBILITY_VISIBLE;
	assert(AcHousingAccessPolicy::HookVisibilityReconciled(1u, housing));
	housing.hook_visibility = AC_HOUSING_HOOK_VISIBILITY_UNKNOWN;
	assert(!AcHousingAccessPolicy::HookVisibilityReconciled(1u, housing));

    AcHousingAccessSnapshot access{};
    const std::vector<uint8_t> empty = Packet(AC_HOUSING_HAR_OPEN, 0u);
    assert(AcHousingAccessPolicy::ParseUpdateHar(
        empty.data(), static_cast<uint32_t>(empty.size()), &access));
    assert(access.schema == AC_HOUSING_ACCESS_SCHEMA);
    assert(access.byte_size == sizeof(access));
    assert(access.har_version == 0x10000002u);
    assert(access.access_bitmask == AC_HOUSING_HAR_OPEN);
    assert(access.guest_count == 0u);
    assert((access.flags & (AC_HOUSING_ACCESS_VALID |
        AC_HOUSING_ACCESS_COMPLETE)) == (AC_HOUSING_ACCESS_VALID |
        AC_HOUSING_ACCESS_COMPLETE));
    assert(AcHousingAccessPolicy::BulkMutationReconciled(
        AC_HOUSING_ACTION_REMOVE_ALL_GUESTS, access));
    assert(AcHousingAccessPolicy::BulkMutationReconciled(
        AC_HOUSING_ACTION_REMOVE_ALL_STORAGE, access));

    const std::vector<uint8_t> one = Packet(
        AC_HOUSING_HAR_OPEN | AC_HOUSING_HAR_ALLEGIANCE_GUEST, 1u);
    assert(AcHousingAccessPolicy::ParseUpdateHar(
        one.data(), static_cast<uint32_t>(one.size()), &access));
    assert(access.guest_count == 1u);
    assert(access.guests[0].iid == 0x50000000u);
    assert(std::string(access.guests[0].name) == "Rethree");
    assert((access.guests[0].flags & AC_HOUSING_GUEST_STORAGE) != 0u);
    assert(!AcHousingAccessPolicy::BulkMutationReconciled(
        AC_HOUSING_ACTION_REMOVE_ALL_GUESTS, access));
    assert(!AcHousingAccessPolicy::BulkMutationReconciled(
        AC_HOUSING_ACTION_REMOVE_ALL_STORAGE, access));
    access.guests[0].flags &= ~AC_HOUSING_GUEST_STORAGE;
    assert(AcHousingAccessPolicy::BulkMutationReconciled(
        AC_HOUSING_ACTION_REMOVE_ALL_STORAGE, access));
    assert(!AcHousingAccessPolicy::BulkMutationReconciled(
        AC_HOUSING_ACTION_SET_OPEN, access));

    const std::vector<uint8_t> long_name = Packet(
        0u, 1u, 64u, std::string(80u, 'L'), 2u);
    assert(AcHousingAccessPolicy::ParseUpdateHar(
        long_name.data(), static_cast<uint32_t>(long_name.size()), &access));
    assert(access.roommate_count == 2u);
    assert(std::string(access.guests[0].name).size() ==
        AC_HOUSING_GUEST_NAME_MAX - 1u);
    assert((access.guests[0].flags & AC_HOUSING_GUEST_NAME_TRUNCATED) != 0u);

    std::string non_printable = "A B";
    non_printable[1] = '\x01';
    const std::vector<uint8_t> sanitized = Packet(
        0u, 1u, 64u, non_printable);
    assert(AcHousingAccessPolicy::ParseUpdateHar(
        sanitized.data(), static_cast<uint32_t>(sanitized.size()), &access));
    assert(std::string(access.guests[0].name) == "A?B");

    const std::vector<uint8_t> overflow = Packet(0u, AC_HOUSING_MAX_GUESTS + 1u);
    assert(AcHousingAccessPolicy::ParseUpdateHar(
        overflow.data(), static_cast<uint32_t>(overflow.size()), &access));
    assert(access.guest_count == AC_HOUSING_MAX_GUESTS);
    assert((access.flags & AC_HOUSING_ACCESS_OVERFLOW) != 0u);

    std::vector<uint8_t> truncated = one;
    truncated.pop_back();
    assert(!AcHousingAccessPolicy::ParseUpdateHar(
        truncated.data(), static_cast<uint32_t>(truncated.size()), &access));
    std::vector<uint8_t> trailing = one;
    trailing.push_back(0u);
    assert(!AcHousingAccessPolicy::ParseUpdateHar(
        trailing.data(), static_cast<uint32_t>(trailing.size()), &access));
    std::vector<uint8_t> wrong_version = empty;
    wrong_version[4] = 1u;
    assert(!AcHousingAccessPolicy::ParseUpdateHar(
        wrong_version.data(), static_cast<uint32_t>(wrong_version.size()), &access));
    const std::vector<uint8_t> zero_buckets = Packet(0u, 0u, 0u);
    assert(!AcHousingAccessPolicy::ParseUpdateHar(
        zero_buckets.data(), static_cast<uint32_t>(zero_buckets.size()), &access));
    const std::vector<uint8_t> unknown_bits = Packet(0x80000000u, 0u);
    assert(!AcHousingAccessPolicy::ParseUpdateHar(
        unknown_bits.data(), static_cast<uint32_t>(unknown_bits.size()), &access));
    const std::vector<uint8_t> zero_iid = Packet(0u, 1u, 64u, "Guest", 0u, 0u);
    assert(!AcHousingAccessPolicy::ParseUpdateHar(
        zero_iid.data(), static_cast<uint32_t>(zero_iid.size()), &access));
    const std::vector<uint8_t> empty_name = Packet(0u, 1u, 64u, "");
    assert(!AcHousingAccessPolicy::ParseUpdateHar(
        empty_name.data(), static_cast<uint32_t>(empty_name.size()), &access));

    TestHarQueryLedger();
    TestAccessMutationVerdict();
    TestRequeryRepliesAreQuiet();
    return 0;
}
