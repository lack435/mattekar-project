// action_bar_capture.cpp -- retail mutually exclusive action-bar mirror (v35).

#include <windows.h>
#include "client_module.h"
#include <float.h>
#include <stdint.h>
#include <string.h>

#include "action_bar_capture.h"
#include "action_bar_policy.h"
#include "diag_log.h"
#include "magic_capture.h"
#include "spell_favorite_channel.h"

namespace {
    const uint32_t UI_MANAGER_RVA       = 0x43E03C;
    const uint32_t PLAYER_SYSTEM_RVA    = 0x47119C;
    const uint32_t MAGIC_SYSTEM_RVA     = 0x47144C;
    const uint32_t COMBAT_SYSTEM_RVA    = 0x47166C;
    const uint32_t OBJECT_MAINT_RVA     = 0x442ADC;
    const uint32_t CLIENT_TIME_RVA      = 0x4379A8;

    const uint32_t COMBAT_PANEL_VTABLE_RVA = 0x3C5FB8;
    const uint32_t FLOATY_PANEL_VTABLE_RVA = 0x3BDC98;
    const uint32_t COMBAT_UI_VTABLE_RVA    = 0x3B9770;
    const uint32_t SPELL_UI_VTABLE_RVA     = 0x3B7298;

    const uint32_t UI_MANAGER_ELEMENTS = 0x14;
    const uint32_t SMART_DATA           = 0x00;
    const uint32_t SMART_NUM            = 0x08;
    const uint32_t PANEL_CHILDREN       = 0x5FC;
    const uint32_t PANEL_CURRENT        = 0x608;
    const uint32_t PANEL_DEFAULT        = 0x60C;
    const uint32_t PANEL_CHILD_SIZE     = 12;
    const uint32_t PANEL_COMBAT_ID      = 17;
    const uint32_t PANEL_SPELL_ID       = 22;

    const uint32_t SPELL_UI_TAB_VIEW    = 0x5FC;
    const uint32_t SPELL_UI_SUBMENUS    = 0x628;
    const uint32_t TABBED_SELECTED_ID   = 0x6D8;
    const uint32_t SUBMENU_SIZE         = 28;
    const uint32_t SUBMENU_SELECTED     = 0x0C;
    const uint32_t SUBMENU_COUNT        = 0x10;
    const uint32_t SUBMENU_INDEX        = 0x14;
    const uint32_t SPELL_TAB_FIRST_ID   = 0x100000AA;
    const uint32_t SPELL_TAB_LAST_ID    = 0x100000B0;
    const uint32_t SPELL_TAB_EIGHT_ID   = 0x100005C3;

    const uint32_t PLAYER_FAVORITES     = 0x3C;
    const uint32_t PLAYER_IID           = 0x1E8;
    const uint32_t PACKABLE_LIST_SIZE   = 16;
    const uint32_t LIST_HEAD            = 0x04;
    const uint32_t LIST_TAIL            = 0x08;
    const uint32_t LIST_COUNT           = 0x0C;
    const uint32_t FAVORITE_NODE_NEXT   = 0x04;

    const uint32_t MAGIC_SPELL_TABLE    = 0x10;
    const uint32_t SPELL_TABLE_BUCKETS  = 0x40;
    const uint32_t SPELL_TABLE_SIZE     = 0x44;
    const uint32_t SPELL_NODE_DATA      = 0x08;
    const uint32_t SPELL_NODE_NEXT      = 0x98;
    const uint32_t SPELL_NAME           = 0x04;
    const uint32_t SPELL_DESCRIPTION    = 0x08;
    const uint32_t SPELL_SCHOOL         = 0x0C;
    const uint32_t SPELL_ICON           = 0x10;
    const uint32_t SPELL_CATEGORY       = 0x14;
    const uint32_t SPELL_BITFIELD       = 0x18;
    const uint32_t SPELL_BASE_MANA      = 0x1C;
    const uint32_t SPELL_POWER          = 0x2C;
    const uint32_t SPELL_RECOVERY       = 0x70;
    const uint32_t SPELL_DISPLAY_ORDER  = 0x7C;
    const uint32_t SPELL_TARGET_TYPE    = 0x80;
    const uint32_t REF_BUFFER_LENGTH    = 0x08;
    const uint32_t REF_BUFFER_DATA      = 0x14;
    const uint32_t INQ_SPELL_FORMULA_RVA = 0x197E20;
    const uint32_t FORMULA_POWER_LEVEL_RVA = 0x1BDA10;
    const uint32_t SET_SELECTED_RVA     = 0x0C66F0;

    const uint32_t OBJECT_WEENIE_TABLE  = 180;
    const uint32_t HASH_MASK            = 0x04;
    const uint32_t HASH_SHIFT           = 0x08;
    const uint32_t HASH_BUCKETS         = 0x0C;
    const uint32_t HASH_NODE_NEXT       = 0x04;
    const uint32_t HASH_NODE_IID        = 0x08;
    const uint32_t WEENIE_QUALITIES     = 0x14C;
    const uint32_t QUALITIES_ENCHANTS   = 0x70;
    const uint32_t ENCHANT_COOLDOWNS    = 0x0C;
    const uint32_t ENCHANT_ID           = 0x04;
    const uint32_t ENCHANT_START        = 0x18;
    const uint32_t ENCHANT_DURATION     = 0x20;
    const uint32_t ENCHANT_NODE_NEXT    = 0x50;

    const uint32_t COMBAT_MODE_OFFSET   = 0x1C;
    const uint32_t COMBAT_HEIGHT        = 0x24;
    const uint32_t COMBAT_BUILDING      = 0x30;
    const uint32_t COMBAT_POWERBAR_MODE = 0x34;
    const uint32_t COMBAT_CHARGE_POWER  = 0x38;
    const uint32_t COMBAT_ATTACKING     = 0x3C;
    const uint32_t COMBAT_SERVER_PENDING = 0x3D;
    const uint32_t COMBAT_REQUEST_HELD  = 0x3E;
    const uint32_t COMBAT_REQUESTED_POWER = 0x40;
    const uint32_t COMBAT_REPEATING     = 0x44;
    const uint32_t COMBAT_AUTOMATIC     = 0x45;
    const uint32_t COMBAT_QUEUED        = 0x47;
    const uint32_t COMBAT_QUEUED_POWER  = 0x48;
    const uint32_t COMBAT_DESIRED_POWER = 0x4C;
    const uint32_t PLAYER_MODULE        = 0x34;
    const uint32_t PLAYER_OPTION_MASK   = 0x8C;
    const uint32_t OPTION_AUTO_REPEAT_BIT = 1;
    const uint32_t OPTION_USE_CHARGE_BIT  = 28;
    const uint32_t MODE_NONCOMBAT       = 1;
    const uint32_t MODE_MELEE           = 2;
    const uint32_t MODE_MISSILE         = 4;
    const uint32_t MODE_MAGIC           = 8;

    const uint32_t MAX_UI_ELEMENTS      = 65536;
    const uint32_t MAX_SOURCE_SPELLS    = 4096;
    const uint32_t MAX_SPELL_BUCKETS    = 65536;
    const uint32_t MAX_BUCKET_CHAIN     = 4096;
    const DWORD    RESCAN_INTERVAL_MS   = 1000;

    uintptr_t g_panel = 0;
    DWORD g_lastScanTick = 0;
    AcActionBar g_scratch{};
    AcActionBar g_last{};
    bool g_everPublished = false;
    AcActionBarDiagState g_diag{};
    AcActionBarSpell g_metadataCache[AC_ACTION_BAR_MAX_SPELLS]{};
    uint32_t g_metadataCacheCount = 0;
    uint32_t g_metadataCacheNext = 0;
    uintptr_t g_cachedSpellTable = 0;

    typedef void*(__thiscall* InqSpellFormulaFn)(void* spellBase, void* result);
    typedef uint32_t(__thiscall* FormulaPowerLevelFn)(void* formula);
    typedef void(__thiscall* SetSelectedSpellFn)(void* submenu, uint32_t spellId);

    bool IsReadableRange(uintptr_t address, size_t bytes) {
        if (!address || !bytes || address + bytes < address) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        return address + bytes <= end;
    }

    bool ValidatePanel(uintptr_t panel, uintptr_t base,
                       uintptr_t* combatUi, uintptr_t* spellUi, uintptr_t* current) {
        __try {
            if (!IsReadableRange(panel, PANEL_DEFAULT + sizeof(uintptr_t))) return false;
            const uintptr_t vtable = *reinterpret_cast<uintptr_t*>(panel);
            if (vtable != base + COMBAT_PANEL_VTABLE_RVA &&
                vtable != base + FLOATY_PANEL_VTABLE_RVA) return false;
            const uintptr_t children = panel + PANEL_CHILDREN;
            const uintptr_t data = *reinterpret_cast<uintptr_t*>(children + SMART_DATA);
            const uint32_t count = *reinterpret_cast<uint32_t*>(children + SMART_NUM);
            if (count != 2 || !IsReadableRange(data, count * PANEL_CHILD_SIZE)) return false;

            uintptr_t foundCombat = 0;
            uintptr_t foundSpell = 0;
            for (uint32_t i = 0; i < count; ++i) {
                const uintptr_t record = data + i * PANEL_CHILD_SIZE;
                const uintptr_t child = *reinterpret_cast<uintptr_t*>(record);
                const uint32_t id = *reinterpret_cast<uint32_t*>(record + 4);
                if (!child || !IsReadableRange(child, sizeof(uintptr_t))) return false;
                const uintptr_t childVtable = *reinterpret_cast<uintptr_t*>(child);
                if (id == PANEL_COMBAT_ID && childVtable == base + COMBAT_UI_VTABLE_RVA) {
                    if (foundCombat) return false;
                    foundCombat = child;
                } else if (id == PANEL_SPELL_ID && childVtable == base + SPELL_UI_VTABLE_RVA) {
                    if (foundSpell) return false;
                    foundSpell = child;
                } else {
                    return false;
                }
            }
            if (!foundCombat || !foundSpell || foundCombat == foundSpell) return false;
            const uintptr_t shown = *reinterpret_cast<uintptr_t*>(panel + PANEL_CURRENT);
            if (shown && shown != foundCombat && shown != foundSpell) return false;
            *combatUi = foundCombat;
            *spellUi = foundSpell;
            *current = shown;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    uintptr_t FindPanel(uintptr_t base) {
        __try {
            void* manager = *reinterpret_cast<void**>(base + UI_MANAGER_RVA);
            if (!manager || !IsReadableRange(reinterpret_cast<uintptr_t>(manager),
                                             UI_MANAGER_ELEMENTS + 12)) return 0;
            const uintptr_t elements = reinterpret_cast<uintptr_t>(manager) + UI_MANAGER_ELEMENTS;
            const uintptr_t data = *reinterpret_cast<uintptr_t*>(elements + SMART_DATA);
            const uint32_t count = *reinterpret_cast<uint32_t*>(elements + SMART_NUM);
            if (!data || count > MAX_UI_ELEMENTS ||
                !IsReadableRange(data, (size_t)count * sizeof(uintptr_t))) return 0;

            uintptr_t match = 0;
            uint32_t matches = 0;
            for (uint32_t i = 0; i < count; ++i) {
                const uintptr_t element = *reinterpret_cast<uintptr_t*>(data + i * sizeof(uintptr_t));
                if (!element || !IsReadableRange(element, sizeof(uintptr_t))) continue;
                const uintptr_t vtable = *reinterpret_cast<uintptr_t*>(element);
                if (vtable != base + COMBAT_PANEL_VTABLE_RVA &&
                    vtable != base + FLOATY_PANEL_VTABLE_RVA) continue;
                uintptr_t combat = 0, spell = 0, current = 0;
                if (ValidatePanel(element, base, &combat, &spell, &current)) {
                    match = element;
                    if (++matches > 1) return 0;
                }
            }
            return matches == 1 ? match : 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
    }

    uintptr_t EnsurePanel(uintptr_t base, uintptr_t* combatUi,
                          uintptr_t* spellUi, uintptr_t* current) {
        if (g_panel && ValidatePanel(g_panel, base, combatUi, spellUi, current)) return g_panel;
        g_panel = 0;
        const DWORD now = GetTickCount();
        if (g_lastScanTick && now - g_lastScanTick < RESCAN_INTERVAL_MS) return 0;
        g_lastScanTick = now;
        g_panel = FindPanel(base);
        if (!g_panel || !ValidatePanel(g_panel, base, combatUi, spellUi, current)) {
            g_panel = 0;
        }
        return g_panel;
    }

    bool CopyNibbleString(uintptr_t field, char* out, uint32_t capacity, bool* truncated) {
        out[0] = 0;
        *truncated = false;
        const uintptr_t buffer = *reinterpret_cast<uintptr_t*>(field);
        if (!buffer) return true;
        if (!IsReadableRange(buffer, REF_BUFFER_DATA)) return false;
        const uint32_t length = *reinterpret_cast<uint32_t*>(buffer + REF_BUFFER_LENGTH);
        if (length > 16384 || (length && !IsReadableRange(buffer + REF_BUFFER_DATA, length))) {
            return false;
        }
        uint32_t copied = 0;
        for (uint32_t i = 0; i < length; ++i) {
            const uint8_t raw = *reinterpret_cast<uint8_t*>(buffer + REF_BUFFER_DATA + i);
            const uint8_t decoded = static_cast<uint8_t>((raw >> 4) | (raw << 4));
            if (!decoded) break;
            if (copied + 1 < capacity) out[copied++] = static_cast<char>(decoded);
            else *truncated = true;
        }
        out[copied] = 0;
        return true;
    }

    bool ReadMetadata(uintptr_t baseData, AcActionBarSpell* out) {
        bool nameTruncated = false;
        bool descriptionTruncated = false;
        if (!IsReadableRange(baseData, 0x90) ||
            !CopyNibbleString(baseData + SPELL_NAME, out->name,
                              AC_ACTION_BAR_SPELL_NAME_MAX, &nameTruncated) ||
            !CopyNibbleString(baseData + SPELL_DESCRIPTION, out->description,
                              AC_ACTION_BAR_SPELL_DESC_MAX, &descriptionTruncated)) return false;
        const double recovery = *reinterpret_cast<double*>(baseData + SPELL_RECOVERY);
        if (!_finite(recovery) || recovery < 0.0 || recovery > FLT_MAX) return false;
        out->school = *reinterpret_cast<uint32_t*>(baseData + SPELL_SCHOOL);
        out->icon_id = *reinterpret_cast<uint32_t*>(baseData + SPELL_ICON);
        out->category = *reinterpret_cast<uint32_t*>(baseData + SPELL_CATEGORY);
        out->bitfield = *reinterpret_cast<uint32_t*>(baseData + SPELL_BITFIELD);
        out->base_mana = *reinterpret_cast<int32_t*>(baseData + SPELL_BASE_MANA);
        out->power = *reinterpret_cast<int32_t*>(baseData + SPELL_POWER);
        out->display_order = *reinterpret_cast<int32_t*>(baseData + SPELL_DISPLAY_ORDER);
        out->target_type = *reinterpret_cast<uint32_t*>(baseData + SPELL_TARGET_TYPE);
        uint32_t formula[9]{};
        uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
        if (!base || !reinterpret_cast<InqSpellFormulaFn>(base + INQ_SPELL_FORMULA_RVA)(
                reinterpret_cast<void*>(baseData), formula)) return false;
        out->icon_power_level = reinterpret_cast<FormulaPowerLevelFn>(
            base + FORMULA_POWER_LEVEL_RVA)(formula);
        if (out->icon_power_level > 10u) return false;
        out->recovery_interval = static_cast<float>(recovery);
        out->flags |= AC_ACTION_SPELL_METADATA_VALID;
        if (nameTruncated) out->flags |= AC_ACTION_SPELL_NAME_TRUNCATED;
        if (descriptionTruncated) out->flags |= AC_ACTION_SPELL_DESCRIPTION_TRUNCATED;
        return true;
    }

    int FindSpellIndex(const AcActionBar* bar, uint32_t spellId) {
        for (uint32_t i = 0; i < bar->spell_count; ++i) {
            if (bar->spells[i].spell_id == spellId) return static_cast<int>(i);
        }
        return -1;
    }

    void ResetMetadataCache(uintptr_t spellTable) {
        memset(g_metadataCache, 0, sizeof(g_metadataCache));
        g_metadataCacheCount = 0;
        g_metadataCacheNext = 0;
        g_cachedSpellTable = spellTable;
    }

    void StoreMetadata(const AcActionBarSpell& spell) {
        for (uint32_t i = 0; i < g_metadataCacheCount; ++i) {
            if (g_metadataCache[i].spell_id == spell.spell_id) {
                g_metadataCache[i] = spell;
                return;
            }
        }
        uint32_t index = g_metadataCacheCount;
        if (g_metadataCacheCount < AC_ACTION_BAR_MAX_SPELLS) {
            ++g_metadataCacheCount;
        } else {
            index = g_metadataCacheNext++ % AC_ACTION_BAR_MAX_SPELLS;
        }
        g_metadataCache[index] = spell;
    }

    uint32_t SeedCachedMetadata(AcActionBar* out) {
        uint32_t unresolvedUnique = 0;
        for (uint32_t i = 0; i < out->spell_count; ++i) {
            AcActionBarSpell* spell = &out->spells[i];
            for (uint32_t cached = 0; cached < g_metadataCacheCount; ++cached) {
                if (g_metadataCache[cached].spell_id == spell->spell_id) {
                    *spell = g_metadataCache[cached];
                    break;
                }
            }
            if (spell->flags & AC_ACTION_SPELL_METADATA_VALID) continue;
            bool seen = false;
            for (uint32_t prior = 0; prior < i; ++prior) {
                if (out->spells[prior].spell_id == spell->spell_id) {
                    seen = true;
                    break;
                }
            }
            if (!seen) ++unresolvedUnique;
        }
        return unresolvedUnique;
    }

    bool CaptureMetadata(uintptr_t magicSystem, AcActionBar* out) {
        if (!magicSystem || !IsReadableRange(magicSystem, MAGIC_SPELL_TABLE + 4)) return false;
        const uintptr_t table = *reinterpret_cast<uintptr_t*>(magicSystem + MAGIC_SPELL_TABLE);
        if (!table || !IsReadableRange(table, SPELL_TABLE_SIZE + 4)) return false;
        const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(table + SPELL_TABLE_BUCKETS);
        const uint32_t size = *reinterpret_cast<uint32_t*>(table + SPELL_TABLE_SIZE);
        if (!buckets || size == 0 || size > MAX_SPELL_BUCKETS ||
            !IsReadableRange(buckets, (size_t)size * sizeof(uintptr_t))) return false;
        if (table != g_cachedSpellTable) ResetMetadataCache(table);
        uint32_t unresolvedUnique = SeedCachedMetadata(out);
        if (!unresolvedUnique) return true;

        for (uint32_t bucket = 0; bucket < size; ++bucket) {
            uintptr_t node = *reinterpret_cast<uintptr_t*>(buckets + bucket * sizeof(uintptr_t));
            uint32_t guard = 0;
            while (node && guard++ < MAX_BUCKET_CHAIN) {
                if (!IsReadableRange(node, SPELL_NODE_NEXT + sizeof(uintptr_t))) return false;
                const uint32_t id = *reinterpret_cast<uint32_t*>(node);
                const int first = FindSpellIndex(out, id);
                if (first >= 0 && !(out->spells[first].flags & AC_ACTION_SPELL_METADATA_VALID)) {
                    if (!ReadMetadata(node + SPELL_NODE_DATA, &out->spells[first])) return false;
                    StoreMetadata(out->spells[first]);
                    for (uint32_t i = (uint32_t)first + 1; i < out->spell_count; ++i) {
                        if (out->spells[i].spell_id == id) out->spells[i] = out->spells[first];
                    }
                    if (--unresolvedUnique == 0) return true;
                }
                node = *reinterpret_cast<uintptr_t*>(node + SPELL_NODE_NEXT);
            }
            if (node) return false;
        }
        return true;
    }

    uintptr_t WeenieFor(uintptr_t objectMaint, uint32_t iid) {
        if (!objectMaint || !iid) return 0;
        const uintptr_t table = objectMaint + OBJECT_WEENIE_TABLE;
        if (!IsReadableRange(table, HASH_BUCKETS + sizeof(uintptr_t))) return 0;
        const uint32_t mask = *reinterpret_cast<uint32_t*>(table + HASH_MASK);
        const uint32_t shift = *reinterpret_cast<uint32_t*>(table + HASH_SHIFT) & 31;
        const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(table + HASH_BUCKETS);
        if (!buckets || mask == 0 || mask >= 65536 || ((mask + 1) & mask) != 0 ||
            !IsReadableRange(buckets, (size_t)(mask + 1) * sizeof(uintptr_t))) return 0;
        const uint32_t bucket = ((iid >> shift) ^ iid) & mask;
        uintptr_t node = *reinterpret_cast<uintptr_t*>(buckets + bucket * sizeof(uintptr_t));
        uint32_t guard = 0;
        while (node && guard++ < MAX_BUCKET_CHAIN) {
            if (!IsReadableRange(node, HASH_NODE_IID + 4)) return 0;
            if (*reinterpret_cast<uint32_t*>(node + HASH_NODE_IID) == iid) return node;
            node = *reinterpret_cast<uintptr_t*>(node + HASH_NODE_NEXT);
        }
        return 0;
    }

    bool CaptureCooldowns(uintptr_t base, uintptr_t playerSystem, AcActionBar* out) {
        if (!IsReadableRange(playerSystem, PLAYER_IID + 4)) return false;
        const uint32_t playerIid = *reinterpret_cast<uint32_t*>(playerSystem + PLAYER_IID);
        const uintptr_t objectMaint = *reinterpret_cast<uintptr_t*>(base + OBJECT_MAINT_RVA);
        const uintptr_t weenie = WeenieFor(objectMaint, playerIid);
        if (!weenie || !IsReadableRange(weenie, WEENIE_QUALITIES + sizeof(uintptr_t))) return false;
        const uintptr_t qualities = *reinterpret_cast<uintptr_t*>(weenie + WEENIE_QUALITIES);
        if (!qualities || !IsReadableRange(qualities, QUALITIES_ENCHANTS + sizeof(uintptr_t))) {
            return false;
        }
        const uintptr_t registry = *reinterpret_cast<uintptr_t*>(qualities + QUALITIES_ENCHANTS);
        if (!registry) return true;
        if (!IsReadableRange(registry, ENCHANT_COOLDOWNS + sizeof(uintptr_t))) return false;
        const uintptr_t list = *reinterpret_cast<uintptr_t*>(registry + ENCHANT_COOLDOWNS);
        if (!list) return true;
        if (!IsReadableRange(list, LIST_COUNT + 4)) return false;

        const uint32_t declared = *reinterpret_cast<uint32_t*>(list + LIST_COUNT);
        const uintptr_t tail = *reinterpret_cast<uintptr_t*>(list + LIST_TAIL);
        uintptr_t node = *reinterpret_cast<uintptr_t*>(list + LIST_HEAD);
        if (declared > MAX_SOURCE_SPELLS || ((declared == 0) != (node == 0)) ||
            ((declared == 0) != (tail == 0))) return false;
        const double clientTime = *reinterpret_cast<double*>(base + CLIENT_TIME_RVA);
        if (!_finite(clientTime)) return false;

        uintptr_t last = 0;
        for (uint32_t i = 0; i < declared; ++i) {
            if (!node || !IsReadableRange(node, ENCHANT_NODE_NEXT + sizeof(uintptr_t))) return false;
            const uint32_t enchantId = *reinterpret_cast<uint32_t*>(node + ENCHANT_ID);
            const double start = *reinterpret_cast<double*>(node + ENCHANT_START);
            const double duration = *reinterpret_cast<double*>(node + ENCHANT_DURATION);
            if (!_finite(start) || !_finite(duration) || duration < 0.0 || duration > FLT_MAX) {
                return false;
            }
            const double rawRemaining = start + duration - clientTime;
            if (!_finite(rawRemaining)) return false;
            const double remaining = rawRemaining > duration ? duration : rawRemaining;
            if (remaining > 0.0) {
                const uint32_t spellId = enchantId & 0xFFFFu;
                for (uint32_t s = 0; s < out->spell_count; ++s) {
                    AcActionBarSpell* spell = &out->spells[s];
                    if (spell->spell_id != spellId ||
                        (spell->flags & AC_ACTION_SPELL_COOLDOWN_ACTIVE)) continue;
                    spell->cooldown_duration = static_cast<float>(duration);
                    spell->cooldown_remaining = static_cast<float>(remaining);
                    spell->flags |= AC_ACTION_SPELL_COOLDOWN_ACTIVE;
                }
            }
            last = node;
            node = *reinterpret_cast<uintptr_t*>(node + ENCHANT_NODE_NEXT);
        }
        return !node && last == tail;
    }

    bool GatherCombatBar(uintptr_t combatSystem, uintptr_t playerSystem, AcCombatBar* out) {
        if (!out || !IsReadableRange(combatSystem, COMBAT_DESIRED_POWER + sizeof(float)) ||
            !IsReadableRange(playerSystem + PLAYER_MODULE,
                PLAYER_OPTION_MASK + sizeof(uint32_t))) return false;

        const uint32_t height = *reinterpret_cast<uint32_t*>(combatSystem + COMBAT_HEIGHT);
        const uint32_t powerBarMode =
            *reinterpret_cast<uint32_t*>(combatSystem + COMBAT_POWERBAR_MODE);
        const float desired = *reinterpret_cast<float*>(combatSystem + COMBAT_DESIRED_POWER);
        const float charge = *reinterpret_cast<float*>(combatSystem + COMBAT_CHARGE_POWER);
        const float requested = *reinterpret_cast<float*>(combatSystem + COMBAT_REQUESTED_POWER);
        const float queued = *reinterpret_cast<float*>(combatSystem + COMBAT_QUEUED_POWER);
        if (!AcBridge_IsValidCombatAttackHeight(height, powerBarMode) ||
            powerBarMode > AC_POWER_BAR_JUMP ||
            !_finite(desired) || !_finite(charge) || !_finite(requested) || !_finite(queued) ||
            desired < 0.0f || desired > 1.0f || charge < 0.0f || charge > 1.0f ||
            requested < 0.0f || requested > 1.0f || queued < 0.0f || queued > 1.0f)
            return false;

        uint32_t flags = AC_COMBAT_BAR_NONE;
        if (*reinterpret_cast<uint8_t*>(combatSystem + COMBAT_BUILDING))
            flags |= AC_COMBAT_BAR_BUILDING;
        if (*reinterpret_cast<uint8_t*>(combatSystem + COMBAT_ATTACKING))
            flags |= AC_COMBAT_BAR_ATTACK_IN_PROGRESS;
        if (*reinterpret_cast<uint8_t*>(combatSystem + COMBAT_SERVER_PENDING))
            flags |= AC_COMBAT_BAR_SERVER_PENDING;
        if (*reinterpret_cast<uint8_t*>(combatSystem + COMBAT_REQUEST_HELD))
            flags |= AC_COMBAT_BAR_REQUEST_HELD;
        if (*reinterpret_cast<uint8_t*>(combatSystem + COMBAT_REPEATING))
            flags |= AC_COMBAT_BAR_REPEATING;
        if (*reinterpret_cast<uint8_t*>(combatSystem + COMBAT_AUTOMATIC))
            flags |= AC_COMBAT_BAR_AUTOMATIC;
        if (*reinterpret_cast<uint8_t*>(combatSystem + COMBAT_QUEUED))
            flags |= AC_COMBAT_BAR_QUEUED;
        const uint32_t options = *reinterpret_cast<uint32_t*>(
            playerSystem + PLAYER_MODULE + PLAYER_OPTION_MASK);
        if (options & (1u << OPTION_AUTO_REPEAT_BIT))
            flags |= AC_COMBAT_BAR_AUTO_REPEAT_OPTION;
        if (options & (1u << OPTION_USE_CHARGE_BIT))
            flags |= AC_COMBAT_BAR_USE_CHARGE_OPTION;

        out->flags = flags;
        out->attack_height = height;
        out->power_bar_mode = powerBarMode;
        out->desired_power = desired;
        out->charge_power = charge;
        out->requested_power = requested;
        out->queued_power = queued;
        return true;
    }

    // The spell part: the open tab, the eight favorite lists, their metadata and cooldowns. Only
    // the spell fields of `out` are written, and its own fault handler keeps a fault here from
    // costing the combat part (#3990). On any failure the caller clears what was written.
    AcActionBarCheck GatherSpellBar(uintptr_t base, uintptr_t spellUi, uintptr_t playerSystem,
                                    uintptr_t magicSystem, AcActionBar* out, bool* truncated) {
        __try {
            if (!IsReadableRange(spellUi, SPELL_UI_SUBMENUS +
                                 AC_ACTION_BAR_TAB_COUNT * SUBMENU_SIZE)) return AC_ACTION_BAR_CHECK_SPELL_UI;
            const uintptr_t tabView = *reinterpret_cast<uintptr_t*>(spellUi + SPELL_UI_TAB_VIEW);
            if (!tabView || !IsReadableRange(tabView, TABBED_SELECTED_ID + 4)) return AC_ACTION_BAR_CHECK_SPELL_UI;
            const uint32_t selectedElement = *reinterpret_cast<uint32_t*>(
                tabView + TABBED_SELECTED_ID);
            uint32_t activeTab = 0;
            if (selectedElement >= SPELL_TAB_FIRST_ID && selectedElement <= SPELL_TAB_LAST_ID) {
                activeTab = selectedElement - SPELL_TAB_FIRST_ID;
            } else if (selectedElement == SPELL_TAB_EIGHT_ID) {
                activeTab = 7;
            } else {
                return AC_ACTION_BAR_CHECK_SPELL_TAB;
            }
            out->active_tab = activeTab;
            out->tab_count = AC_ACTION_BAR_TAB_COUNT;

            uint32_t sourceTotal = 0;
            for (uint32_t tab = 0; tab < AC_ACTION_BAR_TAB_COUNT; ++tab) {
                const uintptr_t submenu = spellUi + SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE;
                const uint32_t submenuIndex = *reinterpret_cast<uint32_t*>(submenu + SUBMENU_INDEX);
                const uint32_t submenuCount = *reinterpret_cast<uint32_t*>(submenu + SUBMENU_COUNT);
                const uint32_t selectedSpell = *reinterpret_cast<uint32_t*>(submenu + SUBMENU_SELECTED);
                const uintptr_t list = playerSystem + PLAYER_FAVORITES + tab * PACKABLE_LIST_SIZE;
                if (!IsReadableRange(list, PACKABLE_LIST_SIZE)) return AC_ACTION_BAR_CHECK_FAVORITES;
                const uint32_t declared = *reinterpret_cast<uint32_t*>(list + LIST_COUNT);
                uintptr_t node = *reinterpret_cast<uintptr_t*>(list + LIST_HEAD);
                const uintptr_t tail = *reinterpret_cast<uintptr_t*>(list + LIST_TAIL);
                if (submenuIndex != tab || submenuCount != declared || declared > MAX_SOURCE_SPELLS ||
                    sourceTotal > MAX_SOURCE_SPELLS - declared ||
                    ((declared == 0) != (node == 0)) || ((declared == 0) != (tail == 0))) {
                    return AC_ACTION_BAR_CHECK_FAVORITES;
                }

                AcActionBarTab* tabOut = &out->tabs[tab];
                tabOut->first_spell = out->spell_count;
                tabOut->source_count = declared;
                tabOut->selected_spell_id = selectedSpell;
                uintptr_t last = 0;
                for (uint32_t i = 0; i < declared; ++i) {
                    if (!node || !IsReadableRange(node, 12)) return AC_ACTION_BAR_CHECK_FAVORITES;
                    const uint32_t spellId = *reinterpret_cast<uint32_t*>(node);
                    if (!spellId) return AC_ACTION_BAR_CHECK_FAVORITES;
                    if (out->spell_count < AC_ACTION_BAR_MAX_SPELLS) {
                        out->spells[out->spell_count].spell_id = spellId;
                        ++out->spell_count;
                        ++tabOut->copied_count;
                    } else {
                        *truncated = true;
                    }
                    last = node;
                    node = *reinterpret_cast<uintptr_t*>(node + FAVORITE_NODE_NEXT);
                }
                if (node || last != tail) return AC_ACTION_BAR_CHECK_FAVORITES;
                sourceTotal += declared;
            }
            out->source_spell_count = sourceTotal;
            if (!CaptureMetadata(magicSystem, out)) return AC_ACTION_BAR_CHECK_METADATA;
            if (!CaptureCooldowns(base, playerSystem, out)) return AC_ACTION_BAR_CHECK_COOLDOWNS;
            return AC_ACTION_BAR_CHECK_OK;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return AC_ACTION_BAR_CHECK_FAULT;
        }
    }

    // A spell part that did not read publishes as zeros, which is what readers check (#3990).
    void ClearSpellBar(AcActionBar* out) {
        out->active_tab = 0;
        out->tab_count = 0;
        out->spell_count = 0;
        out->source_spell_count = 0;
        memset(out->tabs, 0, sizeof(out->tabs));
        memset(out->spells, 0, sizeof(out->spells));
    }

    // Fills `out` (zeroed by the caller) and reports each part in `checks`. The bar is published
    // whenever its pane and mode read; each part's flag says whether that part did.
    void GatherActionBar(uintptr_t base, AcActionBar* out, AcActionBarChecks* checks) {
        checks->bar = AC_ACTION_BAR_CHECK_OK;
        checks->combat = AC_ACTION_BAR_CHECK_OK;
        checks->spells = AC_ACTION_BAR_CHECK_OK;
        bool combatWanted = false;
        bool truncated = false;
        __try {
            uintptr_t combatUi = 0, spellUi = 0, current = 0;
            if (!EnsurePanel(base, &combatUi, &spellUi, &current)) {
                checks->bar = AC_ACTION_BAR_CHECK_PANEL;
                return;
            }
            void* playerRaw = *reinterpret_cast<void**>(base + PLAYER_SYSTEM_RVA);
            void* magicRaw = *reinterpret_cast<void**>(base + MAGIC_SYSTEM_RVA);
            void* combatRaw = *reinterpret_cast<void**>(base + COMBAT_SYSTEM_RVA);
            const uintptr_t playerSystem = reinterpret_cast<uintptr_t>(playerRaw);
            const uintptr_t magicSystem = reinterpret_cast<uintptr_t>(magicRaw);
            const uintptr_t combatSystem = reinterpret_cast<uintptr_t>(combatRaw);
            if (!combatSystem || !IsReadableRange(combatSystem, COMBAT_MODE_OFFSET + 4)) {
                checks->bar = AC_ACTION_BAR_CHECK_COMBAT_SYSTEM;
                return;
            }

            const uint32_t mode = *reinterpret_cast<uint32_t*>(combatSystem + COMBAT_MODE_OFFSET);
            uint32_t presentation = AC_ACTION_BAR_PRESENTATION_NONE;
            if (mode == MODE_NONCOMBAT && current == 0) {
                presentation = AC_ACTION_BAR_PRESENTATION_NONE;
            } else if (mode == MODE_MELEE && current == combatUi) {
                presentation = AC_ACTION_BAR_PRESENTATION_MELEE;
            } else if (mode == MODE_MISSILE && current == combatUi) {
                presentation = AC_ACTION_BAR_PRESENTATION_MISSILE;
            } else if (mode == MODE_MAGIC && current == spellUi) {
                presentation = AC_ACTION_BAR_PRESENTATION_SPELL;
            } else {
                checks->bar = AC_ACTION_BAR_CHECK_PRESENTATION;
                return;
            }
            out->combat_mode = mode;
            out->presentation = presentation;

            const bool combatPresentation =
                presentation == AC_ACTION_BAR_PRESENTATION_MELEE ||
                presentation == AC_ACTION_BAR_PRESENTATION_MISSILE;
            const bool jumpPowerBar =
                IsReadableRange(combatSystem, COMBAT_POWERBAR_MODE + sizeof(uint32_t)) &&
                *reinterpret_cast<uint32_t*>(combatSystem + COMBAT_POWERBAR_MODE) ==
                    AC_POWER_BAR_JUMP;
            combatWanted = combatPresentation || jumpPowerBar;
            if (combatWanted) {
                // GatherCombatBar writes `out->combat` only on success, so a failure leaves it zero.
                if (!playerSystem) {
                    checks->combat = AC_ACTION_BAR_CHECK_PLAYER_SYSTEM;
                } else if (!GatherCombatBar(combatSystem, playerSystem, &out->combat)) {
                    checks->combat = AC_ACTION_BAR_CHECK_COMBAT_STATE;
                }
            }

            if (!playerSystem) {
                checks->spells = AC_ACTION_BAR_CHECK_PLAYER_SYSTEM;
            } else if (!magicSystem) {
                checks->spells = AC_ACTION_BAR_CHECK_MAGIC_SYSTEM;
            } else {
                checks->spells = static_cast<uint8_t>(
                    GatherSpellBar(base, spellUi, playerSystem, magicSystem, out, &truncated));
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            checks->bar = AC_ACTION_BAR_CHECK_FAULT;
        }
        if (checks->bar != AC_ACTION_BAR_CHECK_OK) return;
        if (checks->spells != AC_ACTION_BAR_CHECK_OK) ClearSpellBar(out);
        out->flags = AcActionBar_Flags(checks, combatWanted ? 1 : 0, truncated ? 1 : 0);
    }

    void LogChecks(const AcActionBarChecks& checks) {
        const int step = AcActionBarDiag_Step(&g_diag, &checks);
        if (step == AC_ACTION_BAR_DIAG_QUIET) return;
        if (checks.bar != AC_ACTION_BAR_CHECK_OK) {
            AcBridge_DiagLogf("action-bar: not published (%s)", AcActionBar_CheckName(checks.bar));
        } else {
            AcBridge_DiagLogf("action-bar: published; combat %s, spells %s",
                              AcActionBar_CheckName(checks.combat), AcActionBar_CheckName(checks.spells));
        }
        if (step == AC_ACTION_BAR_DIAG_LAST) {
            AcBridge_DiagLog("action-bar: further changes are not logged this session");
        }
    }

    void PublishIfChanged(AcBridgeShared* shared, const AcActionBar* value) {
        const uint8_t* nextPayload = reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t);
        const uint8_t* lastPayload = reinterpret_cast<const uint8_t*>(&g_last) + sizeof(uint32_t);
        const size_t payloadSize = sizeof(AcActionBar) - sizeof(uint32_t);
        if (g_everPublished && memcmp(nextPayload, lastPayload, payloadSize) == 0) return;
        AcActionBar* destination = &shared->action_bar;
        AcBridge_ActionBarBegin(destination);
        memcpy(reinterpret_cast<uint8_t*>(destination) + sizeof(uint32_t), nextPayload, payloadSize);
        AcBridge_ActionBarEnd(destination);
        g_last = *value;
        g_everPublished = true;
    }
}

void AcBridge_UpdateActionBar(AcBridgeShared* shared, bool inWorld) {
    if (!shared) return;
    memset(&g_scratch, 0, sizeof(g_scratch));
    if (inWorld) {
        HMODULE module = AcClientModule();
        if (module) {
            AcActionBarChecks checks{};
            GatherActionBar(reinterpret_cast<uintptr_t>(module), &g_scratch, &checks);
            if (checks.bar != AC_ACTION_BAR_CHECK_OK) memset(&g_scratch, 0, sizeof(g_scratch));
            LogChecks(checks);
        }
    }
    PublishIfChanged(shared, &g_scratch);
}

bool AcBridge_FindSpellBar(uintptr_t* outSpellUi, uint32_t* outOpenTab) {
    *outSpellUi = 0;
    *outOpenTab = 0;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t combatUi = 0, spellUi = 0, current = 0;
        if (!EnsurePanel(base, &combatUi, &spellUi, &current) || current != spellUi) return false;
        void* combatRaw = *reinterpret_cast<void**>(base + COMBAT_SYSTEM_RVA);
        if (!combatRaw || *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(combatRaw) +
                COMBAT_MODE_OFFSET) != MODE_MAGIC) return false;
        if (!IsReadableRange(spellUi, SPELL_UI_SUBMENUS + AC_ACTION_BAR_TAB_COUNT * SUBMENU_SIZE)) return false;
        const uintptr_t tabView = *reinterpret_cast<uintptr_t*>(spellUi + SPELL_UI_TAB_VIEW);
        if (!tabView || !IsReadableRange(tabView, TABBED_SELECTED_ID + 4)) return false;
        const uint32_t selectedElement = *reinterpret_cast<uint32_t*>(tabView + TABBED_SELECTED_ID);
        if (selectedElement >= SPELL_TAB_FIRST_ID && selectedElement <= SPELL_TAB_LAST_ID) {
            *outOpenTab = selectedElement - SPELL_TAB_FIRST_ID;
        } else if (selectedElement == SPELL_TAB_EIGHT_ID) {
            *outOpenTab = 7;
        } else {
            return false;
        }
        *outSpellUi = spellUi;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool AcBridge_ReadSpellMetadata(uint32_t spellId, AcActionBarSpell* out) {
    memset(out, 0, sizeof(*out));
    out->spell_id = spellId;
    HMODULE module = AcClientModule();
    if (!spellId || !module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        const uintptr_t magicSystem = *reinterpret_cast<uintptr_t*>(base + MAGIC_SYSTEM_RVA);
        if (!magicSystem || !IsReadableRange(magicSystem, MAGIC_SPELL_TABLE + 4)) return false;
        const uintptr_t table = *reinterpret_cast<uintptr_t*>(magicSystem + MAGIC_SPELL_TABLE);
        if (!table || !IsReadableRange(table, SPELL_TABLE_SIZE + 4)) return false;
        if (table != g_cachedSpellTable) ResetMetadataCache(table);
        for (uint32_t cached = 0; cached < g_metadataCacheCount; ++cached) {
            if (g_metadataCache[cached].spell_id == spellId) {
                // The cache holds the table's metadata alone (a bar's cooldowns go on its own copy).
                *out = g_metadataCache[cached];
                return true;
            }
        }
        const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(table + SPELL_TABLE_BUCKETS);
        const uint32_t size = *reinterpret_cast<uint32_t*>(table + SPELL_TABLE_SIZE);
        if (!buckets || size == 0 || size > MAX_SPELL_BUCKETS ||
            !IsReadableRange(buckets, (size_t)size * sizeof(uintptr_t))) return false;
        for (uint32_t bucket = 0; bucket < size; ++bucket) {
            uintptr_t node = *reinterpret_cast<uintptr_t*>(buckets + bucket * sizeof(uintptr_t));
            uint32_t guard = 0;
            while (node && guard++ < MAX_BUCKET_CHAIN) {
                if (!IsReadableRange(node, SPELL_NODE_NEXT + sizeof(uintptr_t))) return false;
                if (*reinterpret_cast<uint32_t*>(node) == spellId) {
                    if (!ReadMetadata(node + SPELL_NODE_DATA, out)) {
                        memset(out, 0, sizeof(*out));
                        out->spell_id = spellId;
                        return false;
                    }
                    StoreMetadata(*out);
                    return true;
                }
                node = *reinterpret_cast<uintptr_t*>(node + SPELL_NODE_NEXT);
            }
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        memset(out, 0, sizeof(*out));
        out->spell_id = spellId;
        return false;
    }
}

bool AcBridge_SelectFavoriteSpell(uint32_t spellId) {
    if (!spellId) return false;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t combatUi = 0, spellUi = 0, current = 0;
        if (!EnsurePanel(base, &combatUi, &spellUi, &current) || current != spellUi) return false;
        void* combatRaw = *reinterpret_cast<void**>(base + COMBAT_SYSTEM_RVA);
        void* playerRaw = *reinterpret_cast<void**>(base + PLAYER_SYSTEM_RVA);
        if (!combatRaw || !playerRaw ||
            *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(combatRaw) +
                COMBAT_MODE_OFFSET) != MODE_MAGIC) return false;

        const uintptr_t tabView = *reinterpret_cast<uintptr_t*>(spellUi + SPELL_UI_TAB_VIEW);
        if (!tabView || !IsReadableRange(tabView, TABBED_SELECTED_ID + 4)) return false;
        const uint32_t selectedElement = *reinterpret_cast<uint32_t*>(tabView + TABBED_SELECTED_ID);
        uint32_t activeTab;
        if (selectedElement >= SPELL_TAB_FIRST_ID && selectedElement <= SPELL_TAB_LAST_ID) {
            activeTab = selectedElement - SPELL_TAB_FIRST_ID;
        } else if (selectedElement == SPELL_TAB_EIGHT_ID) {
            activeTab = 7;
        } else {
            return false;
        }

        const uintptr_t submenu = spellUi + SPELL_UI_SUBMENUS + activeTab * SUBMENU_SIZE;
        const uintptr_t list = reinterpret_cast<uintptr_t>(playerRaw) + PLAYER_FAVORITES +
            activeTab * PACKABLE_LIST_SIZE;
        if (!IsReadableRange(submenu, SUBMENU_SIZE) ||
            !IsReadableRange(list, PACKABLE_LIST_SIZE)) return false;
        const uint32_t declared = *reinterpret_cast<uint32_t*>(list + LIST_COUNT);
        if (declared == 0 || declared > MAX_SOURCE_SPELLS ||
            *reinterpret_cast<uint32_t*>(submenu + SUBMENU_INDEX) != activeTab ||
            *reinterpret_cast<uint32_t*>(submenu + SUBMENU_COUNT) != declared) return false;

        uintptr_t node = *reinterpret_cast<uintptr_t*>(list + LIST_HEAD);
        const uintptr_t tail = *reinterpret_cast<uintptr_t*>(list + LIST_TAIL);
        bool found = false;
        uintptr_t last = 0;
        for (uint32_t i = 0; i < declared; ++i) {
            if (!node || !IsReadableRange(node, 12)) return false;
            found |= *reinterpret_cast<uint32_t*>(node) == spellId;
            last = node;
            node = *reinterpret_cast<uintptr_t*>(node + FAVORITE_NODE_NEXT);
        }
        if (node || last != tail || !found) return false;
        reinterpret_cast<SetSelectedSpellFn>(base + SET_SELECTED_RVA)(
            reinterpret_cast<void*>(submenu), spellId);
        return *reinterpret_cast<uint32_t*>(submenu + SUBMENU_SELECTED) == spellId;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---------------------------------------------------------------------------
// v112 spell-favorite editing (ADR 0035 P1, #2191; re/offsets/action-bar.md "Editing favorites").
// One request per tick, on this EndScene thread, before the action bar is captured, so the edit
// reaches UE in this frame's snapshot. Policy: spell_favorite_channel.h.
// ---------------------------------------------------------------------------

static const uint32_t ADD_SPELL_SHORTCUT_RVA = 0x0C7F10;     // gmSpellcastingUI::AddSpellShortcut
static const uint32_t REMOVE_SPELL_FROM_MENU_RVA = 0x0C74E0; // SpellCastSubMenu::RemoveSpellFromMenu
static const uint32_t GET_ATTRIBUTE_INT_RVA = 0x060B30;      // UIElement::GetAttribute_Int
static const uint32_t SUBMENU_ITEM_LIST = 0x04;
static const uint32_t ITEM_LIST_SLOT_COUNT = 0x610;          // UIElement_ListBox::m_listItems.m_num
static const uint32_t ITEM_LIST_FILL_ATTRIBUTE = 0x10000015; // -1: the list grows with no slot limit

// v116 tab selection (#2227; re/offsets/action-bar.md "Selecting a tab"): the three calls retail's
// FirstSpellTab notice makes, with the tab's button id.
static const uint32_t PANEL_OPEN_TAB_RVA = 0x06C110;          // UIElement_Panel::OpenTab
static const uint32_t UPDATE_ENDOWMENT_ICON_RVA = 0x0C6D10;   // gmSpellcastingUI::UpdateEndowmentIcon
static const uint32_t UPDATE_CAST_TOOLTIP_RVA = 0x0C7620;     // gmSpellcastingUI::UpdateCastButtonTooltip

// v119 append to another tab (#2196; re/offsets/action-bar.md "Dropping on a tab number"): retail's
// drop on a tab number, HandleDropRelease's call on THAT tab's submenu, then the two refreshes above.
static const uint32_t SUBMENU_ADD_FAVORITE_RVA = 0x0C7C50;    // SpellCastSubMenu::AddFavorite

// Prologues checked once before the first call; a mismatch turns the feature off for the session.
static const uint8_t ADD_SPELL_SHORTCUT_PROLOGUE[] = {
    0x8B, 0x44, 0x24, 0x0C, 0x8B, 0x54, 0x24, 0x04, 0x56, 0x8B, 0xF1};
static const uint8_t REMOVE_SPELL_FROM_MENU_PROLOGUE[] = {
    0x8B, 0x44, 0x24, 0x04, 0x85, 0xC0, 0x57, 0x8B, 0xF9};
static const uint8_t GET_ATTRIBUTE_INT_PROLOGUE[] = {
    0x83, 0xEC, 0x0C, 0x8B, 0x01, 0x53, 0x56, 0x8B, 0x74, 0x24, 0x18};

static const uint8_t PANEL_OPEN_TAB_PROLOGUE[] = {
    0x53, 0x57, 0x8B, 0x7C, 0x24, 0x0C, 0x33, 0xD2, 0x8B, 0xC7, 0xF7, 0xB1, 0x5C, 0x06, 0x00, 0x00};
static const uint8_t UPDATE_ENDOWMENT_ICON_PROLOGUE[] = {
    0x81, 0xEC, 0x30, 0x01, 0x00, 0x00, 0x55, 0x56, 0x8B, 0xF1};
static const uint8_t UPDATE_CAST_TOOLTIP_PROLOGUE[] = {
    0x81, 0xEC, 0xA8, 0x00, 0x00, 0x00, 0x56, 0x8B, 0xF1};

// Live 2026-10-01: sub esp, 134h; push ebx; push ebp; push esi; push edi (and ret 0Ch).
static const uint8_t SUBMENU_ADD_FAVORITE_PROLOGUE[] = {
    0x81, 0xEC, 0x34, 0x01, 0x00, 0x00, 0x53, 0x55, 0x56, 0x57};

static SpellFavoriteChannel g_favoriteChannel;
static int g_favoriteFeature = 0;  // 0 unchecked, 1 on, -1 off for this session
static int g_tabSelectFeature = 0; // the same, for SELECT_TAB (its own calls, so its own switch)
static int g_tabAppendFeature = 0; // the same, for APPEND_TO_TAB
static int g_placeInTabFeature = 0; // the same, for PLACE_IN_TAB
static uint32_t g_favoriteIds[MAX_SOURCE_SPELLS]{};
static uint32_t g_targetIds[MAX_SOURCE_SPELLS]{};  // APPEND_TO_TAB / PLACE_IN_TAB: the target tab's favorites
static uint32_t g_sourceIds[MAX_SOURCE_SPELLS]{};  // PLACE_IN_TAB: the source tab's favorites

static bool PrologueMatches(uintptr_t address, const uint8_t* expected, size_t size) {
    __try {
        if (!IsReadableRange(address, size)) return false;
        return memcmp(reinterpret_cast<const void*>(address), expected, size) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// One tab's favorites (PlayerModule list `tab`) copied into ids, when the list walks cleanly and the
// tab's submenu agrees with it (tab index, spell count). Callers hold the SEH guard.
static bool ReadTabFavorites(uintptr_t spellUi, uintptr_t player, uint32_t tab, uint32_t* ids, uint32_t* outCount) {
    if (!IsReadableRange(spellUi, SPELL_UI_SUBMENUS + AC_ACTION_BAR_TAB_COUNT * SUBMENU_SIZE)) return false;
    const uintptr_t submenu = spellUi + SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE;
    const uintptr_t list = player + PLAYER_FAVORITES + tab * PACKABLE_LIST_SIZE;
    if (!IsReadableRange(list, PACKABLE_LIST_SIZE)) return false;
    const uint32_t declared = *reinterpret_cast<uint32_t*>(list + LIST_COUNT);
    if (declared > MAX_SOURCE_SPELLS ||
        *reinterpret_cast<uint32_t*>(submenu + SUBMENU_INDEX) != tab ||
        *reinterpret_cast<uint32_t*>(submenu + SUBMENU_COUNT) != declared) return false;
    uintptr_t node = *reinterpret_cast<uintptr_t*>(list + LIST_HEAD);
    const uintptr_t tail = *reinterpret_cast<uintptr_t*>(list + LIST_TAIL);
    if ((declared == 0) != (node == 0) || (declared == 0) != (tail == 0)) return false;
    uintptr_t last = 0;
    for (uint32_t i = 0; i < declared; ++i) {
        if (!node || !IsReadableRange(node, 12)) return false;
        ids[i] = *reinterpret_cast<uint32_t*>(node);
        last = node;
        node = *reinterpret_cast<uintptr_t*>(node + FAVORITE_NODE_NEXT);
    }
    if (node || last != tail) return false;
    *outCount = declared;
    return true;
}

// The open tab as the native edit sees it: magic stance with the spell bar shown, the open tab, its
// submenu, and its favorites copied into ids (the validation AcBridge_SelectFavoriteSpell makes).
static bool ReadOpenSpellTab(uintptr_t base, uintptr_t* outSpellUi, uintptr_t* outSubmenu,
                             uint32_t* outTab, uint32_t* ids, uint32_t* outCount) {
    __try {
        uintptr_t combatUi = 0, spellUi = 0, current = 0;
        if (!EnsurePanel(base, &combatUi, &spellUi, &current) || current != spellUi) return false;
        void* combatRaw = *reinterpret_cast<void**>(base + COMBAT_SYSTEM_RVA);
        void* playerRaw = *reinterpret_cast<void**>(base + PLAYER_SYSTEM_RVA);
        if (!combatRaw || !playerRaw ||
            !IsReadableRange(reinterpret_cast<uintptr_t>(combatRaw), COMBAT_MODE_OFFSET + 4) ||
            *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(combatRaw) +
                COMBAT_MODE_OFFSET) != MODE_MAGIC) return false;
        if (!IsReadableRange(spellUi, SPELL_UI_SUBMENUS + AC_ACTION_BAR_TAB_COUNT * SUBMENU_SIZE)) return false;
        const uintptr_t tabView = *reinterpret_cast<uintptr_t*>(spellUi + SPELL_UI_TAB_VIEW);
        if (!tabView || !IsReadableRange(tabView, TABBED_SELECTED_ID + 4)) return false;
        const uint32_t selectedElement = *reinterpret_cast<uint32_t*>(tabView + TABBED_SELECTED_ID);
        uint32_t activeTab;
        if (selectedElement >= SPELL_TAB_FIRST_ID && selectedElement <= SPELL_TAB_LAST_ID) {
            activeTab = selectedElement - SPELL_TAB_FIRST_ID;
        } else if (selectedElement == SPELL_TAB_EIGHT_ID) {
            activeTab = 7;
        } else {
            return false;
        }
        uint32_t declared = 0;
        if (!ReadTabFavorites(spellUi, reinterpret_cast<uintptr_t>(playerRaw), activeTab, ids, &declared)) {
            return false;
        }
        *outSpellUi = spellUi;
        *outSubmenu = spellUi + SPELL_UI_SUBMENUS + activeTab * SUBMENU_SIZE;
        *outTab = activeTab;
        *outCount = declared;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The player's favorites on any tab 0..7, open or not, copied into ids, checked against that tab's
// submenu (its tab index and spell count must agree with the list).
static bool ReadSpellTabFavorites(uintptr_t base, uintptr_t spellUi, uint32_t tab, uint32_t* ids, uint32_t* outCount) {
    __try {
        void* playerRaw = *reinterpret_cast<void**>(base + PLAYER_SYSTEM_RVA);
        if (!playerRaw || !spellUi || tab >= AC_ACTION_BAR_TAB_COUNT) return false;
        return ReadTabFavorites(spellUi, reinterpret_cast<uintptr_t>(playerRaw), tab, ids, outCount);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The three calls go through an explicit ESP save/restore (the frida-probe skill's port rule): their
// stack cleanup (ret 0Ch, ret 4, ret 8) is read from the disassembly, not from a symbol.
static void CallAddSpellShortcut(uintptr_t fn, uintptr_t spellUi, uint32_t spellId, int32_t position) {
    volatile uint32_t savedEsp = 0;
    const uint32_t allowReplace = 1u;  // retail's drop path: HandleDropRelease passes true
    __asm {
        mov  savedEsp, esp
        push allowReplace
        push position
        push spellId
        mov  ecx, spellUi
        call fn
        mov  esp, savedEsp
    }
}

static int32_t CallRemoveSpellFromMenu(uintptr_t fn, uintptr_t submenu, uint32_t spellId) {
    int32_t result = -1;
    volatile uint32_t savedEsp = 0;
    __asm {
        mov  savedEsp, esp
        push spellId
        mov  ecx, submenu
        call fn
        mov  esp, savedEsp
        mov  result, eax
    }
    return result;
}

static uint32_t CallGetAttributeInt(uintptr_t fn, uintptr_t element, uint32_t attribute, int32_t* outValue) {
    uint32_t found = 0;
    volatile uint32_t savedEsp = 0;
    __asm {
        mov  savedEsp, esp
        push outValue
        push attribute
        mov  ecx, element
        call fn
        mov  esp, savedEsp
        movzx eax, al
        mov  found, eax
    }
    return found;
}

static uint32_t CallPanelOpenTab(uintptr_t fn, uintptr_t panel, uint32_t tabButtonId) {
    uint32_t opened = 0;
    volatile uint32_t savedEsp = 0;
    __asm {
        mov  savedEsp, esp
        push tabButtonId
        mov  ecx, panel
        call fn
        mov  esp, savedEsp
        movzx eax, al
        mov  opened, eax
    }
    return opened;
}

static void CallSpellUiRefresh(uintptr_t fn, uintptr_t spellUi) {
    volatile uint32_t savedEsp = 0;
    __asm {
        mov  savedEsp, esp
        mov  ecx, spellUi
        call fn
        mov  esp, savedEsp
    }
}

// position -1 is retail's drop on a tab number (an append); v133 PLACE_IN_TAB passes an explicit one.
static void CallSubmenuAddFavorite(uintptr_t fn, uintptr_t submenu, uint32_t spellId, int32_t position) {
    volatile uint32_t savedEsp = 0;
    const uint32_t allowReplace = 1u;  // as HandleDropRelease passes it
    __asm {
        mov  savedEsp, esp
        push allowReplace
        push position
        push spellId
        mov  ecx, submenu
        call fn
        mov  esp, savedEsp
    }
}

// APPEND_TO_TAB's guarded calls, retail's drop on a tab number: AddFavorite on the target submenu,
// then the cast-state refresh. false: a fault (the feature turns off).
static bool ApplyTabAppend(uintptr_t base, uintptr_t spellUi, uint32_t tab, uint32_t spellId) {
    __try {
        CallSubmenuAddFavorite(base + SUBMENU_ADD_FAVORITE_RVA, spellUi + SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE,
            spellId, -1);
        CallSpellUiRefresh(base + UPDATE_ENDOWMENT_ICON_RVA, spellUi);
        CallSpellUiRefresh(base + UPDATE_CAST_TOOLTIP_RVA, spellUi);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// One guarded SpellCastSubMenu::AddFavorite. false: it faulted.
static bool TryAddFavorite(uintptr_t base, uintptr_t spellUi, uint32_t tab, uint32_t spellId, int32_t position) {
    __try {
        CallSubmenuAddFavorite(base + SUBMENU_ADD_FAVORITE_RVA, spellUi + SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE,
            spellId, position);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// PLACE_IN_TAB's calls, retail's drag between tabs (S0, re/offsets/action-bar.md "Split spell bars"):
// RemoveSpellFromMenu on the source submenu when there is one (0x1E4), then AddFavorite on the target
// submenu at the position (0x1E3), then the cast-state refresh, each stage guarded on its own. false: a
// fault. When the add faults after the remove went, the target is read back and, if it does not hold
// the spell, the spell goes back to its source index, so a fault never drops it from both tabs.
static bool ApplyPlaceInTab(uintptr_t base, uintptr_t spellUi, const SpellFavoritePlaceInTabPlan& plan, uint32_t tab,
                            uint32_t spellId) {
    if (plan.has_source) {
        int32_t removedAt = -1;
        __try {
            removedAt = CallRemoveSpellFromMenu(base + REMOVE_SPELL_FROM_MENU_RVA,
                spellUi + SPELL_UI_SUBMENUS + plan.source_tab * SUBMENU_SIZE, spellId);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        if (removedAt < 0) {
            return false;  // the submenu did not hold it after all: add nothing, so no copy is left on both
        }
    }
    if (!TryAddFavorite(base, spellUi, tab, spellId, static_cast<int32_t>(plan.target.native_position))) {
        uint32_t targetCount = 0;
        const bool targetHolds = ReadSpellTabFavorites(base, spellUi, tab, g_targetIds, &targetCount) &&
            AcSpellFavorite_IndexOf(g_targetIds, targetCount, spellId) >= 0;
        uint32_t sourceCount = 0;
        const bool sourceHolds = plan.has_source &&
            ReadSpellTabFavorites(base, spellUi, plan.source_tab, g_sourceIds, &sourceCount) &&
            AcSpellFavorite_IndexOf(g_sourceIds, sourceCount, spellId) >= 0;
        if (plan.has_source && !targetHolds && !sourceHolds) {
            TryAddFavorite(base, spellUi, plan.source_tab, spellId, plan.source_index);
        }
        return false;
    }
    __try {
        CallSpellUiRefresh(base + UPDATE_ENDOWMENT_ICON_RVA, spellUi);
        CallSpellUiRefresh(base + UPDATE_CAST_TOOLTIP_RVA, spellUi);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// SELECT_TAB's guarded calls: OpenTab on the tab view, then the cast-state refresh retail's tab
// notices make. false: a fault (the feature turns off). *outOpened: OpenTab's answer.
static bool ApplyTabSelect(uintptr_t base, uintptr_t spellUi, uint32_t tab, bool* outOpened) {
    *outOpened = false;
    __try {
        const uintptr_t tabView = *reinterpret_cast<uintptr_t*>(spellUi + SPELL_UI_TAB_VIEW);
        const uint32_t buttonId = AcSpellTab_ButtonId(tab);
        if (!tabView || !buttonId) return true;
        *outOpened = CallPanelOpenTab(base + PANEL_OPEN_TAB_RVA, tabView, buttonId) != 0;
        if (*outOpened) {
            CallSpellUiRefresh(base + UPDATE_ENDOWMENT_ICON_RVA, spellUi);
            CallSpellUiRefresh(base + UPDATE_CAST_TOOLTIP_RVA, spellUi);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Whether a tab's item list (the open one's, or v119 a closed one's) can take one more spell without
// InsertSpellShortcut's null-item branch (it returns no item when the list has no trailing empty slot
// AND a slot limit, and AddFavorite then uses that null item). Live: every tab's list reports -1, no
// limit; a closed tab's list has no trailing empty slot, so it passes on that attribute.
static bool TabListTakesInsert(uintptr_t base, uintptr_t submenu, uint32_t count) {
    __try {
        const uintptr_t itemList = *reinterpret_cast<uintptr_t*>(submenu + SUBMENU_ITEM_LIST);
        if (!itemList || !IsReadableRange(itemList, ITEM_LIST_SLOT_COUNT + 4)) return false;
        if (*reinterpret_cast<uint32_t*>(itemList + ITEM_LIST_SLOT_COUNT) > count) return true;
        int32_t limit = 0;
        return CallGetAttributeInt(base + GET_ATTRIBUTE_INT_RVA, itemList, ITEM_LIST_FILL_ATTRIBUTE, &limit) &&
            limit == -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// One guarded native call. false: it faulted (the client may be half-edited; the feature turns off).
static bool ApplyFavoriteCall(uintptr_t base, uint32_t op, uintptr_t spellUi, uintptr_t submenu,
                              uint32_t spellId, uint32_t position) {
    __try {
        if (op == AC_SPELL_FAVORITE_OP_PLACE) {
            CallAddSpellShortcut(base + ADD_SPELL_SHORTCUT_RVA, spellUi, spellId, static_cast<int32_t>(position));
        } else {
            CallRemoveSpellFromMenu(base + REMOVE_SPELL_FROM_MENU_RVA, submenu, spellId);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void WriteSpellFavoriteAck(AcBridgeShared* shared, uint32_t seq, uint32_t op, uint32_t spellId,
                                  uint32_t tab, uint32_t position, uint32_t result,
                                  int32_t observedIndex, uint32_t observedCount) {
    AcSpellFavoriteAck* ack = &shared->spell_favorite_ack;
    AcBridge_SpellFavoriteAckBegin(ack);
    ack->bridge_epoch = shared->inventory_extension.header.bridge_epoch;
    ack->request_seq = seq;
    ack->op = op;
    ack->spell_id = spellId;
    ack->tab = tab;
    ack->position = position;
    ack->result = result;
    ack->observed_index = observedIndex;
    ack->observed_count = observedCount;
    ack->_reserved[0] = 0;
    ack->_reserved[1] = 0;
    AcBridge_SpellFavoriteAckEnd(ack);
}

// v116 SELECT_TAB (#2227): open `tab` with retail's own calls, then read the open tab back.
static void TickSpellTabSelect(AcBridgeShared* shared, uintptr_t base, uint32_t playerIid, uint32_t seq,
                               uint32_t tab) {
    if (g_tabSelectFeature == 0) {
        g_tabSelectFeature =
            PrologueMatches(base + PANEL_OPEN_TAB_RVA, PANEL_OPEN_TAB_PROLOGUE, sizeof(PANEL_OPEN_TAB_PROLOGUE)) &&
            PrologueMatches(base + UPDATE_ENDOWMENT_ICON_RVA, UPDATE_ENDOWMENT_ICON_PROLOGUE,
                sizeof(UPDATE_ENDOWMENT_ICON_PROLOGUE)) &&
            PrologueMatches(base + UPDATE_CAST_TOOLTIP_RVA, UPDATE_CAST_TOOLTIP_PROLOGUE,
                sizeof(UPDATE_CAST_TOOLTIP_PROLOGUE)) ? 1 : -1;
    }
    SpellFavoriteState state{};
    state.available = g_tabSelectFeature > 0;
    state.in_world = playerIid != 0;
    uintptr_t spellUi = 0, submenu = 0;
    if (state.available && state.in_world) {
        state.spell_presentation = ReadOpenSpellTab(base, &spellUi, &submenu, &state.active_tab,
            g_favoriteIds, &state.count);
    }
    uint32_t result = AcSpellTab_Plan(tab, state);
    int32_t observedTab = state.spell_presentation ? static_cast<int32_t>(state.active_tab) : -1;
    uint32_t observedCount = state.spell_presentation ? state.count : 0u;
    if (result == AC_SPELL_FAVORITE_RESULT_NONE) {
        bool opened = false;
        if (!ApplyTabSelect(base, spellUi, tab, &opened)) {
            result = AC_SPELL_FAVORITE_RESULT_FAULTED;
            observedTab = -1;
            observedCount = 0;
        } else {
            uintptr_t afterUi = 0, afterSubmenu = 0;
            uint32_t afterTab = 0, afterCount = 0;
            const bool readable = ReadOpenSpellTab(base, &afterUi, &afterSubmenu, &afterTab,
                g_favoriteIds, &afterCount);
            result = AcSpellTab_PostCheck(tab, opened, readable, afterTab);
            observedTab = readable ? static_cast<int32_t>(afterTab) : -1;
            observedCount = readable ? afterCount : 0u;
        }
        if (result == AC_SPELL_FAVORITE_RESULT_FAULTED) {
            g_tabSelectFeature = -1;  // never drive a tab view this channel no longer understands
        }
    }
    WriteSpellFavoriteAck(shared, seq, AC_SPELL_FAVORITE_OP_SELECT_TAB, 0, tab, 0, result, observedTab,
        observedCount);
}

// v119 APPEND_TO_TAB (#2196): append spellId to `tab` (not the open tab) with retail's own calls,
// then read both tabs back: the target must have gained it last and the open tab must not have moved.
static void TickSpellTabAppend(AcBridgeShared* shared, uintptr_t base, uint32_t playerIid, uint32_t seq,
                               uint32_t spellId, uint32_t tab, uint32_t expectedCount) {
    if (g_tabAppendFeature == 0) {
        g_tabAppendFeature =
            PrologueMatches(base + SUBMENU_ADD_FAVORITE_RVA, SUBMENU_ADD_FAVORITE_PROLOGUE,
                sizeof(SUBMENU_ADD_FAVORITE_PROLOGUE)) &&
            PrologueMatches(base + UPDATE_ENDOWMENT_ICON_RVA, UPDATE_ENDOWMENT_ICON_PROLOGUE,
                sizeof(UPDATE_ENDOWMENT_ICON_PROLOGUE)) &&
            PrologueMatches(base + UPDATE_CAST_TOOLTIP_RVA, UPDATE_CAST_TOOLTIP_PROLOGUE,
                sizeof(UPDATE_CAST_TOOLTIP_PROLOGUE)) &&
            PrologueMatches(base + GET_ATTRIBUTE_INT_RVA, GET_ATTRIBUTE_INT_PROLOGUE,
                sizeof(GET_ATTRIBUTE_INT_PROLOGUE)) ? 1 : -1;
    }
    SpellFavoriteState state{};
    state.available = g_tabAppendFeature > 0;
    state.in_world = playerIid != 0;
    state.learned = 1;
    uintptr_t spellUi = 0, openSubmenu = 0;
    uint32_t openCount = 0;
    if (state.available && state.in_world && tab < AC_ACTION_BAR_TAB_COUNT) {
        // The open tab (magic stance, the bar shown), then the target's own list.
        state.spell_presentation = ReadOpenSpellTab(base, &spellUi, &openSubmenu, &state.active_tab,
                g_favoriteIds, &openCount) &&
            ReadSpellTabFavorites(base, spellUi, tab, g_targetIds, &state.count);
        state.ids = g_targetIds;
        if (state.spell_presentation) {
            state.learned = AcBridge_IsSpellLearned(base, playerIid, spellId);
        }
    }
    SpellFavoritePlanResult plan = AcSpellFavorite_PlanAppend(spellId, tab, expectedCount, state);
    if (plan.result == AC_SPELL_FAVORITE_RESULT_NONE &&
        !TabListTakesInsert(base, spellUi + SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE, state.count)) {
        plan.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
    }
    uint32_t result = plan.result;
    int32_t observedIndex = plan.current_index;
    uint32_t observedCount = state.count;
    if (result == AC_SPELL_FAVORITE_RESULT_NONE) {
        if (!ApplyTabAppend(base, spellUi, tab, spellId)) {
            result = AC_SPELL_FAVORITE_RESULT_FAULTED;
            observedIndex = -1;
            observedCount = 0;
        } else {
            uintptr_t afterUi = 0, afterSubmenu = 0;
            uint32_t afterOpenTab = 0, afterOpenCount = 0, afterCount = 0;
            const bool openUnchanged = ReadOpenSpellTab(base, &afterUi, &afterSubmenu, &afterOpenTab,
                    g_favoriteIds, &afterOpenCount) &&
                afterOpenTab == state.active_tab && afterOpenCount == openCount;
            const bool readable = ReadSpellTabFavorites(base, spellUi, tab, g_targetIds, &afterCount);
            result = AcSpellFavorite_PostCheckAppend(spellId, plan, g_targetIds, afterCount, readable, openUnchanged);
            observedIndex = readable ? AcSpellFavorite_IndexOf(g_targetIds, afterCount, spellId) : -1;
            observedCount = readable ? afterCount : 0u;
        }
        if (result == AC_SPELL_FAVORITE_RESULT_FAULTED) {
            g_tabAppendFeature = -1;  // never edit a tab this channel no longer understands
        }
    }
    WriteSpellFavoriteAck(shared, seq, AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, spellId, tab, 0, result,
        observedIndex, observedCount);
}

// v133 PLACE_IN_TAB (#2590): place spellId on `tab` (open or not) at `position`, first removing it from
// the source tab when there is one, then read the target, the source and the open tab back. Everything
// that can refuse (staleness, presence, learned, the target's capacity) is decided before the remove.
static void TickSpellPlaceInTab(AcBridgeShared* shared, uintptr_t base, uint32_t playerIid, uint32_t seq,
                                uint32_t spellId, uint32_t tab, uint32_t position, uint32_t expectedCount,
                                uint32_t sourceTabPlusOne) {
    if (g_placeInTabFeature == 0) {
        g_placeInTabFeature =
            PrologueMatches(base + SUBMENU_ADD_FAVORITE_RVA, SUBMENU_ADD_FAVORITE_PROLOGUE,
                sizeof(SUBMENU_ADD_FAVORITE_PROLOGUE)) &&
            PrologueMatches(base + REMOVE_SPELL_FROM_MENU_RVA, REMOVE_SPELL_FROM_MENU_PROLOGUE,
                sizeof(REMOVE_SPELL_FROM_MENU_PROLOGUE)) &&
            PrologueMatches(base + UPDATE_ENDOWMENT_ICON_RVA, UPDATE_ENDOWMENT_ICON_PROLOGUE,
                sizeof(UPDATE_ENDOWMENT_ICON_PROLOGUE)) &&
            PrologueMatches(base + UPDATE_CAST_TOOLTIP_RVA, UPDATE_CAST_TOOLTIP_PROLOGUE,
                sizeof(UPDATE_CAST_TOOLTIP_PROLOGUE)) &&
            PrologueMatches(base + GET_ATTRIBUTE_INT_RVA, GET_ATTRIBUTE_INT_PROLOGUE,
                sizeof(GET_ATTRIBUTE_INT_PROLOGUE)) ? 1 : -1;
    }
    SpellFavoriteState state{};
    state.available = g_placeInTabFeature > 0;
    state.in_world = playerIid != 0;
    state.learned = 1;
    uintptr_t spellUi = 0, openSubmenu = 0;
    uint32_t openCount = 0, sourceCount = 0;
    bool sourceReadable = false;
    const bool hasSource = sourceTabPlusOne != 0;
    const uint32_t sourceTab = hasSource ? sourceTabPlusOne - 1u : 0u;
    if (state.available && state.in_world && tab < AC_ACTION_BAR_TAB_COUNT &&
        (!hasSource || (sourceTab < AC_ACTION_BAR_TAB_COUNT && sourceTab != tab))) {
        // The open tab (magic stance, the bar shown), then the target's and the source's own lists.
        state.spell_presentation = ReadOpenSpellTab(base, &spellUi, &openSubmenu, &state.active_tab,
                g_favoriteIds, &openCount) &&
            ReadSpellTabFavorites(base, spellUi, tab, g_targetIds, &state.count);
        state.ids = g_targetIds;
        if (state.spell_presentation && hasSource) {
            sourceReadable = ReadSpellTabFavorites(base, spellUi, sourceTab, g_sourceIds, &sourceCount);
        }
        if (state.spell_presentation) {
            state.learned = AcBridge_IsSpellLearned(base, playerIid, spellId);
        }
    }
    SpellFavoritePlaceInTabPlan plan = AcSpellFavorite_PlanPlaceInTab(spellId, tab, position, expectedCount,
        sourceTabPlusOne, state, g_sourceIds, sourceCount, sourceReadable);
    if (plan.target.result == AC_SPELL_FAVORITE_RESULT_NONE &&
        !TabListTakesInsert(base, spellUi + SPELL_UI_SUBMENUS + tab * SUBMENU_SIZE, state.count)) {
        plan.target.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;  // refused before the source's remove
    }
    uint32_t result = plan.target.result;
    int32_t observedIndex = plan.target.current_index;
    uint32_t observedCount = state.count;
    if (result == AC_SPELL_FAVORITE_RESULT_NONE) {
        if (!ApplyPlaceInTab(base, spellUi, plan, tab, spellId)) {
            // Faulted (the feature turns off); the ack still says where the target stands now.
            uint32_t afterCount = 0;
            const bool readable = ReadSpellTabFavorites(base, spellUi, tab, g_targetIds, &afterCount);
            result = AC_SPELL_FAVORITE_RESULT_FAULTED;
            observedIndex = readable ? AcSpellFavorite_IndexOf(g_targetIds, afterCount, spellId) : -1;
            observedCount = readable ? afterCount : 0u;
        } else {
            uintptr_t afterUi = 0, afterSubmenu = 0;
            uint32_t afterOpenTab = 0, afterOpenCount = 0, afterCount = 0, afterSourceCount = 0;
            const bool openUnchanged = ReadOpenSpellTab(base, &afterUi, &afterSubmenu, &afterOpenTab,
                    g_favoriteIds, &afterOpenCount) && afterOpenTab == state.active_tab;
            const bool readable = ReadSpellTabFavorites(base, spellUi, tab, g_targetIds, &afterCount);
            const bool afterSourceReadable = hasSource &&
                ReadSpellTabFavorites(base, spellUi, sourceTab, g_sourceIds, &afterSourceCount);
            result = AcSpellFavorite_PostCheckPlaceInTab(spellId, plan, g_targetIds, afterCount, readable,
                g_sourceIds, afterSourceCount, afterSourceReadable, openUnchanged);
            observedIndex = readable ? AcSpellFavorite_IndexOf(g_targetIds, afterCount, spellId) : -1;
            observedCount = readable ? afterCount : 0u;
        }
        if (result == AC_SPELL_FAVORITE_RESULT_FAULTED) {
            g_placeInTabFeature = -1;  // never edit a tab this channel no longer understands
        }
    }
    WriteSpellFavoriteAck(shared, seq, AC_SPELL_FAVORITE_OP_PLACE_IN_TAB, spellId, tab, position, result,
        observedIndex, observedCount);
}

void AcBridge_TickSpellFavoriteOperations(AcBridgeShared* shared, uint32_t playerIid) {
    if (!shared) return;
    HMODULE module = AcClientModule();
    if (!module) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);

    // A stable copy of the request: the seq even and unchanged across the payload read.
    volatile AcSpellFavoriteRequest* request = &shared->spell_favorite_request;
    const uint32_t seq = request->seq;
    if (seq & 1u) return;
    _ReadWriteBarrier();
    const uint32_t op = request->op;
    const uint32_t spellId = request->spell_id;
    const uint32_t tab = request->tab;
    const uint32_t position = request->position;
    const uint32_t expectedCount = request->expected_tab_count;
    const uint32_t sourceTabPlusOne = request->source_tab_plus_one;
    _ReadWriteBarrier();
    if (request->seq != seq || !g_favoriteChannel.Consume(seq)) return;

    if (op == AC_SPELL_FAVORITE_OP_SELECT_TAB) {
        TickSpellTabSelect(shared, base, playerIid, seq, tab);
        return;
    }
    if (op == AC_SPELL_FAVORITE_OP_APPEND_TO_TAB) {
        TickSpellTabAppend(shared, base, playerIid, seq, spellId, tab, expectedCount);
        return;
    }
    if (op == AC_SPELL_FAVORITE_OP_PLACE_IN_TAB) {
        TickSpellPlaceInTab(shared, base, playerIid, seq, spellId, tab, position, expectedCount, sourceTabPlusOne);
        return;
    }

    if (g_favoriteFeature == 0) {
        g_favoriteFeature =
            PrologueMatches(base + ADD_SPELL_SHORTCUT_RVA, ADD_SPELL_SHORTCUT_PROLOGUE,
                sizeof(ADD_SPELL_SHORTCUT_PROLOGUE)) &&
            PrologueMatches(base + REMOVE_SPELL_FROM_MENU_RVA, REMOVE_SPELL_FROM_MENU_PROLOGUE,
                sizeof(REMOVE_SPELL_FROM_MENU_PROLOGUE)) &&
            PrologueMatches(base + GET_ATTRIBUTE_INT_RVA, GET_ATTRIBUTE_INT_PROLOGUE,
                sizeof(GET_ATTRIBUTE_INT_PROLOGUE)) ? 1 : -1;
    }

    SpellFavoriteState state{};
    state.available = g_favoriteFeature > 0;
    state.in_world = playerIid != 0;
    state.learned = 1;
    uintptr_t spellUi = 0, submenu = 0;
    if (state.available && state.in_world) {
        state.spell_presentation = ReadOpenSpellTab(base, &spellUi, &submenu, &state.active_tab,
            g_favoriteIds, &state.count);
        state.ids = g_favoriteIds;
        if (op == AC_SPELL_FAVORITE_OP_PLACE && state.spell_presentation) {
            state.learned = AcBridge_IsSpellLearned(base, playerIid, spellId);
        }
    }
    SpellFavoritePlanResult plan = AcSpellFavorite_Plan(op, spellId, tab, position, expectedCount, state);
    if (plan.result == AC_SPELL_FAVORITE_RESULT_NONE && op == AC_SPELL_FAVORITE_OP_PLACE &&
        !TabListTakesInsert(base, submenu, state.count)) {
        plan.result = AC_SPELL_FAVORITE_RESULT_UNAVAILABLE;
    }

    uint32_t result = plan.result;
    int32_t observedIndex = plan.current_index;
    uint32_t observedCount = state.count;
    if (result == AC_SPELL_FAVORITE_RESULT_NONE) {
        if (!ApplyFavoriteCall(base, op, spellUi, submenu, spellId, plan.native_position)) {
            result = AC_SPELL_FAVORITE_RESULT_FAULTED;
            observedIndex = -1;
        } else {
            uintptr_t afterUi = 0, afterSubmenu = 0;
            uint32_t afterTab = 0, afterCount = 0;
            const bool readable = ReadOpenSpellTab(base, &afterUi, &afterSubmenu, &afterTab,
                g_favoriteIds, &afterCount) && afterTab == state.active_tab;
            result = AcSpellFavorite_PostCheck(op, spellId, plan, g_favoriteIds, afterCount, readable);
            observedIndex = readable ? AcSpellFavorite_IndexOf(g_favoriteIds, afterCount, spellId) : -1;
            observedCount = readable ? afterCount : 0u;
        }
        if (result == AC_SPELL_FAVORITE_RESULT_FAULTED) {
            g_favoriteFeature = -1;  // never edit a list this channel no longer understands
        }
    }

    WriteSpellFavoriteAck(shared, seq, op, spellId, tab, position, result, observedIndex, observedCount);
}
