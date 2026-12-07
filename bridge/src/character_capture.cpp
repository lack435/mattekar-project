// character_capture.cpp -- client-authored character state for ADR 0018.
//
// The bridge reads only live qualities and pure client cost helpers. It gathers
// into bridge-owned POD, validates the complete bounded set, and then publishes
// through the character seqlock. No advancement call is made in P0.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>
#include "character_capture.h"
#include "ac_character_augmentation_properties.h"
#include "character_buff_split.h"
#include "character_operation.h"
#include "character_recovery.h"
#include "character_skill_base_policy.h"
#include "MinHook.h"
#include "diag_log.h"

void AcBridge_UpdateCharacter(AcBridgeShared* shared, uint32_t player_iid);

namespace {
    const uint32_t PLAYER_OBJECT_RVA = 0x444D68;
    const uint32_t CPLAYER_SYSTEM_RVA = 0x47119C;
    const uint32_t PLAYER_SYSTEM_IID = 0x1E8;
    const uint32_t PHYSICS_WEENIE = 300;
    const uint32_t WEENIE_IID = 8;
    const uint32_t WEENIE_QUALITIES = 0x14C;
    const uint32_t QUALITIES_BASE = 0x38;
    const uint32_t ATTRIBUTE_CACHE = 0x60;
    const uint32_t QUALITIES_SIZE = 0x90;
    const uint32_t QUALITIES_ENCHANTMENT_REGISTRY = 0x70;

    const uint32_t INQ_INT_RVA = 0x190C20;
    const uint32_t INQ_INT64_RVA = 0x190C70;
    const uint32_t INQ_ATTRIBUTE_RVA = 0x192700;
    const uint32_t INQ_SKILL_RECORD_RVA = 0x192AF0;
    const uint32_t INQ_SKILL_CLASS_RVA = 0x192B70;
    const uint32_t INQ_ATTRIBUTE_2ND_RVA = 0x192D20;
    const uint32_t INQ_SKILL_BASE_RVA = 0x192E60;
    const uint32_t INQ_SKILL_RVA = 0x193380;
    const uint32_t RESOURCE_GET_RVA = 0x015730;
    const uint32_t SKILL_BASE_GET_RVA = 0x09B8B0;
    const uint32_t XP_ATTRIBUTE_RVA = 0x1C9330;
    const uint32_t XP_VITAL_RVA = 0x1C9370;
    const uint32_t XP_SKILL_RVA = 0x1C93B0;
    const uint32_t MAX_SPECIALIZED_SKILL_RVA = 0x1C9550;
    const uint32_t MAX_TRAINED_SKILL_RVA = 0x1C9580;
    const uint32_t MAX_ATTRIBUTE_RVA = 0x1C95B0;
    const uint32_t MAX_VITAL_RVA = 0x1C95E0;

    const uint32_t ATTRIBUTE_LEVEL_FROM_XP = 4;
    const uint32_t ATTRIBUTE_INITIAL_LEVEL = 8;
    const uint32_t ATTRIBUTE_XP_SPENT = 12;
    const uint32_t SECONDARY_CURRENT_LEVEL = 16;

    const uint32_t PROPERTY_TOTAL_XP = 1;
    const uint32_t PROPERTY_AVAILABLE_XP = 2;
    const uint32_t PROPERTY_AVAILABLE_SKILL_CREDITS = 24;
    const uint32_t PROPERTY_LEVEL = 25;
    // v148 (#3311): retail's gmVitaeUI::Update reads the pool from 0x81 and the level from 0x8B,
    // falling back to the level (0x19), and asks VitaeSystem::VitaeCPPoolThreshold (0x5C9FB0) for the
    // pool that returns the next 1% (live-verified 2026-10-20).
    const uint32_t PROPERTY_VITAE_CP_POOL = 0x81;
    const uint32_t PROPERTY_VITAE_LEVEL = 0x8B;
    const uint32_t VITAE_CP_POOL_THRESHOLD_RVA = 0x1C9FB0;
    // CEnchantmentRegistry::_vitae points at the vitae Enchantment; its _smod.val is the multiplier.
    const uint32_t REGISTRY_VITAE = 0x10;
    const uint32_t ENCHANT_STAT_VALUE = 0x4C;

    const uint32_t SKILL_TABLE_RESOURCE_TYPE = 4;
    const uint32_t SKILL_TABLE_RESOURCE_GROUP = 2;
    const uint32_t SKILL_TABLE_RESOURCE_DID = 0x10000004;
    const uint32_t TARGET_SKILL_COUNT = 54;
    const DWORD CHARACTER_RECONCILE_INTERVAL_MS = 250;
    const uint32_t PLAYER_SYSTEM_USE_TIME_RVA = 0x163EB0;

    typedef int (__thiscall* InqIntFn)(
        void* self, uint32_t id, int32_t* out, int32_t raw, int32_t local);
    typedef int (__thiscall* InqInt64Fn)(
        void* self, uint32_t id, uint64_t* out);
    typedef int (__thiscall* InqValueFn)(
        void* self, uint32_t id, uint32_t* out, int32_t raw);
    typedef int (__thiscall* InqSkillRecordFn)(
        void* self, uint32_t id, void* out);
    typedef int (__thiscall* InqSkillClassFn)(
        void* self, uint32_t id, uint32_t* out);
    typedef void* (__cdecl* ResourceGetFn)(
        uint32_t type, uint32_t group, uint32_t did);
    typedef void* (__thiscall* SkillBaseGetFn)(void* self, uint32_t id);
    typedef uint32_t (__cdecl* XpLevelFn)(uint32_t level);
    typedef uint32_t (__cdecl* XpSkillFn)(uint32_t advancement_class, uint32_t level);
    typedef uint32_t (__cdecl* MaxLevelFn)();
    typedef void (__thiscall* ResourceReleaseFn)(void* self);
    typedef uint32_t (__cdecl* VitaeThresholdFn)(float vitae, uint32_t level);

    struct StatDefinition {
        uint32_t id;
        uint32_t cache_offset;
    };

    struct VitalDefinition {
        uint32_t id;
        uint32_t cache_offset;
        uint32_t maximum_property;
        uint32_t current_property;
    };

    const StatDefinition PRIMARY_DEFINITIONS[AC_CHARACTER_PRIMARY_COUNT] = {
        {1, 0x04}, {2, 0x08}, {3, 0x0C},
        {4, 0x10}, {5, 0x14}, {6, 0x18},
    };

    const VitalDefinition VITAL_DEFINITIONS[AC_CHARACTER_VITAL_COUNT] = {
        {1, 0x1C, 1, 2},
        {3, 0x20, 3, 4},
        {5, 0x24, 5, 6},
    };

    AcCharacterSnapshot g_scratch{};
    uint32_t g_primary_levels_from_xp[AC_CHARACTER_PRIMARY_COUNT]{};
    uint32_t g_vital_levels_from_xp[AC_CHARACTER_VITAL_COUNT]{};
    uint32_t g_skill_levels_from_xp[AC_CHARACTER_MAX_SKILLS]{};
    // The player's CACQualities with no enchantment registry, for the skill base (#1999). The
    // client's getters read a copy safely (re/offsets/character-advancement.md "Buff split").
    __declspec(align(8)) uint8_t g_unenchanted_qualities[QUALITIES_SIZE]{};
    AcCharacterSnapshot g_last{};
    // v107 (#1926): each stat's helpful/harmful split, published with the snapshot's generation.
    AcCharacterBuffSplit g_split_scratch{};
    AcCharacterBuffSplit g_split_last{};
    bool g_ever_published = false;
    uint64_t g_generation = 0;
    uint32_t g_player_epoch = 0;
    uint32_t g_last_player_iid = 0;
    uint32_t g_bridge_epoch = 0;
    uintptr_t g_module_base = 0;
    AcBridgeShared* g_shared = nullptr;
    DWORD g_last_reconcile_tick = 0;

    typedef void (__thiscall* PlayerSystemUseTimeFn)(void* self);
    PlayerSystemUseTimeFn g_original_use_time = nullptr;

    uintptr_t ModuleBase() {
        return g_module_base;
    }

    uint32_t NextNonzero(uint32_t value) {
        ++value;
        return value != 0u ? value : 1u;
    }

    void Split64(uint64_t value, uint32_t* lo, uint32_t* hi) {
        *lo = static_cast<uint32_t>(value);
        *hi = static_cast<uint32_t>(value >> 32);
    }

    void ResetSplitScratch(uint32_t player_iid) {
        memset(&g_split_scratch, 0, sizeof(g_split_scratch));
        g_split_scratch.schema = AC_CHARACTER_BUFF_SPLIT_SCHEMA;
        g_split_scratch.player_iid = player_iid;
        g_split_scratch.player_epoch = g_player_epoch;
    }
    bool IsPlayerIid(uint32_t iid) {
        return iid >= 0x50000000u && iid < 0x60000000u;
    }

    bool ReadPlayerSystemIid(uintptr_t base, uint32_t* out) {
        uintptr_t system = base + CPLAYER_SYSTEM_RVA;
        uint32_t iid = *reinterpret_cast<uint32_t*>(system + PLAYER_SYSTEM_IID);
        if (!IsPlayerIid(iid)) {
            system = *reinterpret_cast<uintptr_t*>(system);
            if (system <= 0x10000u) return false;
            iid = *reinterpret_cast<uint32_t*>(system + PLAYER_SYSTEM_IID);
        }
        if (!IsPlayerIid(iid)) return false;
        *out = iid;
        return true;
    }

    void __fastcall HookedPlayerSystemUseTime(void* self, void*) {
        g_original_use_time(self);
        AcBridgeShared* shared = g_shared;
        if (!shared) return;
        const DWORD now = GetTickCount();
        if (now - g_last_reconcile_tick < CHARACTER_RECONCILE_INTERVAL_MS) {
            return;
        }
        g_last_reconcile_tick = now;
        uint32_t player_iid = 0;
        __try {
            player_iid = *reinterpret_cast<uint32_t*>(
                reinterpret_cast<uintptr_t>(self) + PLAYER_SYSTEM_IID);
            if (!IsPlayerIid(player_iid)) player_iid = 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            player_iid = 0;
        }
        AcBridge_UpdateCharacter(shared, player_iid);
        AcBridge_TickCharacterOperations(shared, player_iid);
    }

    bool InqIntValue(InqIntFn inq, void* base_qualities, uint32_t id,
                     int32_t* value) {
        *value = 0;
        return inq(base_qualities, id, value, 0, 0) != 0;
    }

    bool Inq64Value(InqInt64Fn inq, void* base_qualities, uint32_t id,
                    uint64_t* value) {
        *value = 0;
        return inq(base_qualities, id, value) != 0;
    }

    bool InqUnsignedValue(InqValueFn inq, void* qualities, uint32_t id,
                          int32_t raw, uint32_t* value) {
        *value = 0;
        return inq(qualities, id, value, raw) != 0;
    }

    // v148 (#3311): the vitae penalty into the header, as retail's vitae indicator lights it (a vitae
    // enchantment below 1.0) and gmVitaeUI::Update counts it. Without one the vitae words stay 0.
    void GatherVitae(uintptr_t base, uintptr_t qualities, void* base_qualities, InqIntFn inq_int,
                     AcCharacterSnapshotHeader* header) {
        const uintptr_t registry =
            *reinterpret_cast<uintptr_t*>(qualities + QUALITIES_ENCHANTMENT_REGISTRY);
        const uintptr_t enchantment =
            registry ? *reinterpret_cast<uintptr_t*>(registry + REGISTRY_VITAE) : 0;
        if (!enchantment) return;
        const float vitae = *reinterpret_cast<float*>(enchantment + ENCHANT_STAT_VALUE);
        if (!(vitae > 0.0f && vitae < 1.0f)) return;  // also refuses a NaN
        int32_t pool = 0;
        InqIntValue(inq_int, base_qualities, PROPERTY_VITAE_CP_POOL, &pool);
        int32_t level = 0;
        if (!InqIntValue(inq_int, base_qualities, PROPERTY_VITAE_LEVEL, &level)) {
            InqIntValue(inq_int, base_qualities, PROPERTY_LEVEL, &level);
        }
        const VitaeThresholdFn threshold =
            reinterpret_cast<VitaeThresholdFn>(base + VITAE_CP_POOL_THRESHOLD_RVA);
        header->flags |= AC_CHARACTER_SNAPSHOT_VITAE;
        header->vitae = vitae;
        header->vitae_cp_pool = pool > 0 ? static_cast<uint32_t>(pool) : 0u;
        header->vitae_cp_threshold = threshold(vitae, static_cast<uint32_t>(level));
    }

    void ReleaseSkillTable(void* table) {
        if (!table) return;
        __try {
            void** vtable = *reinterpret_cast<void***>(table);
            ResourceReleaseFn release =
                reinterpret_cast<ResourceReleaseFn>(vtable[5]);
            release(table);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            AcBridge_DiagLog("character skill-table release fault");
        }
    }

    uint64_t CostDelta(uint32_t cumulative, uint32_t invested) {
        return cumulative >= invested
            ? static_cast<uint64_t>(cumulative - invested)
            : 0u;
    }

    void FillCostFlags(uint64_t available_xp, uint32_t level_from_xp,
                       uint32_t maximum, uint32_t invested, XpLevelFn cumulative,
                       AcCharacterStatRecord* record) {
        if (level_from_xp >= maximum) {
            record->flags |= AC_CHARACTER_RECORD_CAPPED;
            return;
        }
        const uint32_t ten_target =
            level_from_xp + 10u < maximum ? level_from_xp + 10u : maximum;
        const uint64_t cost1 = CostDelta(cumulative(level_from_xp + 1u), invested);
        const uint64_t cost10 = CostDelta(cumulative(ten_target), invested);
        Split64(cost1, &record->cost_to_raise_1_lo, &record->cost_to_raise_1_hi);
        Split64(cost10, &record->cost_to_raise_10_lo, &record->cost_to_raise_10_hi);
        if (cost1 != 0u && available_xp >= cost1) {
            record->flags |= AC_CHARACTER_RECORD_CAN_RAISE_1;
        }
        if (cost10 != 0u && available_xp >= cost10) {
            record->flags |= AC_CHARACTER_RECORD_CAN_RAISE_10;
        }
    }

    void FillSkillCostFlags(uintptr_t base, uint64_t available_xp,
                            uint32_t advancement_class, uint32_t level_from_xp,
                            uint32_t invested, AcCharacterSkillRecord* record) {
        MaxLevelFn maximum_fn = nullptr;
        if (advancement_class == AC_CHARACTER_CLASS_TRAINED) {
            maximum_fn = reinterpret_cast<MaxLevelFn>(base + MAX_TRAINED_SKILL_RVA);
        } else if (advancement_class == AC_CHARACTER_CLASS_SPECIALIZED) {
            maximum_fn = reinterpret_cast<MaxLevelFn>(base + MAX_SPECIALIZED_SKILL_RVA);
        } else {
            return;
        }
        const uint32_t maximum = maximum_fn();
        if (level_from_xp >= maximum) {
            record->flags |= AC_CHARACTER_RECORD_CAPPED;
            return;
        }
        XpSkillFn cumulative = reinterpret_cast<XpSkillFn>(base + XP_SKILL_RVA);
        const uint32_t ten_target =
            level_from_xp + 10u < maximum ? level_from_xp + 10u : maximum;
        const uint64_t cost1 =
            CostDelta(cumulative(advancement_class, level_from_xp + 1u), invested);
        const uint64_t cost10 =
            CostDelta(cumulative(advancement_class, ten_target), invested);
        Split64(cost1, &record->cost_to_raise_1_lo, &record->cost_to_raise_1_hi);
        Split64(cost10, &record->cost_to_raise_10_lo, &record->cost_to_raise_10_hi);
        if (cost1 != 0u && available_xp >= cost1) {
            record->flags |= AC_CHARACTER_RECORD_CAN_RAISE_1;
        }
        if (cost10 != 0u && available_xp >= cost10) {
            record->flags |= AC_CHARACTER_RECORD_CAN_RAISE_10;
        }
    }

    bool GatherPrimary(uintptr_t base, uintptr_t cache, void* qualities,
                       uint64_t available_xp, uint32_t index) {
        const StatDefinition& definition = PRIMARY_DEFINITIONS[index];
        uintptr_t source =
            *reinterpret_cast<uintptr_t*>(cache + definition.cache_offset);
        if (!source) return false;
        AcCharacterStatRecord& record = g_scratch.primaries[index];
        record.id = definition.id;
        record.kind = AC_CHARACTER_STAT_PRIMARY;
        record.flags = AC_CHARACTER_RECORD_VALID;
        const uint32_t level_from_xp =
            *reinterpret_cast<uint32_t*>(source + ATTRIBUTE_LEVEL_FROM_XP);
        g_primary_levels_from_xp[index] = level_from_xp;
        const uint32_t initial =
            *reinterpret_cast<uint32_t*>(source + ATTRIBUTE_INITIAL_LEVEL);
        const uint32_t invested =
            *reinterpret_cast<uint32_t*>(source + ATTRIBUTE_XP_SPENT);
        InqValueFn inq =
            reinterpret_cast<InqValueFn>(base + INQ_ATTRIBUTE_RVA);
        if (!InqUnsignedValue(inq, qualities, definition.id, 0,
                             &record.effective_value)) {
            return false;
        }
        record.base_value = initial + level_from_xp;
        record.current_value = record.effective_value;
        Split64(invested, &record.invested_xp_lo, &record.invested_xp_hi);
        MaxLevelFn maximum =
            reinterpret_cast<MaxLevelFn>(base + MAX_ATTRIBUTE_RVA);
        XpLevelFn cumulative =
            reinterpret_cast<XpLevelFn>(base + XP_ATTRIBUTE_RVA);
        FillCostFlags(available_xp, level_from_xp, maximum(), invested,
                      cumulative, &record);
        return true;
    }

    bool GatherVital(uintptr_t base, uintptr_t cache, void* qualities,
                     uint64_t available_xp, uint32_t index) {
        const VitalDefinition& definition = VITAL_DEFINITIONS[index];
        uintptr_t source =
            *reinterpret_cast<uintptr_t*>(cache + definition.cache_offset);
        if (!source) return false;
        AcCharacterStatRecord& record = g_scratch.vitals[index];
        record.id = definition.id;
        record.kind = AC_CHARACTER_STAT_VITAL;
        record.flags = AC_CHARACTER_RECORD_VALID;
        const uint32_t level_from_xp =
            *reinterpret_cast<uint32_t*>(source + ATTRIBUTE_LEVEL_FROM_XP);
        g_vital_levels_from_xp[index] = level_from_xp;
        const uint32_t invested =
            *reinterpret_cast<uint32_t*>(source + ATTRIBUTE_XP_SPENT);
        InqValueFn inq =
            reinterpret_cast<InqValueFn>(base + INQ_ATTRIBUTE_2ND_RVA);
        if (!InqUnsignedValue(inq, qualities, definition.maximum_property, 1,
                             &record.base_value) ||
            !InqUnsignedValue(inq, qualities, definition.maximum_property, 0,
                             &record.effective_value)) {
            return false;
        }
        record.current_value =
            *reinterpret_cast<uint32_t*>(source + SECONDARY_CURRENT_LEVEL);
        Split64(invested, &record.invested_xp_lo, &record.invested_xp_hi);
        MaxLevelFn maximum =
            reinterpret_cast<MaxLevelFn>(base + MAX_VITAL_RVA);
        XpLevelFn cumulative =
            reinterpret_cast<XpLevelFn>(base + XP_VITAL_RVA);
        FillCostFlags(available_xp, level_from_xp, maximum(), invested,
                      cumulative, &record);
        return true;
    }

    bool GatherSkill(uintptr_t base, void* qualities, void* unenchanted_qualities,
                     void* skill_table, uint32_t available_credits,
                     uint32_t id, uint32_t index) {
        SkillBaseGetFn get_definition =
            reinterpret_cast<SkillBaseGetFn>(base + SKILL_BASE_GET_RVA);
        void* definition = get_definition(skill_table, id);
        AcCharacterSkillRecord& record = g_scratch.skills[index];
        record.id = id;
        record.flags = AC_CHARACTER_RECORD_VALID;
        if (!definition) {
            record.flags |= AC_CHARACTER_RECORD_UNAVAILABLE;
            record.advancement_class = AC_CHARACTER_CLASS_UNAVAILABLE;
            return true;
        }

        // Native Skill is 32 bytes in the supported build. The final double
        // begins at +0x18; a 28-byte buffer corrupts the caller's stack.
        uint8_t skill_record[32] = {};
        InqSkillRecordFn inq_record =
            reinterpret_cast<InqSkillRecordFn>(base + INQ_SKILL_RECORD_RVA);
        InqSkillClassFn inq_class =
            reinterpret_cast<InqSkillClassFn>(base + INQ_SKILL_CLASS_RVA);
        InqValueFn inq_base =
            reinterpret_cast<InqValueFn>(base + INQ_SKILL_BASE_RVA);
        InqValueFn inq_effective =
            reinterpret_cast<InqValueFn>(base + INQ_SKILL_RVA);
        if (!inq_record(qualities, id, skill_record)) {
            return false;
        }
        if (!inq_class(qualities, id, &record.advancement_class)) {
            return false;
        }
        // The base is InqSkill before the skill's own enchantments, with the governing
        // attributes enchanted (character_skill_base_policy.h): init_level, the level from XP
        // and the augmentation terms all count, so Buffs shows only enchantments.
        uint32_t unenchanted_value = 0u;
        uint32_t formula_enchanted = 0u;
        uint32_t formula_raw = 0u;
        if (!InqUnsignedValue(
                inq_effective, unenchanted_qualities, id, 0,
                &unenchanted_value) ||
            !InqUnsignedValue(
                inq_base, qualities, id, 0, &formula_enchanted) ||
            !InqUnsignedValue(
                inq_base, qualities, id, 1, &formula_raw)) {
            return false;
        }
        if (!InqUnsignedValue(
                inq_effective, qualities, id, 0,
                &record.effective_value)) {
            return false;
        }
        if (record.advancement_class < AC_CHARACTER_CLASS_UNTRAINED ||
            record.advancement_class > AC_CHARACTER_CLASS_SPECIALIZED) {
            return false;
        }

        const uint32_t invested =
            *reinterpret_cast<uint32_t*>(skill_record + 8);
        const uint32_t level_from_xp =
            *reinterpret_cast<uint32_t*>(skill_record + 16);
        if (!AcCharacterSkillBase(unenchanted_value, formula_enchanted,
                                  formula_raw, &record.base_value)) {
            return false;
        }
        g_skill_levels_from_xp[index] = level_from_xp;
        Split64(invested, &record.invested_xp_lo, &record.invested_xp_hi);

        const int32_t train_cost =
            *reinterpret_cast<int32_t*>(
                reinterpret_cast<uintptr_t>(definition) + 0x10);
        if (record.advancement_class == AC_CHARACTER_CLASS_UNTRAINED &&
            train_cost >= 0) {
            record.train_credit_cost = static_cast<uint32_t>(train_cost);
            if (available_credits >= record.train_credit_cost) {
                record.flags |= AC_CHARACTER_RECORD_TRAINABLE;
            }
        }
        return true;
    }

    bool GatherAugmentations(uintptr_t base, void* base_qualities) {
        InqIntFn inq = reinterpret_cast<InqIntFn>(base + INQ_INT_RVA);
        const auto& properties = AcCharacterCatalog::AugmentationProperties;
        for (uint32_t i = 0;
             i < sizeof(properties) / sizeof(properties[0]);
             ++i) {
            int32_t rank = 0;
            if (!InqIntValue(inq, base_qualities, properties[i],
                             &rank) || rank <= 0) {
                continue;
            }
            if (g_scratch.header.augmentation_count >=
                AC_CHARACTER_MAX_AUGMENTATIONS) {
                g_scratch.header.flags |= AC_CHARACTER_SNAPSHOT_OVERFLOW;
                g_scratch.header.invalid_reason = AC_CHARACTER_INVALID_OVERFLOW;
                return false;
            }
            AcCharacterAugmentationRecord& record =
                g_scratch.augmentations[g_scratch.header.augmentation_count++];
            record.catalog_id = AcCharacterCatalog::AugmentationCatalogId(i);
            record.rank = static_cast<uint32_t>(rank);
            record.flags = AC_CHARACTER_AUGMENTATION_PRESENT |
                AC_CHARACTER_AUGMENTATION_VALID;
        }
        return true;
    }

    // Returns 1 complete, 0 deliberate unavailable, or -1 transient fault.
    int GatherCharacter(uint32_t player_iid) {
        ResetSplitScratch(player_iid);
        memset(&g_scratch, 0, sizeof(g_scratch));
        memset(g_primary_levels_from_xp, 0,
               sizeof(g_primary_levels_from_xp));
        memset(g_vital_levels_from_xp, 0,
               sizeof(g_vital_levels_from_xp));
        memset(g_skill_levels_from_xp, 0, sizeof(g_skill_levels_from_xp));
        AcCharacterSnapshotHeader& header = g_scratch.header;
        header.schema = AC_CHARACTER_SNAPSHOT_SCHEMA;
        header.bridge_epoch = g_bridge_epoch;
        header.player_epoch = g_player_epoch;
        header.player_iid = player_iid;

        if (!player_iid) {
            header.invalid_reason = AC_CHARACTER_INVALID_NO_PLAYER;
            return 0;
        }

        void* skill_table = nullptr;
        int result = -1;
        __try {
            const uintptr_t base = ModuleBase();
            if (!base) {
                header.invalid_reason = AC_CHARACTER_INVALID_SOURCE_UNAVAILABLE;
                result = 0;
                __leave;
            }
            uint32_t system_iid = 0;
            if (!ReadPlayerSystemIid(base, &system_iid) ||
                system_iid != player_iid) {
                header.invalid_reason = AC_CHARACTER_INVALID_IDENTITY_CHANGED;
                result = 0;
                __leave;
            }
            uintptr_t physics =
                *reinterpret_cast<uintptr_t*>(base + PLAYER_OBJECT_RVA);
            uintptr_t weenie = physics
                ? *reinterpret_cast<uintptr_t*>(physics + PHYSICS_WEENIE) : 0;
            if (!weenie ||
                *reinterpret_cast<uint32_t*>(weenie + WEENIE_IID) != player_iid) {
                header.invalid_reason = AC_CHARACTER_INVALID_IDENTITY_CHANGED;
                result = 0;
                __leave;
            }
            uintptr_t qualities =
                *reinterpret_cast<uintptr_t*>(weenie + WEENIE_QUALITIES);
            uintptr_t cache = qualities
                ? *reinterpret_cast<uintptr_t*>(qualities + ATTRIBUTE_CACHE) : 0;
            if (!qualities || !cache) {
                header.invalid_reason = AC_CHARACTER_INVALID_SOURCE_UNAVAILABLE;
                result = 0;
                __leave;
            }
            void* base_qualities =
                reinterpret_cast<void*>(qualities + QUALITIES_BASE);
            InqIntFn inq_int =
                reinterpret_cast<InqIntFn>(base + INQ_INT_RVA);
            InqInt64Fn inq_int64 =
                reinterpret_cast<InqInt64Fn>(base + INQ_INT64_RVA);
            uint64_t total_xp = 0;
            uint64_t available_xp = 0;
            int32_t available_credits = 0;
            int32_t level = 0;
            if (!Inq64Value(inq_int64, base_qualities, PROPERTY_TOTAL_XP,
                            &total_xp) ||
                !Inq64Value(inq_int64, base_qualities, PROPERTY_AVAILABLE_XP,
                            &available_xp) ||
                !InqIntValue(inq_int, base_qualities,
                             PROPERTY_AVAILABLE_SKILL_CREDITS,
                             &available_credits) ||
                !InqIntValue(inq_int, base_qualities, PROPERTY_LEVEL, &level) ||
                available_credits < 0 || level < 0) {
                header.invalid_reason = AC_CHARACTER_INVALID_SOURCE_UNAVAILABLE;
                result = 0;
                __leave;
            }
            Split64(total_xp, &header.total_xp_lo, &header.total_xp_hi);
            Split64(available_xp, &header.available_xp_lo,
                    &header.available_xp_hi);
            header.available_skill_credits =
                static_cast<uint32_t>(available_credits);
            header.level = static_cast<uint32_t>(level);

            for (uint32_t i = 0; i < AC_CHARACTER_PRIMARY_COUNT; ++i) {
                if (!GatherPrimary(base, cache, reinterpret_cast<void*>(qualities),
                                   available_xp, i)) {
                    header.invalid_reason = AC_CHARACTER_INVALID_CORE_COUNT;
                    result = 0;
                    __leave;
                }
                ++header.primary_count;
            }
            for (uint32_t i = 0; i < AC_CHARACTER_VITAL_COUNT; ++i) {
                if (!GatherVital(base, cache, reinterpret_cast<void*>(qualities),
                                 available_xp, i)) {
                    header.invalid_reason = AC_CHARACTER_INVALID_CORE_COUNT;
                    result = 0;
                    __leave;
                }
                ++header.vital_count;
            }

            ResourceGetFn resource_get =
                reinterpret_cast<ResourceGetFn>(base + RESOURCE_GET_RVA);
            skill_table = resource_get(SKILL_TABLE_RESOURCE_TYPE,
                                       SKILL_TABLE_RESOURCE_GROUP,
                                       SKILL_TABLE_RESOURCE_DID);
            if (!skill_table) {
                header.invalid_reason = AC_CHARACTER_INVALID_SOURCE_UNAVAILABLE;
                result = 0;
                __leave;
            }
            // A NULL registry is the client's own "no enchantments" state (every
            // CACQualities::Enchant* returns unchanged), so InqSkill on this copy is the skill
            // with no enchantment and no vitae.
            memcpy(g_unenchanted_qualities, reinterpret_cast<const void*>(qualities),
                   QUALITIES_SIZE);
            *reinterpret_cast<uintptr_t*>(
                reinterpret_cast<uintptr_t>(g_unenchanted_qualities) +
                QUALITIES_ENCHANTMENT_REGISTRY) = 0;
            for (uint32_t id = 1; id <= TARGET_SKILL_COUNT; ++id) {
                if (!GatherSkill(base, reinterpret_cast<void*>(qualities),
                                 g_unenchanted_qualities, skill_table,
                                 header.available_skill_credits,
                                 id, id - 1u)) {
                    header.invalid_reason =
                        AC_CHARACTER_INVALID_UNSUPPORTED_CLASS;
                    result = 0;
                    __leave;
                }
                ++header.skill_count;
            }
            // ExperienceSystem acquires the independent experience-table
            // resource internally. Keep the two cache lifetimes non-nested.
            ReleaseSkillTable(skill_table);
            skill_table = nullptr;
            for (uint32_t i = 0; i < header.skill_count; ++i) {
                AcCharacterSkillRecord& record = g_scratch.skills[i];
                const uint64_t invested =
                    static_cast<uint64_t>(record.invested_xp_lo) |
                    (static_cast<uint64_t>(record.invested_xp_hi) << 32);
                FillSkillCostFlags(
                    base, available_xp, record.advancement_class,
                    g_skill_levels_from_xp[i], static_cast<uint32_t>(invested),
                    &record);
            }
            if (!GatherAugmentations(base, base_qualities)) {
                result = 0;
                __leave;
            }

            if (header.primary_count != AC_CHARACTER_PRIMARY_COUNT ||
                header.vital_count != AC_CHARACTER_VITAL_COUNT ||
                header.skill_count != TARGET_SKILL_COUNT) {
                header.invalid_reason = AC_CHARACTER_INVALID_CORE_COUNT;
                result = 0;
                __leave;
            }
            header.flags = AC_CHARACTER_SNAPSHOT_VALID |
                AC_CHARACTER_SNAPSHOT_COMPLETE;
            header.invalid_reason = AC_CHARACTER_INVALID_NONE;
            GatherVitae(base, qualities, base_qualities, inq_int, &header);
            AcBridge_ComputeBuffSplit(base, qualities, g_scratch, &g_split_scratch);
            result = 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            header.flags = AC_CHARACTER_SNAPSHOT_UNSUPPORTED_STATE;
            header.invalid_reason = AC_CHARACTER_INVALID_FAULT;
            result = -1;
        }
        ReleaseSkillTable(skill_table);
        return result;
    }

    // The split's content, without its seqlock, generation or timing (which change every pass).
    bool SplitContentEqual(const AcCharacterBuffSplit& left, const AcCharacterBuffSplit& right) {
        AcCharacterBuffSplit a = left;
        AcCharacterBuffSplit b = right;
        a.seq = b.seq = 0;
        a.generation_lo = b.generation_lo = 0;
        a.generation_hi = b.generation_hi = 0;
        a.sweep_microseconds = b.sweep_microseconds = 0;
        return memcmp(&a, &b, sizeof(a)) == 0;
    }

    void PublishBuffSplit(AcBridgeShared* shared) {
        AcCharacterBuffSplit* destination = &shared->character_buff_split;
        const uint32_t sequence = destination->seq;
        g_split_scratch.generation_lo = g_scratch.header.generation_lo;
        g_split_scratch.generation_hi = g_scratch.header.generation_hi;
        AcBridge_CharacterBuffSplitBegin(destination);
        memcpy(reinterpret_cast<uint8_t*>(destination) + sizeof(uint32_t),
               reinterpret_cast<const uint8_t*>(&g_split_scratch) + sizeof(uint32_t),
               sizeof(g_split_scratch) - sizeof(uint32_t));
        destination->seq = sequence + 1u; // retain odd value established by Begin
        AcBridge_CharacterBuffSplitEnd(destination);
        memcpy(&g_split_last, &g_split_scratch, sizeof(g_split_last));
    }

    void PublishCharacter(AcBridgeShared* shared) {
        AcCharacterSnapshotHeader& header = g_scratch.header;
        header.generation_lo = 0;
        header.generation_hi = 0;
        if (g_ever_published &&
            memcmp(&g_scratch, &g_last, sizeof(g_scratch)) == 0 &&
            SplitContentEqual(g_split_scratch, g_split_last)) {
            return;
        }
        ++g_generation;
        if (!g_generation) ++g_generation;
        Split64(g_generation, &header.generation_lo, &header.generation_hi);

        AcCharacterSnapshot* destination = &shared->character_extension.snapshot;
        const uint32_t sequence = destination->header.seq;
        AcBridge_CharacterSnapshotBegin(destination);
        memcpy(reinterpret_cast<uint8_t*>(destination) + sizeof(uint32_t),
               reinterpret_cast<const uint8_t*>(&g_scratch) + sizeof(uint32_t),
               sizeof(g_scratch) - sizeof(uint32_t));
        destination->header.seq =
            sequence + 1u; // retain odd value established by Begin
        AcBridge_CharacterSnapshotEnd(destination);
        PublishBuffSplit(shared);

        header.generation_lo = 0;
        header.generation_hi = 0;
        memcpy(&g_last, &g_scratch, sizeof(g_last));
        g_ever_published = true;
    }


    void NormalizeInvalidSnapshot(uint32_t player_iid, uint32_t reason,
                                  uint32_t flags) {
        ResetSplitScratch(player_iid);
        memset(&g_scratch, 0, sizeof(g_scratch));
        g_scratch.header.schema = AC_CHARACTER_SNAPSHOT_SCHEMA;
        g_scratch.header.player_iid = player_iid;
        g_scratch.header.bridge_epoch = g_bridge_epoch;
        g_scratch.header.player_epoch = g_player_epoch;
        g_scratch.header.invalid_reason = reason;
        g_scratch.header.flags = flags;
    }

}

void AcBridge_CharacterInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    if (!shared || !input_mutex) return;
    g_shared = shared;
    g_module_base =
        reinterpret_cast<uintptr_t>(AcClientModule());
    g_last_reconcile_tick = 0;
    g_bridge_epoch = shared->inventory_extension.header.bridge_epoch;
    if (!g_bridge_epoch) g_bridge_epoch = 1u;
    g_generation = 0;
    g_player_epoch = 0;
    g_last_player_iid = 0;
    g_ever_published = false;
    memset(&g_last, 0, sizeof(g_last));
    memset(&g_split_last, 0, sizeof(g_split_last));
    AcBridge_ResetBuffSplit();

    DWORD wait = WaitForSingleObject(input_mutex, 2000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        AcBridge_DiagLog("character init could not acquire input mutex");
        return;
    }

    AcCharacterExtension& extension = shared->character_extension;
    const bool retained =
        extension.snapshot.header.schema == AC_CHARACTER_SNAPSHOT_SCHEMA &&
        extension.mailbox.schema == AC_CHARACTER_MAILBOX_SCHEMA &&
        extension.result_control.schema == AC_CHARACTER_RESULT_SCHEMA;
    if (!retained) {
        memset(&extension, 0, sizeof(extension));
        extension.snapshot.header.schema = AC_CHARACTER_SNAPSHOT_SCHEMA;
        extension.mailbox.schema = AC_CHARACTER_MAILBOX_SCHEMA;
        extension.result_control.schema = AC_CHARACTER_RESULT_SCHEMA;
    }
    if (retained) {
        AcCharacterRecoverRetainedTransport(extension, g_bridge_epoch);
    } else {
        extension.mailbox.bridge_epoch = g_bridge_epoch;
        extension.result_control.bridge_epoch = g_bridge_epoch;
    }

    AcBridge_CharacterSnapshotBegin(&extension.snapshot);
    memset(reinterpret_cast<uint8_t*>(&extension.snapshot) + sizeof(uint32_t),
           0, sizeof(extension.snapshot) - sizeof(uint32_t));
    extension.snapshot.header.schema = AC_CHARACTER_SNAPSHOT_SCHEMA;
    extension.snapshot.header.bridge_epoch = g_bridge_epoch;
    extension.snapshot.header.invalid_reason =
        AC_CHARACTER_INVALID_SOURCE_UNAVAILABLE;
    AcBridge_CharacterSnapshotEnd(&extension.snapshot);
    AcCharacterBuffSplit& split = shared->character_buff_split;
    AcBridge_CharacterBuffSplitBegin(&split);
    memset(reinterpret_cast<uint8_t*>(&split) + sizeof(uint32_t), 0,
           sizeof(split) - sizeof(uint32_t));
    split.schema = AC_CHARACTER_BUFF_SPLIT_SCHEMA;
    AcBridge_CharacterBuffSplitEnd(&split);
    ReleaseMutex(input_mutex);
    AcBridge_CharacterOperationsInitialize(shared, input_mutex);
}

bool AcBridge_InstallCharacterCaptureHook() {
    if (!g_module_base || g_original_use_time) {
        return g_module_base != 0;
    }
    void* target = reinterpret_cast<void*>(
        g_module_base + PLAYER_SYSTEM_USE_TIME_RVA);
    if (MH_CreateHook(
            target, &HookedPlayerSystemUseTime,
            reinterpret_cast<LPVOID*>(&g_original_use_time)) != MH_OK) {
        g_original_use_time = nullptr;
        return false;
    }
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_original_use_time = nullptr;
        return false;
    }
    return true;
}

bool AcBridge_RemoveCharacterCaptureHook() {
    AcBridge_CharacterOperationsShutdown();
    g_shared = nullptr;
    if (g_original_use_time && g_module_base) {
        void* target = reinterpret_cast<void*>(
            g_module_base + PLAYER_SYSTEM_USE_TIME_RVA);
        const MH_STATUS removed = MH_RemoveHook(target);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
        g_original_use_time = nullptr;
    }
    g_module_base = 0;
    return true;
}

void AcBridge_UpdateCharacter(AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared) return;
    if (player_iid != g_last_player_iid) {
        g_last_player_iid = player_iid;
        g_player_epoch = NextNonzero(g_player_epoch);
        g_generation = 0;
        g_ever_published = false;
        memset(&g_last, 0, sizeof(g_last));
        memset(&g_split_last, 0, sizeof(g_split_last));
    }
    const int gathered = GatherCharacter(player_iid);
    if (gathered <= 0) {
        const uint32_t reason = g_scratch.header.invalid_reason != 0u
            ? g_scratch.header.invalid_reason
            : AC_CHARACTER_INVALID_SOURCE_UNAVAILABLE;
        const uint32_t flags = gathered < 0
            ? AC_CHARACTER_SNAPSHOT_UNSUPPORTED_STATE : 0u;
        NormalizeInvalidSnapshot(player_iid, reason, flags);
    }
    PublishCharacter(shared);
}

bool AcBridge_QueryCharacterOperationObservation(
        uint32_t player_iid, uint32_t operation, uint32_t target_id,
        AcCharacterOperationObservation* out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));

    const AcCharacterOperationSpec spec =
        AcCharacterOperationDescribe(operation);
    const int gathered = GatherCharacter(player_iid);
    if (gathered <= 0) {
        const uint32_t reason = g_scratch.header.invalid_reason != 0u
            ? g_scratch.header.invalid_reason
            : AC_CHARACTER_INVALID_SOURCE_UNAVAILABLE;
        const uint32_t flags = gathered < 0
            ? AC_CHARACTER_SNAPSHOT_UNSUPPORTED_STATE : 0u;
        NormalizeInvalidSnapshot(player_iid, reason, flags);
    }
    // A request is bound to the last published generation. Publish any live
    // change discovered by this immediate re-query before validation so the
    // old request becomes stale instead of riding an unpublished state change.
    if (g_shared) {
        PublishCharacter(g_shared);
    }
    const AcCharacterSnapshotHeader& header = g_scratch.header;
    out->snapshot_flags = header.flags;
    out->bridge_epoch = header.bridge_epoch;
    out->player_epoch = header.player_epoch;
    out->player_iid = header.player_iid;
    out->generation = g_generation;
    out->available_xp =
        static_cast<uint64_t>(header.available_xp_lo) |
        (static_cast<uint64_t>(header.available_xp_hi) << 32);
    out->available_skill_credits = header.available_skill_credits;
    if (gathered <= 0 || !spec.valid || target_id == 0u) {
        return false;
    }

    uint32_t level_from_xp = 0u;
    uint32_t maximum = 0u;
    if (spec.target_kind == AC_CHARACTER_OPERATION_TARGET_PRIMARY) {
        for (uint32_t i = 0; i < header.primary_count; ++i) {
            const AcCharacterStatRecord& record = g_scratch.primaries[i];
            if (record.id != target_id) continue;
            out->target_found = true;
            out->target_kind = spec.target_kind;
            out->target_id = record.id;
            out->record_flags = record.flags;
            out->base_value = record.base_value;
            out->effective_value = record.effective_value;
            out->advancement_class = 0u;
            out->invested_xp =
                static_cast<uint64_t>(record.invested_xp_lo) |
                (static_cast<uint64_t>(record.invested_xp_hi) << 32);
            level_from_xp = g_primary_levels_from_xp[i];
            MaxLevelFn maximum_fn = reinterpret_cast<MaxLevelFn>(
                ModuleBase() + MAX_ATTRIBUTE_RVA);
            maximum = maximum_fn();
            out->exact_cost = spec.maximum_raise == 1u
                ? static_cast<uint64_t>(record.cost_to_raise_1_lo) |
                    (static_cast<uint64_t>(record.cost_to_raise_1_hi) << 32)
                : static_cast<uint64_t>(record.cost_to_raise_10_lo) |
                    (static_cast<uint64_t>(record.cost_to_raise_10_hi) << 32);
            break;
        }
    } else if (spec.target_kind == AC_CHARACTER_OPERATION_TARGET_VITAL) {
        for (uint32_t i = 0; i < header.vital_count; ++i) {
            const AcCharacterStatRecord& record = g_scratch.vitals[i];
            if (record.id != target_id) continue;
            out->target_found = true;
            out->target_kind = spec.target_kind;
            out->target_id = record.id;
            out->record_flags = record.flags;
            out->base_value = record.base_value;
            out->effective_value = record.effective_value;
            out->advancement_class = 0u;
            out->invested_xp =
                static_cast<uint64_t>(record.invested_xp_lo) |
                (static_cast<uint64_t>(record.invested_xp_hi) << 32);
            level_from_xp = g_vital_levels_from_xp[i];
            MaxLevelFn maximum_fn = reinterpret_cast<MaxLevelFn>(
                ModuleBase() + MAX_VITAL_RVA);
            maximum = maximum_fn();
            out->exact_cost = spec.maximum_raise == 1u
                ? static_cast<uint64_t>(record.cost_to_raise_1_lo) |
                    (static_cast<uint64_t>(record.cost_to_raise_1_hi) << 32)
                : static_cast<uint64_t>(record.cost_to_raise_10_lo) |
                    (static_cast<uint64_t>(record.cost_to_raise_10_hi) << 32);
            break;
        }
    } else if (spec.target_kind == AC_CHARACTER_OPERATION_TARGET_SKILL) {
        for (uint32_t i = 0; i < header.skill_count; ++i) {
            const AcCharacterSkillRecord& record = g_scratch.skills[i];
            if (record.id != target_id) continue;
            out->target_found = true;
            out->target_kind = spec.target_kind;
            out->target_id = record.id;
            out->record_flags = record.flags;
            out->base_value = record.base_value;
            out->effective_value = record.effective_value;
            out->advancement_class = record.advancement_class;
            out->invested_xp =
                static_cast<uint64_t>(record.invested_xp_lo) |
                (static_cast<uint64_t>(record.invested_xp_hi) << 32);
            level_from_xp = g_skill_levels_from_xp[i];
            MaxLevelFn maximum_fn = nullptr;
            if (record.advancement_class == AC_CHARACTER_CLASS_TRAINED) {
                maximum_fn = reinterpret_cast<MaxLevelFn>(
                    ModuleBase() + MAX_TRAINED_SKILL_RVA);
            } else if (record.advancement_class ==
                       AC_CHARACTER_CLASS_SPECIALIZED) {
                maximum_fn = reinterpret_cast<MaxLevelFn>(
                    ModuleBase() + MAX_SPECIALIZED_SKILL_RVA);
            }
            maximum = maximum_fn ? maximum_fn() : level_from_xp;
            if (operation == AC_CHARACTER_OPERATION_TRAIN_SKILL) {
                out->exact_cost = record.train_credit_cost;
                out->expected_after_value = record.base_value;
            } else {
                out->exact_cost = spec.maximum_raise == 1u
                    ? static_cast<uint64_t>(record.cost_to_raise_1_lo) |
                        (static_cast<uint64_t>(record.cost_to_raise_1_hi) << 32)
                    : static_cast<uint64_t>(record.cost_to_raise_10_lo) |
                        (static_cast<uint64_t>(record.cost_to_raise_10_hi) << 32);
            }
            break;
        }
    }

    if (out->target_found && spec.maximum_raise != 0u &&
        level_from_xp < maximum) {
        const uint32_t remaining = maximum - level_from_xp;
        const uint32_t delta =
            remaining < spec.maximum_raise ? remaining : spec.maximum_raise;
        out->expected_after_value = out->base_value + delta;
    }
    return out->target_found;
}
