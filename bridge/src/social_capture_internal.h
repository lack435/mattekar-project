// social_capture_internal.h -- what the social_capture*.cpp units share: the
// live-verified client layout (RVAs, offsets, native prototypes), the pending-operation
// and allegiance-title records, the Social state social_capture.cpp owns that the
// other units read, and the cross-unit entry points. Internal to Social capture; the
// public surface is social_capture.h.
#pragma once
#include <windows.h>
#include <stdint.h>
#include "ac_bridge_protocol.h"
#include "social_channel.h"

namespace SocialCapturePrivate {
    const uintptr_t GET_FELLOWSHIP_SYSTEM_RVA = 0x169E30u;
    const uintptr_t GET_ALLEGIANCE_SYSTEM_RVA = 0x16AD30u;
    const uintptr_t ALLEGIANCE_GET_TITLE_RVA = 0x1B7620u;
    const uintptr_t EXPERIENCE_PROPORTION_RVA = 0x1BACC0u;
    const uintptr_t EVEN_SPLIT_PERCENT_RVA = 0x1BACE0u;
    const uintptr_t ASSIGN_LEADER_RVA = 0x2A6ED0u;
    const uintptr_t CHANGE_OPEN_RVA = 0x2A6FA0u;
    const uintptr_t DISMISS_RVA = 0x2A7070u;
    const uintptr_t QUIT_RVA = 0x2A7140u;
    const uintptr_t RECRUIT_RVA = 0x2A7210u;
    const uintptr_t CREATE_RVA = 0x2A7700u;
    const uintptr_t FELLOWSHIP_UPDATE_REQUEST_RVA = 0x2A72E0u;
    const uintptr_t CONFIRMATION_RESPONSE_RVA = 0x2A2030u;
    const uintptr_t FELLOWSHIP_REQUEST_NOTICE_RVA = 0x2A75B0u;
    const uintptr_t ABORT_CONFIRMATION_NOTICE_RVA = 0x2A3280u;
    const uintptr_t SWEAR_ALLEGIANCE_RVA = 0x2A80F0u;
    const uintptr_t BREAK_ALLEGIANCE_RVA = 0x2A78E0u;
    const uintptr_t ALLEGIANCE_REQUEST_NOTICE_RVA = 0x2A8380u;
    const uintptr_t ADD_FRIEND_RVA = 0x2A6B70u;
    const uintptr_t REMOVE_FRIEND_RVA = 0x2A65B0u;
    const uintptr_t MODIFY_ACCOUNT_SQUELCH_RVA = 0x2A5000u;
    const uintptr_t MODIFY_CHARACTER_SQUELCH_RVA = 0x2A50F0u;
    const uintptr_t SQUELCH_INFO_IS_EMPTY_RVA = 0x2B1AF0u;
    const uintptr_t COMMUNICATION_SYSTEM_GLOBAL_RVA = 0x470BE4u;
    const uintptr_t NOTICE_GET_HANDLERS_RVA = 0x03C930u;
    const uintptr_t NOTICE_HANDLER_GLOBAL_RVA = 0x438374u;
    const uintptr_t FRIENDS_UI_VTABLE_RVA = 0x3A5AB0u;
    const uint32_t FRIENDS_UPDATE_NOTICE = 0x004DD26Fu;
    const uint32_t FRIENDS_NOTICE_HANDLER_OFFSET = 0x5F8u;
    const uint32_t FRIENDS_LIST_OFFSET = 0x610u;
    const uintptr_t COBJECTMAINT_RVA = 0x442ADCu;
    const uintptr_t IS_PLAYER_RVA = 0x18D6C0u;
    const uint32_t OBJMAINT_WEENIE_TABLE = 180u;
    const uint32_t HASH_MASK = 4u;
    const uint32_t HASH_SHIFT = 8u;
    const uint32_t HASH_BUCKETS = 12u;
    const uint32_t HASH_NODE_NEXT = 4u;
    const uint32_t HASH_NODE_ID = 8u;
    const uint32_t MAX_BUCKETS = 64u;
    const uint64_t OPERATION_TIMEOUT_MS = 5000u;
    const uint64_t INVITATION_TIMEOUT_MS = 35000u;

    typedef void* (__cdecl* GetFellowshipSystemFn)();
    typedef void* (__cdecl* GetAllegianceSystemFn)();
    typedef uint32_t (__cdecl* ExperienceProportionFn)(uint32_t);
    typedef float (__cdecl* EvenSplitPercentFn)(uint32_t);
    typedef bool (__cdecl* FellowshipIidActionFn)(uint32_t);
    typedef bool (__cdecl* FellowshipCreateFn)(void*, int);
    typedef bool (__cdecl* FellowshipUpdateRequestFn)(int);
    typedef bool (__cdecl* FriendAddFn)(void*);
    typedef bool (__cdecl* AccountSquelchFn)(int, void*);
    typedef bool (__cdecl* CharacterSquelchFn)(int, uint32_t, void*, uint32_t);
    typedef int (__thiscall* SquelchInfoIsEmptyFn)(void*);
    typedef void* (__thiscall* NoticeGetHandlersFn)(void*, uint32_t);
    typedef bool (__cdecl* ConfirmationResponseFn)(uint32_t, uint32_t, int);
    typedef void (__thiscall* PStringCtorFn)(void*, const char*);
    typedef void (__thiscall* PStringDtorFn)(void*);
    typedef int (__thiscall* IsPlayerFn)(void*);
    typedef int (__thiscall* AllegianceGetTitleFn)(void*, void*);
    typedef bool (__cdecl* FellowshipRequestNoticeFn)(void*, uint32_t);
    typedef bool (__cdecl* AbortConfirmationNoticeFn)(int, uint32_t);

    struct PendingOperation {
        bool active;
        AcSocialOperationMailbox request;
        uint32_t request_seq;
        uint32_t native_result;
        uint64_t started_ms;
        // #2455: AcBridge_ReadWeenieErrorSeq() when the request went to the server.
        uint32_t weenie_error_baseline;
    };

    struct AllegianceTitleCacheEntry {
        uint32_t rank;
        uint32_t heritage;
        uint32_t gender;
        char title[AC_SOCIAL_NAME_MAX];
    };

    // Defined in social_capture.cpp.
    extern AcBridgeShared* g_shared;
    extern AcSquelchSnapshot g_last_squelch;
    extern uint32_t g_last_squelch_iids[AC_SQUELCH_MAX_ENTRIES];
    void ClearInvitation(uint32_t matching_context = 0u);
    void ClearAllegianceInvitation(uint32_t matching_context = 0u);
    bool LockInput();
    void UnlockInput();

    // social_capture_operations.cpp
    extern PendingOperation g_pending;
    void PublishResult(
            AcSocialExtension* extension,
            const AcSocialOperationMailbox& request,
            uint32_t request_seq, uint32_t native_result,
            uint32_t terminal_state, uint32_t error_code,
            uint32_t flags, uint32_t server_error = 0u);

    // social_capture_gather.cpp
    extern AllegianceTitleCacheEntry g_allegiance_title_cache[64];
    extern uint32_t g_allegiance_title_cache_count;
    bool CopyLegacyString(
            uintptr_t field, char (&out)[AC_SOCIAL_NAME_MAX]);
    bool GatherFriends(uintptr_t base, AcFriendsSnapshot* out);
    bool GatherSquelch(
            uintptr_t base, AcSquelchSnapshot* out, uint32_t* entry_iids);
    bool GatherFellowship(
            uintptr_t base, AcSocialSnapshot* out);
    bool GatherAllegiance(
            uintptr_t base, uint32_t player_iid,
            AcAllegianceSnapshot* out);
}
