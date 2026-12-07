// character_buff_split.cpp -- each character stat's helpful/harmful split (v107, #1926).
//
// The client already knows how a stat's enchantments combine (multipliers before additions,
// the attribute and vital floors, rounding, vitae, skills computed from enchanted attributes),
// so the bridge re-derives none of it. It copies the player's CACQualities (0x90 bytes) into
// scratch, points the copy's enchantment registry (+0x70) at a scratch registry whose two lists
// hold copies of only the nodes one pass keeps, and asks the client's own getters again. The
// getters only read `this`, the registry and its lists (re/tools/frida/buff_split_probe.js ran
// them on a copy fenced by a read-only page and a no-access page: 200 identical repeats, no
// fault, the real registry untouched); the cull copies the winners into its own heap list and
// frees them. Layouts: re/offsets/character-advancement.md "Buff split".

#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "character_buff_split.h"
#include "character_buff_split_policy.h"
#include "magic_capture.h"
#include "diag_log.h"

namespace {
    const uint32_t INQ_ATTRIBUTE_RVA = 0x192700;
    const uint32_t INQ_ATTRIBUTE_2ND_RVA = 0x192D20;
    const uint32_t INQ_SKILL_RVA = 0x193380;

    const uint32_t QUALITIES_SIZE = 0x90;
    const uint32_t QUALITIES_REGISTRY = 0x70;
    const uint32_t REGISTRY_SIZE = 0x1C;
    const uint32_t REGISTRY_MULT_LIST = 0x04;
    const uint32_t REGISTRY_ADD_LIST = 0x08;
    const uint32_t REGISTRY_VITAE = 0x10;
    const uint32_t LIST_SIZE = 0x10;
    const uint32_t LIST_HEAD = 0x04;
    const uint32_t LIST_TAIL = 0x08;
    const uint32_t LIST_COUNT = 0x0C;
    const uint32_t NODE_SIZE = 0x58;
    const uint32_t ENCHANTMENT_SIZE = 0x50;
    const uint32_t NODE_NEXT = 0x50;
    const uint32_t NODE_PREV = 0x54;
    const uint32_t ENCHANT_RAW_ID = 0x04;
    const uint32_t ENCHANT_STAT_TYPE = 0x44;

    typedef int (__thiscall* InqValueFn)(void* self, uint32_t id, uint32_t* out, int32_t raw);

    struct SourceNode {
        uintptr_t address;
        uint32_t list;          // 0 mult, 1 add
        uint32_t stat_mod_type;
        bool helpful;
    };

    // Scratch the client reads during a pass. Pointer-aligned; a node copy keeps the client's
    // 0x58-byte stride so its next/prev links sit where the cull expects them.
    __declspec(align(8)) uint8_t g_qualities[QUALITIES_SIZE];
    __declspec(align(8)) uint8_t g_registry[32];
    __declspec(align(8)) uint8_t g_lists[2][LIST_SIZE];
    __declspec(align(8)) uint8_t g_nodes[AC_BUFF_SPLIT_MAX_NODES][NODE_SIZE];
    SourceNode g_sources[AC_BUFF_SPLIT_MAX_NODES];
    bool g_disabled = false;
    bool g_logged_cost = false;

    // Read one list's nodes into g_sources. False when the list is malformed or overflows.
    bool CollectList(uintptr_t module_base, uintptr_t list, uint32_t list_index,
                     uint32_t* count, uint32_t* out_flags) {
        if (!list) return true;
        const uint32_t declared = *reinterpret_cast<uint32_t*>(list + LIST_COUNT);
        uintptr_t node = *reinterpret_cast<uintptr_t*>(list + LIST_HEAD);
        const uintptr_t tail = *reinterpret_cast<uintptr_t*>(list + LIST_TAIL);
        if ((declared == 0u) != (node == 0u) || (declared == 0u) != (tail == 0u)) return false;
        if (declared > AC_BUFF_SPLIT_MAX_NODES - *count) {
            *out_flags |= AC_CHARACTER_BUFF_SPLIT_OVERFLOW;
            return false;
        }
        uintptr_t last = 0;
        for (uint32_t index = 0; index < declared; ++index) {
            if (!node) return false;
            SourceNode& source = g_sources[(*count)++];
            source.address = node;
            source.list = list_index;
            source.stat_mod_type = *reinterpret_cast<uint32_t*>(node + ENCHANT_STAT_TYPE);
            const uint32_t spell_id = *reinterpret_cast<uint32_t*>(node + ENCHANT_RAW_ID) & 0xFFFFu;
            if (!AcBridge_FindSpellHelpful(module_base, spell_id, &source.helpful)) {
                *out_flags |= AC_CHARACTER_BUFF_SPLIT_UNKNOWN_SPELL;
                return false;
            }
            last = node;
            node = *reinterpret_cast<uintptr_t*>(node + NODE_NEXT);
        }
        return !node && last == tail;
    }

    // Point the scratch qualities at a scratch registry holding the nodes this pass keeps.
    void BuildPass(uintptr_t qualities, uintptr_t registry, uint32_t source_count,
                   uint32_t kind, uint32_t pass) {
        memcpy(g_qualities, reinterpret_cast<const void*>(qualities), QUALITIES_SIZE);
        memcpy(g_registry, reinterpret_cast<const void*>(registry), REGISTRY_SIZE);
        const uintptr_t real_lists[2] = {
            *reinterpret_cast<uintptr_t*>(registry + REGISTRY_MULT_LIST),
            *reinterpret_cast<uintptr_t*>(registry + REGISTRY_ADD_LIST),
        };
        uint32_t used = 0;
        for (uint32_t list = 0; list < 2; ++list) {
            uintptr_t fake = 0;
            if (real_lists[list]) {
                fake = reinterpret_cast<uintptr_t>(g_lists[list]);
                memcpy(g_lists[list], reinterpret_cast<const void*>(real_lists[list]), LIST_SIZE);
                uintptr_t head = 0;
                uintptr_t previous = 0;
                uint32_t kept = 0;
                for (uint32_t index = 0; index < source_count; ++index) {
                    const SourceNode& source = g_sources[index];
                    if (source.list != list ||
                        !AcBuffSplit_KeepNode(kind, pass, source.helpful, source.stat_mod_type)) {
                        continue;
                    }
                    const uintptr_t copy = reinterpret_cast<uintptr_t>(g_nodes[used++]);
                    memcpy(reinterpret_cast<void*>(copy),
                           reinterpret_cast<const void*>(source.address), ENCHANTMENT_SIZE);
                    *reinterpret_cast<uintptr_t*>(copy + NODE_NEXT) = 0;
                    *reinterpret_cast<uintptr_t*>(copy + NODE_PREV) = previous;
                    if (previous) *reinterpret_cast<uintptr_t*>(previous + NODE_NEXT) = copy;
                    if (!head) head = copy;
                    previous = copy;
                    ++kept;
                }
                *reinterpret_cast<uintptr_t*>(fake + LIST_HEAD) = head;
                *reinterpret_cast<uintptr_t*>(fake + LIST_TAIL) = previous;
                *reinterpret_cast<uint32_t*>(fake + LIST_COUNT) = kept;
            }
            *reinterpret_cast<uintptr_t*>(
                reinterpret_cast<uintptr_t>(g_registry) +
                (list == 0 ? REGISTRY_MULT_LIST : REGISTRY_ADD_LIST)) = fake;
        }
        if (!AcBuffSplit_KeepVitae(pass)) {
            *reinterpret_cast<uintptr_t*>(
                reinterpret_cast<uintptr_t>(g_registry) + REGISTRY_VITAE) = 0;
        }
        *reinterpret_cast<uintptr_t*>(
            reinterpret_cast<uintptr_t>(g_qualities) + QUALITIES_REGISTRY) =
            reinterpret_cast<uintptr_t>(g_registry);
    }

    bool Query(InqValueFn inq, uint32_t id, uint32_t* out) {
        *out = 0;
        return inq(g_qualities, id, out, 0) != 0;
    }

    // Returns false on a malformed source (the caller publishes the split as unknown).
    bool Compute(uintptr_t module_base, uintptr_t qualities, const AcCharacterSnapshot& snapshot,
                 AcCharacterBuffSplit* out) {
        const AcCharacterSnapshotHeader& header = snapshot.header;
        out->primary_count = header.primary_count;
        out->vital_count = header.vital_count;
        out->skill_count = header.skill_count;
        const uintptr_t registry = *reinterpret_cast<uintptr_t*>(qualities + QUALITIES_REGISTRY);
        uint32_t source_count = 0;
        uintptr_t vitae = 0;
        if (registry) {
            if (!CollectList(module_base, *reinterpret_cast<uintptr_t*>(registry + REGISTRY_MULT_LIST),
                             0, &source_count, &out->flags) ||
                !CollectList(module_base, *reinterpret_cast<uintptr_t*>(registry + REGISTRY_ADD_LIST),
                             1, &source_count, &out->flags)) {
                return false;
            }
            vitae = *reinterpret_cast<uintptr_t*>(registry + REGISTRY_VITAE);
        }
        out->enchantment_count = source_count;
        if (source_count == 0u && !vitae) {
            for (uint32_t i = 0; i < header.primary_count; ++i) {
                AcBuffSplit_FillUnenchanted(snapshot.primaries[i].id,
                    snapshot.primaries[i].effective_value, &out->primaries[i]);
            }
            for (uint32_t i = 0; i < header.vital_count; ++i) {
                AcBuffSplit_FillUnenchanted(snapshot.vitals[i].id,
                    snapshot.vitals[i].effective_value, &out->vitals[i]);
            }
            for (uint32_t i = 0; i < header.skill_count; ++i) {
                const AcCharacterSkillRecord& skill = snapshot.skills[i];
                if (skill.flags & AC_CHARACTER_RECORD_UNAVAILABLE) continue;
                AcBuffSplit_FillUnenchanted(skill.id, skill.effective_value, &out->skills[i]);
            }
            return true;
        }

        const InqValueFn inq_attribute =
            reinterpret_cast<InqValueFn>(module_base + INQ_ATTRIBUTE_RVA);
        const InqValueFn inq_vital =
            reinterpret_cast<InqValueFn>(module_base + INQ_ATTRIBUTE_2ND_RVA);
        const InqValueFn inq_skill = reinterpret_cast<InqValueFn>(module_base + INQ_SKILL_RVA);
        static uint32_t values[AC_BUFF_SPLIT_PASS_COUNT][AC_CHARACTER_PRIMARY_COUNT +
            AC_CHARACTER_VITAL_COUNT + AC_CHARACTER_MAX_SKILLS];
        static bool present[AC_BUFF_SPLIT_PASS_COUNT][AC_CHARACTER_PRIMARY_COUNT +
            AC_CHARACTER_VITAL_COUNT + AC_CHARACTER_MAX_SKILLS];
        const uint32_t vital_base = AC_CHARACTER_PRIMARY_COUNT;
        const uint32_t skill_base = AC_CHARACTER_PRIMARY_COUNT + AC_CHARACTER_VITAL_COUNT;
        for (uint32_t pass = 0; pass < AC_BUFF_SPLIT_PASS_COUNT; ++pass) {
            BuildPass(qualities, registry, source_count, AC_BUFF_SPLIT_KIND_STAT, pass);
            for (uint32_t i = 0; i < header.primary_count; ++i) {
                present[pass][i] = Query(inq_attribute, snapshot.primaries[i].id, &values[pass][i]);
            }
            for (uint32_t i = 0; i < header.vital_count; ++i) {
                // Vital ids 1/3/5 are the maximum properties InqAttribute2nd answers for.
                present[pass][vital_base + i] =
                    Query(inq_vital, snapshot.vitals[i].id, &values[pass][vital_base + i]);
            }
            BuildPass(qualities, registry, source_count, AC_BUFF_SPLIT_KIND_SKILL, pass);
            for (uint32_t i = 0; i < header.skill_count; ++i) {
                const AcCharacterSkillRecord& skill = snapshot.skills[i];
                present[pass][skill_base + i] = !(skill.flags & AC_CHARACTER_RECORD_UNAVAILABLE) &&
                    Query(inq_skill, skill.id, &values[pass][skill_base + i]);
            }
        }
        const auto fill = [&](uint32_t slot, uint32_t id, uint32_t effective,
                              AcCharacterBuffSplitRecord* record) {
            if (!present[AC_BUFF_SPLIT_PASS_NEUTRAL][slot] ||
                !present[AC_BUFF_SPLIT_PASS_HELPFUL][slot] ||
                !present[AC_BUFF_SPLIT_PASS_HARMFUL][slot]) {
                return;
            }
            AcBuffSplit_FillRecord(id, effective, values[AC_BUFF_SPLIT_PASS_NEUTRAL][slot],
                values[AC_BUFF_SPLIT_PASS_HELPFUL][slot], values[AC_BUFF_SPLIT_PASS_HARMFUL][slot],
                record);
        };
        for (uint32_t i = 0; i < header.primary_count; ++i) {
            fill(i, snapshot.primaries[i].id, snapshot.primaries[i].effective_value,
                 &out->primaries[i]);
        }
        for (uint32_t i = 0; i < header.vital_count; ++i) {
            fill(vital_base + i, snapshot.vitals[i].id, snapshot.vitals[i].effective_value,
                 &out->vitals[i]);
        }
        for (uint32_t i = 0; i < header.skill_count; ++i) {
            fill(skill_base + i, snapshot.skills[i].id, snapshot.skills[i].effective_value,
                 &out->skills[i]);
        }
        return true;
    }
}

void AcBridge_ResetBuffSplit() {
    g_disabled = false;
    g_logged_cost = false;
}

void AcBridge_ComputeBuffSplit(uintptr_t module_base, uintptr_t qualities,
                               const AcCharacterSnapshot& snapshot,
                               AcCharacterBuffSplit* out) {
    const uint32_t seq = out->seq;
    memset(out, 0, sizeof(*out));
    out->seq = seq;
    out->schema = AC_CHARACTER_BUFF_SPLIT_SCHEMA;
    out->player_iid = snapshot.header.player_iid;
    out->player_epoch = snapshot.header.player_epoch;
    if (g_disabled) {
        out->flags = AC_CHARACTER_BUFF_SPLIT_DISABLED;
        return;
    }
    if (!module_base || !qualities ||
        snapshot.header.primary_count > AC_CHARACTER_PRIMARY_COUNT ||
        snapshot.header.vital_count > AC_CHARACTER_VITAL_COUNT ||
        snapshot.header.skill_count > AC_CHARACTER_MAX_SKILLS) {
        return;
    }
    LARGE_INTEGER frequency{};
    LARGE_INTEGER start{};
    LARGE_INTEGER stop{};
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&start);
    bool computed = false;
    __try {
        computed = Compute(module_base, qualities, snapshot, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_disabled = true;
        const uint32_t kept_seq = out->seq;
        memset(out, 0, sizeof(*out));
        out->seq = kept_seq;
        out->schema = AC_CHARACTER_BUFF_SPLIT_SCHEMA;
        out->player_iid = snapshot.header.player_iid;
        out->player_epoch = snapshot.header.player_epoch;
        out->flags = AC_CHARACTER_BUFF_SPLIT_DISABLED;
        AcBridge_DiagLog("character buff split faulted; disabled for this session");
        return;
    }
    QueryPerformanceCounter(&stop);
    if (frequency.QuadPart > 0) {
        const int64_t micros = (stop.QuadPart - start.QuadPart) * 1000000 / frequency.QuadPart;
        out->sweep_microseconds = micros > 0xFFFFFFFFll ? 0xFFFFFFFFu : static_cast<uint32_t>(micros);
    }
    if (!computed) {
        // Keep OVERFLOW / UNKNOWN_SPELL for diagnosis; no record is valid.
        memset(out->primaries, 0, sizeof(out->primaries));
        memset(out->vitals, 0, sizeof(out->vitals));
        memset(out->skills, 0, sizeof(out->skills));
        return;
    }
    out->flags |= AC_CHARACTER_BUFF_SPLIT_VALID;
    if (!g_logged_cost && out->enchantment_count > 0u) {
        g_logged_cost = true;
        char line[128];
        wsprintfA(line, "character buff split: %u enchantments, %u us",
                  out->enchantment_count, out->sweep_microseconds);
        AcBridge_DiagLog(line);
    }
}
