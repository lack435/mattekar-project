#include "AcCore/AcSocialActions.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcCharacterCreation.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcPackedText.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace AcCore
{
	enum class ESocialPayload { Unknown, Empty, Word, Text, TextThenWord, WordThenText, TextThenText, SharePreference };
	using FActionType = ESocialActionType;
	using FRefusal = ESocialActionRefusal;
	static constexpr uint32_t ShareExperienceOption = 15;

	static bool EqualsNoCase(std::string_view Left, std::string_view Right)
	{
		return Left.size() == Right.size() && std::equal(Left.begin(), Left.end(), Right.begin(),
			[](char A, char B) { return std::tolower(static_cast<unsigned char>(A)) == std::tolower(static_cast<unsigned char>(B)); });
	}

	std::optional<uint32_t> ParseAllegianceHouseSelector(std::string_view Arguments)
	{
		std::string_view Words[2];
		size_t Count = 0;
		size_t Position = 0;
		while (Position < Arguments.size())
		{
			const size_t Start = Arguments.find_first_not_of(' ', Position);
			if (Start == std::string_view::npos)
			{
				break;
			}
			const size_t End = std::min(Arguments.find(' ', Start), Arguments.size());
			if (Count < 2)
			{
				Words[Count] = Arguments.substr(Start, End - Start);
			}
			++Count;
			Position = End;
		}
		// Fewer than two words is the status request, whatever the one word is.
		if (Count < 2)
		{
			return 1u;
		}
		const bool bOpen = EqualsNoCase(Words[1], "open");
		if (!bOpen && !EqualsNoCase(Words[1], "close"))
		{
			return std::nullopt;
		}
		if (EqualsNoCase(Words[0], "guest"))
		{
			return bOpen ? 2u : 3u;
		}
		if (EqualsNoCase(Words[0], "storage"))
		{
			return bOpen ? 4u : 5u;
		}
		return std::nullopt;
	}

	static ESocialPayload GetSocialPayload(ESocialActionType Type)
	{
		switch (Type)
		{
		case FActionType::ClearFriends:
		case FActionType::QueryAllegianceName:
		case FActionType::ClearAllegianceName:
		case FActionType::ListAllegianceOfficerTitles:
		case FActionType::ClearAllegianceOfficerTitles:
		case FActionType::QueryAllegianceMotd:
		case FActionType::ClearAllegianceMotd:
		case FActionType::ListAllegianceBans:
		case FActionType::ListAllegianceOfficers:
		case FActionType::ClearAllegianceOfficers:
		case FActionType::RecallAllegianceHometown:
			return ESocialPayload::Empty;
		case FActionType::RemoveFriend:
		case FActionType::AllegianceHouseAction:
		case FActionType::SwearAllegiance:
		case FActionType::BreakAllegiance:
		case FActionType::RequestAllegianceUpdates:
		case FActionType::AllegianceLock:
		case FActionType::QuitFellowship:
		case FActionType::DismissFellow:
		case FActionType::RecruitFellow:
		case FActionType::RequestFellowshipUpdates:
		case FActionType::AssignFellowshipLeader:
		case FActionType::SetFellowshipOpen:
			return ESocialPayload::Word;
		case FActionType::AddFriend:
		case FActionType::SetAllegianceName:
		case FActionType::SetApprovedAllegianceVassal:
		case FActionType::SetAllegianceMotd:
		case FActionType::RemoveAllegianceOfficer:
		case FActionType::QueryAllegianceMember:
		case FActionType::AddAllegianceBan:
		case FActionType::RemoveAllegianceBan:
			return ESocialPayload::Text;
		case FActionType::CreateFellowship:
		case FActionType::SetAllegianceOfficer:
		case FActionType::BreakAllegianceByName:
		case FActionType::SetAllegianceChatGag:
			return ESocialPayload::TextThenWord;
		case FActionType::KickAllegianceChat:
			return ESocialPayload::TextThenText;
		case FActionType::SetAllegianceOfficerTitle:
			return ESocialPayload::WordThenText;
		case FActionType::ShareExperiencePreference:
			return ESocialPayload::SharePreference;
		}
		return ESocialPayload::Unknown;
	}

	std::vector<uint8_t> EncodeSocialAction(uint32_t Sequence, const FSocialAction& Action)
	{
		std::vector<uint8_t> Bytes;
		AppendPackedValue(Bytes, GameActionMessageType);
		AppendPackedValue(Bytes, Sequence);
		AppendPackedValue(Bytes, static_cast<uint32_t>(Action.Type));
		const ESocialPayload Layout = GetSocialPayload(Action.Type);
		if (Layout == ESocialPayload::Unknown)
		{
			return {};
		}
		if (Layout == ESocialPayload::SharePreference)
		{
			AppendPackedValue(Bytes, ShareExperienceOption);
		}
		if (Layout == ESocialPayload::Word || Layout == ESocialPayload::WordThenText ||
			Layout == ESocialPayload::SharePreference)
		{
			AppendPackedValue(Bytes, Action.Value);
		}
		if ((Layout == ESocialPayload::Text || Layout == ESocialPayload::TextThenWord ||
			Layout == ESocialPayload::WordThenText || Layout == ESocialPayload::TextThenText) && !AppendPackedText(Bytes, Action.Text))
		{
			return {};
		}
		if (Layout == ESocialPayload::TextThenWord)
		{
			AppendPackedValue(Bytes, Action.Value);
		}
		if (Layout == ESocialPayload::TextThenText && !AppendPackedText(Bytes, Action.Reason))
		{
			return {};
		}
		return Bytes;
	}

	static bool DecodeSocialPayload(FByteReader& Reader, FSocialAction& OutAction)
	{
		uint32_t Option = 0;
		switch (GetSocialPayload(OutAction.Type))
		{
		case ESocialPayload::Empty: return true;
		case ESocialPayload::Word: return Reader.ReadU32(OutAction.Value);
		case ESocialPayload::Text: return ReadPackedText(Reader, OutAction.Text);
		case ESocialPayload::TextThenWord:
			return ReadPackedText(Reader, OutAction.Text) && Reader.ReadU32(OutAction.Value);
		case ESocialPayload::WordThenText:
			return Reader.ReadU32(OutAction.Value) && ReadPackedText(Reader, OutAction.Text);
		case ESocialPayload::TextThenText:
			return ReadPackedText(Reader, OutAction.Text) && ReadPackedText(Reader, OutAction.Reason);
		case ESocialPayload::SharePreference:
			return Reader.ReadU32(Option) && Option == ShareExperienceOption && Reader.ReadU32(OutAction.Value);
		case ESocialPayload::Unknown: break;
		}
		return false;
	}

	bool DecodeSocialAction(const uint8_t* Message, size_t Size, FSocialActionMessage& OutMessage)
	{
		FByteReader Reader(Message, Size);
		FSocialActionMessage Decoded{};
		uint32_t Type = 0;
		uint32_t ActionType = 0;
		if (!Reader.ReadU32(Type) || Type != GameActionMessageType ||
			!Reader.ReadU32(Decoded.Sequence) || !Reader.ReadU32(ActionType))
		{
			OutMessage = {};
			return false;
		}
		Decoded.Action.Type = static_cast<ESocialActionType>(ActionType);
		if (!DecodeSocialPayload(Reader, Decoded.Action))
		{
			OutMessage = {};
			return false;
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	static FSocialActionPlan Refuse(FRefusal Refusal)
	{
		return {Refusal, {}, {}, {}};
	}

	static FSocialActionPlan Send(ESocialActionType Type, uint32_t Value = 0, std::string Text = {}, std::string Reason = {})
	{
		return {FRefusal::None, FSocialAction{Type, Value, std::move(Text), std::move(Reason)}, {}, {}};
	}

	static FSocialActionPlan Prompt(ESocialConfirmation Type, uint32_t Id, std::string_view Name)
	{
		if (Name.empty())
		{
			return Refuse(FRefusal::EmptyName);
		}
		return {FRefusal::None, {}, {}, FSocialActionPrompt{Type, Id, std::string(Name)}};
	}

	static const FAllegianceNode* FindAllegianceNode(const FSocialActionState& State, uint32_t Id)
	{
		if (!Id || !State.Allegiance)
		{
			return nullptr;
		}
		const auto& Nodes = State.Allegiance->Nodes;
		const auto Found = std::find_if(Nodes.begin(), Nodes.end(),
			[Id](const FAllegianceNode& Node) { return Node.CharacterId == Id; });
		return Found != Nodes.end() ? &*Found : nullptr;
	}

	static const FAllegianceNode* FindPatron(const FSocialActionState& State)
	{
		const FAllegianceNode* Player = FindAllegianceNode(State, State.PlayerId);
		return Player ? FindAllegianceNode(State, Player->ParentId) : nullptr;
	}

	static FRefusal CheckWorldSelection(const FSocialActionState& State)
	{
		if (!State.WorldSelectionId)
		{
			return FRefusal::NoSelection;
		}
		if (State.WorldSelectionId == State.PlayerId)
		{
			return FRefusal::Self;
		}
		return State.bWorldSelectionIsPlayer ? FRefusal::None : FRefusal::NotAPlayer;
	}

	static FSocialActionPlan PlanSwear(const FSocialActionState& State)
	{
		if (FindPatron(State))
		{
			return Refuse(FRefusal::HasPatron);
		}
		const FRefusal Selection = CheckWorldSelection(State);
		if (Selection != FRefusal::None)
		{
			return Refuse(Selection);
		}
		if (FindAllegianceNode(State, State.WorldSelectionId))
		{
			return Refuse(FRefusal::AlreadyInAllegiance);
		}
		if (State.bSwearDialogOpen)
		{
			return Refuse(FRefusal::ConfirmationPending);
		}
		return Prompt(ESocialConfirmation::Swear, State.WorldSelectionId, State.WorldSelectionName);
	}

	static FSocialActionPlan PlanBreakWithPatron(const FSocialActionState& State)
	{
		if (State.bBreakDialogOpen)
		{
			return Refuse(FRefusal::ConfirmationPending);
		}
		if (const FAllegianceNode* Patron = FindPatron(State))
		{
			return Prompt(ESocialConfirmation::BreakWithPatron, Patron->CharacterId, Patron->Name);
		}
		return Refuse(FRefusal::NoPatron);
	}

	FSocialActionPlan PlanKickVassal(const FSocialActionState& State)
	{
		if (State.bKickDialogOpen)
		{
			return Refuse(FRefusal::ConfirmationPending);
		}
		if (!State.SelectedVassalId)
		{
			return Refuse(FRefusal::NoSelection);
		}
		if (const FAllegianceNode* Vassal = FindAllegianceNode(State, State.SelectedVassalId))
		{
			return Prompt(ESocialConfirmation::KickVassal, Vassal->CharacterId, Vassal->Name);
		}
		return Refuse(FRefusal::NoAllegianceEntry);
	}

	std::optional<FSocialAction> ConfirmSocialAction(const FSocialActionState& State,
		const FSocialActionPrompt& Prompt, bool bAccepted)
	{
		if (!bAccepted)
		{
			return std::nullopt;
		}
		switch (Prompt.Type)
		{
		case ESocialConfirmation::Swear:
			if (Prompt.CharacterId)
			{
				return FSocialAction{FActionType::SwearAllegiance, Prompt.CharacterId, {}};
			}
			break;
		case ESocialConfirmation::BreakWithPatron:
		{
			const FAllegianceNode* Patron = FindPatron(State);
			return FSocialAction{FActionType::BreakAllegiance, Patron ? Patron->CharacterId : 0, {}};
		}
		case ESocialConfirmation::KickVassal:
			if (Prompt.CharacterId)
			{
				return FSocialAction{FActionType::BreakAllegiance, Prompt.CharacterId, {}};
			}
			break;
		}
		return std::nullopt;
	}

	static bool IsFellow(const FFellowshipFullUpdate& Fellowship, uint32_t Id)
	{
		return std::any_of(Fellowship.Members.begin(), Fellowship.Members.end(),
			[Id](const FFellowshipMember& Fellow) { return Fellow.CharacterId == Id; });
	}

	static uint32_t SelectSuccessor(const FFellowshipFullUpdate& Fellowship, size_t InitialMemberCount)
	{
		if (!Fellowship.MemberBucketCount)
		{
			return 0;
		}
		uint32_t Successor = 0;
		uint32_t BestBucket = Fellowship.MemberBucketCount;
		const auto Consider = [&](uint32_t Id)
		{
			const uint32_t Bucket = Id % Fellowship.MemberBucketCount;
			if (Id && Id != Fellowship.LeaderId && Bucket < BestBucket)
			{
				Successor = Id;
				BestBucket = Bucket;
			}
		};
		// The panel's hash chain reverses wire order on full updates. Later additions
		// prepend in the game system and land at the end of the panel's copied chain.
		const size_t InitialEnd = std::min(InitialMemberCount, Fellowship.Members.size());
		for (size_t Index = InitialEnd; Index != 0; --Index)
		{
			Consider(Fellowship.Members[Index - 1].CharacterId);
		}
		for (size_t Index = InitialEnd; Index < Fellowship.Members.size(); ++Index)
		{
			Consider(Fellowship.Members[Index].CharacterId);
		}
		return Successor;
	}

	static FSocialActionPlan PlanFellowship(const FSocialActionState& State, const FSocialAction& Request)
	{
		const FFellowshipFullUpdate* Fellowship = State.Fellowship;
		if (!Fellowship)
		{
			return Refuse(FRefusal::NoFellowship);
		}
		const bool bLeader = Fellowship->LeaderId == State.PlayerId;
		if (Request.Type == FActionType::RecruitFellow)
		{
			if (!bLeader && !Fellowship->Open)
			{
				return Refuse(FRefusal::LeaderRequired);
			}
			const FRefusal Selection = CheckWorldSelection(State);
			if (Selection != FRefusal::None)
			{
				return Refuse(Selection);
			}
			if (IsFellow(*Fellowship, State.WorldSelectionId))
			{
				return Refuse(FRefusal::AlreadyAFellow);
			}
			if (Fellowship->Members.size() >= 9)
			{
				return Refuse(FRefusal::FellowshipFull);
			}
			return Send(Request.Type, State.WorldSelectionId);
		}
		if (Request.Type == FActionType::QuitFellowship && !Request.Value)
		{
			FSocialActionPlan Plan = Send(Request.Type);
			if (bLeader)
			{
				const size_t InitialCount = State.InitialFellowshipMemberCount.value_or(Fellowship->Members.size());
				if (const uint32_t Successor = SelectSuccessor(*Fellowship, InitialCount))
				{
					Plan.Second = std::move(Plan.First);
					Plan.First = FSocialAction{FActionType::AssignFellowshipLeader, Successor, {}};
				}
			}
			return Plan;
		}
		if (!bLeader)
		{
			return Refuse(FRefusal::LeaderRequired);
		}
		if (Request.Type == FActionType::SetFellowshipOpen)
		{
			return Send(Request.Type, Fellowship->Open == 0 ? 1u : 0u);
		}
		if (Request.Type == FActionType::QuitFellowship)
		{
			return Send(Request.Type, 1);
		}
		if (!State.SelectedFellowId)
		{
			return Refuse(FRefusal::NoSelection);
		}
		if (!IsFellow(*Fellowship, State.SelectedFellowId))
		{
			return Refuse(FRefusal::NotAFellow);
		}
		if (State.SelectedFellowId == State.PlayerId)
		{
			return Refuse(FRefusal::Self);
		}
		return Send(Request.Type, State.SelectedFellowId);
	}

	FSocialActionPlan PlanSocialAction(const FSocialActionState& State, const FSocialAction& Request)
	{
		if (Request.Text.find('\0') != std::string::npos || Request.Reason.find('\0') != std::string::npos)
		{
			return Refuse(FRefusal::InvalidText);
		}
		switch (Request.Type)
		{
		case FActionType::CreateFellowship:
			if (State.Fellowship)
			{
				return Refuse(FRefusal::AlreadyInFellowship);
			}
			if (Request.Text.empty())
			{
				return Refuse(FRefusal::EmptyName);
			}
			if (Request.Text.size() > MaximumCharacterNameBytes)
			{
				return Refuse(FRefusal::InvalidText);
			}
			return Send(Request.Type, State.bShareExperiencePreference ? 1u : 0u,
				FormatCharacterCreationName(Request.Text));
		case FActionType::RecruitFellow:
		case FActionType::QuitFellowship:
		case FActionType::DismissFellow:
		case FActionType::AssignFellowshipLeader:
		case FActionType::SetFellowshipOpen:
			return PlanFellowship(State, Request);
		case FActionType::ShareExperiencePreference:
			if ((Request.Value != 0) == State.bShareExperiencePreference)
			{
				return Refuse(FRefusal::Unchanged);
			}
			return Send(Request.Type, Request.Value ? 1u : 0u);
		case FActionType::SwearAllegiance:
			return PlanSwear(State);
		case FActionType::BreakAllegiance:
			return PlanBreakWithPatron(State);
		case FActionType::BreakAllegianceByName:
		case FActionType::SetAllegianceChatGag:
			return Request.Text.empty() ? Refuse(FRefusal::EmptyName) :
				Send(Request.Type, Request.Value ? 1u : 0u, Request.Text);
		case FActionType::RequestAllegianceUpdates:
			return Send(Request.Type, Request.Value ? 1u : 0u);
		case FActionType::QueryAllegianceMember:
			return Request.Text.empty() ? Refuse(FRefusal::EmptyName) : Send(Request.Type, 0, Request.Text);
		case FActionType::AddFriend:
			if (Request.Text.empty())
			{
				return Refuse(FRefusal::EmptyName);
			}
			if (State.FriendCount >= 100)
			{
				return Refuse(FRefusal::FriendsFull);
			}
			return Send(Request.Type, 0, Request.Text);
		case FActionType::RemoveFriend:
			return State.SelectedFriendId ? Send(Request.Type, State.SelectedFriendId) : Refuse(FRefusal::NoSelection);
		case FActionType::SetAllegianceOfficerTitle:
			if (Request.Value < 1 || Request.Value > 3)
			{
				return Refuse(FRefusal::InvalidOfficerTitleIndex);
			}
			return Send(Request.Type, Request.Value, Request.Text);
		case FActionType::SetAllegianceOfficer:
			if (Request.Value < 1 || Request.Value > 3)
			{
				return Refuse(FRefusal::InvalidOfficerLevel);
			}
			[[fallthrough]];
		case FActionType::RemoveAllegianceOfficer:
		case FActionType::AddAllegianceBan:
		case FActionType::RemoveAllegianceBan:
			return Request.Text.empty() ? Refuse(FRefusal::EmptyName) : Send(Request.Type, Request.Value, Request.Text);
		default:
			break;
		}
		if (GetSocialPayload(Request.Type) == ESocialPayload::Unknown)
		{
			return Refuse(FRefusal::UnknownAction);
		}
		return Send(Request.Type, Request.Value, Request.Text, Request.Reason);
	}

	static char LowerFriendNameByte(char Byte)
	{
		return Byte >= 'A' && Byte <= 'Z' ? static_cast<char>(Byte + ('a' - 'A')) : Byte;
	}

	uint32_t FindFriendByName(const std::vector<FFriendData>& Friends, std::string_view Name)
	{
		if (Name.empty())
		{
			return 0;
		}
		for (const FFriendData& Friend : Friends)
		{
			std::string_view StoredName(Friend.Name);
			const size_t First = StoredName.find_first_not_of('+');
			if (First != std::string_view::npos)
			{
				StoredName.remove_prefix(First);
				if (std::equal(Name.begin(), Name.end(), StoredName.begin(), StoredName.end(),
					[](char Left, char Right) { return LowerFriendNameByte(Left) == LowerFriendNameByte(Right); }))
				{
					return Friend.CharacterId;
				}
			}
		}
		return 0;
	}
}
