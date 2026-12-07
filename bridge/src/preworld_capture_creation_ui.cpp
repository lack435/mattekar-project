// preworld_capture_creation_ui.cpp -- drives retail character generation: applying a
// proposal to the native pages, its echo check, and the submit sequence.
// Split from preworld_capture.cpp; the client layout, shared operation state and
// cross-unit entry points it uses are in preworld_capture_internal.h.

#include <windows.h>
#include <float.h>
#include <math.h>
#include <string.h>
#include "preworld_creation.h"
#include "preworld_creation_echo_reader.h"
#include "preworld_creation_mutation_policy.h"
#include "preworld_creation_policy.h"
#include "preworld_capture_internal.h"

namespace PreWorldCapturePrivate {
    struct ElementMessage {
        uint32_t element_id;
        void* element;
        uint32_t message;
        uint8_t reserved[0x1Cu];
    };
    static_assert(sizeof(ElementMessage) == 0x28u,
                  "native element message must be 0x28 bytes");

    bool ReadCreationObjects(
            void** ui_out, void** state_out, void** page_out,
            uint32_t* mode_out) {
        *ui_out = nullptr;
        *state_out = nullptr;
        *page_out = nullptr;
        *mode_out = 0u;
        void* flow = *reinterpret_cast<void**>(
            g_base + UI_FLOW_GLOBAL_RVA);
        void* player_system = *reinterpret_cast<void**>(
            g_base + PLAYER_SYSTEM_GLOBAL_RVA);
        if (!flow || !player_system) return false;
        const uintptr_t flow_address =
            reinterpret_cast<uintptr_t>(flow);
        *mode_out = *reinterpret_cast<uint32_t*>(
            flow_address + 0x8Cu);
        *ui_out = *reinterpret_cast<void**>(
            flow_address + 0x94u);
        *state_out = *reinterpret_cast<void**>(
            reinterpret_cast<uintptr_t>(player_system) + 0x2Cu);
        if (*ui_out) {
            *page_out = *reinterpret_cast<void**>(
                reinterpret_cast<uintptr_t>(*ui_out) + 0xBCu);
        }
        return *ui_out != nullptr && *state_out != nullptr;
    }

    uint32_t ValidateCreationDispatchObject(
            uint32_t operation, void** ui_out, void** state_out,
            void** page_out) {
        __try {
            uint32_t mode = 0u;
            if (!ReadCreationObjects(
                    ui_out, state_out, page_out, &mode)) {
                return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
            }
            if (operation == AC_PREWORLD_OPERATION_BEGIN_CREATE) {
                if (mode != UI_MODE_CHARACTER_LIST) {
                    return AC_PREWORLD_ERROR_MODE_CHANGED;
                }
                const uintptr_t vftable =
                    *reinterpret_cast<uintptr_t*>(*ui_out);
                if (vftable !=
                        g_base + CHARACTER_MANAGEMENT_VFTABLE_RVA) {
                    return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
                }
                return AC_PREWORLD_ERROR_NONE;
            }
            if (mode != UI_MODE_CHARACTER_GENERATION ||
                *page_out == nullptr) {
                return AC_PREWORLD_ERROR_MODE_CHANGED;
            }
              const bool needs_view =
                  operation == AC_PREWORLD_OPERATION_RANDOMIZE ||
                  operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL;
              if (*reinterpret_cast<uintptr_t*>(*ui_out) !=
                      g_base + CHARACTER_GENERATION_VFTABLE_RVA ||
                  *reinterpret_cast<uintptr_t*>(*page_out) !=
                      g_base + APPEARANCE_PAGE_VFTABLE_RVA ||
                  (needs_view &&
                   *reinterpret_cast<void**>(
                       reinterpret_cast<uintptr_t>(*page_out) + 0x668u) ==
                       nullptr)) {
                return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
            }
            const uintptr_t state =
                reinterpret_cast<uintptr_t>(*state_out);
            if (*reinterpret_cast<uint32_t*>(state + 0x224u) != 0u ||
                *reinterpret_cast<uint32_t*>(state + 0x228u) != 0u) {
                return AC_PREWORLD_ERROR_PRIVILEGE_REQUEST;
            }
            return AC_PREWORLD_ERROR_NONE;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            *ui_out = nullptr;
            *state_out = nullptr;
            *page_out = nullptr;
            return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
        }
    }

    bool AdvanceCategoryIndex(
            void* page, void* state, uint32_t category,
            uintptr_t panel_offset, uintptr_t state_offset,
            uintptr_t count_offset, int32_t target,
            bool includes_none) {
        AppearanceCategoryFn select_category =
            reinterpret_cast<AppearanceCategoryFn>(
                g_base + APPEARANCE_CATEGORY_RVA);
        GetElementByIdFn get_element =
            reinterpret_cast<GetElementByIdFn>(
                g_base + GET_ELEMENT_BY_ID_RVA);
        ElementListenerFn listener =
            reinterpret_cast<ElementListenerFn>(
                g_base + APPEARANCE_LISTENER_RVA);
        const uintptr_t page_address =
            reinterpret_cast<uintptr_t>(page);
        const uintptr_t state_address =
            reinterpret_cast<uintptr_t>(state);
        const int32_t count =
            *reinterpret_cast<int32_t*>(
                page_address + count_offset);
        int32_t current =
            *reinterpret_cast<int32_t*>(
                state_address + state_offset);
        if (count <= 0 ||
            count > static_cast<int32_t>(
                AC_PREWORLD_CREATION_MAX_OPTIONS) ||
            target < (includes_none ? -1 : 0) ||
            target >= count) {
            return false;
        }
        const int32_t cycle = count + (includes_none ? 1 : 0);
        const int32_t current_slot =
            includes_none ? current + 1 : current;
        const int32_t target_slot =
            includes_none ? target + 1 : target;
        if (current_slot < 0 || current_slot >= cycle) return false;
        int32_t steps =
            (target_slot - current_slot + cycle) % cycle;
        select_category(page, category);
        while (steps-- > 0) {
            void* panel = *reinterpret_cast<void**>(
                page_address + panel_offset);
            if (!panel) return false;
            void* button = get_element(panel, 0x1000030Bu);
            if (!button) return false;
            ElementMessage message{};
            message.element_id = 0x1000030Bu;
            message.element = button;
            message.message = 1u;
            listener(page, &message);
        }
        current = *reinterpret_cast<int32_t*>(
            state_address + state_offset);
        return current == target;
    }

    bool SetCategoryChoice(
            void* page, uint32_t category, int32_t target) {
        if (target < 0) return false;
        reinterpret_cast<AppearanceCategoryFn>(
            g_base + APPEARANCE_CATEGORY_RVA)(page, category);
        reinterpret_cast<AppearanceChoiceFn>(
            g_base + APPEARANCE_CHOICE_RVA)(page, target);
        return true;
    }

    bool UpdateCreationView(void* page) {
        if (!page) return false;
        void* view = *reinterpret_cast<void**>(
            reinterpret_cast<uintptr_t>(page) + 0x668u);
        if (!view) return false;
        reinterpret_cast<SetVoidFn>(
            g_base + UPDATE_CREATION_VIEW_RVA)(view);
        return true;
    }

      bool CaptureExpectedCreationEcho(
              void* state,
              AcPreWorldCreationProposal* expected) {
          if (!state || !expected || !g_shared) return false;
          __try {
              const AcPreWorldCreationCatalog& catalog =
                  g_shared->preworld_extension.creation.catalog;
              return AcPreWorldReadNativeCreationProposal(
                  reinterpret_cast<uintptr_t>(state),
                  Join64(
                      catalog.header.generation_lo,
                      catalog.header.generation_hi),
                  expected);
          } __except (EXCEPTION_EXECUTE_HANDLER) {
              return false;
          }
      }

      bool ApplyCreationProposal(
              void* state, void* page,
              const AcPreWorldCreationProposal& proposal,
              uint32_t basic_mutation) {
          const uintptr_t state_address =
              reinterpret_cast<uintptr_t>(state);
          if (basic_mutation ==
                  AC_PREWORLD_BASIC_MUTATION_HERITAGE) {
              reinterpret_cast<SetIntFn>(
                  g_base + SET_HERITAGE_RVA)(
                      state,
                      static_cast<int>(proposal.heritage_key));
              return UpdateCreationView(page);
          }
          if (basic_mutation ==
                  AC_PREWORLD_BASIC_MUTATION_GENDER) {
              reinterpret_cast<SetIntFn>(
                  g_base + SET_GENDER_RVA)(
                      state,
                      static_cast<int>(proposal.gender_key));
              return UpdateCreationView(page);
          }
          if (basic_mutation ==
                  AC_PREWORLD_BASIC_MUTATION_TEMPLATE) {
                reinterpret_cast<SetTemplateFn>(
                    g_base + SET_TEMPLATE_RVA)(
                        state, proposal.template_index, true);
                return UpdateCreationView(page);
          }
          if (basic_mutation ==
                  AC_PREWORLD_BASIC_MUTATION_START_AREA) {
              reinterpret_cast<SetIntFn>(
                  g_base + SET_START_AREA_RVA)(
                      state,
                      static_cast<int>(proposal.start_area));
              return true;
          }
        bool fit_template = false;
        if (*reinterpret_cast<uint32_t*>(
                state_address + 0xD4u) !=
                proposal.heritage_key) {
            reinterpret_cast<SetIntFn>(
                g_base + SET_HERITAGE_RVA)(
                    state,
                    static_cast<int>(proposal.heritage_key));
            fit_template = true;
        }
        if (*reinterpret_cast<uint32_t*>(
                state_address + 0xD8u) !=
                proposal.gender_key) {
            reinterpret_cast<SetIntFn>(
                g_base + SET_GENDER_RVA)(
                    state,
                    static_cast<int>(proposal.gender_key));
            fit_template = true;
        }
        if (*reinterpret_cast<int32_t*>(
                state_address + 0x180u) !=
                proposal.template_index) {
            reinterpret_cast<SetTemplateFn>(
                g_base + SET_TEMPLATE_RVA)(
                    state, proposal.template_index, false);
            fit_template = true;
        }
        if (*reinterpret_cast<uint32_t*>(
                state_address + 0x1F8u) !=
                proposal.start_area) {
            reinterpret_cast<SetIntFn>(
                g_base + SET_START_AREA_RVA)(
                    state,
                    static_cast<int>(proposal.start_area));
        }
        if (fit_template) {
            reinterpret_cast<SetVoidFn>(
                g_base + FIT_TEMPLATE_RVA)(state);
        }

        for (uint32_t index = 0u; index < 6u; ++index) {
            const uintptr_t attribute =
                state_address + 0x184u + index * 4u;
            const uint32_t current =
                *reinterpret_cast<uint32_t*>(attribute);
            const uint32_t target = proposal.attributes[index];
            if (current <= target) continue;
            SetAttributeFn setter =
                reinterpret_cast<SetAttributeFn>(
                    g_base + SET_ATTRIBUTE_RVAS[index]);
            if (setter(
                    state,
                    static_cast<int>(target),
                    false) == 0 &&
                *reinterpret_cast<uint32_t*>(attribute) !=
                    target) {
                return false;
            }
        }
        for (uint32_t index = 0u; index < 6u; ++index) {
            const uintptr_t attribute =
                state_address + 0x184u + index * 4u;
            const uint32_t current =
                *reinterpret_cast<uint32_t*>(attribute);
            const uint32_t target = proposal.attributes[index];
            if (current >= target) continue;
            SetAttributeFn setter =
                reinterpret_cast<SetAttributeFn>(
                    g_base + SET_ATTRIBUTE_RVAS[index]);
            if (setter(
                    state, static_cast<int>(target), false) == 0 &&
                *reinterpret_cast<uint32_t*>(attribute) != target) {
                return false;
            }
        }

          SetSkillLevelFn set_skill =
              reinterpret_cast<SetSkillLevelFn>(
                  g_base + SET_SKILL_LEVEL_RVA);
          const uint32_t skill_count =
              *reinterpret_cast<uint32_t*>(
                  state_address + 0x1ACu);
        const uintptr_t levels =
            *reinterpret_cast<uintptr_t*>(
                state_address + 0x1B0u);
        if (skill_count != proposal.skill_count ||
            (skill_count != 0u && !levels)) {
            return false;
          }
          for (uint32_t skill = 0u;
               skill < skill_count; ++skill) {
              const uint32_t current =
                  *reinterpret_cast<uint32_t*>(
                      levels + skill * 4u);
              const uint32_t target =
                  proposal.skill_levels[skill];
              if (current > target &&
                  set_skill(
                      state, skill,
                      static_cast<int>(target)) == 0 &&
                  *reinterpret_cast<uint32_t*>(
                      levels + skill * 4u) != target) {
                  return false;
              }
          }
          for (uint32_t skill = 0u;
               skill < skill_count; ++skill) {
              const uint32_t current =
                  *reinterpret_cast<uint32_t*>(
                      levels + skill * 4u);
              const uint32_t target =
                  proposal.skill_levels[skill];
              if (current < target &&
                  set_skill(
                      state, skill,
                      static_cast<int>(target)) == 0 &&
                  *reinterpret_cast<uint32_t*>(
                      levels + skill * 4u) != target) {
                  return false;
              }
          }

        reinterpret_cast<SetNameFn>(
            g_base + SET_NAME_RVA)(
                state, proposal.requested_name);

          if ((*reinterpret_cast<int32_t*>(
                   state_address + 0xF0u) !=
                   proposal.hair_style_index &&
               !AdvanceCategoryIndex(
                   page, state, 1u, 0x624u, 0xF0u, 0x700u,
                   proposal.hair_style_index, false)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0xE8u) !=
                   proposal.hair_color_index &&
               !SetCategoryChoice(
                   page, 1u, proposal.hair_color_index)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0xECu) !=
                   proposal.eye_color_index &&
               !SetCategoryChoice(
                   page, 2u, proposal.eye_color_index)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0xDCu) !=
                   proposal.eyes_index &&
               !AdvanceCategoryIndex(
                   page, state, 3u, 0x628u, 0xDCu, 0x718u,
                   proposal.eyes_index, false)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0xE0u) !=
                   proposal.nose_index &&
               !AdvanceCategoryIndex(
                   page, state, 4u, 0x62Cu, 0xE0u, 0x730u,
                   proposal.nose_index, false)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0xE4u) !=
                   proposal.mouth_index &&
               !AdvanceCategoryIndex(
                   page, state, 5u, 0x630u, 0xE4u, 0x748u,
                   proposal.mouth_index, false)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0xF4u) !=
                   proposal.headgear_style_index &&
               !AdvanceCategoryIndex(
                   page, state, 6u, 0x638u, 0xF4u, 0x778u,
                   proposal.headgear_style_index, true)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0xFCu) !=
                   proposal.shirt_style_index &&
               !AdvanceCategoryIndex(
                   page, state, 7u, 0x63Cu, 0xFCu, 0x790u,
                   proposal.shirt_style_index, false)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0x104u) !=
                   proposal.trousers_style_index &&
               !AdvanceCategoryIndex(
                   page, state, 8u, 0x640u, 0x104u, 0x7A8u,
                   proposal.trousers_style_index, false)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0x10Cu) !=
                   proposal.footwear_style_index &&
               !AdvanceCategoryIndex(
                   page, state, 9u, 0x644u, 0x10Cu, 0x7C0u,
                   proposal.footwear_style_index, false))) {
            return false;
          }
          if (proposal.headgear_style_index != -1 &&
              *reinterpret_cast<int32_t*>(
                  state_address + 0xF8u) !=
                  proposal.headgear_color_index &&
              !SetCategoryChoice(
                  page, 6u, proposal.headgear_color_index)) {
              return false;
          }
          if ((*reinterpret_cast<int32_t*>(
                   state_address + 0x100u) !=
                   proposal.shirt_color_index &&
               !SetCategoryChoice(
                   page, 7u, proposal.shirt_color_index)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0x108u) !=
                   proposal.trousers_color_index &&
               !SetCategoryChoice(
                   page, 8u, proposal.trousers_color_index)) ||
              (*reinterpret_cast<int32_t*>(
                   state_address + 0x110u) !=
                   proposal.footwear_color_index &&
               !SetCategoryChoice(
                   page, 9u, proposal.footwear_color_index))) {
              return false;
          }

          if (fabs(
                  *reinterpret_cast<double*>(
                      state_address + 0x148u) -
                  static_cast<double>(proposal.skin_shade)) >
                  0.0002) {
              reinterpret_cast<SetDoubleFn>(
                  g_base + SET_SKIN_SHADE_RVA)(
                      state, proposal.skin_shade);
          }
          if (fabs(
                  *reinterpret_cast<double*>(
                      state_address + 0x150u) -
                  static_cast<double>(proposal.hair_shade)) >
                  0.0002) {
              reinterpret_cast<SetDoubleFn>(
                  g_base + SET_HAIR_SHADE_RVA)(
                      state, proposal.hair_shade);
          }
        AppearanceShadeFn set_clothing_shade =
            reinterpret_cast<AppearanceShadeFn>(
                g_base + APPEARANCE_SHADE_RVA);
        const float clothing_shades[] = {
            proposal.headgear_shade,
            proposal.shirt_shade,
            proposal.trousers_shade,
            proposal.footwear_shade,
          };
          for (uint32_t index = 0u; index < 4u; ++index) {
              if (fabs(
                      *reinterpret_cast<double*>(
                          state_address + 0x158u +
                          index * 8u) -
                      static_cast<double>(
                          clothing_shades[index])) <=
                      0.0002) {
                  continue;
              }
              reinterpret_cast<AppearanceCategoryFn>(
                g_base + APPEARANCE_CATEGORY_RVA)(
                    page, 6u + index);
            set_clothing_shade(
                page, clothing_shades[index]);
        }
        return UpdateCreationView(page);
    }

    bool FloatMatches(float left, float right) {
        return fabs(
            static_cast<double>(left) -
            static_cast<double>(right)) <= 0.0002;
    }

    bool ProposalEchoMatches(
            const AcPreWorldCreationProposal& proposal,
            const AcPreWorldCreationProposal& echo,
            bool require_name) {
        if (echo.heritage_key != proposal.heritage_key ||
            echo.gender_key != proposal.gender_key ||
            echo.template_index != proposal.template_index ||
            echo.start_area != proposal.start_area ||
            echo.eyes_index != proposal.eyes_index ||
            echo.nose_index != proposal.nose_index ||
            echo.mouth_index != proposal.mouth_index ||
            echo.hair_color_index !=
                proposal.hair_color_index ||
            echo.eye_color_index !=
                proposal.eye_color_index ||
            echo.hair_style_index !=
                proposal.hair_style_index ||
            echo.headgear_style_index !=
                proposal.headgear_style_index ||
            echo.headgear_color_index !=
                proposal.headgear_color_index ||
            echo.shirt_style_index !=
                proposal.shirt_style_index ||
            echo.shirt_color_index !=
                proposal.shirt_color_index ||
            echo.trousers_style_index !=
                proposal.trousers_style_index ||
            echo.trousers_color_index !=
                proposal.trousers_color_index ||
            echo.footwear_style_index !=
                proposal.footwear_style_index ||
            echo.footwear_color_index !=
                proposal.footwear_color_index ||
            !FloatMatches(echo.skin_shade, proposal.skin_shade) ||
            !FloatMatches(echo.hair_shade, proposal.hair_shade) ||
            !FloatMatches(
                echo.headgear_shade,
                proposal.headgear_shade) ||
            !FloatMatches(
                echo.shirt_shade, proposal.shirt_shade) ||
            !FloatMatches(
                echo.trousers_shade,
                proposal.trousers_shade) ||
            !FloatMatches(
                echo.footwear_shade,
                proposal.footwear_shade) ||
            echo.skill_count != proposal.skill_count) {
            return false;
        }
        for (uint32_t index = 0u; index < 6u; ++index) {
            if (echo.attributes[index] !=
                proposal.attributes[index]) {
                return false;
            }
        }
        for (uint32_t index = 0u;
             index < proposal.skill_count; ++index) {
            if (echo.skill_levels[index] !=
                proposal.skill_levels[index]) {
                return false;
            }
        }
        return !require_name ||
            HasTerminatedName(proposal.requested_name);
    }

    bool CopyReturnedName(
            const char* source, uint32_t source_capacity) {
        return AcPreWorldCopyBoundedAsciiName(
            source, source_capacity, g_active.returned_name,
            sizeof(g_active.returned_name));
    }

      bool PrepareNativeSubmit(void* ui) {
          reinterpret_cast<SetProgressStateFn>(
              g_base + SET_PROGRESS_STATE_RVA)(ui, 6u);
          g_active.creation_stage = 1u;
          return true;
      }

      void SetNativeText(
              void* element, const wchar_t* text) {
          uintptr_t pstring = 0u;
          bool constructed = false;
          __try {
              reinterpret_cast<PStringWideCtorFn>(
                  g_base + PSTRING_WIDE_CTOR_RVA)(
                      &pstring, text);
              constructed = true;
              reinterpret_cast<SetTextFn>(
                  g_base + SET_TEXT_RVA)(
                      element, &pstring);
          } __finally {
              if (constructed) {
                  reinterpret_cast<PStringWideDtorFn>(
                      g_base + PSTRING_WIDE_DTOR_RVA)(
                          &pstring);
              }
          }
      }

      uint32_t AdvanceNativeSubmit() {
        void* ui = nullptr;
        void* state = nullptr;
        void* page = nullptr;
        uint32_t error = ValidateCreationDispatchObject(
            g_active.request.operation, &ui, &state, &page);
        if (error != AC_PREWORLD_ERROR_NONE) return error;
        const uintptr_t ui_address =
            reinterpret_cast<uintptr_t>(ui);
        if (*reinterpret_cast<uint32_t*>(
                ui_address + 0xF8u) != 6u) {
            return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
        }
        void* summary = *reinterpret_cast<void**>(
            ui_address + 0xC4u);
        void* finish_button = *reinterpret_cast<void**>(
            ui_address + 0xE8u);
        void* name_box = summary
            ? *reinterpret_cast<void**>(
                reinterpret_cast<uintptr_t>(summary) + 0x608u)
            : nullptr;
        if (!summary || !finish_button || !name_box) {
            return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
        }
        if (*reinterpret_cast<uintptr_t*>(summary) !=
                g_base + SUMMARY_PAGE_VFTABLE_RVA ||
            *reinterpret_cast<uintptr_t*>(finish_button) !=
                g_base + BUTTON_VFTABLE_RVA ||
            *reinterpret_cast<uintptr_t*>(name_box) !=
                g_base + TEXT_ENTRY_VFTABLE_RVA) {
            return AC_PREWORLD_ERROR_NATIVE_NOT_READY;
        }
        if (!ProposalEchoMatches(
                g_active.creation_request.proposal,
                g_shared->preworld_extension.creation.state.echo,
                true)) {
            return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
        }

        wchar_t wide_name[AC_PREWORLD_NAME_MAX] = {};
        for (uint32_t index = 0u;
             index < AC_PREWORLD_NAME_MAX - 1u; ++index) {
            const unsigned char value =
                static_cast<unsigned char>(
                    g_active.creation_request.proposal.
                        requested_name[index]);
            wide_name[index] = static_cast<wchar_t>(value);
            if (value == 0u) break;
        }
          SetNativeText(name_box, wide_name);

        ElementMessage name_message{};
        name_message.element_id = 0x10000402u;
        name_message.element = name_box;
        name_message.message = 0x12u;
        reinterpret_cast<ElementListenerFn>(
            g_base + SUMMARY_LISTENER_RVA)(
                summary, &name_message);

        const uintptr_t state_address =
            reinterpret_cast<uintptr_t>(state);
        if (*reinterpret_cast<uint8_t*>(
                reinterpret_cast<uintptr_t>(summary) +
                    0x61Cu) == 0u ||
            *reinterpret_cast<uint32_t*>(
                state_address + 0x224u) != 0u ||
            *reinterpret_cast<uint32_t*>(
                state_address + 0x228u) != 0u) {
            return AC_PREWORLD_ERROR_NATIVE_REJECTED;
        }
        if (!CopyReturnedName(
                reinterpret_cast<const char*>(
                    state_address + 0x1D0u),
                33u)) {
            return AC_PREWORLD_ERROR_NATIVE_REJECTED;
        }
        g_active.initial_verification_serial =
            InterlockedCompareExchange(
                &g_verification_serial, 0, 0);
        ElementMessage finish_message{};
        finish_message.element_id = 0x100003C8u;
        finish_message.element = finish_button;
        finish_message.message = 1u;
        if (g_active.request.operation ==
                AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) {
            AcPreWorldCreationMarkDispatchAttempted(
                &g_active.creation_stage);
            const int result =
                reinterpret_cast<DoFinishFn>(
                    g_base + DO_FINISH_RVA)(ui, false);
            g_active.native_result =
                static_cast<uint32_t>(result);
            if (result == 0) {
                return AC_PREWORLD_ERROR_NATIVE_REJECTED;
            }
        } else {
            AcPreWorldCreationMarkDispatchAttempted(
                &g_active.creation_stage);
            reinterpret_cast<ElementListenerFn>(
                g_base + MAIN_LISTENER_RVA)(
                    ui, &finish_message);
            if (*reinterpret_cast<int32_t*>(
                    state_address + 0x1A0u) > 0) {
                return
                    AC_PREWORLD_ERROR_CREDIT_CONFIRMATION_REQUIRED;
            }
        }
        if (*reinterpret_cast<uint32_t*>(
                state_address + 0x220u) != 2u) {
            return AC_PREWORLD_ERROR_NATIVE_REJECTED;
        }
        return AC_PREWORLD_ERROR_NONE;
    }

    uint32_t SafeAdvanceNativeSubmit() {
        __try {
            return AdvanceNativeSubmit();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return AC_PREWORLD_ERROR_NATIVE_EXCEPTION;
        }
    }
}
