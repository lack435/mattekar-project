// preworld_capture_proposal.cpp -- validation of a UE character-creation proposal
// against the native catalog and state.
// Split from preworld_capture.cpp; the client layout, shared operation state and
// cross-unit entry points it uses are in preworld_capture_internal.h.

#include <windows.h>
#include <float.h>
#include <math.h>
#include <string.h>
#include "preworld_creation_mutation_policy.h"
#include "preworld_creation_policy.h"
#include "preworld_capture_internal.h"

namespace PreWorldCapturePrivate {
    bool IsCreationOperation(uint32_t operation) {
        return operation >= AC_PREWORLD_OPERATION_BEGIN_CREATE &&
            operation <= AC_PREWORLD_OPERATION_CANCEL_CREATE;
    }

    bool CreationCatalogValid(
            const AcPreWorldCreationCatalog& catalog) {
        return catalog.header.schema ==
                AC_PREWORLD_CREATION_CATALOG_SCHEMA &&
            catalog.header.bridge_epoch ==
                g_shared->preworld_extension.header.bridge_epoch &&
            (catalog.header.flags &
                (AC_PREWORLD_CREATION_CATALOG_VALID |
                 AC_PREWORLD_CREATION_CATALOG_COMPLETE)) ==
                (AC_PREWORLD_CREATION_CATALOG_VALID |
                 AC_PREWORLD_CREATION_CATALOG_COMPLETE) &&
            catalog.header.option_count <=
                AC_PREWORLD_CREATION_MAX_OPTIONS;
    }

    bool CreationStateValid(
            const AcPreWorldCreationState& state) {
        return state.header.schema ==
                AC_PREWORLD_CREATION_STATE_SCHEMA &&
            state.header.bridge_epoch ==
                g_shared->preworld_extension.header.bridge_epoch &&
            (state.header.flags &
                (AC_PREWORLD_CREATION_STATE_VALID |
                 AC_PREWORLD_CREATION_STATE_COMPLETE |
                 AC_PREWORLD_CREATION_STATE_PREVIEW_VALID |
                 AC_PREWORLD_CREATION_STATE_PRIVILEGE_REJECTED)) ==
                (AC_PREWORLD_CREATION_STATE_VALID |
                 AC_PREWORLD_CREATION_STATE_COMPLETE |
                 AC_PREWORLD_CREATION_STATE_PREVIEW_VALID);
    }

    bool HasTerminatedName(const char* name) {
        if (!name || name[0] == '\0') return false;
        for (uint32_t index = 0u;
             index < AC_PREWORLD_NAME_MAX; ++index) {
            const unsigned char value =
                static_cast<unsigned char>(name[index]);
            if (value == 0u) return true;
            if (value < 0x20u || value > 0x7Eu) return false;
        }
        return false;
    }

    bool ReservedWordsAreZero(
            const uint32_t* words, uint32_t count) {
        for (uint32_t index = 0u; index < count; ++index) {
            if (words[index] != 0u) return false;
        }
        return true;
    }

      bool CatalogHas(
              const AcPreWorldCreationCatalog& catalog,
              uint32_t kind, int32_t native_index,
            uint32_t heritage, uint32_t gender) {
        for (uint32_t index = 0u;
             index < catalog.header.option_count; ++index) {
            const AcPreWorldCreationOption& option =
                catalog.options[index];
            if (option.kind == kind &&
                static_cast<int32_t>(option.native_index) ==
                    native_index &&
                option.heritage_key == heritage &&
                option.gender_key == gender &&
                (option.flags &
                    AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) ==
                    0u) {
                return true;
            }
          }
          return false;
      }

      bool ShadeValid(float value) {
        return _finite(value) != 0 &&
            value >= 0.0f && value <= 1.0f;
    }

      uint32_t ValidateCreationProposal(
              const AcPreWorldCreationRequest& request,
              const AcPreWorldCreationCatalog& catalog,
              const AcPreWorldCreationState& state,
              bool require_name) {
        const AcPreWorldCreationProposal& proposal =
            request.proposal;
        if (request.schema !=
                AC_PREWORLD_CREATION_REQUEST_SCHEMA ||
            request._reserved != 0u ||
            proposal.schema !=
                AC_PREWORLD_CREATION_PROPOSAL_SCHEMA ||
            proposal.flags != 0u ||
            !ReservedWordsAreZero(
                proposal._reserved,
                sizeof(proposal._reserved) /
                    sizeof(proposal._reserved[0]))) {
            return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
        }
        if (request.request_id_lo == 0u &&
            request.request_id_hi == 0u) {
            return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
        }
        if (!CreationCatalogValid(catalog) ||
            !CreationStateValid(state)) {
            return AC_PREWORLD_ERROR_CATALOG_UNAVAILABLE;
        }
          if (Join64(
                  proposal.catalog_generation_lo,
                proposal.catalog_generation_hi) !=
            Join64(
                catalog.header.generation_lo,
                catalog.header.generation_hi)) {
              return AC_PREWORLD_ERROR_STALE_CATALOG;
          }
          const uint32_t basic_mutation =
              AcPreWorldClassifyBasicCreationMutation(
                  proposal, state.echo);
            if (!require_name &&
                basic_mutation !=
                    AC_PREWORLD_BASIC_MUTATION_OTHER) {
                if (basic_mutation ==
                        AC_PREWORLD_BASIC_MUTATION_NONE) {
                    return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
                }
              const bool target_valid =
                  basic_mutation ==
                          AC_PREWORLD_BASIC_MUTATION_HERITAGE
                      ? CatalogHas(
                            catalog,
                            AC_PREWORLD_CREATION_OPTION_HERITAGE,
                            static_cast<int32_t>(
                                proposal.heritage_key),
                            proposal.heritage_key, 0u)
                      : basic_mutation ==
                            AC_PREWORLD_BASIC_MUTATION_GENDER
                          ? CatalogHas(
                                catalog,
                                AC_PREWORLD_CREATION_OPTION_GENDER,
                                static_cast<int32_t>(
                                    proposal.gender_key),
                                state.echo.heritage_key,
                                proposal.gender_key)
                          : basic_mutation ==
                                AC_PREWORLD_BASIC_MUTATION_TEMPLATE
                              ? CatalogHas(
                                    catalog,
                                    AC_PREWORLD_CREATION_OPTION_TEMPLATE,
                                    proposal.template_index,
                                    state.echo.heritage_key, 0u)
                              : CatalogHas(
                                    catalog,
                                    AC_PREWORLD_CREATION_OPTION_START_AREA,
                                    static_cast<int32_t>(
                                        proposal.start_area),
                                    0u, 0u);
              return target_valid
                  ? AC_PREWORLD_ERROR_NONE
                  : AC_PREWORLD_ERROR_INVALID_PROPOSAL;
          }
          if ((proposal.requested_name[0] == '\0'
                 ? require_name
                 : !HasTerminatedName(proposal.requested_name)) ||
            proposal.skill_count != state.echo.skill_count ||
            proposal.skill_count >
                AC_PREWORLD_CREATION_MAX_SKILLS ||
            !ShadeValid(proposal.skin_shade) ||
            !ShadeValid(proposal.hair_shade) ||
            !ShadeValid(proposal.headgear_shade) ||
            !ShadeValid(proposal.shirt_shade) ||
            !ShadeValid(proposal.trousers_shade) ||
            !ShadeValid(proposal.footwear_shade)) {
            return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
        }
        if (!CatalogHas(
                catalog, AC_PREWORLD_CREATION_OPTION_HERITAGE,
                static_cast<int32_t>(proposal.heritage_key),
                proposal.heritage_key, 0u) ||
            !CatalogHas(
                catalog, AC_PREWORLD_CREATION_OPTION_GENDER,
                static_cast<int32_t>(proposal.gender_key),
                proposal.heritage_key, proposal.gender_key) ||
            !CatalogHas(
                catalog, AC_PREWORLD_CREATION_OPTION_TEMPLATE,
                proposal.template_index,
                proposal.heritage_key, 0u) ||
            !CatalogHas(
                catalog, AC_PREWORLD_CREATION_OPTION_START_AREA,
                static_cast<int32_t>(proposal.start_area), 0u, 0u)) {
            return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
        }
        struct IndexedField {
            uint32_t kind;
            int32_t value;
        };
        const IndexedField appearance[] = {
            { AC_PREWORLD_CREATION_OPTION_EYES,
              proposal.eyes_index },
            { AC_PREWORLD_CREATION_OPTION_NOSE,
              proposal.nose_index },
            { AC_PREWORLD_CREATION_OPTION_MOUTH,
              proposal.mouth_index },
            { AC_PREWORLD_CREATION_OPTION_HAIR_COLOR,
              proposal.hair_color_index },
            { AC_PREWORLD_CREATION_OPTION_EYE_COLOR,
              proposal.eye_color_index },
            { AC_PREWORLD_CREATION_OPTION_HAIR_STYLE,
              proposal.hair_style_index },
            { AC_PREWORLD_CREATION_OPTION_SHIRT_STYLE,
              proposal.shirt_style_index },
            { AC_PREWORLD_CREATION_OPTION_TROUSERS_STYLE,
              proposal.trousers_style_index },
            { AC_PREWORLD_CREATION_OPTION_FOOTWEAR_STYLE,
              proposal.footwear_style_index },
        };
        for (uint32_t index = 0u;
             index < sizeof(appearance) / sizeof(appearance[0]);
             ++index) {
            if (!CatalogHas(
                    catalog, appearance[index].kind,
                    appearance[index].value,
                    proposal.heritage_key,
                    proposal.gender_key)) {
                return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
            }
        }
        if (proposal.headgear_style_index != -1 &&
            !CatalogHas(
                catalog,
                AC_PREWORLD_CREATION_OPTION_HEADGEAR_STYLE,
                proposal.headgear_style_index,
                proposal.heritage_key,
                proposal.gender_key)) {
            return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
        }
        const int32_t clothing_colors[] = {
            proposal.shirt_color_index,
            proposal.trousers_color_index,
            proposal.footwear_color_index,
        };
        for (uint32_t index = 0u;
             index < sizeof(clothing_colors) /
                 sizeof(clothing_colors[0]); ++index) {
            if (!CatalogHas(
                    catalog,
                    AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR,
                    clothing_colors[index],
                    proposal.heritage_key,
                    proposal.gender_key)) {
                return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
            }
        }
        if (proposal.headgear_style_index == -1) {
            if (proposal.headgear_color_index != -1) {
                return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
            }
        } else if (!CatalogHas(
                catalog,
                AC_PREWORLD_CREATION_OPTION_CLOTHING_COLOR,
                proposal.headgear_color_index,
                proposal.heritage_key,
                proposal.gender_key)) {
            return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
        }
        uint32_t attribute_spend = 0u;
        for (uint32_t index = 0u; index < 6u; ++index) {
            const uint32_t value = proposal.attributes[index];
            if (!AcPreWorldCreationAttributeValid(value)) {
                return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
            }
            attribute_spend += value - 10u;
        }
        if (attribute_spend >
                state.header.total_attribute_credits) {
            return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
        }
          for (uint32_t skill = 0u;
               skill < proposal.skill_count; ++skill) {
              const uint32_t level =
                  proposal.skill_levels[skill];
              // A free trained skill stays trained (#2155); the floor never lifts one the echo has below it.
              const uint32_t minimum =
                  AcPreWorldCreationSkillFloor(
                      catalog, proposal.heritage_key, skill);
              if (level > 3u ||
                  (level < minimum &&
                   state.echo.skill_levels[skill] >= minimum) ||
                  (level == 0u &&
                   state.echo.skill_levels[skill] != 0u)) {
                return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
            }
            if (level != 0u &&
                !CatalogHas(
                    catalog,
                    AC_PREWORLD_CREATION_OPTION_SKILL,
                    static_cast<int32_t>(skill), 0u, 0u)) {
                return AC_PREWORLD_ERROR_INVALID_PROPOSAL;
            }
        }
        return AC_PREWORLD_ERROR_NONE;
    }
}
