#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ac_bridge_protocol.h"

inline bool AcMagic_EffectChangedForPublish(
        const AcMagicEffect& current, const AcMagicEffect& previous) {
    if (memcmp(&current, &previous,
            offsetof(AcMagicEffect, remaining_seconds)) != 0) return true;
    // Ordinary countdown decay is presentation-only. An increase means the same
    // effect was refreshed in place and establishes a new interpolation basis.
    return current.remaining_seconds > previous.remaining_seconds + 0.05f;
}

// The catalog walk is skipped while the player, learned ids, required ids and the
// item-referenced optional ids all match the last walk.
inline bool AcMagic_CatalogCacheMatches(
        uint32_t player_iid, uint32_t learned_count, uint32_t required_count,
        uint32_t optional_count,
        const uint32_t* learned_ids, const uint32_t* required_ids,
        const uint32_t* optional_ids,
        uint32_t cached_player_iid, uint32_t cached_learned_count,
        uint32_t cached_required_count, uint32_t cached_optional_count,
        const uint32_t* cached_learned_ids, const uint32_t* cached_required_ids,
        const uint32_t* cached_optional_ids) {
    return cached_player_iid == player_iid &&
        cached_learned_count == learned_count &&
        cached_required_count == required_count &&
        cached_optional_count == optional_count &&
        memcmp(cached_learned_ids, learned_ids,
            learned_count * sizeof(uint32_t)) == 0 &&
        memcmp(cached_required_ids, required_ids,
            required_count * sizeof(uint32_t)) == 0 &&
        memcmp(cached_optional_ids, optional_ids,
            optional_count * sizeof(uint32_t)) == 0;
}

// ADR 0046 P3-14c: the spell ids the bridge's own item-detail cache references -- each
// appraised item's spells and the enchantments on it -- so the Magic channel can carry
// their catalog names (ADR 0035: names come from the client spell catalog). Masks the
// active-enchantment flag (0x80000000), drops zero, and writes the sorted unique ids to
// out (at most out_max; the cache holds at most AC_ITEM_DETAIL_MAX * AC_ITEM_DETAIL_MAX_SPELLS).
// Records from another player identity than the snapshot's are skipped.
inline int AcMagic_CompareSpellIdForPolicy(const void* left, const void* right) {
    const uint32_t a = *static_cast<const uint32_t*>(left);
    const uint32_t b = *static_cast<const uint32_t*>(right);
    return a < b ? -1 : a > b ? 1 : 0;
}

inline uint32_t AcMagic_CollectItemSpellIds(
        const AcItemDetailSnapshot& details, uint32_t* out, uint32_t out_max) {
    uint32_t count = 0;
    const uint32_t records = details.count < AC_ITEM_DETAIL_MAX
        ? details.count : AC_ITEM_DETAIL_MAX;
    for (uint32_t record = 0; record < records; ++record) {
        const AcItemDetailRecord& item = details.records[record];
        if (item.player_epoch != details.player_epoch) continue;
        const uint32_t spells = item.spell_count < AC_ITEM_DETAIL_MAX_SPELLS
            ? item.spell_count : AC_ITEM_DETAIL_MAX_SPELLS;
        for (uint32_t index = 0; index < spells && count < out_max; ++index) {
            const uint32_t spell_id = item.spells[index] & 0x7FFFFFFFu;
            if (spell_id) out[count++] = spell_id;
        }
    }
    if (!count) return 0;
    qsort(out, count, sizeof(uint32_t), AcMagic_CompareSpellIdForPolicy);
    uint32_t write = 1;
    for (uint32_t read = 1; read < count; ++read) {
        if (out[read] != out[write - 1]) out[write++] = out[read];
    }
    return write;
}

// The item-referenced ids the catalog lookup may add this capture: those not already
// required (learned spells and active effects, sorted), capped so required + optional never
// exceeds AC_MAGIC_MAX_SPELLS. The Magic channel must never fail because of an item: an id
// past the cap, or one the catalog lacks, simply has no name. Returns the count written to
// out (sorted, since item_ids is).
inline uint32_t AcMagic_SelectOptionalSpellIds(
        const uint32_t* item_ids, uint32_t item_count,
        const uint32_t* required_ids, uint32_t required_count, uint32_t* out) {
    if (required_count >= AC_MAGIC_MAX_SPELLS) return 0;
    const uint32_t capacity = AC_MAGIC_MAX_SPELLS - required_count;
    uint32_t count = 0;
    uint32_t required = 0;
    for (uint32_t index = 0; index < item_count && count < capacity; ++index) {
        const uint32_t spell_id = item_ids[index];
        while (required < required_count && required_ids[required] < spell_id) ++required;
        if (required < required_count && required_ids[required] == spell_id) continue;
        out[count++] = spell_id;
    }
    return count;
}
