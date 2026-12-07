#include <cassert>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "magic_capture_policy.h"

int main() {
    static AcMagicSnapshot snapshot{};
    snapshot.schema = AC_MAGIC_SCHEMA;
    snapshot.byte_size = sizeof(snapshot);
    AcBridge_MagicSnapshotBegin(&snapshot);
    assert((snapshot.seq & 1u) != 0u);

    snapshot.flags = AC_MAGIC_VALID | AC_MAGIC_COMPLETE;
    snapshot.player_iid = 0x50000001u;
    snapshot.generation_lo = 1u;
    snapshot.spell_count = 2u;
    snapshot.source_spell_count = 2u;
    snapshot.effect_count = 2u;
    snapshot.source_effect_count = 2u;
    snapshot.helpful_count = 1u;
    snapshot.harmful_count = 1u;

    AcMagicSpell& armor = snapshot.spells[0];
    armor.spell_id = 0x18u;
    armor.icon_power_level = 1u;
    armor.flags = AC_MAGIC_SPELL_METADATA_VALID | AC_MAGIC_SPELL_LEARNED;
    std::memcpy(armor.name, "Armor Self I", 13u);

    AcMagicEffect& timed = snapshot.effects[0];
    timed.raw_enchantment_id = armor.spell_id;
    timed.spell_id = armor.spell_id;
    timed.flags = AC_MAGIC_EFFECT_HELPFUL | AC_MAGIC_EFFECT_TIMING_VALID;
    timed.duration_seconds = 30.0f;
    timed.remaining_seconds = 12.0f;

    AcMagicSpell& vulnerability = snapshot.spells[1];
    vulnerability.spell_id = 0x19u;
    vulnerability.icon_power_level = 1u;
    vulnerability.flags = AC_MAGIC_SPELL_METADATA_VALID | AC_MAGIC_SPELL_LEARNED;
    std::memcpy(vulnerability.name, "Acid Vulnerability Self I", 26u);

    AcMagicEffect& sustained = snapshot.effects[1];
    sustained.raw_enchantment_id = vulnerability.spell_id;
    sustained.spell_id = vulnerability.spell_id;
    sustained.source_iid = 0x80000001u;
    sustained.flags = AC_MAGIC_EFFECT_HARMFUL |
        AC_MAGIC_EFFECT_SOURCE_SUSTAINED;

    AcBridge_MagicSnapshotEnd(&snapshot);
    assert(snapshot.seq != 0u && (snapshot.seq & 1u) == 0u);
    assert((timed.flags & AC_MAGIC_EFFECT_HELPFUL) != 0u);
    assert((timed.flags & AC_MAGIC_EFFECT_HARMFUL) == 0u);
    assert((timed.flags & AC_MAGIC_EFFECT_TIMING_VALID) != 0u);
    assert(timed.remaining_seconds <= timed.duration_seconds);
    assert((sustained.flags & AC_MAGIC_EFFECT_HARMFUL) != 0u);
    assert((sustained.flags & AC_MAGIC_EFFECT_HELPFUL) == 0u);
    assert((sustained.flags & AC_MAGIC_EFFECT_SOURCE_SUSTAINED) != 0u);
    assert(sustained.duration_seconds == 0.0f);
    assert(sustained.remaining_seconds == 0.0f);

    AcMagicEffect previous = timed;
    AcMagicEffect current = previous;
    current.remaining_seconds = previous.remaining_seconds - 0.5f;
    assert(!AcMagic_EffectChangedForPublish(current, previous));
    current.remaining_seconds = previous.remaining_seconds + 1.0f;
    assert(AcMagic_EffectChangedForPublish(current, previous));
    current = previous;
    ++current.raw_enchantment_id;
    assert(AcMagic_EffectChangedForPublish(current, previous));

    // #2370 (v127): the observed-clock stamp ages a snapshot against the frame's current clock,
    // across the 32-bit millisecond wrap; a stamp newer than "now" is age 0, a bad clock no stamp.
    const double cast_time = 305000000.25;
    const uint32_t stamp = AcBridge_ClientClockMs(cast_time);
    assert(AcBridge_ClientClockAgeSeconds(AcBridge_ClientClockMs(cast_time + 60.0), stamp) > 59.99);
    assert(AcBridge_ClientClockAgeSeconds(AcBridge_ClientClockMs(cast_time + 60.0), stamp) < 60.01);
    assert(AcBridge_ClientClockAgeSeconds(5000u, 0xFFFFF000u) > 9.0);
    assert(AcBridge_ClientClockAgeSeconds(stamp, AcBridge_ClientClockMs(cast_time + 0.5)) == 0.0);
    assert(AcBridge_ClientClockMs(-1.0) == 0u);

    const uint32_t learned[] = { 0x18u, 0x19u };
    const uint32_t required[] = { 0x18u, 0x19u, 0x20u };
    const uint32_t optional[] = { 0x5CEu, 0x841u };
    assert(AcMagic_CatalogCacheMatches(
        snapshot.player_iid, 2u, 3u, 2u, learned, required, optional,
        snapshot.player_iid, 2u, 3u, 2u, learned, required, optional));
    const uint32_t changed_learned[] = { 0x18u, 0x20u };
    assert(!AcMagic_CatalogCacheMatches(
        snapshot.player_iid, 2u, 3u, 2u, changed_learned, required, optional,
        snapshot.player_iid, 2u, 3u, 2u, learned, required, optional));
    // A newly appraised item's spell is part of the cache key: the catalog is walked again.
    const uint32_t changed_optional[] = { 0x5CEu, 0x842u };
    assert(!AcMagic_CatalogCacheMatches(
        snapshot.player_iid, 2u, 3u, 2u, learned, required, changed_optional,
        snapshot.player_iid, 2u, 3u, 2u, learned, required, optional));
    assert(!AcMagic_CatalogCacheMatches(
        snapshot.player_iid, 2u, 3u, 1u, learned, required, optional,
        snapshot.player_iid, 2u, 3u, 2u, learned, required, optional));

    // ADR 0046 P3-14c: item-referenced spell ids come from the bridge's own item-detail
    // cache, with the active-enchantment flag masked off, zero dropped, duplicates merged,
    // and a record from an earlier player identity ignored.
    static AcItemDetailSnapshot details{};
    static uint32_t item_ids[AC_ITEM_DETAIL_MAX * AC_ITEM_DETAIL_MAX_SPELLS]{};
    details.player_epoch = 7u;
    details.count = 3u;
    details.records[0].player_epoch = 7u;
    details.records[0].spell_count = 3u;
    details.records[0].spells[0] = 0x841u;
    details.records[0].spells[1] = 0x800005CEu;      // an enchantment on the item
    details.records[0].spells[2] = 0x19u;             // also learned
    details.records[1].player_epoch = 7u;
    details.records[1].spell_count = 2u;
    details.records[1].spells[0] = 0x5CEu;            // the same spell, not active here
    details.records[1].spells[1] = 0u;
    details.records[2].player_epoch = 6u;              // stale identity
    details.records[2].spell_count = 1u;
    details.records[2].spells[0] = 0x999u;
    uint32_t item_count = AcMagic_CollectItemSpellIds(
        details, item_ids, AC_ITEM_DETAIL_MAX * AC_ITEM_DETAIL_MAX_SPELLS);
    assert(item_count == 3u);
    assert(item_ids[0] == 0x19u && item_ids[1] == 0x5CEu && item_ids[2] == 0x841u);

    // Optional ids never duplicate a required one ...
    uint32_t selected[AC_MAGIC_MAX_SPELLS]{};
    uint32_t selected_count = AcMagic_SelectOptionalSpellIds(
        item_ids, item_count, required, 3u, selected);
    assert(selected_count == 2u && selected[0] == 0x5CEu && selected[1] == 0x841u);

    // ... and never take the room the required ids need: with the channel nearly full of
    // learned spells and effects, only what fits is looked up (the rest go unnamed), and
    // with it full none are -- the snapshot itself never fails because of an item.
    static uint32_t crowded[AC_MAGIC_MAX_SPELLS]{};
    for (uint32_t index = 0; index < AC_MAGIC_MAX_SPELLS; ++index) {
        crowded[index] = 0x10000u + index;
    }
    selected_count = AcMagic_SelectOptionalSpellIds(
        item_ids, item_count, crowded, AC_MAGIC_MAX_SPELLS - 1u, selected);
    assert(selected_count == 1u && selected[0] == 0x19u);
    selected_count = AcMagic_SelectOptionalSpellIds(
        item_ids, item_count, crowded, AC_MAGIC_MAX_SPELLS, selected);
    assert(selected_count == 0u);

    // A full cache fills the collection buffer without overrunning it.
    details.count = AC_ITEM_DETAIL_MAX;
    for (uint32_t record = 0; record < AC_ITEM_DETAIL_MAX; ++record) {
        details.records[record].player_epoch = 7u;
        details.records[record].spell_count = AC_ITEM_DETAIL_MAX_SPELLS + 5u;
        for (uint32_t index = 0; index < AC_ITEM_DETAIL_MAX_SPELLS; ++index) {
            details.records[record].spells[index] = 1u + record * AC_ITEM_DETAIL_MAX_SPELLS + index;
        }
    }
    item_count = AcMagic_CollectItemSpellIds(details, item_ids, 100u);
    assert(item_count == 100u);
    item_count = AcMagic_CollectItemSpellIds(
        details, item_ids, AC_ITEM_DETAIL_MAX * AC_ITEM_DETAIL_MAX_SPELLS);
    assert(item_count == AC_ITEM_DETAIL_MAX * AC_ITEM_DETAIL_MAX_SPELLS);
    return 0;
}
