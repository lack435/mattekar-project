#pragma once

// Engine-free. See re/wire/social-actions.md.
#include "AcCore/AcCoreApi.h"
#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcSocialMessages.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	enum class ESocialActionType : uint32_t
	{
		ShareExperiencePreference = 0x0005,
		RemoveFriend = 0x0017,
		AddFriend = 0x0018,
		SwearAllegiance = 0x001D,
		BreakAllegiance = 0x001E,
		RequestAllegianceUpdates = 0x001F,
		ClearFriends = 0x0025,
		QueryAllegianceName = 0x0030,
		ClearAllegianceName = 0x0031,
		SetAllegianceName = 0x0033,
		SetAllegianceOfficer = 0x003B,
		SetAllegianceOfficerTitle = 0x003C,
		ListAllegianceOfficerTitles = 0x003D,
		ClearAllegianceOfficerTitles = 0x003E,
		AllegianceLock = 0x003F,
		SetApprovedAllegianceVassal = 0x0040,
		SetAllegianceChatGag = 0x0041,
		AllegianceHouseAction = 0x0042,
		CreateFellowship = 0x00A2,
		QuitFellowship = 0x00A3,
		DismissFellow = 0x00A4,
		RecruitFellow = 0x00A5,
		RequestFellowshipUpdates = 0x00A6,
		SetAllegianceMotd = 0x0254,
		QueryAllegianceMotd = 0x0255,
		ClearAllegianceMotd = 0x0256,
		BreakAllegianceByName = 0x0277,
		QueryAllegianceMember = 0x027B,
		AssignFellowshipLeader = 0x0290,
		SetFellowshipOpen = 0x0291,
		KickAllegianceChat = 0x02A0,
		AddAllegianceBan = 0x02A1,
		RemoveAllegianceBan = 0x02A2,
		ListAllegianceBans = 0x02A3,
		RemoveAllegianceOfficer = 0x02A5,
		ListAllegianceOfficers = 0x02A6,
		ClearAllegianceOfficers = 0x02A7,
		RecallAllegianceHometown = 0x02AB
	};

	struct FSocialAction
	{
		ESocialActionType Type{};
		uint32_t Value = 0;
		std::string Text;
		std::string Reason;
	};

	struct FSocialActionMessage
	{
		uint32_t Sequence = 0;
		FSocialAction Action;
	};

	// The selector stock `@allegiance house` sends for the words after `house` (re/wire/social-actions.md):
	// 1 status, 2 and 3 guest open and close, 4 and 5 storage open and close. Empty for any other pair, which
	// sends nothing (the allegiance command then prints its usage line).
	AC_CORE_API std::optional<uint32_t> ParseAllegianceHouseSelector(std::string_view Arguments);

	// Wire codec. Plan a UI action before encoding it for a live session.
	AC_CORE_API std::vector<uint8_t> EncodeSocialAction(uint32_t Sequence, const FSocialAction& Action);
	AC_CORE_API bool DecodeSocialAction(const uint8_t* Message, size_t Size, FSocialActionMessage& OutMessage);

	enum class ESocialActionRefusal : uint8_t
	{
		None,
		AlreadyInFellowship,
		NoFellowship,
		LeaderRequired,
		FellowshipFull,
		NoSelection,
		NotAPlayer,
		Self,
		AlreadyAFellow,
		NotAFellow,
		HasPatron,
		AlreadyInAllegiance,
		NoPatron,
		NoAllegianceEntry,
		ConfirmationPending,
		EmptyName,
		InvalidText,
		InvalidOfficerLevel,
		InvalidOfficerTitleIndex,
		FriendsFull,
		Unchanged,
		UnknownAction
	};

	struct FSocialActionState
	{
		uint32_t PlayerId = 0;
		uint32_t WorldSelectionId = 0;
		bool bWorldSelectionIsPlayer = false;
		std::string_view WorldSelectionName;
		uint32_t SelectedFellowId = 0;
		uint32_t SelectedVassalId = 0;
		uint32_t SelectedFriendId = 0;
		size_t FriendCount = 0;
		bool bShareExperiencePreference = false;
		bool bSwearDialogOpen = false;
		bool bBreakDialogOpen = false;
		bool bKickDialogOpen = false;
		const FFellowshipFullUpdate* Fellowship = nullptr;
		// The full update supplies the prefix. New members are appended by the state owner.
		// Omit this for a fresh full update.
		std::optional<size_t> InitialFellowshipMemberCount;
		const FAllegianceProfile* Allegiance = nullptr;
	};

	enum class ESocialConfirmation : uint8_t
	{
		Swear,
		BreakWithPatron,
		KickVassal
	};

	struct FSocialActionPrompt
	{
		ESocialConfirmation Type = ESocialConfirmation::Swear;
		uint32_t CharacterId = 0;
		std::string Name;
	};

	struct FSocialActionPlan
	{
		ESocialActionRefusal Refusal = ESocialActionRefusal::None;
		std::optional<FSocialAction> First;
		std::optional<FSocialAction> Second;
		std::optional<FSocialActionPrompt> Prompt;
	};

	// Selection comes from the state. Value selects disband, preference, account-wide break,
	// officer level or title index. Names and MOTD text come from parsed commands.
	// SetFellowshipOpen toggles the current panel value. A planned share/open/clear action also
	// tells the UI which local preference, openness or friends display to update immediately.
	AC_CORE_API FSocialActionPlan PlanSocialAction(const FSocialActionState& State, const FSocialAction& Request);
	AC_CORE_API FSocialActionPlan PlanKickVassal(const FSocialActionState& State);
	AC_CORE_API std::optional<FSocialAction> ConfirmSocialAction(
		const FSocialActionState& State, const FSocialActionPrompt& Prompt, bool bAccepted);

	// Slash-command removal selects the first matching list entry in retail list order.
	AC_CORE_API uint32_t FindFriendByName(const std::vector<FFriendData>& Friends, std::string_view Name);
}
