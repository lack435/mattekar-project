// housing_access_policy.h -- bounded parser for authoritative UpdateHAR packets.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "ac_bridge_protocol.h"

namespace AcHousingAccessPolicy {

struct Reader {
    const uint8_t* data;
    size_t size;
    size_t offset;

    bool U16(uint16_t* value) {
        if (!value || offset + 2u > size) return false;
        memcpy(value, data + offset, 2u);
        offset += 2u;
        return true;
    }
    bool U32(uint32_t* value) {
        if (!value || offset + 4u > size) return false;
        memcpy(value, data + offset, 4u);
        offset += 4u;
        return true;
    }
    bool Skip(size_t count) {
        if (count > size - offset) return false;
        offset += count;
        return true;
    }
};

inline bool CopyString16(Reader* reader, char* output, uint32_t* flags) {
    if (!reader || !output || !flags) return false;
    uint16_t length = 0u;
    if (!reader->U16(&length) || length > reader->size - reader->offset) return false;
    const size_t copy_count = length < AC_HOUSING_GUEST_NAME_MAX
        ? length : AC_HOUSING_GUEST_NAME_MAX - 1u;
    for (size_t i = 0u; i < copy_count; ++i) {
        const uint8_t value = reader->data[reader->offset + i];
        output[i] = value >= 0x20u && value < 0x7Fu ? static_cast<char>(value) : '?';
    }
    output[copy_count] = '\0';
    if (copy_count != length) *flags |= AC_HOUSING_GUEST_NAME_TRUNCATED;
    const size_t padded = (static_cast<size_t>(length) + 2u + 3u) & ~size_t(3u);
    return reader->Skip(padded - 2u);
}

inline bool ParseUpdateHar(const void* packet, uint32_t packet_size,
        AcHousingAccessSnapshot* output) {
    if (!packet || !output || packet_size < 24u) return false;
    AcHousingAccessSnapshot value{};
    value.schema = AC_HOUSING_ACCESS_SCHEMA;
    value.byte_size = sizeof(value);
    Reader reader{reinterpret_cast<const uint8_t*>(packet), packet_size, 0u};
    uint32_t opcode = 0u;
    uint32_t table_header = 0u;
    if (!reader.U32(&opcode) || opcode != 0x0257u ||
            !reader.U32(&value.har_version) || value.har_version != 0x10000002u ||
            !reader.U32(&value.access_bitmask) ||
            !reader.U32(&value.monarch_iid) ||
            !reader.U32(&table_header)) return false;
    const uint32_t known_bits = AC_HOUSING_HAR_OPEN |
        AC_HOUSING_HAR_ALLEGIANCE_GUEST |
        AC_HOUSING_HAR_ALLEGIANCE_STORAGE;
    if ((value.access_bitmask & ~known_bits) != 0u) return false;
    const uint32_t declared_guests = table_header & 0xFFFFu;
    const uint32_t buckets = table_header >> 16u;
    if (buckets == 0u || buckets > 4096u || declared_guests > 4096u) return false;
    value.flags = AC_HOUSING_ACCESS_VALID | AC_HOUSING_ACCESS_COMPLETE;
    if (declared_guests > AC_HOUSING_MAX_GUESTS)
        value.flags |= AC_HOUSING_ACCESS_OVERFLOW;
    for (uint32_t i = 0u; i < declared_guests; ++i) {
        uint32_t iid = 0u;
        uint32_t storage = 0u;
        AcHousingGuest scratch{};
        AcHousingGuest* guest = i < AC_HOUSING_MAX_GUESTS
            ? &value.guests[value.guest_count] : &scratch;
        if (!reader.U32(&iid) || !reader.U32(&storage) ||
                !CopyString16(&reader, guest->name, &guest->flags)) return false;
        if (iid == 0u || guest->name[0] == '\0') return false;
        guest->iid = iid;
        if (storage != 0u) guest->flags |= AC_HOUSING_GUEST_STORAGE;
        if (i < AC_HOUSING_MAX_GUESTS) ++value.guest_count;
    }
    if (!reader.U32(&value.roommate_count) ||
            value.roommate_count > (reader.size - reader.offset) / 4u ||
            !reader.Skip(static_cast<size_t>(value.roommate_count) * 4u)) return false;
    if (reader.offset != reader.size) return false;
    *output = value;
    return true;
}

inline bool BulkMutationReconciled(uint32_t action,
        const AcHousingAccessSnapshot& access) {
    if (action == AC_HOUSING_ACTION_REMOVE_ALL_GUESTS)
        return access.guest_count == 0u;
    if (action != AC_HOUSING_ACTION_REMOVE_ALL_STORAGE)
        return false;
    for (uint32_t i = 0u; i < access.guest_count; ++i) {
        if ((access.guests[i].flags & AC_HOUSING_GUEST_STORAGE) != 0u)
            return false;
    }
    return true;
}

// Which UpdateHAR replies answer the bridge's own RequestFullGuestList queries (the idle
// 60 s poll and the post-action query), so the client's "Guests: ..." dump of those replies
// stays out of Mattekar's chat while a player-typed /house guest list still shows. The server
// answers queries in order, so while the bridge has queries outstanding the next reply is
// the oldest of them. A query unanswered for a whole window (the house went away mid-query)
// is forgotten rather than left to swallow a later player-typed list; if its reply turns up
// after all it shifts the count, so for a while after a drop no reply ordinal is trusted.
struct HarQueryLedger {
    static const uint64_t WINDOW_MS = 10000u;
    static const uint64_t DROP_DISTRUST_MS = 60000u;

    uint32_t outstanding = 0u;
    uint64_t last_query_ms = 0u;
    bool dropped = false;
    uint64_t last_drop_ms = 0u;

    // One bridge query about to be sent; returns how many bridge queries are then
    // outstanding, this one included (its reply is that many bridge replies away).
    uint32_t OnQuerySent(uint64_t now_ms) {
        ExpireIfStale(now_ms);
        ++outstanding;
        last_query_ms = now_ms;
        return outstanding;
    }

    // One UpdateHAR reply arrived: true when it answers a bridge query.
    bool OnReply(uint64_t now_ms) {
        ExpireIfStale(now_ms);
        if (outstanding == 0u) return false;
        --outstanding;
        return true;
    }

    // The client refused to send a query just recorded with OnQuerySent.
    void OnQueryNotSent() {
        if (outstanding != 0u) --outstanding;
    }

    // A reply ordinal computed now can be trusted: no forgotten query's late reply can
    // still shift the count.
    bool OrdinalsTrusted(uint64_t now_ms) const {
        return !dropped || now_ms - last_drop_ms > DROP_DISTRUST_MS;
    }

private:
    void ExpireIfStale(uint64_t now_ms) {
        if (outstanding != 0u && now_ms - last_query_ms > WINDOW_MS) {
            outstanding = 0u;
            dropped = true;
            last_drop_ms = now_ms;
        }
    }
};

enum class AccessMutationVerdict { Pending, Succeeded, Refused };

// An access mutation is followed by the bridge's own guest-list query. ACE handles the
// mutation and the query in order, but an answer in order is not an answer after the
// change: when the house's landblock is not loaded, ACE applies the mutation to a House it
// loads from the database and only queues the save, and it builds each UpdateHAR from a
// fresh database load, so the reply to our query can still show the state before a change
// the game did make (re/offsets/housing.md). A reply that does not show the change is
// therefore not yet a refusal: the bridge asks again, a few times, and refuses only when
// every answer in that short window stays unchanged (a refused change never mutates the
// house: bad name, already a guest, not in an allegiance). A newer HAR that reconciles is
// success whichever reply carried it. Anything less certain -- no target reply yet (an
// idle poll reply already in flight comes first), an ordinal that may have shifted, a
// target reply that did not parse -- stays pending until the caller's deadline.
// Known limit: ACE has no structured signal for most refusals (a bad name is only a chat
// line), so the window is a bound, not proof. A save still queued behind a backlog past
// the whole window (about 4 s) would read as a refusal; the list itself still corrects
// on the next reply that shows the change.
struct AccessMutationFollowUp {
    static const uint32_t MAX_REQUERIES = 3u;

    // The wait before re-query `index` (0-based): 0.5 s, 1 s, 2 s, backing off so a slow
    // save queue gets the most time before the last answer decides.
    static uint64_t RequeryDelayMs(uint32_t index) {
        return 500u << (index < 2u ? index : 2u);
    }

    uint32_t requeries_sent = 0u;
    bool requery_scheduled = false;
    uint64_t requery_due_ms = 0u;

    // The verdict for this tick, from the latest published access state and the reply that
    // answered the bridge's newest post-action query (the target reply). An unchanged
    // target reply with re-queries left schedules one and stays pending.
    AccessMutationVerdict Decide(uint64_t now_ms, bool reconciled_newer_har,
            bool target_trusted, bool target_reply_seen, bool target_reply_parsed,
            bool target_reply_reconciles) {
        if (reconciled_newer_har) return AccessMutationVerdict::Succeeded;
        // The last target reply was already judged; wait for the re-query's answer.
        if (requery_scheduled) return AccessMutationVerdict::Pending;
        if (!(target_trusted && target_reply_seen && target_reply_parsed) ||
                target_reply_reconciles)
            return AccessMutationVerdict::Pending;
        if (requeries_sent >= MAX_REQUERIES) return AccessMutationVerdict::Refused;
        requery_scheduled = true;
        requery_due_ms = now_ms + RequeryDelayMs(requeries_sent);
        return AccessMutationVerdict::Pending;
    }

    // True once when a scheduled re-query is due; the caller then sends it (arming a new
    // target reply). A re-query the client refuses to send leaves no target reply, so the
    // action waits for a reconciling HAR or the deadline rather than being refused.
    bool TakeDueRequery(uint64_t now_ms) {
        if (!requery_scheduled || now_ms < requery_due_ms) return false;
        requery_scheduled = false;
        ++requeries_sent;
        return true;
    }
};

// Retail's /house boot (v113, #2115): BOOT_PLAYER names one player, BOOT_ALL nobody.
inline bool IsBootAction(uint32_t action) {
    return action == AC_HOUSING_ACTION_BOOT_PLAYER || action == AC_HOUSING_ACTION_BOOT_ALL;
}

// The management actions that carry a player name.
inline bool ManagementActionNamed(uint32_t action) {
    return action == AC_HOUSING_ACTION_ADD_GUEST ||
        action == AC_HOUSING_ACTION_REMOVE_GUEST ||
        action == AC_HOUSING_ACTION_SET_GUEST_STORAGE ||
        action == AC_HOUSING_ACTION_BOOT_PLAYER;
}

// A recall or a boot changes nothing the bridge can read back (ACE never touches the guest
// list on a boot, and its outcome is a chat line), so the action finishes on the client's
// acceptance of the request.
inline bool CompletesOnNativeAcceptance(uint32_t action) {
    return action == AC_HOUSING_ACTION_RECALL_HOUSE ||
        action == AC_HOUSING_ACTION_RECALL_MANSION || IsBootAction(action);
}

// The request's name and value fit its action: a named action carries a NUL-terminated
// name of 1..63 bytes whose length matches, any other action an empty name; a toggle's
// value is 0 or 1, and the no-argument actions (bulk removals, abandon, the boots) carry 0.
// The recalls ignore the value. `name` is the mailbox's AC_HOUSING_GUEST_NAME_MAX buffer.
inline bool ManagementRequestShapeValid(uint32_t action, uint32_t name_length,
        const char* name, uint32_t value) {
    if (!name) return false;
    if (ManagementActionNamed(action)) {
        if (name_length == 0u || name_length >= AC_HOUSING_GUEST_NAME_MAX ||
                strnlen(name, AC_HOUSING_GUEST_NAME_MAX) != name_length)
            return false;
    } else if (name_length != 0u || name[0] != '\0') {
        return false;
    }
    const bool recall = action == AC_HOUSING_ACTION_RECALL_HOUSE ||
        action == AC_HOUSING_ACTION_RECALL_MANSION;
    if (!recall && value > 1u) return false;
    const bool no_argument = action == AC_HOUSING_ACTION_REMOVE_ALL_GUESTS ||
        action == AC_HOUSING_ACTION_REMOVE_ALL_STORAGE ||
        action == AC_HOUSING_ACTION_ABANDON || IsBootAction(action);
    return !(no_argument && value != 0u);
}

inline uint32_t HookVisibilityFromCounts(uint32_t empty_count,
        uint32_t visible_empty_count, uint32_t hidden_empty_count) {
    if (empty_count == 0u ||
            visible_empty_count + hidden_empty_count != empty_count)
        return AC_HOUSING_HOOK_VISIBILITY_UNKNOWN;
    if (visible_empty_count == empty_count)
        return AC_HOUSING_HOOK_VISIBILITY_VISIBLE;
    if (hidden_empty_count == empty_count)
        return AC_HOUSING_HOOK_VISIBILITY_HIDDEN;
    return AC_HOUSING_HOOK_VISIBILITY_MIXED;
}

inline bool HookVisibilityReconciled(uint32_t desired_value,
        const AcHousingSnapshot& housing) {
    const uint32_t expected = desired_value != 0u
        ? AC_HOUSING_HOOK_VISIBILITY_VISIBLE
        : AC_HOUSING_HOOK_VISIBILITY_HIDDEN;
    return housing.hook_visibility == expected;
}

} // namespace AcHousingAccessPolicy
