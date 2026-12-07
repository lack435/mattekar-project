#include <windows.h>
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "preworld_creation.h"
#include "preworld_creation_echo_reader.h"
#include "preworld_creation_policy.h"
#include "barber_capture.h"
#include "part_identity.h"

namespace {
    const uintptr_t UI_FLOW_GLOBAL_RVA = 0x43E72Cu;
    const uintptr_t PLAYER_SYSTEM_GLOBAL_RVA = 0x47119Cu;
    const uint32_t UI_MODE_CHARACTER_GENERATION = 0x1000000Bu;

    const uint32_t MAX_NATIVE_ARRAY = 4096u;
    const uint32_t MAX_NATIVE_BUCKETS = 4096u;
    const uint32_t MAX_NATIVE_HASH_ELEMENTS = 1024u;
    const uint32_t PREVIEW_OBJECT_ID = 1u;
    const uintptr_t SKILL_TRAINED_COST_RVA = 0x1C36B0u;
    const uintptr_t SKILL_SPECIALIZED_COST_RVA = 0x1C37B0u;

    const uint32_t P_PARTARRAY = 16u;
    const uint32_t PA_SETUP = 84u;
    const uint32_t PA_NUM_PARTS = 88u;
    const uint32_t PA_PARTS = 92u;
    const uint32_t SETUP_DID = 40u;
    const uint32_t SETUP_NUM_PARTS = 56u;
    const uint32_t SETUP_PARTS = 60u;
    const uint32_t GFXOBJ_DID = 40u;
    const uint32_t GFXOBJ_NUM_SURFACES = 52u;
    const uint32_t GFXOBJ_SURFACES = 56u;
    const uint32_t PART_SURFACES = 196u;
    const uint32_t SURFACE_TEX_DID = 104u;
    const uint32_t PART_SHIFTPAL = 216u;
    const uint32_t PALETTE_DID = 40u;
    const uint32_t PALETTE_NUM_COLORS = 56u;
    const uint32_t PALETTE_COLORS = 64u;

    AcBridgeShared* g_shared = nullptr;
    uintptr_t g_base = 0u;
    uint32_t g_bridge_epoch = 0u;
    uintptr_t g_catalog_pointer = 0u;
    bool g_catalog_barber = false;
    uint64_t g_catalog_generation = 0u;
    uint64_t g_state_generation = 0u;
    uint64_t g_catalog_hash = 0u;
    uint64_t g_state_hash = 0u;
    bool g_catalog_published = false;
    bool g_state_published = false;
    AcPreWorldCreationCatalog g_catalog_candidate{};
    AcPreWorldCreationState g_state_candidate{};

    typedef int (__thiscall* SkillCostFn)(
        void*, uint32_t, uint32_t, uint32_t);

    uint32_t U32(uintptr_t address) {
        return *reinterpret_cast<const uint32_t*>(address);
    }

    int32_t S32(uintptr_t address) {
        return *reinterpret_cast<const int32_t*>(address);
    }

    uintptr_t Pointer(uintptr_t address) {
        return *reinterpret_cast<const uintptr_t*>(address);
    }

    double F64(uintptr_t address) {
        return *reinterpret_cast<const double*>(address);
    }

    uint64_t HashBytes(const void* data, size_t size) {
        const uint8_t* bytes = static_cast<const uint8_t*>(data);
        uint64_t hash = 1469598103934665603ull;
        for (size_t index = 0; index < size; ++index) {
            hash ^= bytes[index];
            hash *= 1099511628211ull;
        }
        return hash;
    }

    void Split64(uint64_t value, uint32_t* lo, uint32_t* hi) {
        *lo = static_cast<uint32_t>(value);
        *hi = static_cast<uint32_t>(value >> 32);
    }

    bool CopyCatalogString(uintptr_t pstring, char* destination) {
        if (!destination) return false;
        destination[0] = '\0';
        const uintptr_t text = Pointer(pstring);
        if (!text) return false;
        for (uint32_t index = 0u; index < AC_PREWORLD_NAME_MAX; ++index) {
            const char value = *reinterpret_cast<const char*>(text + index);
            destination[index] = value;
            if (value == '\0') return index != 0u;
        }
        destination[AC_PREWORLD_NAME_MAX - 1u] = '\0';
        return false;
    }

    bool CopyFixedString(
            uintptr_t source, uint32_t capacity, char* destination) {
        if (!source || !destination || capacity == 0u) return false;
        destination[0] = '\0';
        const uint32_t limit =
            capacity < AC_PREWORLD_NAME_MAX
                ? capacity : AC_PREWORLD_NAME_MAX;
        for (uint32_t index = 0u; index < limit; ++index) {
            const char value =
                *reinterpret_cast<const char*>(source + index);
            destination[index] = value;
            if (value == '\0') return true;
        }
        destination[AC_PREWORLD_NAME_MAX - 1u] = '\0';
        return false;
    }

    bool ReadArray(
            uintptr_t address, uint32_t stride,
            uintptr_t* data, uint32_t* count) {
        *data = Pointer(address);
        *count = U32(address + 8u);
        return *count <= MAX_NATIVE_ARRAY &&
            (*count == 0u || (*data != 0u && stride != 0u));
    }

    AcPreWorldCreationOption* AddOption(
            uint32_t kind, uint32_t native_index,
            uint32_t heritage_key, uint32_t gender_key) {
        AcPreWorldCreationCatalogHeader& header =
            g_catalog_candidate.header;
        if (header.option_count >=
                AC_PREWORLD_CREATION_MAX_OPTIONS) {
            header.flags |= AC_PREWORLD_CREATION_CATALOG_OVERFLOW;
            header.invalid_reason = AC_PREWORLD_INVALID_OVERFLOW;
            return nullptr;
        }
        AcPreWorldCreationOption& option =
            g_catalog_candidate.options[header.option_count++];
        option.kind = kind;
        option.native_index = native_index;
        option.heritage_key = heritage_key;
        option.gender_key = gender_key;
        return &option;
    }

    void SetOptionLabel(
            AcPreWorldCreationOption* option, uintptr_t pstring) {
        if (option &&
            CopyCatalogString(pstring, option->label)) {
            option->flags |=
                AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID;
        }
    }

    bool AddDidArray(
            uintptr_t array_address, uint32_t kind,
            uint32_t heritage_key, uint32_t gender_key) {
        uintptr_t data = 0u;
        uint32_t count = 0u;
        if (!ReadArray(array_address, 4u, &data, &count)) {
            return false;
        }
        for (uint32_t index = 0u; index < count; ++index) {
            AcPreWorldCreationOption* option = AddOption(
                kind, index, heritage_key, gender_key);
            if (!option) return false;
            option->data_id0 = U32(data + index * 4u);
            option->flags |=
                AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID;
        }
        return true;
    }

    bool AddIndexedArray(
            uintptr_t array_address, uint32_t stride, uint32_t kind,
            uint32_t heritage_key, uint32_t gender_key,
            uint32_t icon_offset) {
        uintptr_t data = 0u;
        uint32_t count = 0u;
        if (!ReadArray(array_address, stride, &data, &count)) {
            return false;
        }
        for (uint32_t index = 0u; index < count; ++index) {
            const uintptr_t value = data + index * stride;
            AcPreWorldCreationOption* option = AddOption(
                kind, index, heritage_key, gender_key);
            if (!option) return false;
            if (icon_offset != UINT32_MAX) {
                option->data_id0 = U32(value + icon_offset);
                option->flags |=
                    AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID;
            }
        }
        return true;
    }

    bool AddStyleArray(
            uintptr_t array_address, uint32_t kind,
            uint32_t heritage_key, uint32_t gender_key) {
        uintptr_t data = 0u;
        uint32_t count = 0u;
        if (!ReadArray(array_address, 16u, &data, &count)) {
            return false;
        }
        for (uint32_t index = 0u; index < count; ++index) {
            const uintptr_t value = data + index * 16u;
            AcPreWorldCreationOption* option = AddOption(
                kind, index, heritage_key, gender_key);
            if (!option) return false;
            SetOptionLabel(option, value + 4u);
            option->data_id0 = U32(value + 8u);
            option->data_id1 = U32(value + 12u);
            option->flags |=
                AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID |
                AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID1_VALID;
        }
        return true;
    }

    template<typename Visitor>
    bool WalkHashTable(
            uintptr_t table, uint32_t expected_limit,
            Visitor visitor, uint32_t* visited_out) {
        const uintptr_t intrusive = table + 4u;
        const uintptr_t buckets = Pointer(intrusive + 96u);
        const uint32_t bucket_count = U32(intrusive + 104u);
        const uint32_t element_count = U32(intrusive + 108u);
        if (bucket_count > MAX_NATIVE_BUCKETS ||
            element_count > expected_limit ||
            (bucket_count != 0u && buckets == 0u)) {
            return false;
        }
        uint32_t visited = 0u;
        for (uint32_t bucket = 0u;
             bucket < bucket_count; ++bucket) {
            uintptr_t node = Pointer(buckets + bucket * 4u);
            uint32_t chain_count = 0u;
            while (node != 0u) {
                if (++visited > element_count ||
                    ++chain_count > element_count) {
                    return false;
                }
                if (!visitor(node, U32(node))) return false;
                node = Pointer(node + 4u);
            }
        }
        if (visited != element_count) return false;
        if (visited_out) *visited_out = visited;
        return true;
    }

    bool GatherGender(
            uintptr_t node, uint32_t gender_key,
            uint32_t heritage_key) {
        const uintptr_t value = node + 8u;
        AcPreWorldCreationOption* gender = AddOption(
            AC_PREWORLD_CREATION_OPTION_GENDER,
            gender_key, heritage_key, gender_key);
        if (!gender) return false;
        SetOptionLabel(gender, value + 4u);
        gender->data_id0 = U32(value + 12u);
        gender->data_id1 = U32(value + 20u);
        gender->value0 = static_cast<int32_t>(U32(value + 80u));
        gender->value1 = static_cast<int32_t>(U32(value + 84u));
        gender->flags |=
            AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID |
            AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID1_VALID |
            AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID |
            AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
        ++g_catalog_candidate.header.gender_count;

        return
            AddDidArray(value + 88u,
                AC_PREWORLD_CREATION_OPTION_HAIR_COLOR,
                heritage_key, gender_key) &&
            AddIndexedArray(value + 100u, 60u,
                AC_PREWORLD_CREATION_OPTION_HAIR_STYLE,
                heritage_key, gender_key, 4u) &&
            AddDidArray(value + 112u,
                AC_PREWORLD_CREATION_OPTION_EYE_COLOR,
                heritage_key, gender_key) &&
            AddIndexedArray(value + 124u, 100u,
                AC_PREWORLD_CREATION_OPTION_EYES,
                heritage_key, gender_key, 4u) &&
            AddIndexedArray(value + 136u, 52u,
                AC_PREWORLD_CREATION_OPTION_NOSE,
                heritage_key, gender_key, 4u) &&
            AddIndexedArray(value + 148u, 52u,
                AC_PREWORLD_CREATION_OPTION_MOUTH,
                heritage_key, gender_key, 4u) &&
            AddStyleArray(value + 160u,
                AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE,
                heritage_key, gender_key) &&
            AddStyleArray(value + 172u,
                AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE,
                heritage_key, gender_key) &&
            AddStyleArray(value + 184u,
                AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE,
                heritage_key, gender_key) &&
            AddStyleArray(value + 196u,
                AC_PREWORLD_CREATION_OPTION_FOOTWEAR_STYLE,
                heritage_key, gender_key) &&
            AddDidArray(value + 208u,
                AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR,
                heritage_key, gender_key);
    }

    bool GatherHeritage(uintptr_t node, uint32_t heritage_key) {
        const uintptr_t value = node + 8u;
        AcPreWorldCreationOption* heritage = AddOption(
            AC_PREWORLD_CREATION_OPTION_HERITAGE,
            heritage_key, heritage_key, 0u);
        if (!heritage) return false;
        SetOptionLabel(heritage, value + 4u);
        heritage->data_id0 = U32(value + 8u);
        heritage->data_id1 = U32(value + 12u);
        heritage->value0 = static_cast<int32_t>(U32(value + 20u));
        heritage->value1 = static_cast<int32_t>(U32(value + 24u));
        heritage->flags |=
            AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID |
            AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID1_VALID |
            AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID |
            AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
        ++g_catalog_candidate.header.heritage_count;

        uintptr_t skills = 0u;
        uint32_t skill_count = 0u;
        if (!ReadArray(value + 52u, 16u, &skills, &skill_count)) {
            return false;
        }
        for (uint32_t index = 0u;
             index < skill_count; ++index) {
            const uintptr_t skill = skills + index * 16u;
            AcPreWorldCreationOption* option = AddOption(
                AC_PREWORLD_CREATION_OPTION_SKILL,
                U32(skill + 4u), heritage_key, 0u);
            if (!option) return false;
            option->value0 = S32(skill + 8u);
            option->value1 = S32(skill + 12u);
            option->flags |=
                AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID |
                AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID |
                AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT;
        }

        uintptr_t templates = 0u;
        uint32_t template_count = 0u;
        if (!ReadArray(
                value + 64u, 64u,
                &templates, &template_count)) {
            return false;
        }
        for (uint32_t index = 0u;
             index < template_count; ++index) {
            const uintptr_t item = templates + index * 64u;
            AcPreWorldCreationOption* option = AddOption(
                AC_PREWORLD_CREATION_OPTION_TEMPLATE,
                index, heritage_key, 0u);
            if (!option) return false;
            SetOptionLabel(option, item + 4u);
            option->data_id0 = U32(item + 8u);
            option->flags |=
                AC_PREWORLD_CREATION_OPTION_FLAG_DATA_ID0_VALID;
        }

        uint32_t gender_count = 0u;
        return WalkHashTable(
            value + 76u, 32u,
            [heritage_key](uintptr_t gender_node, uint32_t gender_key) {
                return GatherGender(
                    gender_node, gender_key, heritage_key);
            },
            &gender_count);
    }

    bool GatherSkillCatalog(uintptr_t state, uintptr_t catalog) {
        const uintptr_t list = state + 0x1C0u;
        uintptr_t node = Pointer(list + 4u);
        const uint32_t record_count = U32(list + 12u);
        const uint32_t total_skill_count = U32(state + 0x1ACu);
        if (record_count > AC_PREWORLD_CREATION_MAX_SKILLS ||
            total_skill_count > AC_PREWORLD_CREATION_MAX_SKILLS ||
            (record_count != 0u && node == 0u)) {
            return false;
        }
        bool seen[AC_PREWORLD_CREATION_MAX_SKILLS] = {};
        SkillCostFn trained_cost = reinterpret_cast<SkillCostFn>(
            g_base + SKILL_TRAINED_COST_RVA);
        SkillCostFn specialized_cost = reinterpret_cast<SkillCostFn>(
            g_base + SKILL_SPECIALIZED_COST_RVA);
        const uint32_t heritage = U32(state + 0xD4u);
        const uint32_t gender = U32(state + 0xD8u);
        for (uint32_t index = 0u; index < record_count; ++index) {
            if (!node) return false;
            const uintptr_t record = Pointer(node);
            if (!record) return false;
            const uint32_t skill_id = U32(record + 32u);
            if (skill_id >= total_skill_count ||
                skill_id >= AC_PREWORLD_CREATION_MAX_SKILLS ||
                seen[skill_id]) {
                return false;
            }
            seen[skill_id] = true;
            AcPreWorldCreationOption* option = AddOption(
                AC_PREWORLD_CREATION_OPTION_SKILL,
                skill_id, 0u, 0u);
            if (!option ||
                !CopyFixedString(record, 30u, option->label)) {
                return false;
            }
            option->value0 = trained_cost(
                reinterpret_cast<void*>(catalog),
                skill_id, heritage, gender);
            option->value1 = specialized_cost(
                reinterpret_cast<void*>(catalog),
                skill_id, heritage, gender);
            if (option->value0 < 0 || option->value1 < 0) {
                return false;
            }
            option->flags |=
                AC_PREWORLD_CREATION_OPTION_FLAG_LABEL_VALID |
                AC_PREWORLD_CREATION_OPTION_FLAG_VALUE0_VALID |
                AC_PREWORLD_CREATION_OPTION_FLAG_VALUE1_VALID;
            node = Pointer(node + 4u);
        }
        if (node != 0u) return false;
        g_catalog_candidate.header.skill_count = record_count;
        return true;
    }

    bool GatherCatalog(uintptr_t state, uintptr_t catalog) {
        memset(&g_catalog_candidate, 0,
               sizeof(g_catalog_candidate));
        AcPreWorldCreationCatalogHeader& header =
            g_catalog_candidate.header;
        header.schema = AC_PREWORLD_CREATION_CATALOG_SCHEMA;
        header.bridge_epoch = g_bridge_epoch;
        __try {
            uintptr_t starts = 0u;
            uint32_t start_count = 0u;
            if (!ReadArray(
                    catalog + 0x30u, 20u,
                    &starts, &start_count)) {
                header.invalid_reason =
                    AC_PREWORLD_INVALID_ARRAY;
                return false;
            }
            header.start_area_count = start_count;
            for (uint32_t index = 0u;
                 index < start_count; ++index) {
                const uintptr_t item = starts + index * 20u;
                AcPreWorldCreationOption* option = AddOption(
                    AC_PREWORLD_CREATION_OPTION_START_AREA,
                    index, 0u, 0u);
                if (!option) return false;
                SetOptionLabel(option, item + 4u);
            }
            uint32_t heritage_count = 0u;
            if (!WalkHashTable(
                    catalog + 0x3Cu, 64u,
                    [](uintptr_t node, uint32_t key) {
                        return GatherHeritage(node, key);
                    },
                    &heritage_count) ||
                heritage_count != header.heritage_count ||
                !GatherSkillCatalog(state, catalog)) {
                header.invalid_reason =
                    AC_PREWORLD_INVALID_ARRAY;
                return false;
            }
            header.flags =
                AC_PREWORLD_CREATION_CATALOG_VALID |
                AC_PREWORLD_CREATION_CATALOG_COMPLETE;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            header.invalid_reason = AC_PREWORLD_INVALID_FAULT;
            return false;
        }
    }

    // The preview figure of a gmCG3DView (its CPhysicsObj at + 8): the CharGen appearance page's
    // or, v139 (#2903), the barber page's.
    bool GatherPreviewFromView(
            uintptr_t view,
            AcPreWorldCreationState& out) {
        const uintptr_t object = view ? Pointer(view + 8u) : 0u;
        const uintptr_t part_array =
            object ? Pointer(object + P_PARTARRAY) : 0u;
        const uintptr_t setup =
            part_array ? Pointer(part_array + PA_SETUP) : 0u;
        if (!view || !object || !part_array || !setup) {
            return false;
        }
        const uint32_t part_count =
            U32(part_array + PA_NUM_PARTS);
        const uint32_t setup_count =
            U32(setup + SETUP_NUM_PARTS);
        const uintptr_t parts = Pointer(part_array + PA_PARTS);
        const uintptr_t defaults = Pointer(setup + SETUP_PARTS);
        if (part_count == 0u || part_count > 128u ||
            part_count != setup_count || !parts || !defaults) {
            return false;
        }
        out.header.preview_setup_id = U32(setup + SETUP_DID);
        out.header.preview_part_count = part_count;
        uintptr_t palette_pointers[
            AC_PREWORLD_CREATION_MAX_PALETTES] = {};

        for (uint32_t part_index = 0u;
             part_index < part_count; ++part_index) {
            const uintptr_t part =
                Pointer(parts + part_index * 4u);
            if (!part) continue;
            // Never the client's distance LOD: swapped when the applied
            // GfxObj differs from the default, published as the GfxObj drawn
            // at close range; the surfaces came from slot 0 (part_identity.h,
            // #4601).
            const uintptr_t gfx = AcPartIdentity::AppliedGfxObj(
                static_cast<uint32_t>(part), U32);
            if (!gfx) continue;
            const uintptr_t surface_gfx = AcPartIdentity::SurfaceGfxObj(
                static_cast<uint32_t>(part), U32);
            const uint32_t live_did = U32(gfx + GFXOBJ_DID);
            const uint32_t default_did =
                U32(defaults + part_index * 4u);
            if (live_did != default_did) {
                if (out.header.part_swap_count >=
                        AC_PREWORLD_CREATION_MAX_PART_SWAPS) {
                    out.header.flags |=
                        AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW;
                    return false;
                }
                AcPartSwap& swap = out.part_swaps[
                    out.header.part_swap_count++];
                swap.object_id = PREVIEW_OBJECT_ID;
                swap.part_index = part_index;
                swap.gfx_did = AcPartIdentity::PublishedDid(
                    static_cast<uint32_t>(part), live_did, default_did, U32);
            }

            const uint32_t surface_count = surface_gfx
                ? U32(surface_gfx + GFXOBJ_NUM_SURFACES) : 0u;
            const uintptr_t default_surfaces = surface_gfx
                ? Pointer(surface_gfx + GFXOBJ_SURFACES) : 0u;
            const uintptr_t current_surfaces =
                Pointer(part + PART_SURFACES);
            if (surface_count <= 64u &&
                default_surfaces && current_surfaces) {
                for (uint32_t surface = 0u;
                     surface < surface_count; ++surface) {
                    const uintptr_t original =
                        Pointer(default_surfaces + surface * 4u);
                    const uintptr_t current =
                        Pointer(current_surfaces + surface * 4u);
                    if (!original || !current ||
                        original == current) {
                        continue;
                    }
                    const uint32_t old_did =
                        U32(original + SURFACE_TEX_DID);
                    const uint32_t new_did =
                        U32(current + SURFACE_TEX_DID);
                    if (old_did == new_did) continue;
                    if (out.header.texture_override_count >=
                            AC_PREWORLD_CREATION_MAX_TEXTURE_OVERRIDES) {
                        out.header.flags |=
                            AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW;
                        return false;
                    }
                    AcTextureOverride& item =
                        out.texture_overrides[
                            out.header.texture_override_count++];
                    item.object_id = PREVIEW_OBJECT_ID;
                    item.old_tex = old_did;
                    item.new_tex = new_did;
                }
            }

            const uintptr_t palette =
                Pointer(part + PART_SHIFTPAL);
            if (!palette) continue;
            uint32_t palette_index = UINT32_MAX;
            for (uint32_t index = 0u;
                 index < out.header.palette_count; ++index) {
                if (palette_pointers[index] == palette) {
                    palette_index = index;
                    break;
                }
            }
            if (palette_index == UINT32_MAX) {
                if (out.header.palette_count >=
                        AC_PREWORLD_CREATION_MAX_PALETTES) {
                    out.header.flags |=
                        AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW;
                    return false;
                }
                const uint32_t color_count =
                    U32(palette + PALETTE_NUM_COLORS);
                const uintptr_t colors =
                    Pointer(palette + PALETTE_COLORS);
                if (color_count == 0u ||
                    color_count > AC_PALETTE_MAX_COLORS ||
                    !colors) {
                    return false;
                }
                palette_index = out.header.palette_count++;
                palette_pointers[palette_index] = palette;
                AcPalette& target = out.palettes[palette_index];
                target.base_did = U32(palette + PALETTE_DID);
                target.num_colors = color_count;
                memcpy(
                    target.colors,
                    reinterpret_cast<const void*>(colors),
                    color_count * sizeof(uint32_t));
            }
            if (out.header.palette_shift_count >=
                    AC_PREWORLD_CREATION_MAX_PAL_SHIFTS) {
                out.header.flags |=
                    AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW;
                return false;
            }
            AcPalShift& shift = out.palette_shifts[
                out.header.palette_shift_count++];
            shift.object_id = PREVIEW_OBJECT_ID;
            shift.part_index = part_index;
            shift.palette_index = palette_index;
        }
        return out.header.preview_setup_id != 0u;
    }

    bool GatherPreview(
            uintptr_t current_ui,
            AcPreWorldCreationState& out) {
        const uintptr_t appearance_page =
            Pointer(current_ui + 0xBCu);
        const uintptr_t view = appearance_page
            ? Pointer(appearance_page + 0x668u) : 0u;
        return appearance_page && GatherPreviewFromView(view, out);
    }

    // v139 (#2903): retail's barber page, in world: its appearance choices and its preview figure.
    bool GatherBarberState(uintptr_t state, uintptr_t view) {
        memset(&g_state_candidate, 0, sizeof(g_state_candidate));
        AcPreWorldCreationStateHeader& header = g_state_candidate.header;
        header.schema = AC_PREWORLD_CREATION_STATE_SCHEMA;
        header.bridge_epoch = g_bridge_epoch;
        header.flags = AC_PREWORLD_CREATION_STATE_BARBER;
        Split64(g_catalog_generation, &header.catalog_generation_lo, &header.catalog_generation_hi);
        __try {
            AcPreWorldReadNativeBarberProposal(state, g_catalog_generation, &g_state_candidate.echo);
            if (!GatherPreviewFromView(view, g_state_candidate)) {
                if ((header.flags & AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW) == 0u) {
                    header.invalid_reason = AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE;
                }
                return false;
            }
            header.flags |= AC_PREWORLD_CREATION_STATE_VALID | AC_PREWORLD_CREATION_STATE_COMPLETE |
                AC_PREWORLD_CREATION_STATE_PREVIEW_VALID;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            header.invalid_reason = AC_PREWORLD_INVALID_FAULT;
            return false;
        }
    }

    uint32_t FillProposalEcho(
            uintptr_t state,
            AcPreWorldCreationProposal& proposal) {
        uint32_t failure = AC_PREWORLD_CREATION_READ_NONE;
        if (!AcPreWorldReadNativeCreationProposal(
                state, g_catalog_generation, &proposal, &failure)) {
            return failure == AC_PREWORLD_CREATION_READ_NAME
                ? AC_PREWORLD_INVALID_NAME
                : AC_PREWORLD_INVALID_OVERFLOW;
        }
        return AC_PREWORLD_INVALID_NONE;
    }

    bool GatherState(
            uintptr_t state, uintptr_t current_ui) {
        memset(&g_state_candidate, 0,
               sizeof(g_state_candidate));
        AcPreWorldCreationStateHeader& header =
            g_state_candidate.header;
        header.schema = AC_PREWORLD_CREATION_STATE_SCHEMA;
        header.bridge_epoch = g_bridge_epoch;
        Split64(
            g_catalog_generation,
            &header.catalog_generation_lo,
            &header.catalog_generation_hi);
        __try {
            const uint32_t echo_invalid_reason =
                FillProposalEcho(state, g_state_candidate.echo);
            if (echo_invalid_reason != AC_PREWORLD_INVALID_NONE) {
                header.invalid_reason = echo_invalid_reason;
                return false;
            }
            header.total_attribute_credits =
                U32(state + 0x19Cu);
            header.remaining_attribute_credits =
                U32(state + 0x1A0u);
            header.total_skill_credits =
                U32(state + 0x1B4u);
            header.remaining_skill_credits =
                U32(state + 0x1B8u);
            header.verification_state =
                U32(state + 0x220u);
            const uint32_t create_as_admin =
                U32(state + 0x224u);
            const uint32_t create_as_envoy =
                U32(state + 0x228u);
            const uintptr_t summary =
                Pointer(current_ui + 0xC4u);
            header.name_entered =
                summary
                    ? *reinterpret_cast<const uint8_t*>(
                        summary + 0x61Cu)
                    : 0u;
            if (create_as_admin != 0u ||
                create_as_envoy != 0u) {
                header.flags |=
                    AC_PREWORLD_CREATION_STATE_PRIVILEGE_REJECTED;
                header.invalid_reason =
                    AC_PREWORLD_INVALID_ACCESSOR;
                return false;
            }
            if (!GatherPreview(current_ui, g_state_candidate)) {
                if ((header.flags &
                        AC_PREWORLD_CREATION_STATE_PREVIEW_OVERFLOW) == 0u) {
                    header.invalid_reason =
                        AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE;
                }
                return false;
            }
            header.flags |=
                AC_PREWORLD_CREATION_STATE_VALID |
                AC_PREWORLD_CREATION_STATE_COMPLETE |
                AC_PREWORLD_CREATION_STATE_PREVIEW_VALID;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            header.invalid_reason = AC_PREWORLD_INVALID_FAULT;
            return false;
        }
    }

    void PublishCatalog(bool valid) {
        AcPreWorldCreationCatalog& destination =
            g_shared->preworld_extension.creation.catalog;
        g_catalog_candidate.header.bridge_epoch = g_bridge_epoch;
        if (!valid) {
            g_catalog_candidate.header.flags &=
                ~(AC_PREWORLD_CREATION_CATALOG_VALID |
                  AC_PREWORLD_CREATION_CATALOG_COMPLETE);
        }
        const uint32_t saved_seq =
            g_catalog_candidate.header.seq;
        const uint32_t saved_generation_lo =
            g_catalog_candidate.header.generation_lo;
        const uint32_t saved_generation_hi =
            g_catalog_candidate.header.generation_hi;
        const uint32_t saved_hash_lo =
            g_catalog_candidate.header.content_hash_lo;
        const uint32_t saved_hash_hi =
            g_catalog_candidate.header.content_hash_hi;
        g_catalog_candidate.header.seq = 0u;
        g_catalog_candidate.header.generation_lo = 0u;
        g_catalog_candidate.header.generation_hi = 0u;
        g_catalog_candidate.header.content_hash_lo = 0u;
        g_catalog_candidate.header.content_hash_hi = 0u;
        const uint64_t hash =
            HashBytes(&g_catalog_candidate, sizeof(g_catalog_candidate));
        g_catalog_candidate.header.seq = saved_seq;
        g_catalog_candidate.header.generation_lo =
            saved_generation_lo;
        g_catalog_candidate.header.generation_hi =
            saved_generation_hi;
        g_catalog_candidate.header.content_hash_lo =
            saved_hash_lo;
        g_catalog_candidate.header.content_hash_hi =
            saved_hash_hi;
        if (g_catalog_published && hash == g_catalog_hash) return;
        g_catalog_hash = hash;
        g_catalog_published = true;
        ++g_catalog_generation;
        if (g_catalog_generation == 0u) ++g_catalog_generation;
        Split64(
            g_catalog_generation,
            &g_catalog_candidate.header.generation_lo,
            &g_catalog_candidate.header.generation_hi);
        Split64(
            hash,
            &g_catalog_candidate.header.content_hash_lo,
            &g_catalog_candidate.header.content_hash_hi);
        AcBridge_PreWorldCreationCatalogBegin(&destination);
        memcpy(
            reinterpret_cast<uint8_t*>(&destination) +
                sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(
                &g_catalog_candidate) + sizeof(uint32_t),
            sizeof(destination) - sizeof(uint32_t));
        AcBridge_PreWorldCreationCatalogEnd(&destination);
    }

    void PublishState(bool valid) {
        AcPreWorldCreationState& destination =
            g_shared->preworld_extension.creation.state;
        g_state_candidate.header.bridge_epoch = g_bridge_epoch;
        if (!valid) {
            g_state_candidate.header.flags &=
                ~(AC_PREWORLD_CREATION_STATE_VALID |
                  AC_PREWORLD_CREATION_STATE_COMPLETE |
                  AC_PREWORLD_CREATION_STATE_PREVIEW_VALID);
        }
        const uint32_t saved_seq =
            g_state_candidate.header.seq;
        const uint32_t saved_generation_lo =
            g_state_candidate.header.state_generation_lo;
        const uint32_t saved_generation_hi =
            g_state_candidate.header.state_generation_hi;
        const uint32_t saved_hash_lo =
            g_state_candidate.header.content_hash_lo;
        const uint32_t saved_hash_hi =
            g_state_candidate.header.content_hash_hi;
        g_state_candidate.header.seq = 0u;
        g_state_candidate.header.state_generation_lo = 0u;
        g_state_candidate.header.state_generation_hi = 0u;
        g_state_candidate.header.content_hash_lo = 0u;
        g_state_candidate.header.content_hash_hi = 0u;
        const uint64_t hash =
            HashBytes(&g_state_candidate, sizeof(g_state_candidate));
        g_state_candidate.header.seq = saved_seq;
        g_state_candidate.header.state_generation_lo =
            saved_generation_lo;
        g_state_candidate.header.state_generation_hi =
            saved_generation_hi;
        g_state_candidate.header.content_hash_lo =
            saved_hash_lo;
        g_state_candidate.header.content_hash_hi =
            saved_hash_hi;
        if (g_state_published && hash == g_state_hash) return;
        g_state_hash = hash;
        g_state_published = true;
        ++g_state_generation;
        if (g_state_generation == 0u) ++g_state_generation;
        Split64(
            g_state_generation,
            &g_state_candidate.header.state_generation_lo,
            &g_state_candidate.header.state_generation_hi);
        Split64(
            hash,
            &g_state_candidate.header.content_hash_lo,
            &g_state_candidate.header.content_hash_hi);
        AcBridge_PreWorldCreationStateBegin(&destination);
        memcpy(
            reinterpret_cast<uint8_t*>(&destination) +
                sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(
                &g_state_candidate) + sizeof(uint32_t),
            sizeof(destination) - sizeof(uint32_t));
        AcBridge_PreWorldCreationStateEnd(&destination);
    }

    void PublishUnavailable() {
        memset(
            &g_catalog_candidate, 0,
            sizeof(g_catalog_candidate));
        g_catalog_candidate.header.schema =
            AC_PREWORLD_CREATION_CATALOG_SCHEMA;
        g_catalog_candidate.header.bridge_epoch =
            g_bridge_epoch;
        g_catalog_candidate.header.invalid_reason =
            AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE;
        PublishCatalog(false);

        memset(
            &g_state_candidate, 0,
            sizeof(g_state_candidate));
        g_state_candidate.header.schema =
            AC_PREWORLD_CREATION_STATE_SCHEMA;
        g_state_candidate.header.bridge_epoch =
            g_bridge_epoch;
        g_state_candidate.header.invalid_reason =
            AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE;
        PublishState(false);
    }
}

void AcBridge_PreWorldCreationInitialize(
        AcBridgeShared* shared, uintptr_t client_base,
        uint32_t bridge_epoch) {
    g_shared = shared;
    g_base = client_base;
    g_bridge_epoch = bridge_epoch;
    g_catalog_pointer = 0u;
    g_catalog_generation = 0u;
    g_state_generation = 0u;
    g_catalog_hash = 0u;
    g_state_hash = 0u;
    g_catalog_published = false;
    g_state_published = false;
    if (!g_shared) return;

      AcPreWorldCreationExtension& creation =
          g_shared->preworld_extension.creation;
      const bool retained =
          creation.header.magic ==
              AC_PREWORLD_CREATION_EXTENSION_MAGIC &&
          creation.header.schema ==
              AC_PREWORLD_CREATION_EXTENSION_SCHEMA &&
          creation.header.byte_size == sizeof(creation);
      const AcPreWorldCreationRequest retained_request =
          creation.request;
      const AcPreWorldCreationResultDetail retained_result =
          creation.result;
      const AcPreWorldOperationMailbox& mailbox =
          g_shared->preworld_extension.mailbox;
      const AcPreWorldOperationResult& result =
          g_shared->preworld_extension.result;
        const bool keep_request =
            retained &&
            mailbox.publish_seq != mailbox.accepted_seq &&
            AcPreWorldCreationOperationCarriesProposal(
                mailbox.operation) &&
          retained_request.schema ==
              AC_PREWORLD_CREATION_REQUEST_SCHEMA &&
          retained_request.request_id_lo ==
              mailbox.request_id_lo &&
          retained_request.request_id_hi ==
              mailbox.request_id_hi;
      const bool keep_result =
          retained &&
          result.operation >=
              AC_PREWORLD_OPERATION_BEGIN_CREATE &&
          result.operation <=
              AC_PREWORLD_OPERATION_CANCEL_CREATE &&
          retained_result.schema ==
              AC_PREWORLD_CREATION_RESULT_SCHEMA &&
          (retained_result.flags &
               AC_PREWORLD_CREATION_RESULT_VALID) != 0u &&
          retained_result.request_id_lo ==
              result.request_id_lo &&
          retained_result.request_id_hi ==
              result.request_id_hi;
      memset(&creation, 0, sizeof(creation));
    creation.header.magic =
        AC_PREWORLD_CREATION_EXTENSION_MAGIC;
    creation.header.schema =
        AC_PREWORLD_CREATION_EXTENSION_SCHEMA;
    creation.header.byte_size = sizeof(creation);
    creation.header.bridge_epoch = bridge_epoch;
    creation.header.catalog_offset =
        offsetof(AcPreWorldCreationExtension, catalog);
    creation.header.catalog_size =
        sizeof(AcPreWorldCreationCatalog);
    creation.header.state_offset =
        offsetof(AcPreWorldCreationExtension, state);
    creation.header.state_size =
        sizeof(AcPreWorldCreationState);
    creation.header.request_offset =
        offsetof(AcPreWorldCreationExtension, request);
    creation.header.request_size =
        sizeof(AcPreWorldCreationRequest);
    creation.header.result_offset =
        offsetof(AcPreWorldCreationExtension, result);
    creation.header.result_size =
        sizeof(AcPreWorldCreationResultDetail);
      creation.request.schema =
          AC_PREWORLD_CREATION_REQUEST_SCHEMA;
      creation.result.schema =
          AC_PREWORLD_CREATION_RESULT_SCHEMA;
      if (keep_request) {
          creation.request = retained_request;
      }
      if (keep_result) {
          creation.result = retained_result;
      }
      PublishUnavailable();
}

void AcBridge_TickPreWorldCreation() {
    if (!g_shared || !g_base) return;
    __try {
        const uintptr_t flow =
            Pointer(g_base + UI_FLOW_GLOBAL_RVA);
        const uint32_t mode =
            flow ? U32(flow + 0x8Cu) : 0u;
        const uintptr_t current_ui =
            flow ? Pointer(flow + 0x94u) : 0u;
        const uintptr_t player_system =
            Pointer(g_base + PLAYER_SYSTEM_GLOBAL_RVA);
        const uintptr_t state = player_system
            ? Pointer(player_system + 0x2Cu) : 0u;
        const uintptr_t catalog = state
            ? Pointer(state + 0x254u) : 0u;
        // v139 (#2903): in world, retail's barber page is the creator again; publish it the same way.
        const uintptr_t barber_view = mode != UI_MODE_CHARACTER_GENERATION
            ? AcBridge_BarberOpenView() : 0u;
        if ((mode != UI_MODE_CHARACTER_GENERATION || !current_ui) && !barber_view) {
            g_catalog_pointer = 0u;
            PublishUnavailable();
            return;
        }
        if (!state || !catalog) {
            g_catalog_pointer = 0u;
            PublishUnavailable();
            return;
        }
        const bool barber = barber_view != 0u;
        if (catalog != g_catalog_pointer || barber != g_catalog_barber ||
            !g_catalog_published) {
            g_catalog_pointer = catalog;
            g_catalog_barber = barber;
            const bool valid = GatherCatalog(state, catalog);
            if (barber) g_catalog_candidate.header.flags |= AC_PREWORLD_CREATION_CATALOG_BARBER;
            PublishCatalog(valid);
        }
        PublishState(barber ? GatherBarberState(state, barber_view)
                            : GatherState(state, current_ui));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        PublishUnavailable();
    }
}

void AcBridge_PreWorldCreationShutdown() {
    g_shared = nullptr;
    g_base = 0u;
    g_bridge_epoch = 0u;
    g_catalog_pointer = 0u;
    g_catalog_published = false;
    g_state_published = false;
}
