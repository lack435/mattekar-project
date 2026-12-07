#include "AcCore/AcSocialActions.h"

#include <cassert>
#include <initializer_list>
#include <vector>

using AcCore::ConfirmSocialAction;
using AcCore::DecodeSocialAction;
using AcCore::EncodeSocialAction;
using AcCore::FAllegianceProfile;
using AcCore::FFellowshipFullUpdate;
using AcCore::FFriendData;
using AcCore::FindFriendByName;
using AcCore::FSocialAction;
using AcCore::FSocialActionMessage;
using AcCore::FSocialActionState;
using AcCore::PlanKickVassal;
using AcCore::PlanSocialAction;
using FActionType = AcCore::ESocialActionType;
using FRefusal = AcCore::ESocialActionRefusal;
using FBytes = std::vector<uint8_t>;

static void CheckWire(const FSocialAction& Action, std::initializer_list<uint8_t> Payload)
{
	const auto Type = static_cast<uint32_t>(Action.Type);
	FBytes Expected{0xB1, 0xF7, 0, 0, 0x12, 0x34, 0x56, 0x78,
		static_cast<uint8_t>(Type), static_cast<uint8_t>(Type >> 8), 0, 0};
	Expected.insert(Expected.end(), Payload);
	const FBytes Actual = EncodeSocialAction(0x78563412, Action);
	assert(Actual == Expected);
	FSocialActionMessage Decoded{};
	assert(DecodeSocialAction(Actual.data(), Actual.size(), Decoded));
	assert(Decoded.Sequence == 0x78563412 && Decoded.Action.Type == Action.Type);
	assert(Decoded.Action.Text == Action.Text && Decoded.Action.Value == Action.Value);
	assert(Decoded.Action.Reason == Action.Reason);
	for (size_t Size = 0; Size < Actual.size(); ++Size)
	{
		Decoded.Sequence = 42;
		Decoded.Action.Text = "previous";
		assert(!DecodeSocialAction(Actual.data(), Size, Decoded));
		assert(Decoded.Sequence == 0 && Decoded.Action.Text.empty());
	}
	Expected.push_back(0xA5);
	assert(DecodeSocialAction(Expected.data(), Expected.size(), Decoded));
	Expected[0] = 0xB0;
	assert(!DecodeSocialAction(Expected.data(), Expected.size(), Decoded));
	Expected[0] = 0xB1;
	Expected[9] = 0xFF;
	assert(!DecodeSocialAction(Expected.data(), Expected.size(), Decoded));
}

static void CheckCodecs()
{
	CheckWire({FActionType::ClearFriends, 0, {}}, {});
	CheckWire({FActionType::RecruitFellow, 0x5000002A, {}}, {0x2A, 0, 0, 0x50});
	CheckWire({FActionType::AddFriend, 0, "Ada"}, {3, 0, 'A', 'd', 'a', 0, 0, 0});
	CheckWire({FActionType::RequestAllegianceUpdates, 1, {}}, {1, 0, 0, 0});
	CheckWire({FActionType::RequestAllegianceUpdates, 0, {}}, {0, 0, 0, 0});
	CheckWire({FActionType::QueryAllegianceMember, 0, "Lugikago"}, {8, 0, 'L', 'u', 'g', 'i', 'k', 'a', 'g', 'o', 0, 0});
	CheckWire({FActionType::CreateFellowship, 1, "Ada"}, {3, 0, 'A', 'd', 'a', 0, 0, 0, 1, 0, 0, 0});
	CheckWire({FActionType::SetAllegianceOfficer, 3, "Al"}, {2, 0, 'A', 'l', 3, 0, 0, 0});
	CheckWire({FActionType::SetAllegianceOfficerTitle, 2, "Sir"}, {2, 0, 0, 0, 3, 0, 'S', 'i', 'r', 0, 0, 0});
	CheckWire({FActionType::SetAllegianceChatGag, 1, "Al"}, {2, 0, 'A', 'l', 1, 0, 0, 0});
	CheckWire({FActionType::SetAllegianceChatGag, 0, "Ada"}, {3, 0, 'A', 'd', 'a', 0, 0, 0, 0, 0, 0, 0});
	CheckWire({FActionType::KickAllegianceChat, 0, "Al", "Why"}, {2, 0, 'A', 'l', 3, 0, 'W', 'h', 'y', 0, 0, 0});
	CheckWire({FActionType::KickAllegianceChat, 0, "", ""}, {0, 0, 0, 0, 0, 0, 0, 0});
	CheckWire({FActionType::ShareExperiencePreference, 1, {}}, {15, 0, 0, 0, 1, 0, 0, 0});
	FBytes OtherOption = EncodeSocialAction(1, {FActionType::ShareExperiencePreference, 1, {}});
	OtherOption[12] = 17;
	FSocialActionMessage Decoded{};
	assert(!DecodeSocialAction(OtherOption.data(), OtherOption.size(), Decoded));
	assert(EncodeSocialAction(1, {}).empty());
}

static void CheckFellowship()
{
	FSocialActionState State{};
	State.PlayerId = 10;
	State.WorldSelectionId = 21;
	State.bWorldSelectionIsPlayer = true;
	const auto Plan = [&](FActionType Type, uint32_t Value = 0, std::string Text = {})
	{
		return PlanSocialAction(State, {Type, Value, Text});
	};

	assert(Plan(FActionType::CreateFellowship).Refusal == FRefusal::EmptyName);
	assert(Plan(FActionType::CreateFellowship, 0, std::string(33, 'X')).Refusal == FRefusal::InvalidText);
	assert(Plan(FActionType::CreateFellowship, 0, std::string("ab\0c", 4)).Refusal == FRefusal::InvalidText);
	assert(Plan(FActionType::CreateFellowship, 0, "  aLpha--IX  ").First->Text == "Alpha-IX");
	assert(Plan(FActionType::CreateFellowship, 0, "123").First->Text.empty());
	State.bShareExperiencePreference = true;
	assert(Plan(FActionType::CreateFellowship, 0, "x").First->Value == 1);
	assert(Plan(FActionType::ShareExperiencePreference, 1).Refusal == FRefusal::Unchanged);
	assert(Plan(FActionType::ShareExperiencePreference, 0).First->Value == 0);
	assert(Plan(FActionType::RecruitFellow).Refusal == FRefusal::NoFellowship);

	FFellowshipFullUpdate Fellowship{};
	Fellowship.LeaderId = State.PlayerId;
	Fellowship.MemberBucketCount = 10;
	for (const uint32_t Id : {10u, 12u, 11u, 31u})
	{
		Fellowship.Members.emplace_back().CharacterId = Id;
	}
	State.Fellowship = &Fellowship;
	assert(Plan(FActionType::CreateFellowship, 0, "x").Refusal == FRefusal::AlreadyInFellowship);
	assert(Plan(FActionType::RecruitFellow).First->Value == 21);
	State.bWorldSelectionIsPlayer = false;
	assert(Plan(FActionType::RecruitFellow).Refusal == FRefusal::NotAPlayer);
	State.bWorldSelectionIsPlayer = true;
	State.WorldSelectionId = 0;
	assert(Plan(FActionType::RecruitFellow).Refusal == FRefusal::NoSelection);
	State.WorldSelectionId = 10;
	assert(Plan(FActionType::RecruitFellow).Refusal == FRefusal::Self);
	State.WorldSelectionId = 31;
	assert(Plan(FActionType::RecruitFellow).Refusal == FRefusal::AlreadyAFellow);
	State.WorldSelectionId = 21;
	Fellowship.Members.resize(9);
	assert(Plan(FActionType::RecruitFellow).Refusal == FRefusal::FellowshipFull);
	Fellowship.Members.resize(4);

	assert(Plan(FActionType::DismissFellow).Refusal == FRefusal::NoSelection);
	State.SelectedFellowId = 21;
	assert(Plan(FActionType::DismissFellow).Refusal == FRefusal::NotAFellow);
	State.SelectedFellowId = 10;
	assert(Plan(FActionType::AssignFellowshipLeader).Refusal == FRefusal::Self);
	State.SelectedFellowId = 31;
	assert(Plan(FActionType::AssignFellowshipLeader).First->Value == 31);
	assert(Plan(FActionType::DismissFellow).First->Value == 31);
	assert(Plan(FActionType::SetFellowshipOpen).First->Value == 1);
	assert(Plan(FActionType::QuitFellowship, 1).First->Value == 1);
	const auto LeaderQuit = Plan(FActionType::QuitFellowship);
	assert(LeaderQuit.First->Type == FActionType::AssignFellowshipLeader && LeaderQuit.First->Value == 31);
	assert(LeaderQuit.Second->Type == FActionType::QuitFellowship && LeaderQuit.Second->Value == 0);
	Fellowship.Members.emplace_back().CharacterId = 41;
	State.InitialFellowshipMemberCount = 3;
	assert(Plan(FActionType::QuitFellowship).First->Value == 11);
	Fellowship.Members.resize(1);
	assert(!Plan(FActionType::QuitFellowship).Second);

	Fellowship.LeaderId = 11;
	assert(Plan(FActionType::QuitFellowship).First->Type == FActionType::QuitFellowship);
	assert(Plan(FActionType::QuitFellowship, 1).Refusal == FRefusal::LeaderRequired);
	assert(Plan(FActionType::SetFellowshipOpen).Refusal == FRefusal::LeaderRequired);
	assert(Plan(FActionType::DismissFellow).Refusal == FRefusal::LeaderRequired);
	assert(Plan(FActionType::RecruitFellow).Refusal == FRefusal::LeaderRequired);
	Fellowship.Open = -1;
	assert(Plan(FActionType::RecruitFellow).First->Value == 21);
	Fellowship.LeaderId = State.PlayerId;
	assert(Plan(FActionType::SetFellowshipOpen).First->Value == 0);
}

static void CheckAllegiance()
{
	FSocialActionState State{};
	State.PlayerId = 10;
	const auto Swear = [&] { return PlanSocialAction(State, {FActionType::SwearAllegiance, 0, {}}); };
	const auto Break = [&] { return PlanSocialAction(State, {FActionType::BreakAllegiance, 0, {}}); };
	assert(Swear().Refusal == FRefusal::NoSelection);
	State.WorldSelectionId = State.PlayerId;
	assert(Swear().Refusal == FRefusal::Self);
	State.WorldSelectionId = 21;
	assert(Swear().Refusal == FRefusal::NotAPlayer);
	State.bWorldSelectionIsPlayer = true;
	assert(Swear().Refusal == FRefusal::EmptyName);
	State.WorldSelectionName = "Prospect";
	State.bSwearDialogOpen = true;
	assert(Swear().Refusal == FRefusal::ConfirmationPending);
	State.bSwearDialogOpen = false;
	const auto SwearPrompt = *Swear().Prompt;
	State.WorldSelectionId = 22;
	assert(!ConfirmSocialAction(State, SwearPrompt, false));
	assert(ConfirmSocialAction(State, SwearPrompt, true)->Value == 21);
	assert(Break().Refusal == FRefusal::NoPatron);
	assert(PlanKickVassal(State).Refusal == FRefusal::NoSelection);
	State.SelectedVassalId = 20;
	assert(PlanKickVassal(State).Refusal == FRefusal::NoAllegianceEntry);

	FAllegianceProfile Profile{};
	auto& Patron = Profile.Nodes.emplace_back();
	Patron.CharacterId = 22;
	Patron.Name = "Patron";
	auto& Vassal = Profile.Nodes.emplace_back();
	Vassal.CharacterId = 20;
	Vassal.ParentId = 10;
	Vassal.Name = "Vassal";
	auto& Player = Profile.Nodes.emplace_back();
	Player.CharacterId = 10;
	State.Allegiance = &Profile;
	assert(Swear().Refusal == FRefusal::AlreadyInAllegiance);
	Player.ParentId = 22;
	assert(Swear().Refusal == FRefusal::HasPatron);
	State.bBreakDialogOpen = true;
	assert(Break().Refusal == FRefusal::ConfirmationPending);
	State.bBreakDialogOpen = false;
	State.bKickDialogOpen = true;
	assert(PlanKickVassal(State).Refusal == FRefusal::ConfirmationPending);
	State.bKickDialogOpen = false;
	const auto BreakPrompt = *Break().Prompt;
	const auto KickPrompt = *PlanKickVassal(State).Prompt;
	assert(BreakPrompt.Name == "Patron" && KickPrompt.Name == "Vassal");
	assert(ConfirmSocialAction(State, BreakPrompt, true)->Value == 22);
	Player.ParentId = 0;
	State.SelectedVassalId = 0;
	assert(ConfirmSocialAction(State, BreakPrompt, true)->Value == 0);
	assert(ConfirmSocialAction(State, KickPrompt, true)->Value == 20);
	assert(!ConfirmSocialAction(State, KickPrompt, false));
	assert(PlanSocialAction(State, {FActionType::SetAllegianceOfficer, 4, "One"}).Refusal == FRefusal::InvalidOfficerLevel);
	assert(PlanSocialAction(State, {FActionType::SetAllegianceOfficerTitle, 0, "One"}).Refusal == FRefusal::InvalidOfficerTitleIndex);
	assert(PlanSocialAction(State, {FActionType::SetAllegianceOfficer, 3, {}}).Refusal == FRefusal::EmptyName);
	assert(PlanSocialAction(State, {FActionType::SetAllegianceOfficer, 3, "One"}).First->Text == "One");
	assert(PlanSocialAction(State, {FActionType::SetAllegianceOfficerTitle, 1, {}}).First->Value == 1);
	assert(PlanSocialAction(State, {FActionType::BreakAllegianceByName, 1, {}}).Refusal == FRefusal::EmptyName);
	assert(PlanSocialAction(State, {FActionType::BreakAllegianceByName, 1, "Walker"}).First->Value == 1);
	State.Allegiance = nullptr;
	assert(PlanSocialAction(State, {FActionType::QueryAllegianceMember, 0, {}}).Refusal == FRefusal::EmptyName);
	assert(PlanSocialAction(State, {FActionType::QueryAllegianceMember, 0, "Member"}).First->Text == "Member");
	assert(PlanSocialAction(State, {FActionType::RequestAllegianceUpdates, 1, {}}).First->Value == 1);
}

static void CheckFriends()
{
	FSocialActionState State{};
	State.FriendCount = 99;
	assert(PlanSocialAction(State, {FActionType::AddFriend, 0, "Ada"}).First->Text == "Ada");
	assert(PlanSocialAction(State, {FActionType::AddFriend, 0, {}}).Refusal == FRefusal::EmptyName);
	State.FriendCount++;
	assert(PlanSocialAction(State, {FActionType::AddFriend, 0, "Ada"}).Refusal == FRefusal::FriendsFull);
	assert(PlanSocialAction(State, {FActionType::RemoveFriend, 0, {}}).Refusal == FRefusal::NoSelection);
	std::vector<FFriendData> Friends{{7, 1, 0, "++Ada", {}, {}}, {8, 0, 0, "Ada", {}, {}}};
	assert(FindFriendByName(Friends, "aDa") == 7);
	assert(FindFriendByName(Friends, "Ada ") == 0);
	State.SelectedFriendId = 7;
	assert(PlanSocialAction(State, {FActionType::RemoveFriend, 0, {}}).First->Value == 7);
	State.FriendCount = 0;
	assert(PlanSocialAction(State, {FActionType::ClearFriends, 0, {}}).First);
	assert(PlanSocialAction(State, {}).Refusal == FRefusal::UnknownAction);
}

// #5909: stock `@allegiance house` and its 16-byte Allegiance house action.
static void CheckAllegianceHouse()
{
	using AcCore::ParseAllegianceHouseSelector;
	assert(ParseAllegianceHouseSelector("") == 1u);
	assert(ParseAllegianceHouseSelector("guest") == 1u);
	assert(ParseAllegianceHouseSelector("GUEST Open") == 2u);
	assert(ParseAllegianceHouseSelector(" guest  close ") == 3u);
	assert(ParseAllegianceHouseSelector("storage open extra") == 4u);
	assert(ParseAllegianceHouseSelector("Storage CLOSE") == 5u);
	assert(!ParseAllegianceHouseSelector("guest toggle"));
	assert(!ParseAllegianceHouseSelector("hooks open"));
	const std::vector<uint8_t> Wire = EncodeSocialAction(0x89ABCDEFu,
		FSocialAction{AcCore::ESocialActionType::AllegianceHouseAction, 4});
	assert((Wire == std::vector<uint8_t>{0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x42, 0, 0, 0, 4, 0, 0, 0}));
	FSocialActionMessage Decoded;
	assert(DecodeSocialAction(Wire.data(), Wire.size(), Decoded) &&
		Decoded.Action.Type == AcCore::ESocialActionType::AllegianceHouseAction && Decoded.Action.Value == 4u);
}

int main()
{
	CheckCodecs();
	CheckFellowship();
	CheckAllegiance();
	CheckFriends();
	CheckAllegianceHouse();
}
