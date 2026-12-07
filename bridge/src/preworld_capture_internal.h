// preworld_capture_internal.h -- what the preworld_capture*.cpp units share: the
// live-verified client layout (RVAs, native prototypes), the in-flight operation record
// and the pre-world state preworld_capture.cpp owns, and the entry points each unit
// provides. Internal to the pre-world capture; the public surface is preworld_capture.h.
#pragma once
#include <windows.h>
#include <stddef.h>
#include <stdint.h>
#include "ac_bridge_protocol.h"
#include "preworld_publication_policy.h"

namespace PreWorldCapturePrivate {
    const uintptr_t UI_FLOW_GLOBAL_RVA = 0x43E72Cu;
    const uintptr_t PLAYER_SYSTEM_GLOBAL_RVA = 0x47119Cu;
    const uintptr_t SELECT_CHARACTER_RVA = 0x0ECDF0u;
    const uintptr_t ENTER_GAME_RVA = 0x0EE0D0u;
    const uintptr_t DELETE_CHARACTER_RVA = 0x1605A0u;
    const uintptr_t CHARACTER_GET_NAME_RVA = 0x0FE980u;
    const uintptr_t CHARACTER_GET_GID_RVA = 0x0FE9B0u;
    const uintptr_t CHARACTER_GET_SLOT_RVA = 0x0FE9E0u;
    const uintptr_t CHARACTER_MANAGEMENT_VFTABLE_RVA = 0x3C3FB0u;
    const uintptr_t CHARACTER_GENERATION_VFTABLE_RVA = 0x3C2F88u;
    const uintptr_t APPEARANCE_PAGE_VFTABLE_RVA = 0x3A0D88u;
    const uintptr_t SUMMARY_PAGE_VFTABLE_RVA = 0x3A0080u;
    const uintptr_t BUTTON_VFTABLE_RVA = 0x39E280u;
    const uintptr_t TEXT_ENTRY_VFTABLE_RVA = 0x39D198u;
    const uintptr_t QUEUE_UI_MODE_RVA = 0x2A1740u;
    const uintptr_t GET_ELEMENT_BY_ID_RVA = 0x063C00u;
    const uintptr_t APPEARANCE_SHADE_RVA = 0x07CC10u;
    const uintptr_t APPEARANCE_CHOICE_RVA = 0x07E100u;
    const uintptr_t APPEARANCE_CATEGORY_RVA = 0x07E610u;
    const uintptr_t APPEARANCE_LISTENER_RVA = 0x07F2E0u;
    const uintptr_t SET_PROGRESS_STATE_RVA = 0x0E86A0u;
    const uintptr_t RECV_VERIFICATION_RVA = 0x0E9CC0u;
    const uintptr_t DO_FINISH_RVA = 0x0E9E00u;
    const uintptr_t MAIN_LISTENER_RVA = 0x0EA0E0u;
    const uintptr_t PSTRING_WIDE_CTOR_RVA = 0x002730u;
    const uintptr_t PSTRING_WIDE_DTOR_RVA = 0x0011B0u;
    const uintptr_t SET_TEXT_RVA = 0x06A740u;
    const uintptr_t SUMMARY_LISTENER_RVA = 0x07C300u;
    const uintptr_t RANDOMIZE_CHARACTER_RVA = 0x1C7D60u;
    const uintptr_t SET_SKIN_SHADE_RVA = 0x1C4830u;
    const uintptr_t SET_HAIR_SHADE_RVA = 0x1C4860u;
    const uintptr_t SET_SKILL_LEVEL_RVA = 0x1C4C00u;
    const uintptr_t SET_NAME_RVA = 0x1C4CF0u;
    const uintptr_t SET_START_AREA_RVA = 0x1C4FE0u;
    const uintptr_t SET_ATTRIBUTE_RVAS[6] = {
        0x1C5640u, 0x1C56C0u, 0x1C5740u,
        0x1C57C0u, 0x1C5840u, 0x1C58C0u,
    };
    const uintptr_t SET_TEMPLATE_RVA = 0x1C6A40u;
    const uintptr_t FIT_TEMPLATE_RVA = 0x1C7110u;
    const uintptr_t SET_GENDER_RVA = 0x1C7480u;
    const uintptr_t SET_HERITAGE_RVA = 0x1C7780u;
    const uintptr_t UPDATE_CREATION_VIEW_RVA = 0x0EF660u;
    const uint32_t UI_MODE_GAMEPLAY = 0x10000008u;
    const uint32_t UI_MODE_CHARACTER_LIST = 0x1000000Au;
    const uint32_t UI_MODE_CHARACTER_GENERATION = 0x1000000Bu;
    const uint64_t SELECT_OPERATION_TIMEOUT_MS = 15000u;
    const uint64_t ENTER_OPERATION_TIMEOUT_MS = 120000u;
    const uint64_t CREATE_OPERATION_TIMEOUT_MS = 30000u;
    const uint64_t SUBMIT_OPERATION_TIMEOUT_MS = 120000u;
    const uint64_t DELETE_OPERATION_TIMEOUT_MS = 30000u;

    typedef const char* (__thiscall* GetNameFn)(void*, int);
    typedef uint32_t (__thiscall* GetGidFn)(void*, int);
    typedef int (__thiscall* GetSlotFn)(void*, uint32_t);
    typedef void (__thiscall* SelectCharacterFn)(void*, uint32_t);
    typedef void (__thiscall* EnterGameFn)(void*);
    typedef void (__thiscall* DeleteCharacterFn)(void*, uint32_t);
    typedef void (__cdecl* QueueUiModeFn)(uint32_t);
    typedef void* (__thiscall* GetElementByIdFn)(void*, uint32_t);
    typedef void (__thiscall* AppearanceShadeFn)(void*, double);
    typedef void (__thiscall* AppearanceChoiceFn)(void*, int);
    typedef void (__thiscall* AppearanceCategoryFn)(void*, uint32_t);
    typedef void (__thiscall* ElementListenerFn)(void*, void*);
    typedef void (__thiscall* SetProgressStateFn)(void*, uint32_t);
    typedef int (__thiscall* DoFinishFn)(void*, bool);
    typedef void (__thiscall* PStringWideCtorFn)(void*, const wchar_t*);
    typedef void (__thiscall* PStringWideDtorFn)(void*);
    typedef void (__thiscall* SetTextFn)(void*, void*);
    typedef void (__thiscall* RandomizeCharacterFn)(void*, uint8_t);
    typedef void (__thiscall* SetDoubleFn)(void*, double);
    typedef int (__thiscall* SetSkillLevelFn)(void*, uint32_t, int);
    typedef void (__thiscall* SetNameFn)(void*, const char*);
    typedef void (__thiscall* SetIntFn)(void*, int);
    typedef int (__thiscall* SetAttributeFn)(void*, int, bool);
    typedef void (__thiscall* SetTemplateFn)(void*, int, bool);
    typedef void (__thiscall* SetVoidFn)(void*);
    typedef void (__thiscall* RecvVerificationFn)(void*, uint32_t);

    enum NativeDispatchOutcome {
        NATIVE_DISPATCH_NOT_ATTEMPTED = 0,
        NATIVE_DISPATCHED = 1,
        NATIVE_DISPATCH_NOT_DISPATCHED = 2,
        NATIVE_DISPATCH_EXCEPTION = 3,
    };

    struct ActiveOperation {
        bool occupied;
        bool dispatched;
        uint32_t request_seq;
        AcPreWorldOperationMailbox request;
        uint64_t deadline;
        uint32_t native_result;
        NativeDispatchOutcome dispatch_outcome;
        AcPreWorldCreationRequest creation_request;
        AcPreWorldDeletionRequest deletion_request;
        uint64_t submitted_generation;
        uint64_t initial_creation_generation;
        LONG initial_verification_serial;
        uint32_t creation_stage;
        uint32_t verification_response;
        uint32_t result_gid;
          uint32_t creation_error;
          uint32_t basic_creation_mutation;
          bool expected_creation_echo_valid;
          AcPreWorldCreationProposal expected_creation_echo;
          bool entered_in_world;
        char returned_name[AC_PREWORLD_NAME_MAX];
    };

    // Shared pre-world state (defined in preworld_capture.cpp).
    extern AcBridgeShared* g_shared;
    extern uintptr_t g_base;
    extern AcPreWorldSnapshot g_candidate;
    extern AcPreWorldSnapshot g_last_good;
    extern AcPreWorldSnapshot g_last_roster;
    extern uint64_t g_generation;
    extern bool g_have_last_good;
    extern bool g_have_last_roster;
    extern AcPreWorldPublicationPolicy g_publication_policy;
    extern volatile LONG g_verification_serial;
    extern ActiveOperation g_active;

    // preworld_capture.cpp
    uint64_t Join64(uint32_t lo, uint32_t hi);
    void Split64(uint64_t value, uint32_t* lo, uint32_t* hi);
    uint64_t HashBytes(const void* data, size_t size);

    // preworld_capture_roster.cpp
    bool GatherSnapshot();
    void PublishCandidate(bool valid);
    const AcPreWorldIdentity* FindIdentity(uint32_t gid);

    // preworld_capture_proposal.cpp
    bool IsCreationOperation(uint32_t operation);
    bool CreationCatalogValid(
            const AcPreWorldCreationCatalog& catalog);
    bool CreationStateValid(
            const AcPreWorldCreationState& state);
    bool HasTerminatedName(const char* name);
    uint32_t ValidateCreationProposal(
            const AcPreWorldCreationRequest& request,
            const AcPreWorldCreationCatalog& catalog,
            const AcPreWorldCreationState& state,
            bool require_name);

    // preworld_capture_creation_ui.cpp
    uint32_t ValidateCreationDispatchObject(
            uint32_t operation, void** ui_out, void** state_out,
            void** page_out);
    bool UpdateCreationView(void* page);
    bool CaptureExpectedCreationEcho(
            void* state,
            AcPreWorldCreationProposal* expected);
    bool ApplyCreationProposal(
            void* state, void* page,
            const AcPreWorldCreationProposal& proposal,
            uint32_t basic_mutation);
    bool ProposalEchoMatches(
            const AcPreWorldCreationProposal& proposal,
            const AcPreWorldCreationProposal& echo,
            bool require_name);
    bool CopyReturnedName(
            const char* source, uint32_t source_capacity);
    bool PrepareNativeSubmit(void* ui);
    uint32_t SafeAdvanceNativeSubmit();
}
