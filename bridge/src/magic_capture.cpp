// magic_capture.cpp -- ADR 0035 client-authored learned spells and effects.

#include <windows.h>
#include "client_module.h"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "magic_capture.h"
#include "magic_capture_policy.h"

namespace {
    const uint32_t OBJECT_MAINT_RVA = 0x442ADC;
    const uint32_t MAGIC_SYSTEM_RVA = 0x47144C;
    const uint32_t CLIENT_TIME_RVA = 0x4379A8;

    const uint32_t OBJECT_WEENIE_TABLE = 180;
    const uint32_t HASH_MASK = 0x04;
    const uint32_t HASH_SHIFT = 0x08;
    const uint32_t HASH_BUCKETS = 0x0C;
    const uint32_t HASH_NODE_NEXT = 0x04;
    const uint32_t HASH_NODE_IID = 0x08;
    const uint32_t WEENIE_QUALITIES = 0x14C;
    const uint32_t QUALITIES_SPELLBOOK = 0x6C;
    const uint32_t QUALITIES_ENCHANTS = 0x70;

    const uint32_t SPELLBOOK_BUCKETS = 0x0C;
    const uint32_t SPELLBOOK_TABLE_SIZE = 0x10;
    const uint32_t SPELLBOOK_COUNT = 0x14;
    const uint32_t SPELLBOOK_NODE_NEXT = 0x0C;

    const uint32_t MAGIC_SPELL_TABLE = 0x10;
    const uint32_t SPELL_TABLE_BUCKETS = 0x40;
    const uint32_t SPELL_TABLE_SIZE = 0x44;
    const uint32_t SPELL_NODE_DATA = 0x08;
    const uint32_t SPELL_NODE_NEXT = 0x98;
    const uint32_t SPELL_NAME = 0x04;
    const uint32_t SPELL_DESCRIPTION = 0x08;
    const uint32_t SPELL_SCHOOL = 0x0C;
    const uint32_t SPELL_ICON = 0x10;
    const uint32_t SPELL_CATEGORY = 0x14;
    const uint32_t SPELL_BITFIELD = 0x18;
    const uint32_t SPELL_BASE_MANA = 0x1C;
    const uint32_t SPELL_POWER = 0x2C;
    const uint32_t SPELL_DISPLAY_ORDER = 0x7C;
    const uint32_t SPELL_TARGET_TYPE = 0x80;
    const uint32_t REF_BUFFER_LENGTH = 0x08;
    const uint32_t REF_BUFFER_DATA = 0x14;
    const uint32_t SPELL_LEVEL_RVA = 0x1981D0;
    // v125 (#2334): the scarab level retail's CompositeSpellIcon keys the level bubble on.
    // The same InqSpellFormula + GetPowerLevelOfPowerComponent pair action_bar_capture.cpp
    // calls (re/offsets/action-bar.md "Retail icon composition").
    const uint32_t INQ_SPELL_FORMULA_RVA = 0x197E20;
    const uint32_t FORMULA_POWER_LEVEL_RVA = 0x1BDA10;

    const uint32_t REGISTRY_MULT_LIST = 0x04;
    const uint32_t REGISTRY_ADD_LIST = 0x08;
    const uint32_t LIST_HEAD = 0x04;
    const uint32_t LIST_TAIL = 0x08;
    const uint32_t LIST_COUNT = 0x0C;
    const uint32_t ENCHANT_RAW_ID = 0x04;
    const uint32_t ENCHANT_SPELL_SET = 0x08;
    const uint32_t ENCHANT_CATEGORY = 0x0C;
    const uint32_t ENCHANT_POWER = 0x10;
    const uint32_t ENCHANT_START = 0x18;
    const uint32_t ENCHANT_DURATION = 0x20;
    const uint32_t ENCHANT_SOURCE_IID = 0x28;
    const uint32_t ENCHANT_STAT_TYPE = 0x44;
    const uint32_t ENCHANT_STAT_KEY = 0x48;
    const uint32_t ENCHANT_STAT_VALUE = 0x4C;
    const uint32_t ENCHANT_NODE_NEXT = 0x50;

    const uint32_t MAX_LEARNED_SPELLS = 4096;
    const uint32_t MAX_HASH_BUCKETS = 65536;
    const uint32_t MAX_BUCKET_CHAIN = 4096;
    const DWORD CAPTURE_INTERVAL_MS = 500;
    // ADR 0046 P3-14c: the item-referenced spell set is re-read from the item-detail cache
    // at most this often, so a background appraisal sweep (about one record a second)
    // republishes the catalog at most every two seconds.
    const DWORD ITEM_SPELL_REFRESH_MS = 2000;
    const uint32_t MAX_ITEM_SPELL_IDS = AC_ITEM_DETAIL_MAX * AC_ITEM_DETAIL_MAX_SPELLS;

    AcMagicSnapshot g_scratch{};
    AcMagicSnapshot g_last{};
    AcMagicSpell g_cached_spells[AC_MAGIC_MAX_SPELLS]{};
    uint32_t g_learned_ids[MAX_LEARNED_SPELLS]{};
    uint32_t g_required_ids[AC_MAGIC_MAX_SPELLS]{};
    uint32_t g_cached_learned_ids[MAX_LEARNED_SPELLS]{};
    uint32_t g_cached_required_ids[AC_MAGIC_MAX_SPELLS]{};
    uint32_t g_item_spell_ids[MAX_ITEM_SPELL_IDS]{};
    uint32_t g_optional_ids[AC_MAGIC_MAX_SPELLS]{};
    uint32_t g_cached_optional_ids[AC_MAGIC_MAX_SPELLS]{};
    uint32_t g_item_spell_count = 0;
    DWORD g_last_item_spell_tick = 0;
    bool g_item_spells_read = false;
    uint32_t g_cached_player_iid = 0;
    uint32_t g_cached_learned_count = 0;
    uint32_t g_cached_required_count = 0;
    uint32_t g_cached_optional_count = 0;
    uint32_t g_cached_spell_count = 0;
    uint64_t g_generation = 0;
    DWORD g_last_capture_tick = 0;
    bool g_ever_published = false;

    typedef uint32_t(__thiscall* SpellLevelFn)(void* spell_base);
    typedef void*(__thiscall* InqSpellFormulaFn)(void* spell_base, void* result);
    typedef uint32_t(__thiscall* FormulaPowerLevelFn)(void* formula);

    bool IsReadableRange(uintptr_t address, size_t bytes) {
        if (!address || !bytes || address + bytes < address) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        return address + bytes <= end;
    }

    int CompareU32(const void* left, const void* right) {
        const uint32_t a = *reinterpret_cast<const uint32_t*>(left);
        const uint32_t b = *reinterpret_cast<const uint32_t*>(right);
        return a < b ? -1 : a > b ? 1 : 0;
    }

    int CompareSpellDisplay(const void* left, const void* right) {
        const AcMagicSpell& a = *reinterpret_cast<const AcMagicSpell*>(left);
        const AcMagicSpell& b = *reinterpret_cast<const AcMagicSpell*>(right);
        if (a.display_order != b.display_order)
            return a.display_order < b.display_order ? -1 : 1;
        return a.spell_id < b.spell_id ? -1 : a.spell_id > b.spell_id ? 1 : 0;
    }

    bool ContainsSorted(const uint32_t* values, uint32_t count, uint32_t value) {
        uint32_t low = 0;
        uint32_t high = count;
        while (low < high) {
            const uint32_t middle = low + (high - low) / 2;
            if (values[middle] < value) low = middle + 1;
            else high = middle;
        }
        return low < count && values[low] == value;
    }

    uint32_t UniqueSorted(uint32_t* values, uint32_t count) {
        if (!count) return 0;
        qsort(values, count, sizeof(uint32_t), CompareU32);
        uint32_t write = 1;
        for (uint32_t read = 1; read < count; ++read) {
            if (values[read] != values[write - 1]) values[write++] = values[read];
        }
        return write;
    }

    uintptr_t FindPlayerWeenie(uintptr_t object_maint, uint32_t player_iid) {
        if (!object_maint || !player_iid) return 0;
        const uintptr_t table = object_maint + OBJECT_WEENIE_TABLE;
        if (!IsReadableRange(table, HASH_BUCKETS + sizeof(uintptr_t))) return 0;
        const uint32_t mask = *reinterpret_cast<uint32_t*>(table + HASH_MASK);
        const uint32_t shift = *reinterpret_cast<uint32_t*>(table + HASH_SHIFT) & 31u;
        const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(table + HASH_BUCKETS);
        if (!buckets || !mask || mask >= MAX_HASH_BUCKETS || ((mask + 1u) & mask) != 0u ||
            !IsReadableRange(buckets, static_cast<size_t>(mask + 1u) * sizeof(uintptr_t))) return 0;
        const uint32_t bucket = ((player_iid >> shift) ^ player_iid) & mask;
        uintptr_t node = *reinterpret_cast<uintptr_t*>(buckets + bucket * sizeof(uintptr_t));
        for (uint32_t guard = 0; node && guard < MAX_BUCKET_CHAIN; ++guard) {
            if (!IsReadableRange(node, HASH_NODE_IID + sizeof(uint32_t))) return 0;
            if (*reinterpret_cast<uint32_t*>(node + HASH_NODE_IID) == player_iid) return node;
            node = *reinterpret_cast<uintptr_t*>(node + HASH_NODE_NEXT);
        }
        return 0;
    }

    char NormalizeClientByte(uint8_t value) {
        if (value == 0x91u || value == 0x92u) return '\'';
        if (value == 0x93u || value == 0x94u) return '"';
        if (value == 0x96u || value == 0x97u) return '-';
        return value < 0x80u ? static_cast<char>(value) : '?';
    }

    bool CopyNibbleString(uintptr_t field, char* out, uint32_t capacity, bool* truncated) {
        if (!out || capacity == 0 || !truncated) return false;
        out[0] = 0;
        *truncated = false;
        const uintptr_t buffer = *reinterpret_cast<uintptr_t*>(field);
        if (!buffer) return true;
        if (!IsReadableRange(buffer, REF_BUFFER_DATA)) return false;
        const uint32_t length = *reinterpret_cast<uint32_t*>(buffer + REF_BUFFER_LENGTH);
        if (length > 16384u || (length && !IsReadableRange(buffer + REF_BUFFER_DATA, length)))
            return false;
        uint32_t copied = 0;
        for (uint32_t index = 0; index < length; ++index) {
            const uint8_t raw = *reinterpret_cast<uint8_t*>(buffer + REF_BUFFER_DATA + index);
            const uint8_t decoded = static_cast<uint8_t>((raw >> 4) | (raw << 4));
            if (!decoded) break;
            if (copied + 1u < capacity) out[copied++] = NormalizeClientByte(decoded);
            else *truncated = true;
        }
        out[copied] = 0;
        return true;
    }

    bool GatherLearnedIds(uintptr_t spellbook, uint32_t* out_count) {
        if (!spellbook || !out_count ||
            !IsReadableRange(spellbook, SPELLBOOK_COUNT + sizeof(uint32_t))) return false;
        const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(spellbook + SPELLBOOK_BUCKETS);
        const uint32_t table_size = *reinterpret_cast<uint32_t*>(spellbook + SPELLBOOK_TABLE_SIZE);
        const uint32_t declared = *reinterpret_cast<uint32_t*>(spellbook + SPELLBOOK_COUNT);
        if (!buckets || !table_size || table_size > MAX_HASH_BUCKETS ||
            declared > MAX_LEARNED_SPELLS ||
            !IsReadableRange(buckets, static_cast<size_t>(table_size) * sizeof(uintptr_t))) return false;
        uint32_t count = 0;
        for (uint32_t bucket = 0; bucket < table_size; ++bucket) {
            uintptr_t node = *reinterpret_cast<uintptr_t*>(buckets + bucket * sizeof(uintptr_t));
            uint32_t guard = 0;
            while (node && guard++ < MAX_BUCKET_CHAIN) {
                if (!IsReadableRange(node, SPELLBOOK_NODE_NEXT + sizeof(uintptr_t)) ||
                    count >= MAX_LEARNED_SPELLS) return false;
                const uint32_t spell_id = *reinterpret_cast<uint32_t*>(node);
                if (!spell_id) return false;
                g_learned_ids[count++] = spell_id;
                node = *reinterpret_cast<uintptr_t*>(node + SPELLBOOK_NODE_NEXT);
            }
            if (node) return false;
        }
        if (count != declared) return false;
        qsort(g_learned_ids, count, sizeof(uint32_t), CompareU32);
        for (uint32_t index = 1; index < count; ++index)
            if (g_learned_ids[index] == g_learned_ids[index - 1]) return false;
        *out_count = count;
        return true;
    }

    bool GatherEffectList(uintptr_t list, const double client_time,
                          AcMagicSnapshot* out, uint32_t* required_count) {
        if (!list) return true;
        if (!IsReadableRange(list, LIST_COUNT + sizeof(uint32_t))) return false;
        const uint32_t declared = *reinterpret_cast<uint32_t*>(list + LIST_COUNT);
        uintptr_t node = *reinterpret_cast<uintptr_t*>(list + LIST_HEAD);
        const uintptr_t tail = *reinterpret_cast<uintptr_t*>(list + LIST_TAIL);
        if (declared > AC_MAGIC_MAX_EFFECTS ||
            out->source_effect_count > AC_MAGIC_MAX_EFFECTS - declared ||
            ((declared == 0u) != (node == 0u)) || ((declared == 0u) != (tail == 0u))) return false;
        uintptr_t last = 0;
        for (uint32_t index = 0; index < declared; ++index) {
            if (!node || !IsReadableRange(node, ENCHANT_NODE_NEXT + sizeof(uintptr_t)) ||
                out->effect_count >= AC_MAGIC_MAX_EFFECTS) return false;
            const uint32_t raw_id = *reinterpret_cast<uint32_t*>(node + ENCHANT_RAW_ID);
            const uint32_t spell_id = raw_id & 0xFFFFu;
            const double start = *reinterpret_cast<double*>(node + ENCHANT_START);
            const double duration = *reinterpret_cast<double*>(node + ENCHANT_DURATION);
            const float stat_value = *reinterpret_cast<float*>(node + ENCHANT_STAT_VALUE);
            if (!spell_id || !_finite(start) || !_finite(duration) || !_finite(stat_value) ||
                duration < -1.0 || duration > FLT_MAX) return false;
            AcMagicEffect& effect = out->effects[out->effect_count++];
            effect.raw_enchantment_id = raw_id;
            effect.spell_id = spell_id;
            effect.spell_set_id = *reinterpret_cast<uint32_t*>(node + ENCHANT_SPELL_SET);
            effect.source_iid = *reinterpret_cast<uint32_t*>(node + ENCHANT_SOURCE_IID);
            effect.category = *reinterpret_cast<uint32_t*>(node + ENCHANT_CATEGORY);
            effect.power_level = *reinterpret_cast<int32_t*>(node + ENCHANT_POWER);
            effect.stat_type = *reinterpret_cast<uint32_t*>(node + ENCHANT_STAT_TYPE);
            effect.stat_key = *reinterpret_cast<uint32_t*>(node + ENCHANT_STAT_KEY);
            effect.stat_value = stat_value;
            if (duration == -1.0) {
                effect.flags |= AC_MAGIC_EFFECT_SOURCE_SUSTAINED;
            } else {
                const double raw_remaining = start + duration - client_time;
                if (!_finite(raw_remaining)) return false;
                const double remaining = raw_remaining < 0.0 ? 0.0 :
                    raw_remaining > duration ? duration : raw_remaining;
                effect.duration_seconds = static_cast<float>(duration);
                effect.remaining_seconds = static_cast<float>(remaining);
                effect.flags |= AC_MAGIC_EFFECT_TIMING_VALID;
            }
            if (*required_count >= AC_MAGIC_MAX_SPELLS) return false;
            g_required_ids[(*required_count)++] = spell_id;
            last = node;
            node = *reinterpret_cast<uintptr_t*>(node + ENCHANT_NODE_NEXT);
        }
        out->source_effect_count += declared;
        return !node && last == tail;
    }

    bool ReadSpellMetadata(uintptr_t module_base, uintptr_t data,
                           uint32_t spell_id, bool learned,
                           AcMagicSpell* out) {
        if (!out || !IsReadableRange(data, 0x90)) return false;
        bool name_truncated = false;
        bool description_truncated = false;
        out->spell_id = spell_id;
        if (!CopyNibbleString(data + SPELL_NAME, out->name,
                AC_MAGIC_SPELL_NAME_MAX, &name_truncated) ||
            !CopyNibbleString(data + SPELL_DESCRIPTION, out->description,
                AC_MAGIC_SPELL_DESC_MAX, &description_truncated)) return false;
        out->icon_id = *reinterpret_cast<uint32_t*>(data + SPELL_ICON);
        out->school = *reinterpret_cast<uint32_t*>(data + SPELL_SCHOOL);
        out->category = *reinterpret_cast<uint32_t*>(data + SPELL_CATEGORY);
        out->bitfield = *reinterpret_cast<uint32_t*>(data + SPELL_BITFIELD);
        out->target_type = *reinterpret_cast<uint32_t*>(data + SPELL_TARGET_TYPE);
        out->base_mana = *reinterpret_cast<int32_t*>(data + SPELL_BASE_MANA);
        out->power = *reinterpret_cast<int32_t*>(data + SPELL_POWER);
        out->display_order = *reinterpret_cast<int32_t*>(data + SPELL_DISPLAY_ORDER);
        out->icon_power_level = reinterpret_cast<SpellLevelFn>(
            module_base + SPELL_LEVEL_RVA)(reinterpret_cast<void*>(data));
        if (out->icon_power_level < 1u || out->icon_power_level > 8u) return false;
        // The scarab level is presentation only: an unreadable formula leaves 0 (no bubble)
        // rather than dropping the spell from the snapshot.
        uint32_t formula[9]{};
        out->scarab_level = 0;
        if (reinterpret_cast<InqSpellFormulaFn>(module_base + INQ_SPELL_FORMULA_RVA)(
                reinterpret_cast<void*>(data), formula)) {
            const uint32_t scarab_level = reinterpret_cast<FormulaPowerLevelFn>(
                module_base + FORMULA_POWER_LEVEL_RVA)(formula);
            if (scarab_level <= 10u) out->scarab_level = scarab_level;
        }
        out->flags = AC_MAGIC_SPELL_METADATA_VALID;
        if (learned) out->flags |= AC_MAGIC_SPELL_LEARNED;
        if (name_truncated) out->flags |= AC_MAGIC_SPELL_NAME_TRUNCATED;
        if (description_truncated) out->flags |= AC_MAGIC_SPELL_DESCRIPTION_TRUNCATED;
        return true;
    }

    const AcMagicSpell* FindCapturedSpell(const AcMagicSnapshot* value, uint32_t spell_id) {
        for (uint32_t index = 0; index < value->spell_count; ++index)
            if (value->spells[index].spell_id == spell_id) return &value->spells[index];
        return nullptr;
    }

    bool GatherSpellMetadata(uintptr_t module_base, uintptr_t magic_system,
                             uint32_t player_iid, AcMagicSnapshot* out,
                             uint32_t learned_count, uint32_t required_count) {
        // Item-referenced ids are OPTIONAL: looked up in the same catalog walk, but a
        // missing or unreadable one is skipped, never a failed snapshot.
        const uint32_t optional_count = AcMagic_SelectOptionalSpellIds(
            g_item_spell_ids, g_item_spell_count, g_required_ids, required_count,
            g_optional_ids);
        const bool cache_matches = AcMagic_CatalogCacheMatches(
            player_iid, learned_count, required_count, optional_count,
            g_learned_ids, g_required_ids, g_optional_ids,
            g_cached_player_iid, g_cached_learned_count,
            g_cached_required_count, g_cached_optional_count,
            g_cached_learned_ids, g_cached_required_ids, g_cached_optional_ids);
        if (cache_matches) {
            out->spell_count = g_cached_spell_count;
            memcpy(out->spells, g_cached_spells,
                out->spell_count * sizeof(AcMagicSpell));
        } else {
            if (!magic_system ||
                !IsReadableRange(magic_system, MAGIC_SPELL_TABLE + sizeof(uintptr_t)))
                return false;
            const uintptr_t table = *reinterpret_cast<uintptr_t*>(magic_system + MAGIC_SPELL_TABLE);
            if (!table || !IsReadableRange(table, SPELL_TABLE_SIZE + sizeof(uint32_t))) return false;
            const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(table + SPELL_TABLE_BUCKETS);
            const uint32_t table_size = *reinterpret_cast<uint32_t*>(table + SPELL_TABLE_SIZE);
            if (!buckets || !table_size || table_size > MAX_HASH_BUCKETS ||
                !IsReadableRange(buckets, static_cast<size_t>(table_size) * sizeof(uintptr_t))) return false;
            uint32_t required_found = 0;
            for (uint32_t bucket = 0; bucket < table_size; ++bucket) {
                uintptr_t node = *reinterpret_cast<uintptr_t*>(buckets + bucket * sizeof(uintptr_t));
                uint32_t guard = 0;
                while (node && guard++ < MAX_BUCKET_CHAIN) {
                    if (!IsReadableRange(node, SPELL_NODE_NEXT + sizeof(uintptr_t))) return false;
                    const uint32_t spell_id = *reinterpret_cast<uint32_t*>(node);
                    if (ContainsSorted(g_required_ids, required_count, spell_id)) {
                        if (out->spell_count >= AC_MAGIC_MAX_SPELLS ||
                            !ReadSpellMetadata(module_base, node + SPELL_NODE_DATA, spell_id,
                                ContainsSorted(g_learned_ids, learned_count, spell_id),
                                &out->spells[out->spell_count])) return false;
                        ++out->spell_count;
                        ++required_found;
                    } else if (ContainsSorted(g_optional_ids, optional_count, spell_id) &&
                               out->spell_count < AC_MAGIC_MAX_SPELLS) {
                        // Selection capped optional ids at the room left after the
                        // required ones, so this never takes a required id's slot.
                        AcMagicSpell& spell = out->spells[out->spell_count];
                        if (ReadSpellMetadata(module_base, node + SPELL_NODE_DATA, spell_id,
                                false, &spell)) {
                            ++out->spell_count;
                        } else {
                            memset(&spell, 0, sizeof(spell));
                        }
                    }
                    node = *reinterpret_cast<uintptr_t*>(node + SPELL_NODE_NEXT);
                }
                if (node) return false;
            }
            if (required_found != required_count) return false;
            qsort(out->spells, out->spell_count, sizeof(AcMagicSpell), CompareSpellDisplay);
            memcpy(g_cached_spells, out->spells,
                out->spell_count * sizeof(AcMagicSpell));
            memcpy(g_cached_learned_ids, g_learned_ids,
                learned_count * sizeof(uint32_t));
            memcpy(g_cached_required_ids, g_required_ids,
                required_count * sizeof(uint32_t));
            memcpy(g_cached_optional_ids, g_optional_ids,
                optional_count * sizeof(uint32_t));
            g_cached_player_iid = player_iid;
            g_cached_learned_count = learned_count;
            g_cached_required_count = required_count;
            g_cached_optional_count = optional_count;
            g_cached_spell_count = out->spell_count;
        }

        uint32_t helpful = 0;
        uint32_t harmful = 0;
        for (uint32_t index = 0; index < out->effect_count; ++index) {
            AcMagicEffect& effect = out->effects[index];
            const AcMagicSpell* spell = FindCapturedSpell(out, effect.spell_id);
            if (!spell) return false;
            if ((spell->bitfield & 0x04u) != 0u) {
                effect.flags |= AC_MAGIC_EFFECT_HELPFUL;
                ++helpful;
            } else {
                effect.flags |= AC_MAGIC_EFFECT_HARMFUL;
                ++harmful;
            }
        }
        out->helpful_count = helpful;
        out->harmful_count = harmful;
        return true;
    }

    bool Gather(uintptr_t base, uint32_t player_iid, AcMagicSnapshot* out) {
        __try {
            const uintptr_t object_maint = *reinterpret_cast<uintptr_t*>(base + OBJECT_MAINT_RVA);
            const uintptr_t weenie = FindPlayerWeenie(object_maint, player_iid);
            if (!weenie || !IsReadableRange(weenie, WEENIE_QUALITIES + sizeof(uintptr_t))) return false;
            const uintptr_t qualities = *reinterpret_cast<uintptr_t*>(weenie + WEENIE_QUALITIES);
            if (!qualities || !IsReadableRange(qualities, QUALITIES_ENCHANTS + sizeof(uintptr_t)))
                return false;
            const uintptr_t spellbook = *reinterpret_cast<uintptr_t*>(qualities + QUALITIES_SPELLBOOK);
            uint32_t learned_count = 0;
            // A character that never learned a spell has no spellbook at all: the client keeps
            // CACQualities::_spell_book NULL, as for an item without spells. That is a complete,
            // empty spellbook, not a failed read; a failed snapshot would also leave every item
            // spell unnamed and the spellbook "not arrived" (packaged beta field report).
            if (spellbook && !GatherLearnedIds(spellbook, &learned_count)) return false;
            out->source_spell_count = learned_count;
            uint32_t required_count = learned_count;
            memcpy(g_required_ids, g_learned_ids, learned_count * sizeof(uint32_t));

            const double client_time = *reinterpret_cast<double*>(base + CLIENT_TIME_RVA);
            if (!_finite(client_time)) return false;
            const uintptr_t registry = *reinterpret_cast<uintptr_t*>(qualities + QUALITIES_ENCHANTS);
            if (registry) {
                if (!IsReadableRange(registry, REGISTRY_ADD_LIST + sizeof(uintptr_t))) return false;
                const uintptr_t mult = *reinterpret_cast<uintptr_t*>(registry + REGISTRY_MULT_LIST);
                const uintptr_t add = *reinterpret_cast<uintptr_t*>(registry + REGISTRY_ADD_LIST);
                if (!GatherEffectList(mult, client_time, out, &required_count) ||
                    !GatherEffectList(add, client_time, out, &required_count)) return false;
            }
            required_count = UniqueSorted(g_required_ids, required_count);
            const uintptr_t magic_system = *reinterpret_cast<uintptr_t*>(base + MAGIC_SYSTEM_RVA);
            if (!GatherSpellMetadata(base, magic_system, player_iid, out,
                    learned_count, required_count)) return false;
            out->player_iid = player_iid;
            out->flags = AC_MAGIC_VALID | AC_MAGIC_COMPLETE;
            // #2370: the clock the remaining_seconds above were taken at. Equivalent() ignores it, so
            // a republish only on change still lets a late reader age the effects correctly.
            if (client_time >= 0.0) {
                out->observed_client_ms = AcBridge_ClientClockMs(client_time);
                out->flags |= AC_MAGIC_OBSERVED_TIME_VALID;
            }
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool Equivalent(const AcMagicSnapshot& left, const AcMagicSnapshot& right) {
        if (left.schema != right.schema || left.byte_size != right.byte_size ||
            left.flags != right.flags || left.player_iid != right.player_iid ||
            left.spell_count != right.spell_count ||
            left.source_spell_count != right.source_spell_count ||
            left.effect_count != right.effect_count ||
            left.source_effect_count != right.source_effect_count ||
            left.helpful_count != right.helpful_count ||
            left.harmful_count != right.harmful_count) return false;
        if (memcmp(left.spells, right.spells,
                left.spell_count * sizeof(AcMagicSpell)) != 0) return false;
        for (uint32_t index = 0; index < left.effect_count; ++index) {
            if (AcMagic_EffectChangedForPublish(
                    left.effects[index], right.effects[index])) return false;
        }
        return true;
    }

    void Split64(uint64_t value, uint32_t* low, uint32_t* high) {
        *low = static_cast<uint32_t>(value);
        *high = static_cast<uint32_t>(value >> 32);
    }

    void Publish(AcBridgeShared* shared, AcMagicSnapshot* value, uint64_t observed_frame) {
        if (g_ever_published && Equivalent(*value, g_last)) return;
        ++g_generation;
        if (!g_generation) ++g_generation;
        Split64(g_generation, &value->generation_lo, &value->generation_hi);
        Split64(observed_frame, &value->observed_frame_lo, &value->observed_frame_hi);
        AcMagicSnapshot& destination = shared->magic_extension.snapshot;
        const uint32_t sequence = destination.seq;
        AcBridge_MagicSnapshotBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_MagicSnapshotEnd(&destination);
        g_last = *value;
        g_ever_published = true;
    }
}

void AcBridge_UpdateMagic(
        AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame) {
    if (!shared) return;
    const DWORD now = GetTickCount();
    if (player_iid && g_last_capture_tick && now - g_last_capture_tick < CAPTURE_INTERVAL_MS)
        return;
    g_last_capture_tick = now;
    // The bridge reads its own published item-detail cache: it is written on this thread
    // (AcBridge_PublishItemDetails, same present tick), so no seqlock read is needed.
    if (!g_item_spells_read || now - g_last_item_spell_tick >= ITEM_SPELL_REFRESH_MS) {
        g_item_spell_count = player_iid ? AcMagic_CollectItemSpellIds(
            shared->inventory_extension.details, g_item_spell_ids, MAX_ITEM_SPELL_IDS) : 0u;
        g_last_item_spell_tick = now;
        g_item_spells_read = true;
    }
    memset(&g_scratch, 0, sizeof(g_scratch));
    g_scratch.schema = AC_MAGIC_SCHEMA;
    g_scratch.byte_size = sizeof(AcMagicSnapshot);
    if (player_iid) {
        HMODULE module = AcClientModule();
        if (!module || !Gather(reinterpret_cast<uintptr_t>(module), player_iid, &g_scratch)) {
            memset(&g_scratch, 0, sizeof(g_scratch));
            g_scratch.schema = AC_MAGIC_SCHEMA;
            g_scratch.byte_size = sizeof(AcMagicSnapshot);
        }
    }
    Publish(shared, &g_scratch, observed_frame);
}

bool AcBridge_FindSpellHelpful(uintptr_t module_base, uint32_t spell_id, bool* out_helpful) {
    if (!out_helpful || !module_base || !spell_id) return false;
    __try {
        const uintptr_t magic_system = *reinterpret_cast<uintptr_t*>(module_base + MAGIC_SYSTEM_RVA);
        if (!magic_system || !IsReadableRange(magic_system, MAGIC_SPELL_TABLE + sizeof(uintptr_t)))
            return false;
        const uintptr_t table = *reinterpret_cast<uintptr_t*>(magic_system + MAGIC_SPELL_TABLE);
        if (!table || !IsReadableRange(table, SPELL_TABLE_SIZE + sizeof(uint32_t))) return false;
        const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(table + SPELL_TABLE_BUCKETS);
        const uint32_t table_size = *reinterpret_cast<uint32_t*>(table + SPELL_TABLE_SIZE);
        if (!buckets || !table_size || table_size > MAX_HASH_BUCKETS) return false;
        // The table hashes by id modulo its size (live: every enchantment's spell was found in
        // its bucket, re/tools/frida/buff_split_probe.js).
        uintptr_t node = *reinterpret_cast<uintptr_t*>(
            buckets + (spell_id % table_size) * sizeof(uintptr_t));
        uint32_t guard = 0;
        while (node && guard++ < MAX_BUCKET_CHAIN) {
            if (!IsReadableRange(node, SPELL_NODE_NEXT + sizeof(uintptr_t))) return false;
            if (*reinterpret_cast<uint32_t*>(node) == spell_id) {
                const uint32_t bitfield =
                    *reinterpret_cast<uint32_t*>(node + SPELL_NODE_DATA + SPELL_BITFIELD);
                *out_helpful = (bitfield & 0x04u) != 0u;
                return true;
            }
            node = *reinterpret_cast<uintptr_t*>(node + SPELL_NODE_NEXT);
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

int AcBridge_IsSpellLearned(uintptr_t module_base, uint32_t player_iid, uint32_t spell_id) {
    if (!module_base || !player_iid || !spell_id) return -1;
    __try {
        const uintptr_t object_maint = *reinterpret_cast<uintptr_t*>(module_base + OBJECT_MAINT_RVA);
        const uintptr_t weenie = FindPlayerWeenie(object_maint, player_iid);
        if (!weenie || !IsReadableRange(weenie, WEENIE_QUALITIES + sizeof(uintptr_t))) return -1;
        const uintptr_t qualities = *reinterpret_cast<uintptr_t*>(weenie + WEENIE_QUALITIES);
        if (!qualities || !IsReadableRange(qualities, QUALITIES_SPELLBOOK + sizeof(uintptr_t))) return -1;
        const uintptr_t spellbook = *reinterpret_cast<uintptr_t*>(qualities + QUALITIES_SPELLBOOK);
        // No spellbook object is a character with no spells, which GatherLearnedIds refuses; here
        // it simply means "not learned".
        if (!spellbook) return 0;
        if (!IsReadableRange(spellbook, SPELLBOOK_COUNT + sizeof(uint32_t))) return -1;
        const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(spellbook + SPELLBOOK_BUCKETS);
        const uint32_t table_size = *reinterpret_cast<uint32_t*>(spellbook + SPELLBOOK_TABLE_SIZE);
        if (!buckets || !table_size || table_size > MAX_HASH_BUCKETS ||
            !IsReadableRange(buckets, static_cast<size_t>(table_size) * sizeof(uintptr_t))) return -1;
        // Walk every bucket (the same bounded walk the capture makes) rather than trust a hash.
        for (uint32_t bucket = 0; bucket < table_size; ++bucket) {
            uintptr_t node = *reinterpret_cast<uintptr_t*>(buckets + bucket * sizeof(uintptr_t));
            uint32_t guard = 0;
            while (node && guard++ < MAX_BUCKET_CHAIN) {
                if (!IsReadableRange(node, SPELLBOOK_NODE_NEXT + sizeof(uintptr_t))) return -1;
                if (*reinterpret_cast<uint32_t*>(node) == spell_id) return 1;
                node = *reinterpret_cast<uintptr_t*>(node + SPELLBOOK_NODE_NEXT);
            }
            if (node) return -1;
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
