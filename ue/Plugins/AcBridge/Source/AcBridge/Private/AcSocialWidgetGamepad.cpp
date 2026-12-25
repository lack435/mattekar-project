// UAcSocialWidget for a gamepad that steps through it (#9506, AcGamepadWindow.h).

#include "AcSocialWidget.h"

#include "AcGamepadWindow.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcSocialWidgetParts.h"
#include "AcUiModel.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/ScrollBox.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTextField.h"

#define LOCTEXT_NAMESPACE "MattekarSocial"

void UAcSocialWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	// An oath's question starts on the answer that changes nothing too.
	Out.bAsksOnCancel = true;
	if (!Model || !SwearButton || !LeaderButton || !FriendTellButton || !SquelchRemoveButton)
	{
		return;
	}
	Out.bBusy = Model->IsOperationPending();
	struct FPage
	{
		UWidget* List;
		UWidget* Actions;
		UWidget* Field;
		bool bAnyone;
	};
	const bool bAllied = Model->IsInAllegiance() && (Model->GetMonarchObjectId() > 0 || Model->GetPatronObjectId() > 0 || !Model->GetVassals().IsEmpty());
	const FPage Pages[] = {
		{AllegianceRoster, SwearButton->GetParent(), nullptr, bAllied},
		{Roster, LeaderButton->GetParent()->GetParent(), Model->IsInFellowship() ? nullptr : FellowshipNameInput, Model->IsInFellowship()},
		{FriendsRoster, FriendTellButton->GetParent(), FriendNameInput, !Model->GetFriends().IsEmpty()},
		{SquelchRoster, SquelchRemoveButton, SquelchNameInput, !Model->GetSquelches().IsEmpty()}};
	const FPage& Page = Pages[ActiveTab];
	// People take the place of the form or the name that gets the first of them.
	Out.Page = Page.bAnyone ? 1 : 0;
	const int64 Key = ActiveTab + 4 * Out.Page;
	if (Page.bAnyone)
	{
		Out.Panes.Add({Page.List->GetCachedWidget(), Key});
		Out.Actions = Page.Actions->GetCachedWidget();
		Out.ActionsLabel = LOCTEXT("GamepadChoose", "Select");
	}
	if (Page.Field)
	{
		Out.Panes.Add({Page.Field->GetCachedWidget(), Key});
	}
	Out.RowMarked = [this](const UAcUiListRow& Row) { MarkMember(Row.GetPayload()); };
	Out.RowPress = [this](const UAcUiListRow& Row) { return DescribeMemberPress(Row.GetPayload()); };
	DescribeTargetAction(Out);
}

bool UAcSocialWidget::DescribeGamepadQuestion(FAcGamepadQuestion& Out) const
{
	// The HUD's own plate for it stays away while this window is open.
	const bool bFellowship = ActiveTab == 1;
	const bool bAsked = Model && (bFellowship ? Model->HasPendingFellowshipInvite() : ActiveTab == 0 && Model->HasPendingAllegianceInvite());
	const UBorder* Area = bFellowship ? InviteArea : AllegianceInviteArea;
	const UWidget* Safe = bAsked && Area
		? WidgetTree->FindWidget(bFellowship ? TEXT("SocialFellowshipDecline") : TEXT("SocialAllegianceDecline")) : nullptr;
	if (!Safe)
	{
		return false;
	}
	Out.Serial = static_cast<int32>(HashCombine(GetTypeHash(ActiveTab),
		GetTypeHash(bFellowship ? Model->GetPendingFellowshipInviter() : Model->GetPendingAllegianceSwearer())));
	Out.Root = Area->GetCachedWidget();
	Out.Safe = Safe->GetCachedWidget();
	Out.DeclineLabel = NSLOCTEXT("MattekarSocial", "Decline", "Decline");
	Out.Decline = [Weak = TWeakObjectPtr<UAcSocialDomain>(Domain), bFellowship]()
	{
		if (UAcSocialDomain* Asked = Weak.Get())
		{
			bFellowship ? Asked->AnswerFellowshipInvite(false) : Asked->AnswerAllegianceInvite(false);
		}
	};
	return true;
}

void UAcSocialWidget::MarkMember(const FAcUiPayload& Payload)
{
	// As a click on the row, but the target in the world stays: recruiting and swearing are about them.
	const uint32 Iid = static_cast<uint32>(Payload.Id);
	SelectedFellowIid = Payload.Key == AcSocialWidgetParts::FellowKey ? Iid : SelectedFellowIid;
	SelectedVassalIid = Payload.Key == AcSocialWidgetParts::VassalKey ? Iid : ActiveTab == 0 ? 0u : SelectedVassalIid;
	SelectedFriendIid = Payload.Key == AcSocialWidgetParts::FriendKey ? Iid : SelectedFriendIid;
	SelectedSquelchName = Payload.Key == AcSocialWidgetParts::SquelchKey ? Payload.Text : SelectedSquelchName;
	ApplyModel();
}

FAcGamepadWindow::FItemPress UAcSocialWidget::DescribeMemberPress(const FAcUiPayload& Payload)
{
	using namespace AcSocialWidgetParts;
	// What is done with this one comes before what is done with them all.
	TArray<UAcUiButton*, TInlineAllocator<6>> Buttons;
	if (Payload.Key == FellowKey)
	{
		// Not the lead: it is handed on with no question.
		Buttons = {DismissButton};
		if (CanRecruitTarget())
		{
			Buttons.Add(RecruitButton);
		}
		Buttons.Append({OpennessButton, QuitButton});
	}
	else if (Payload.Key == VassalKey)
	{
		Buttons = {KickButton, SwearButton, BreakButton};
	}
	else if (Payload.Key == AllegianceKey)
	{
		Buttons = {BreakButton, SwearButton};
	}
	else if (Payload.Key == FriendKey)
	{
		Buttons = {FriendTellButton, FriendRemoveButton};
	}
	else
	{
		Buttons = {SquelchRemoveButton};
	}
	FAcGamepadWindow::FItemPress Press;
	Press.bOnlyPress = true;
	for (const UAcUiButton* Button : Buttons)
	{
		if (Button->GetIsEnabled())
		{
			Press.Label = LOCTEXT("GamepadActions", "Actions");
			Press.bToActions = true;
			Press.FirstAction = Button->GetCachedWidget();
			break;
		}
	}
	if (Domain && (Payload.Key == FellowKey || Payload.Key == VassalKey || Payload.Key == AllegianceKey))
	{
		// A click does that with a mouse.
		Press.OptionsLabel = LOCTEXT("GamepadTarget", "Target");
		Press.Options = [this, Iid = static_cast<uint32>(Payload.Id)]() { Domain->SelectFellow(Iid); };
	}
	return Press;
}

bool UAcSocialWidget::CanRecruitTarget() const
{
	const uint32 Target = Domain && UiModel ? Domain->GetWorldSelectionIid() : 0u;
	return Target != 0 && UiModel->IsOtherPlayer(Target) && RecruitButton->GetIsEnabled() && Model->IsInFellowship() &&
		!Model->GetFellowshipMembers().ContainsByPredicate([Target](const FAcFellowshipMemberValue& Member) { return Member.ObjectId == Target; });
}

void UAcSocialWidget::DescribeTargetAction(FAcGamepadWindow& Out)
{
	const uint32 Target = Domain && UiModel ? Domain->GetWorldSelectionIid() : 0u;
	if (ActiveTab > 1 || !UiModel || !UiModel->IsOtherPlayer(Target) || UiModel->GetSelection().Name.IsEmpty())
	{
		return;
	}
	const FText Name = FText::FromString(UiModel->GetSelection().Name);
	if (ActiveTab == 0 && SwearButton->GetIsEnabled())
	{
		Out.MainLabel = FText::Format(LOCTEXT("GamepadSwear", "Swear to {0}"), Name);
		Out.Main = [this]() { HandleSwear(); };
	}
	else if (ActiveTab == 1 && CanRecruitTarget())
	{
		Out.MainLabel = FText::Format(LOCTEXT("GamepadRecruit", "Recruit {0}"), Name);
		Out.Main = [this]() { HandleRecruit(); };
	}
}

#undef LOCTEXT_NAMESPACE
