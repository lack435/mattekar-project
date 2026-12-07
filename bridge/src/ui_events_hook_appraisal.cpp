// ui_events_hook_appraisal.cpp -- the SetAppraiseInfo decoders (ADR 0013 v29, ADR 0017
// P9b1): the AppraisalProfile layout and the creature/weapon/armor appraisal and item
// detail fills. Split from ui_events_hook.cpp, whose SetAppraiseInfo hook calls them.

#include <windows.h>
#include "client_module.h"
#include <float.h>
#include <stdint.h>
#include <string.h>
#include "combat_text_wire.h"
#include "creature_appraisal_policy.h"
#include "item_detail_extras.h"
#include "object_walk.h"
#include "ui_events_hook_internal.h"

namespace UiEventsHookPrivate {
    const uint32_t APPRAISAL_INQ_INT_RVA   = 0x1B48E0;
    // Declared here, beside the RVAs they resolve, so both the appraisal fill and the
    // P9b1 detail fill can use them regardless of definition order.
    typedef int(__thiscall* AppraisalInqIntFn)(void* self, uint32_t stype, int32_t* out);
    typedef int(__thiscall* AppraisalInqFloatFn)(void* self, uint32_t stype, double* out);
    const uint32_t APPRAISAL_INQ_FLOAT_RVA = 0x1B4970;
    // v107 (#1915): AppraisalProfile::InqBool @ 0x5B4940 (the int hash's shape, a 4-byte out)
    // and InqInt64 @ 0x5B4910 (an 8-byte out); both `ret 8` like InqInt / InqFloat.
    typedef int(__thiscall* AppraisalInqBoolFn)(void* self, uint32_t stype, int32_t* out);
    typedef int(__thiscall* AppraisalInqInt64Fn)(void* self, uint32_t stype, int64_t* out);
    const uint32_t APPRAISAL_INQ_BOOL_RVA = 0x1B4940;
    const uint32_t APPRAISAL_INQ_INT64_RVA = 0x1B4910;
    // ExperienceSystem::ItemTotalXPToLevel @ 0x5C9190: a pure cdecl (the caller in
    // ItemExamineUI::ShowItemLevelInfo pushes six dwords and cleans them with `add esp, 0x18`).
    typedef int32_t(__cdecl* ItemTotalXpToLevelFn)(
        uint64_t total_xp, uint64_t base_xp, int32_t max_level, int32_t xp_style);
    const uint32_t ITEM_TOTAL_XP_TO_LEVEL_RVA = 0x1C9190;
    // AppraisalProfile::InqString @ 0x5B4A00 (image base 0x400000 -> RVA 0x1B4A00), the
    // sibling of InqInt/InqFloat. Fills a PStringBase<char> out-param (a single m_buffer
    // pointer) with a refcounted copy from the profile's string table and returns 1.
    // See re/offsets/item-detail-appraisal.md.
    typedef int(__thiscall* AppraisalInqStringFn)(void* self, uint32_t stype, void* outPStr);
    const uint32_t APPRAISAL_INQ_STRING_RVA = 0x1B4A00;
    // PSRefBuffer<char> layout (verified against the PDB struct database): m_cRef at +0x04,
    // m_len at +0x08, inline chars (m_data) at +0x14 (== PSTR_INLINE).
    const uint32_t PSB_REFCOUNT = 0x04, PSB_LEN = 0x08;
    // STypeString for the inscription BODY. gmExaminationUI::SetInscription reads id 7
    // into m_itemInscriptionText (the body) and id 8 into the signature line -- id 8 is
    // the scribe NAME, not the text (confirmed live: id 8 returned the ScribeName). The
    // long-text body the channel carries is id 7.
    const uint32_t PROP_STR_INSCRIPTION = 7;

    // AppraisalProfile layout, live-verified 2026-07-12 across player, weapon, and armor
    // examines (re/offsets/ui-semantic-events.md). All offsets are x86 client-side only;
    // the copied AcUiAppraisal protocol record is pointer-free and cross-ABI stable.
    const uint32_t AP_SUCCESS = 0x04;
    const uint32_t AP_CREATURE = 0x08;
    const uint32_t AP_WEAPON = 0x10;
    const uint32_t AP_ARMOR = 0x14;
    const uint32_t CP_HEALTH = 0x1C, CP_STAMINA = 0x20, CP_MANA = 0x24;
    const uint32_t CP_MAX_HEALTH = 0x28, CP_MAX_STAMINA = 0x2C, CP_MAX_MANA = 0x30;
    const uint32_t WP_DAMAGE_TYPE = 0x04, WP_SKILL = 0x08, WP_TIME = 0x0C;
    const uint32_t WP_DAMAGE = 0x10, WP_VARIANCE = 0x18, WP_DAMAGE_MOD = 0x20;
    const uint32_t WP_OFFENSE = 0x38;

    // Assessment property ids (ACE PropertyInt/PropertyFloat, matched by the live Inq helpers).
    const uint32_t PROP_ENCUMBRANCE = 5, PROP_VALUE = 19, PROP_ARMOR_LEVEL = 28;
    const uint32_t PROP_LEVEL = 25;
    const uint32_t PROP_WORKMANSHIP = 105, PROP_WEAPON_DEFENSE = 29;

    // ADR 0017 P9b1 property ordinals, live-proven against the client's own appraisal
    // state; see re/offsets/item-detail-appraisal.md. Guessing an ordinal returns a
    // believable integer from a DIFFERENT property with nothing downstream able to
    // detect it, so an unproven one is simply not read: its slot stays absent.
    const uint32_t PROP_SPELLCRAFT = 106, PROP_CUR_MANA = 107, PROP_MAX_MANA = 108;
    const uint32_t PROP_ITEM_DIFFICULTY = 109, PROP_SKILL_LEVEL_LIMIT = 115;
    const uint32_t PROP_MATERIAL_TYPE = 131;
    const uint32_t PROP_WIELD_REQUIREMENTS = 158, PROP_WIELD_SKILL_TYPE = 159;
    const uint32_t PROP_WIELD_DIFFICULTY = 160;
    // ADR 0040: controlled same-IID mutation proved absent -> 1 after one tinker.
    const uint32_t PROP_TINKER_COUNT = 171;
    const uint32_t PROP_GEM_COUNT = 177, PROP_GEM_TYPE = 178;
    // ADR 0046 P3-14c: the skill the client panel names in "Activation requires <skill>: N"
    // (N is slot 7, ItemSkillLevelLimit); see re/offsets/item-examine-panel.md.
    const uint32_t PROP_APPRAISAL_ITEM_SKILL = 176;
    // v107 (#1915): the callees of ItemExamineUI::SetAppraiseInfo that read these
    // (re/offsets/item-examine-panel.md section 5).
    const uint32_t PROP_EQUIPMENT_SET = 265, PROP_ITEM_MANA_COST = 117;
    const uint32_t PROP_FLOAT_MANA_RATE = 5;
    const uint32_t PROP_RARE_ID = 17, PROP_BOOL_RARE_TIMER = 108;
    const uint32_t PROP_BOOL_SELLABLE = 69, PROP_BOOL_RETAINED = 91;
    const uint32_t PROP_BOOL_IVORYABLE = 99, PROP_BOOL_DYEABLE = 100;
    const uint32_t PROP_RESIST_MAGIC = 36, PROP_ATTUNED = 114, PROP_BONDED = 33;
    const uint32_t PROP_IMBUED_EFFECTS[] = { 179, 303, 304, 305, 306 };
    const uint32_t PROP_WIELD_REQUIREMENTS_2 = 270; // then skill type 271, difficulty 272, ... 278
    const uint32_t PROP_FLOAT_MISSILE_DEFENSE = 149, PROP_FLOAT_MAGIC_DEFENSE = 150;
    const uint32_t PROP_FLOAT_MANA_CONVERSION = 144, PROP_FLOAT_ELEMENTAL_DAMAGE = 152;
    const uint32_t PROP_DAMAGE_TYPE = 45;
    const uint32_t PROP_INT64_ITEM_TOTAL_XP = 4, PROP_INT64_ITEM_BASE_XP = 5;
    const uint32_t PROP_ITEM_MAX_LEVEL = 319, PROP_ITEM_XP_STYLE = 320;
    const uint32_t PROP_RATINGS[AC_ITEM_DETAIL_RATING_COUNT] = {
        370, 371, 372, 373, 374, 375, 376, 377, 378, 379, 383, 384, 388, 389,
    };

    // AppraisalProfile+0x30 -> PSmartArray_unsigned_long. Zero RE coverage before P9b0;
    // proven with counts of 10/5/3 on magic items and a NULL pointer on non-magic ones.
    const uint32_t AP_SPELLBOOK = 0x30;
    // AppraisalProfile armor/weapon/resist enchantment bitfields (AppraisalProfile::UnPack
    // fills them from the message; InqIntEnchantmentMod 0x5B3CC0 and the examine panel read
    // them). Bits 0-15: the stat is enchanted; bit << 16: the change is beneficial.
    const uint32_t AP_ARMOR_ENCHANT_BITS = 0x34, AP_WEAPON_ENCHANT_BITS = 0x38;
    const uint32_t AP_RESIST_ENCHANT_BITS = 0x3C;
    const uint32_t SA_DATA = 0x04, SA_NUM = 0x0C;

    // Record one values[] slot and mark it present. Absence is the mask bit, never a
    // zero test: a client-observed gem count of zero and an unread property are otherwise
    // the same bits, which ADR 0017 invariant 6 forbids.
    void SetDetailValue(AcItemDetailRecord* rec, uint32_t slot, int32_t value) {
        rec->values[slot] = value;
        rec->value_present_mask |= (1u << slot);
    }

    // v107 (#1915): the rest of retail's examine lines. Its own SEH guard, so a fault here keeps
    // the groups FillItemDetail already completed; AC_ITEM_DETAIL_EXTRA_READ is set last.
    void FillItemDetailExtras(void* info, uintptr_t base, AcItemDetailRecord* rec) {
        __try {
            AppraisalInqIntFn inqInt = reinterpret_cast<AppraisalInqIntFn>(
                base + APPRAISAL_INQ_INT_RVA);
            AppraisalInqFloatFn inqFloat = reinterpret_cast<AppraisalInqFloatFn>(
                base + APPRAISAL_INQ_FLOAT_RVA);
            AppraisalInqBoolFn inqBool = reinterpret_cast<AppraisalInqBoolFn>(
                base + APPRAISAL_INQ_BOOL_RVA);
            AppraisalInqInt64Fn inqInt64 = reinterpret_cast<AppraisalInqInt64Fn>(
                base + APPRAISAL_INQ_INT64_RVA);
            int32_t iv = 0;
            double dv = 0.0;

            if (inqFloat(info, PROP_FLOAT_MANA_RATE, &dv)) {
                int32_t seconds = 0;
                if (AcItemDetail_ManaRateSeconds(dv, &seconds)) {
                    SetDetailValue(rec, AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS, seconds);
                }
            }

            uint32_t item_flags = 0;
            iv = 1;
            if (inqBool(info, PROP_BOOL_SELLABLE, &iv) && iv == 0) {
                item_flags |= AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD;
            }
            iv = 0;
            if (inqBool(info, PROP_BOOL_RETAINED, &iv) && iv == 1) item_flags |= AC_ITEM_DETAIL_ITEM_RETAINED;
            iv = 0;
            if (inqBool(info, PROP_BOOL_IVORYABLE, &iv) && iv) item_flags |= AC_ITEM_DETAIL_ITEM_IVORYABLE;
            iv = 0;
            if (inqBool(info, PROP_BOOL_DYEABLE, &iv) && iv) item_flags |= AC_ITEM_DETAIL_ITEM_DYEABLE;
            iv = 0;
            if (inqBool(info, PROP_BOOL_RARE_TIMER, &iv) && iv) item_flags |= AC_ITEM_DETAIL_ITEM_RARE_TIMER;
            iv = 0;
            if (inqInt(info, PROP_RESIST_MAGIC, &iv) && AcItemDetail_IsUnenchantable(iv)) {
                item_flags |= AC_ITEM_DETAIL_ITEM_UNENCHANTABLE;
            }
            iv = 0;
            if (inqInt(info, PROP_BONDED, &iv)) {
                item_flags |= AcItemDetail_PackSignedByte(iv, AC_ITEM_DETAIL_ITEM_BONDED_SHIFT);
                rec->extra_present_mask |= AC_ITEM_DETAIL_EXTRA_BONDED;
            }
            iv = 0;
            if (inqInt(info, PROP_ATTUNED, &iv)) {
                item_flags |= AcItemDetail_PackSignedByte(iv, AC_ITEM_DETAIL_ITEM_ATTUNED_SHIFT);
                rec->extra_present_mask |= AC_ITEM_DETAIL_EXTRA_ATTUNED;
            }
            rec->item_flags = item_flags;
            iv = 0;
            if (inqInt(info, PROP_RARE_ID, &iv)) {
                rec->rare_id = iv;
                rec->extra_present_mask |= AC_ITEM_DETAIL_EXTRA_RARE_ID;
            }

            uint32_t imbued = 0;
            bool any_imbue = false;
            for (uint32_t i = 0; i < sizeof(PROP_IMBUED_EFFECTS) / sizeof(PROP_IMBUED_EFFECTS[0]); ++i) {
                iv = 0;
                if (inqInt(info, PROP_IMBUED_EFFECTS[i], &iv)) {
                    imbued |= static_cast<uint32_t>(iv);
                    any_imbue = true;
                }
            }
            if (any_imbue) {
                rec->imbued_effects = imbued;
                rec->extra_present_mask |= AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS;
            }

            for (uint32_t i = 0; i < 3; ++i) {
                const uint32_t first = PROP_WIELD_REQUIREMENTS_2 + 3u * i;
                int32_t kind = 0;
                if (!inqInt(info, first, &kind)) continue;
                int32_t skill = 0;
                int32_t difficulty = 0;
                inqInt(info, first + 1u, &skill);
                inqInt(info, first + 2u, &difficulty);
                rec->wield_requirements[i].kind_and_skill = AcItemDetail_PackRequirement(kind, skill);
                rec->wield_requirements[i].difficulty = difficulty;
                rec->extra_present_mask |= AC_ITEM_DETAIL_EXTRA_REQUIREMENT_2 << i;
            }

            struct { uint32_t prop; float* field; uint32_t bit; } floats[] = {
                { PROP_FLOAT_MISSILE_DEFENSE, &rec->missile_defense, AC_ITEM_DETAIL_EXTRA_MISSILE_DEFENSE },
                { PROP_FLOAT_MAGIC_DEFENSE, &rec->magic_defense, AC_ITEM_DETAIL_EXTRA_MAGIC_DEFENSE },
                { PROP_FLOAT_MANA_CONVERSION, &rec->mana_conversion, AC_ITEM_DETAIL_EXTRA_MANA_CONVERSION },
                { PROP_FLOAT_ELEMENTAL_DAMAGE, &rec->elemental_damage, AC_ITEM_DETAIL_EXTRA_ELEMENTAL_DAMAGE },
            };
            for (uint32_t i = 0; i < sizeof(floats) / sizeof(floats[0]); ++i) {
                dv = 0.0;
                if (inqFloat(info, floats[i].prop, &dv) && dv == dv) {
                    *floats[i].field = static_cast<float>(dv);
                    rec->extra_present_mask |= floats[i].bit;
                }
            }
            iv = 0;
            if (inqInt(info, PROP_DAMAGE_TYPE, &iv)) {
                rec->caster_damage_type = AcItemDetail_ClampLevel(iv);
                rec->extra_present_mask |= AC_ITEM_DETAIL_EXTRA_CASTER_DAMAGE_TYPE;
            }

            for (uint32_t i = 0; i < AC_ITEM_DETAIL_RATING_COUNT; ++i) {
                iv = 0;
                if (inqInt(info, PROP_RATINGS[i], &iv)) {
                    rec->ratings[i] = AcItemDetail_ClampRating(iv);
                    rec->rating_present_mask = static_cast<uint16_t>(rec->rating_present_mask | (1u << i));
                }
            }

            // ShowItemLevelInfo: shown only with a positive base cost (int64 5), maximum level (319)
            // and xp style (320); the level is the client's own ItemTotalXPToLevel.
            int64_t base_xp = 0;
            int32_t max_level = 0;
            int32_t xp_style = 0;
            if (inqInt64(info, PROP_INT64_ITEM_BASE_XP, &base_xp) && base_xp != 0 &&
                inqInt(info, PROP_ITEM_MAX_LEVEL, &max_level) && max_level > 0 &&
                inqInt(info, PROP_ITEM_XP_STYLE, &xp_style) && xp_style > 0) {
                // Retail reads the item's earned XP (int64 4) into a zeroed local and does not test
                // the getter's result (ShowItemLevelInfo 0x4B43AC): an item that has earned none
                // carries no int64 4 and shows level 0. The level is present exactly when retail
                // prints the line, which the three tested properties above decide.
                int64_t total_xp = 0;
                inqInt64(info, PROP_INT64_ITEM_TOTAL_XP, &total_xp);
                ItemTotalXpToLevelFn to_level = reinterpret_cast<ItemTotalXpToLevelFn>(
                    base + ITEM_TOTAL_XP_TO_LEVEL_RVA);
                const int32_t level = to_level(static_cast<uint64_t>(total_xp),
                    static_cast<uint64_t>(base_xp), max_level, xp_style);
                rec->item_level = AcItemDetail_ClampLevel(level);
                rec->item_max_level = AcItemDetail_ClampLevel(max_level);
                rec->extra_present_mask |= AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL;
            }
            rec->extra_present_mask |= AC_ITEM_DETAIL_EXTRA_READ;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // Whatever completed stays; EXTRA_READ stays clear.
        }
    }

    // Capture the half of AppraisalProfile that AcUiAppraisal has no room for. Same
    // contract as FillAppraisal: POD locals only, every game read inside SEH, no profile
    // pointer escapes, and a fault leaves whatever groups already completed.
    void FillItemDetail(uint32_t iid, void* info, AcItemDetailRecord* out) {
        AcItemDetailRecord rec{};
        rec.iid = iid;
        rec.spell_capacity = AC_ITEM_DETAIL_MAX_SPELLS;
        if (!info) {
            *out = rec;
            return;
        }
        __try {
            uintptr_t p = reinterpret_cast<uintptr_t>(info);
            HMODULE module = AcClientModule();
            uintptr_t base = reinterpret_cast<uintptr_t>(module);
            AppraisalInqIntFn inqInt = reinterpret_cast<AppraisalInqIntFn>(
                base + APPRAISAL_INQ_INT_RVA);

            int32_t iv = 0;
            struct { uint32_t prop; uint32_t slot; } kMap[] = {
                { PROP_WIELD_REQUIREMENTS, AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS },
                { PROP_WIELD_SKILL_TYPE,   AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE },
                { PROP_WIELD_DIFFICULTY,   AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY },
                { PROP_CUR_MANA,           AC_ITEM_DETAIL_VALUE_CURRENT_MANA },
                { PROP_MAX_MANA,           AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA },
                { PROP_SPELLCRAFT,         AC_ITEM_DETAIL_VALUE_SPELLCRAFT },
                { PROP_ITEM_DIFFICULTY,    AC_ITEM_DETAIL_VALUE_ARCANE_LORE },
                { PROP_SKILL_LEVEL_LIMIT,  AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT },
                { PROP_MATERIAL_TYPE,      AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE },
                { PROP_GEM_COUNT,          AC_ITEM_DETAIL_VALUE_GEM_COUNT },
                { PROP_GEM_TYPE,           AC_ITEM_DETAIL_VALUE_GEM_TYPE },
                { PROP_TINKER_COUNT,       AC_ITEM_DETAIL_VALUE_TINKER_COUNT },
                { PROP_APPRAISAL_ITEM_SKILL, AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL },
                { PROP_EQUIPMENT_SET,      AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET },
                { PROP_ITEM_MANA_COST,     AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST },
            };
            for (uint32_t i = 0; i < sizeof(kMap) / sizeof(kMap[0]); ++i) {
                iv = 0;
                if (inqInt(info, kMap[i].prop, &iv)) {
                    SetDetailValue(&rec, kMap[i].slot, iv);
                }
            }
            // The int-property loop above ran to completion inside the SEH guard, so the
            // client was successfully queried for every restriction field. A property the
            // query reports absent is genuinely absent for THIS item (its mask bit stays
            // clear); it is NOT an unread field. That is exactly what KNOWN asserts here --
            // "this group's source was read", not "every slot carries a value" -- and it
            // is the state the doc's own example relies on ("requirements are readable ->
            // restriction_state = KNOWN"). A fault mid-loop skips this line, leaving the
            // group UNKNOWN.
            rec.restriction_state = AC_ITEM_DETAIL_KNOWN;

            // Enchantment bitfields. AppraisalProfile::Clear zeroes them before every
            // unpack and the message sets only the ones it carries, so zero is the
            // client's own "nothing enchanted" -- KNOWN, not unknown.
            rec.armor_enchant_bits = *reinterpret_cast<uint32_t*>(p + AP_ARMOR_ENCHANT_BITS);
            rec.weapon_enchant_bits = *reinterpret_cast<uint32_t*>(p + AP_WEAPON_ENCHANT_BITS);
            rec.resist_enchant_bits = *reinterpret_cast<uint32_t*>(p + AP_RESIST_ENCHANT_BITS);
            rec.enchant_state = AC_ITEM_DETAIL_KNOWN;

            // Spell list. A NULL smart-array pointer is the client's representation of
            // "this item has no spells" -- a KNOWN empty list, NOT unknown.
            uintptr_t sa = *reinterpret_cast<uintptr_t*>(p + AP_SPELLBOOK);
            if (!sa) {
                rec.spell_count = 0;
                rec.magic_state = AC_ITEM_DETAIL_KNOWN;
            } else {
                uint32_t num = *reinterpret_cast<uint32_t*>(sa + SA_NUM);
                uintptr_t data = *reinterpret_cast<uintptr_t*>(sa + SA_DATA);
                if (num != 0 && !data) {
                    // A nonzero count with a NULL data pointer is a malformed array, not an
                    // empty list. Report FAILED so the reader does not present "no spells"
                    // for an item whose spell list we could not actually read.
                    rec.spell_count = 0;
                    rec.magic_state = AC_ITEM_DETAIL_FAILED;
                    rec.error_code = 1; // spellbook: nonzero count with null data pointer
                } else {
                    uint32_t copy = num;
                    if (copy > AC_ITEM_DETAIL_MAX_SPELLS) {
                        copy = AC_ITEM_DETAIL_MAX_SPELLS;
                        rec.flags |= AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED;
                    }
                    for (uint32_t i = 0; i < copy; ++i) {
                        rec.spells[i] = *reinterpret_cast<uint32_t*>(data + i * 4);
                    }
                    rec.spell_count = copy;
                    rec.magic_state = AC_ITEM_DETAIL_KNOWN;
                }
            }

            // Text: the item's inscription / long-text body -- the free-text field the
            // client's own examine panel displays via InqString(STypeString 7; id 8 is the
            // scribe NAME, not the body). InqString returns a REFCOUNTED PStringBase<char>:
            // read its inline chars (m_data at
            // +0x14, byte length m_len at +0x08) and release the ref exactly as the client
            // does. A string owned by the profile's string table keeps refcount >= 1, so
            // the decrement here never actually frees it. An item with no inscription
            // leaves text_state UNKNOWN -- we have no long text for it, which is NOT the
            // same as knowing it to be empty (docs/item-detail-channel.md section 5).
            AppraisalInqStringFn inqString = reinterpret_cast<AppraisalInqStringFn>(
                base + APPRAISAL_INQ_STRING_RVA);
            // InqString assigns its result through PStringBase::operator=, which
            // UNCONDITIONALLY InterlockedDecrements the out-param's CURRENT buffer refcount
            // (at m_buffer+0x04) before replacing it -- it null-checks only the destructor
            // call, not the decrement. A zero-initialized out (m_buffer == NULL) therefore
            // faults on &NULL->m_cRef, the SEH guard swallows it, and text silently stays
            // UNKNOWN. The client never hits this because it passes a default-CONSTRUCTED
            // PStringBase whose m_buffer points to a shared non-null empty buffer. Mirror
            // that: seed the out with a throwaway buffer whose refcount starts high enough
            // never to reach zero, so operator= decrements it harmlessly and installs the
            // found string. (m_cRef is at +0x04; +0x00 is only dereferenced by the
            // destructor branch, which the high refcount ensures never runs.)
            volatile LONG detailStrSeed[2] = { 0, 0x40000000 };
            uintptr_t sbuf = reinterpret_cast<uintptr_t>(detailStrSeed);
            if (inqString(info, PROP_STR_INSCRIPTION, &sbuf) &&
                sbuf != reinterpret_cast<uintptr_t>(detailStrSeed)) {
                // m_len INCLUDES the terminating NUL (re/offsets/chat.md,
                // re/chorizite/containers.md), so the character payload is len - 1.
                const uint32_t len = *reinterpret_cast<uint32_t*>(sbuf + PSB_LEN);
                const char* src = reinterpret_cast<const char*>(sbuf + PSTR_INLINE);
                const uint32_t payload = len > 0 ? len - 1 : 0;
                // v161 (#4010): the client's Windows-1252 as UTF-8, cut before a character that
                // would not fit whole (it was ASCII with '?' before, so an accented inscription
                // could not read back as written).
                const uint32_t w = AcCombatTextWire::CopyCp1252ToUtf8(
                    src, payload, rec.text, AC_ITEM_DETAIL_TEXT_MAX);
                if (AcCombatTextWire::Cp1252Utf8Length(src, payload) > w) {
                    rec.flags |= AC_ITEM_DETAIL_FLAG_TEXT_TRUNCATED;
                }
                rec.text_length = w;
                rec.text_state = AC_ITEM_DETAIL_KNOWN;
                if (InterlockedDecrement(
                        reinterpret_cast<volatile LONG*>(sbuf + PSB_REFCOUNT)) == 0) {
                    void** vtbl = *reinterpret_cast<void***>(sbuf);
                    reinterpret_cast<void(__thiscall*)(void*, int)>(vtbl[0])(
                        reinterpret_cast<void*>(sbuf), 1);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // Leave whatever completed; unfinished groups stay UNKNOWN by construction.
        }
        HMODULE extras_module = AcClientModule();
        if (extras_module) {
            FillItemDetailExtras(info, reinterpret_cast<uintptr_t>(extras_module), &rec);
        }
        *out = rec;
    }

    // A non-finite source value has no safe representation in the protocol: every
    // AcUiAppraisal float group is gated by a single presence flag, so the only way to
    // say "this value is not usable" is to leave the whole group's flag clear. Callers
    // must therefore decode into locals, check EVERY member, and set the flag last --
    // substituting 0.0f and flagging the group present would publish a plausible value
    // for unknown data, which ADR 0017 invariant 6 forbids. This helper only converts;
    // AppraisalFinite is the check that must accompany it.
    float AppraisalFloat(double v) {
        return static_cast<float>(v);
    }

    // Finite AND representable as the protocol's float. _finite alone is not enough:
    // the client's weapon fields are doubles, and a finite double beyond FLT_MAX
    // converts to +/-infinity, which would be published with its presence flag set --
    // the same fabricated-value failure, just arriving through the conversion instead
    // of through the source.
    bool AppraisalFinite(double v) {
        return _finite(v) != 0 && v >= -static_cast<double>(FLT_MAX)
            && v <= static_cast<double>(FLT_MAX);
    }

    // Copy the SetAppraiseInfo payload synchronously while its stack-owned AppraisalProfile is
    // alive. POD locals only: every game-memory read/call is inside SEH, and a fault leaves only
    // fields whose presence bits were already completed. No profile pointer escapes this function.
    void FillAppraisal(uint32_t iid, void* info, AcUiAppraisal* out) {
        AcUiAppraisal a{};
        a.iid = iid;

        uint32_t itemType = 0;
        if (AcBridge_ReadWeenieIdentity(iid, &itemType, a.name, AC_UI_APPRAISAL_NAME_MAX)) {
            a.item_type = itemType;
            a.flags |= AC_APPRAISAL_HAS_ITEM_TYPE;
            if (a.name[0]) a.flags |= AC_APPRAISAL_HAS_NAME;
        }
        if (!info) {
            *out = a;
            return;
        }

        __try {
            uintptr_t p = reinterpret_cast<uintptr_t>(info);
            if (*reinterpret_cast<int32_t*>(p + AP_SUCCESS) != 0)
                a.flags |= AC_APPRAISAL_SUCCESS;

            HMODULE module = AcClientModule();
            uintptr_t base = reinterpret_cast<uintptr_t>(module);
            AppraisalInqIntFn inqInt = reinterpret_cast<AppraisalInqIntFn>(
                base + APPRAISAL_INQ_INT_RVA);
            AppraisalInqFloatFn inqFloat = reinterpret_cast<AppraisalInqFloatFn>(
                base + APPRAISAL_INQ_FLOAT_RVA);

            int32_t iv = 0;
            if (inqInt(info, PROP_VALUE, &iv)) {
                a.value = iv; a.flags |= AC_APPRAISAL_HAS_VALUE;
            }
            if (inqInt(info, PROP_ENCUMBRANCE, &iv)) {
                a.encumbrance = iv; a.flags |= AC_APPRAISAL_HAS_ENCUMBRANCE;
            }
            if (inqInt(info, PROP_WORKMANSHIP, &iv)) {
                a.workmanship = iv; a.flags |= AC_APPRAISAL_HAS_WORKMANSHIP;
            }
            if (inqInt(info, PROP_ARMOR_LEVEL, &iv)) {
                a.armor_level = iv; a.flags |= AC_APPRAISAL_HAS_ARMOR_LEVEL;
            }
            // v145: the level retail's examine panel frames (BasicCreatureExamineUI.m_levelValueText).
            if (inqInt(info, PROP_LEVEL, &iv)) {
                a.creature_level = iv; a.flags |= AC_APPRAISAL_HAS_LEVEL;
            }
            double dv = 0.0;
            if (inqFloat(info, PROP_WEAPON_DEFENSE, &dv) && AppraisalFinite(dv)) {
                a.weapon_defense = AppraisalFloat(dv);
                a.flags |= AC_APPRAISAL_HAS_WEAPON_DEFENSE;
            }

            uintptr_t creature = *reinterpret_cast<uintptr_t*>(p + AP_CREATURE);
            if (creature) {
                uint32_t health = *reinterpret_cast<uint32_t*>(creature + CP_HEALTH);
                uint32_t stamina = *reinterpret_cast<uint32_t*>(creature + CP_STAMINA);
                uint32_t mana = *reinterpret_cast<uint32_t*>(creature + CP_MANA);
                uint32_t maxHealth = *reinterpret_cast<uint32_t*>(creature + CP_MAX_HEALTH);
                uint32_t maxStamina = *reinterpret_cast<uint32_t*>(creature + CP_MAX_STAMINA);
                uint32_t maxMana = *reinterpret_cast<uint32_t*>(creature + CP_MAX_MANA);
                a.creature_health = health;
                a.creature_health_max = maxHealth;
                a.creature_stamina = stamina;
                a.creature_stamina_max = maxStamina;
                a.creature_mana = mana;
                a.creature_mana_max = maxMana;
                a.flags |= AC_APPRAISAL_HAS_CREATURE;
                AcBridge_CopyCreatureAttributes(reinterpret_cast<const void*>(creature), a);
            }

            uintptr_t weapon = *reinterpret_cast<uintptr_t*>(p + AP_WEAPON);
            if (weapon) {
                uint32_t damageType = *reinterpret_cast<uint32_t*>(weapon + WP_DAMAGE_TYPE);
                uint32_t skill = *reinterpret_cast<uint32_t*>(weapon + WP_SKILL);
                int32_t time = *reinterpret_cast<int32_t*>(weapon + WP_TIME);
                int32_t damage = *reinterpret_cast<int32_t*>(weapon + WP_DAMAGE);
                double variance = *reinterpret_cast<double*>(weapon + WP_VARIANCE);
                double damageMod = *reinterpret_cast<double*>(weapon + WP_DAMAGE_MOD);
                double offense = *reinterpret_cast<double*>(weapon + WP_OFFENSE);
                // All-or-nothing. AC_APPRAISAL_HAS_WEAPON is one flag over the whole
                // group, so a single non-finite double cannot be zeroed and published
                // alongside the rest -- the reader has no way to learn that one member
                // was fabricated. Leave the group UNKNOWN instead.
                if (AppraisalFinite(variance) && AppraisalFinite(damageMod)
                    && AppraisalFinite(offense)) {
                    a.damage_type = damageType;
                    a.weapon_skill = skill;
                    a.weapon_time = time;
                    a.weapon_damage = damage;
                    a.damage_variance = AppraisalFloat(variance);
                    a.damage_mod = AppraisalFloat(damageMod);
                    a.weapon_offense = AppraisalFloat(offense);
                    a.flags |= AC_APPRAISAL_HAS_WEAPON;
                }
            }

            uintptr_t armor = *reinterpret_cast<uintptr_t*>(p + AP_ARMOR);
            if (armor) {
                // ADR 0017 P9b0: a straight copy. The client's ArmorProfile is ALREADY
                // in the semantic AcUiArmorModIndex order, electric at 6 and nether at 7.
                // This used to transpose the last two entries, which published every
                // appraisal's electric and nether resistances swapped.
                //
                // Proven against the client's own examine panel, which renders each
                // resistance as ArmorLevel x mod: on two items whose two tail values
                // differ, raw[6] reconciles to the Electric row and raw[7] to Nether,
                // with all eight channels matching to three significant figures. See
                // re/offsets/item-detail-appraisal.md.
                //
                // The old record survived because nether is neutral (1.0) on ordinary
                // loot, so raw[7] reads 1.0 on almost any sample and either order fits.
                // All-or-nothing, for the same reason as the weapon group above:
                // AC_APPRAISAL_HAS_ARMOR covers all eight mods, so a non-finite value
                // silently converted to 0.0f would reach the HUD as "0.00 protection"
                // -- a plausible number standing in for unknown data.
                float mods[AC_UI_ARMOR_MOD_COUNT] = {};
                bool modsOk = true;
                for (uint32_t i = 0; i < AC_UI_ARMOR_MOD_COUNT; ++i) {
                    double v = *reinterpret_cast<float*>(armor + 4 + i * 4);
                    if (!AppraisalFinite(v)) { modsOk = false; break; }
                    mods[i] = AppraisalFloat(v);
                }
                if (modsOk) {
                    for (uint32_t i = 0; i < AC_UI_ARMOR_MOD_COUNT; ++i)
                        a.armor_mods[i] = mods[i];
                    a.flags |= AC_APPRAISAL_HAS_ARMOR;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // Keep the self-contained iid/name plus any fully decoded fields.
        }
        *out = a;
    }
}
