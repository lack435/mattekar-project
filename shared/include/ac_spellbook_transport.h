#ifndef AC_SPELLBOOK_TRANSPORT_H
#define AC_SPELLBOOK_TRANSPORT_H

#include <stdint.h>

#define AC_SPELLBOOK_COMPONENT_CAPACITY 256u
#define AC_SPELLBOOK_FILTER_CONTROLS 0x2fffu
#define AC_SPELLBOOK_COMPONENT_MAX_LEVEL 5000

enum AcSpellbookFlags {
    AC_SPELLBOOK_FILTER_VALID = 1u << 0,
    AC_SPELLBOOK_COMPONENTS_VALID = 1u << 1,
};

typedef struct AcSpellbookComponentLevel {
    uint32_t weenie_class;
    int32_t level;
} AcSpellbookComponentLevel;

typedef struct AcSpellbookSnapshot {
    uint32_t seq; // seqlock: odd while the bridge writes
    uint32_t flags;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t filters;
    uint64_t generation; // changes when any published value changes
    uint32_t component_count;
    uint32_t _reserved;
    AcSpellbookComponentLevel components[AC_SPELLBOOK_COMPONENT_CAPACITY];
} AcSpellbookSnapshot;

enum AcSpellbookOperation {
    AC_SPELLBOOK_SET_FILTER = 1,
    AC_SPELLBOOK_REMOVE_SPELL = 2,
    AC_SPELLBOOK_SET_COMPONENT_LEVEL = 3,
    AC_SPELLBOOK_REPAIR_COMPONENT_LEVEL = 4,
};

enum AcSpellbookDispatchResult {
    AC_SPELLBOOK_DISPATCH_NONE = 0,
    AC_SPELLBOOK_DISPATCH_APPLIED = 1, // a local no-op or an accepted send, not a server reply
    AC_SPELLBOOK_DISPATCH_STALE_PLAYER = 2,
    AC_SPELLBOOK_DISPATCH_BAD_REQUEST = 3,
    AC_SPELLBOOK_DISPATCH_FAILED = 4,
};

// One request at a time under the input mutex. The bridge writes result and
// ack_seq only after dispatch. A writer may replace the body once both sequences agree.
typedef struct AcSpellbookRequest {
    uint32_t publish_seq;
    uint32_t ack_seq;
    uint32_t result;
    uint32_t operation;
    uint32_t bridge_epoch;
    uint32_t player_epoch;
    uint32_t player_iid;
    uint32_t id; // filter bit, learned spell ID, or component weenie class
    int32_t value; // requested filter setting, zero, desired level, or observed invalid level
    uint32_t _reserved;
} AcSpellbookRequest;

typedef struct AcSpellbookExtension {
    AcSpellbookSnapshot snapshot;
    AcSpellbookRequest request;
} AcSpellbookExtension;

static inline int AcSpellbook_ValidComponentLevel(int32_t level) {
    return level >= 0 && level <= AC_SPELLBOOK_COMPONENT_MAX_LEVEL;
}

static inline int AcSpellbook_ValidRequest(const AcSpellbookRequest* request) {
    if (!request->id) {
        return 0;
    }
    switch (request->operation) {
    case AC_SPELLBOOK_SET_FILTER:
        return (request->id & ~AC_SPELLBOOK_FILTER_CONTROLS) == 0u &&
            (request->id & (request->id - 1u)) == 0u &&
            (request->value == 0 || request->value == 1);
    case AC_SPELLBOOK_REMOVE_SPELL:
        return request->value == 0;
    case AC_SPELLBOOK_SET_COMPONENT_LEVEL:
        return AcSpellbook_ValidComponentLevel(request->value);
    case AC_SPELLBOOK_REPAIR_COMPONENT_LEVEL:
        return !AcSpellbook_ValidComponentLevel(request->value);
    default:
        return 0;
    }
}

static inline uint32_t AcSpellbook_ApplyFilter(uint32_t filters, uint32_t bit, int32_t enabled) {
    return enabled ? filters | bit : filters & ~bit;
}

#endif // AC_SPELLBOOK_TRANSPORT_H
