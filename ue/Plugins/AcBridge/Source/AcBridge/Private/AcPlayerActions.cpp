#include "AcPlayerActions.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcChatDomain.h"
#include "AcServerFeatures.h"
#include "AcSocialModel.h"
#include "AcTradeDomain.h"
#include "AcUiModel.h"

#define LOCTEXT_NAMESPACE "MattekarPlayerActions"

static FText NotNow()
{
	return LOCTEXT("NotNow", "Not Available Now");
}

FText AcPlayerActions::WhyNotAddFriend(const UAcSocialModel& Social, const FString& Name)
{
	if (Social.CanAddFriend(Name))
	{
		return FText::GetEmpty();
	}
	const TArray<FAcFriendValue> Friends = Social.GetFriends();
	return Friends.ContainsByPredicate([&Name](const FAcFriendValue& Each) { return Each.Name.Equals(Name, ESearchCase::IgnoreCase); })
		? LOCTEXT("AlreadyFriend", "Already a Friend")
		: Friends.Num() >= static_cast<int32>(AC_FRIENDS_MAX_ENTRIES) ? LOCTEXT("FriendsFull", "Friends List Is Full") : NotNow();
}

FText AcPlayerActions::WhyNotSwear(const UAcSocialModel& Social, uint32 PlayerIid)
{
	if (Social.CanSwearAllegianceTo(PlayerIid))
	{
		return FText::GetEmpty();
	}
	if (Social.IsAllegianceValid() && Social.GetPatronObjectId() != 0)
	{
		return Social.GetPatronObjectId() == PlayerIid ? LOCTEXT("YourPatron", "Already Your Patron")
			: LOCTEXT("HavePatron", "You Have a Patron");
	}
	return Social.IsAllegianceValid() && Social.GetVassals().ContainsByPredicate(
		[PlayerIid](const FAcAllegianceMemberValue& Each) { return Each.ObjectId == PlayerIid; })
		? LOCTEXT("YourVassal", "Already Your Vassal") : NotNow();
}

FText AcPlayerActions::WhyNotRecruit(const UAcSocialModel& Social, uint32 PlayerIid)
{
	if (!Social.IsValid())
	{
		return NotNow();
	}
	if (!Social.IsInFellowship())
	{
		return LOCTEXT("NoFellowship", "Not in a Fellowship");
	}
	const TArray<FAcFellowshipMemberValue> Members = Social.GetFellowshipMembers();
	if (Members.ContainsByPredicate([PlayerIid](const FAcFellowshipMemberValue& Each) { return Each.ObjectId == PlayerIid; }))
	{
		return LOCTEXT("AlreadyFellow", "Already in Your Fellowship");
	}
	if (!Social.IsLeader() && !Social.IsFellowshipOpen())
	{
		return LOCTEXT("LeaderOnly", "Only the Leader Can");
	}
	if (Social.IsFellowshipLocked())
	{
		return LOCTEXT("Locked", "Fellowship Is Locked");
	}
	if (Members.Num() >= static_cast<int32>(AC_FELLOWSHIP_MAX_MEMBERS))
	{
		return LOCTEXT("FellowshipFull", "Fellowship Is Full");
	}
	return Social.CanRecruit() ? FText::GetEmpty() : NotNow();
}

TArray<FAcPlayerAction> AcPlayerActions::Describe(const UAcBridgeSubsystem& Subsystem, uint32 PlayerIid)
{
	const UAcUiModel* const Model = Subsystem.GetUiModel();
	const UAcSocialModel* const Social = Subsystem.GetSocialModel();
	const UAcTradeDomain* const Trade = Subsystem.GetDomain<UAcTradeDomain>();
	const UAcChatDomain* const Chat = Subsystem.GetDomain<UAcChatDomain>();
	const FString Name = Model ? Model->GetSelection().Name : FString();
	return {
		{EAcPlayerAction::Trade, LOCTEXT("Trade", "Trade"),
			!Trade || !AcServerFeatures::IsSupported(&Subsystem, AcCore::EServerFeature::Trade)
				? LOCTEXT("NoTrades", "Not on This Server")
				: Trade->IsTradeOpen() ? LOCTEXT("TradeOpen", "A Trade Is Open") : FText::GetEmpty()},
		{EAcPlayerAction::Examine, LOCTEXT("Examine", "Examine"), FText::GetEmpty()},
		{EAcPlayerAction::Tell, LOCTEXT("Tell", "Tell"),
			!Chat || !Chat->CanBeginTell() ? LOCTEXT("NoChatTab", "No Tab Shows Chat")
				: Name.IsEmpty() ? NotNow() : FText::GetEmpty()},
		{EAcPlayerAction::AddFriend, LOCTEXT("AddFriend", "Add Friend"), Social ? WhyNotAddFriend(*Social, Name) : NotNow()},
		{EAcPlayerAction::SwearAllegiance, LOCTEXT("Swear", "Swear Allegiance"), Social ? WhyNotSwear(*Social, PlayerIid) : NotNow()},
		{EAcPlayerAction::Recruit, LOCTEXT("Recruit", "Recruit"), Social ? WhyNotRecruit(*Social, PlayerIid) : NotNow()},
	};
}

void AcPlayerActions::Do(const UAcBridgeSubsystem& Subsystem, uint32 PlayerIid, EAcPlayerAction Action)
{
	const TArray<FAcPlayerAction> Actions = Describe(Subsystem, PlayerIid);
	const FAcPlayerAction* const Found = Actions.FindByPredicate([Action](const FAcPlayerAction& Each) { return Each.Action == Action; });
	if (!Found || !Found->WhyNot.IsEmpty())
	{
		return;
	}
	UAcSocialModel* const Social = Subsystem.GetSocialModel();
	const FString Name = Subsystem.GetUiModel()->GetSelection().Name;
	switch (Action)
	{
	case EAcPlayerAction::Trade:
		Subsystem.GetDomain<UAcTradeDomain>()->RequestOpen(PlayerIid);
		break;
	case EAcPlayerAction::Examine:
		if (UAcBridgeInput* const Input = Subsystem.GetInputSource())
		{
			Input->RequestGamepadInspect();
		}
		break;
	case EAcPlayerAction::Tell:
		Subsystem.GetDomain<UAcChatDomain>()->BeginTellSpeaker(Name, PlayerIid);
		break;
	case EAcPlayerAction::AddFriend:
		Social->AddFriend(Name, PlayerIid);
		break;
	case EAcPlayerAction::SwearAllegiance:
		// The session asks first, as from the Social window.
		Social->SwearAllegiance(PlayerIid);
		break;
	case EAcPlayerAction::Recruit:
		Social->RecruitFellow(PlayerIid);
		break;
	default:
		break;
	}
}

#undef LOCTEXT_NAMESPACE
