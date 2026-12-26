// What the Social window says about its state (ADR 0046 P3-11): the questions an action asks first
// and their answers, an incoming request waiting on its tab, each list's state block, the tabs'
// counts and alerts, and the frame's status line for the tab shown.

#include "AcSocialWidget.h"

#include "AcBookCodePage.h"
#include "AcShellGamepad.h"
#include "AcSocialDomain.h"
#include "AcCore/AcSocialActions.h"
#include "AcSocialModel.h"
#include "AcSocialRequestWidget.h"
#include "AcSocialWidgetParts.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#include "Components/Border.h"
#include "Components/TextBlock.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static const FName NativeAllegiancePromptKey(TEXT("NativeAllegiance"));

void UAcSocialWidget::AskPrompt(UAcUiConfirmation* Prompt, FName Key, int64 Id, const FString& Name,
	const FText& Question, const FText& ConfirmLabel, EAcUiButtonRole Role)
{
	if (Prompt == nullptr)
	{
		return;
	}
	FAcUiPayload Payload;
	Payload.Key = Key;
	Payload.Id = Id;
	Payload.Text = Name;
	Prompt->Ask(Question, ConfirmLabel, Role, Payload);
}

void UAcSocialWidget::AskNativeAllegiance(const AcCore::FSocialActionPrompt& Prompt, uint32 Generation)
{
	const FText Name = FText::FromString(AcBookCodePage::Decode(Prompt.Name));
	FText Question;
	FText ConfirmLabel;
	EAcUiButtonRole Role = EAcUiButtonRole::Destructive;
	switch (Prompt.Type)
	{
	case AcCore::ESocialConfirmation::Swear:
		Question = FText::Format(NSLOCTEXT("MattekarSocial", "SwearQuestion", "Swear allegiance to {0}?"), Name);
		ConfirmLabel = NSLOCTEXT("MattekarSocial", "Swear", "Swear");
		Role = EAcUiButtonRole::Primary;
		break;
	case AcCore::ESocialConfirmation::BreakWithPatron:
		Question = FText::Format(NSLOCTEXT("MattekarSocial", "BreakQuestion", "Break your allegiance to {0}?"), Name);
		ConfirmLabel = NSLOCTEXT("MattekarSocial", "Break", "Break");
		break;
	case AcCore::ESocialConfirmation::KickVassal:
		Question = FText::Format(NSLOCTEXT("MattekarSocial", "KickQuestion", "Kick {0} from your allegiance?"), Name);
		ConfirmLabel = NSLOCTEXT("MattekarSocial", "Kick", "Kick");
		break;
	}
	AskPrompt(AllegiancePrompt, NativeAllegiancePromptKey, Generation, FString(), Question, ConfirmLabel, Role);
}

void UAcSocialWidget::DismissPrompts()
{
	for (UAcUiConfirmation* Prompt : {AllegiancePrompt.Get(), FellowshipPrompt.Get(), SquelchPrompt.Get()})
	{
		if (Prompt != nullptr && Prompt->IsPending())
		{
			Prompt->Dismiss();
		}
	}
}

void UAcSocialWidget::DismissStalePrompts()
{
	for (UAcUiConfirmation* Prompt : {AllegiancePrompt.Get(), FellowshipPrompt.Get(), SquelchPrompt.Get()})
	{
		if (Prompt != nullptr && Prompt->IsPending() && !IsPromptCurrent(Prompt->GetPayload()))
		{
			Prompt->Dismiss();
		}
	}
}

bool UAcSocialWidget::IsPromptCurrent(const FAcUiPayload& Payload) const
{
	using namespace AcSocialWidgetParts;
	if (Model == nullptr)
	{
		return false;
	}
	if (Payload.Key == NativeAllegiancePromptKey)
	{
		return Domain && Domain->UsesNativeSocial();
	}
	// Each check refuses while an operation is under way.
	if (Payload.Key == SwearKey) return Model->CanSwearAllegianceTo(Payload.Id);
	// The question named this patron: a new one is not the one the player agreed to leave.
	if (Payload.Key == BreakKey) return Model->CanBreakAllegiance() && Model->GetPatronObjectId() == Payload.Id;
	if (Payload.Key == KickKey) return Model->CanKickVassal(Payload.Id);
	if (Payload.Key == QuitKey) return Model->CanQuit();
	if (Payload.Key == DismissKey) return Model->CanDismissFellow(Payload.Id);
	if (Payload.Key == DisbandKey) return Model->CanDisband();
	if (Payload.Key == SquelchAccountKey) return Model->CanSquelchName(Payload.Text);
	return false;
}

void UAcSocialWidget::HandlePromptConfirmed(UAcUiConfirmation&, const FAcUiPayload& Payload)
{
	using namespace AcSocialWidgetParts;
	if (Payload.Key == NativeAllegiancePromptKey && Domain)
	{
		Domain->AnswerNativeAllegiance(static_cast<uint32>(Payload.Id), true);
		return;
	}
	// Each answer is checked against the state now: the member may have left since it was asked.
	if (!IsPromptCurrent(Payload))
	{
		ApplyModel();
		return;
	}
	if (Payload.Key == SwearKey) Model->SwearAllegiance(Payload.Id);
	else if (Payload.Key == BreakKey) Model->BreakAllegiance();
	else if (Payload.Key == KickKey) Model->KickVassal(Payload.Id);
	else if (Payload.Key == QuitKey) Model->QuitFellowship();
	else if (Payload.Key == DismissKey) Model->DismissFellow(Payload.Id);
	else if (Payload.Key == DisbandKey) Model->DisbandFellowship();
	else if (Payload.Key == SquelchAccountKey) Model->SquelchAccount(Payload.Text);
	ApplyModel();
}

void UAcSocialWidget::HandlePromptDismissed(UAcUiConfirmation&, const FAcUiPayload& Payload)
{
	if (Payload.Key == NativeAllegiancePromptKey && Domain)
	{
		Domain->AnswerNativeAllegiance(static_cast<uint32>(Payload.Id), false);
	}
}

void UAcSocialWidget::HandleAllegianceRowClicked(UAcUiListRow&, const FAcUiPayload& Payload)
{
	// The monarch and the patron select in the world, as a vassal's row does.
	if (Domain != nullptr && Payload.Id > 0 && Payload.Id <= MAX_uint32)
	{
		Domain->SelectFellow(static_cast<uint32>(Payload.Id));
	}
}

void UAcSocialWidget::UpdateInvites()
{
	// An incoming request waits inline on its tab: it takes no keyboard claim, so Enter still
	// opens chat, and Escape still closes the window (the request stays, and so does its tab's mark).
	const bool bAllegianceInvite = Model != nullptr && Model->HasPendingAllegianceInvite();
	if (AllegianceInviteArea != nullptr)
	{
		AllegianceInviteArea->SetVisibility(bAllegianceInvite ? ESlateVisibility::SelfHitTestInvisible
			: ESlateVisibility::Collapsed);
	}
	if (AllegianceInviteText != nullptr && bAllegianceInvite)
	{
		AllegianceInviteText->SetText(AcFormatSocialInviteText(EAcSocialRequestKind::Allegiance,
			Model->GetPendingAllegianceSwearer(), Domain && Domain->UsesNativeSocial()));
	}
	const bool bFellowshipInvite = Model != nullptr && Model->HasPendingFellowshipInvite();
	if (InviteArea != nullptr)
	{
		InviteArea->SetVisibility(bFellowshipInvite ? ESlateVisibility::SelfHitTestInvisible
			: ESlateVisibility::Collapsed);
	}
	if (InviteText != nullptr && bFellowshipInvite)
	{
		InviteText->SetText(AcFormatSocialInviteText(EAcSocialRequestKind::Fellowship,
			Model->GetPendingFellowshipInviter(), Domain && Domain->UsesNativeSocial()));
	}
}

FString UAcSocialWidget::DescribeLayout() const
{
	if (Model == nullptr)
	{
		return FString();
	}
	const FString Status = WindowChrome != nullptr ? WindowChrome->GetStatus().ToString() : FString();
	return FString::Printf(TEXT("%d%d%d%d%d%d|%d %d %d %d|%s|%s|%s|%s|%s|%s"),
		Model->IsValid() ? 1 : 0, Model->IsInFellowship() ? 1 : 0, Model->IsAllegianceValid() ? 1 : 0,
		Model->IsInAllegiance() ? 1 : 0, Model->AreFriendsValid() ? 1 : 0, Model->IsSquelchValid() ? 1 : 0,
		Model->GetFellowshipMembers().Num(), Model->GetVassals().Num(), Model->GetFriends().Num(),
		Model->GetSquelches().Num(), *Model->GetFellowshipName(), *Model->GetAllegianceName(),
		AllegianceSummary != nullptr ? *AllegianceSummary->GetText().ToString() : TEXT(""),
		Model->HasPendingFellowshipInvite() ? *Model->GetPendingFellowshipInviter() : TEXT(""),
		Model->HasPendingAllegianceInvite() ? *Model->GetPendingAllegianceSwearer() : TEXT(""), *Status);
}

void UAcSocialWidget::UpdateStates()
{
	if (Model == nullptr)
	{
		return;
	}
	const auto Show = [](UWidget* Widget, bool bShown)
	{
		if (Widget != nullptr)
		{
			Widget->SetVisibility(bShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		}
	};
	// Allegiance: not available, or not sworn; otherwise the roster's own rows say it.
	if (AllegianceState != nullptr)
	{
		const bool bValid = Model->IsAllegianceValid();
		const bool bPresent = bValid && Model->IsInAllegiance();
		if (!bValid)
		{
			AllegianceState->SetState(EAcUiStateKind::Unavailable,
				NSLOCTEXT("MattekarSocial", "AllegianceUnavailableTitle", "Allegiance not available"),
				NSLOCTEXT("MattekarSocial", "AllegianceUnavailableDetail",
					"Your allegiance shows here again once the game sends it."));
		}
		else if (!bPresent)
		{
			AllegianceState->SetState(EAcUiStateKind::Empty,
				NSLOCTEXT("MattekarSocial", "NoAllegianceTitle", "Not in an allegiance"),
				AcShellGamepad::ForDevice(NSLOCTEXT("MattekarSocial", "NoAllegianceDetail",
					"Select a player and choose Swear to swear allegiance to them."),
					NSLOCTEXT("MattekarSocial", "NoAllegianceDetailPad",
					"Target a player in the world, then choose Swear here to swear allegiance to them.")));
		}
		Show(AllegianceState, !bPresent);
		Show(VassalHeader, bPresent && Model->GetVassals().Num() > 0);
	}
	// Fellowship: not available (not in one shows retail's creation form instead).
	if (FellowshipState != nullptr)
	{
		FellowshipState->SetState(EAcUiStateKind::Unavailable,
			NSLOCTEXT("MattekarSocial", "FellowshipUnavailableTitle", "Fellowship not available"),
			NSLOCTEXT("MattekarSocial", "FellowshipUnavailableDetail",
				"Your fellowship shows here again once the game sends it."));
		Show(FellowshipState, !Model->IsValid());
	}
	if (FriendsState != nullptr)
	{
		const bool bValid = Model->AreFriendsValid();
		const bool bRows = bValid && Model->GetFriends().Num() > 0;
		if (!bValid)
		{
			FriendsState->SetState(EAcUiStateKind::Unavailable,
				NSLOCTEXT("MattekarSocial", "FriendsUnavailableTitle", "Friends not available"),
				NSLOCTEXT("MattekarSocial", "FriendsUnavailableDetail",
					"Your friends show here again once the game sends them."));
		}
		else
		{
			FriendsState->SetState(EAcUiStateKind::Empty,
				NSLOCTEXT("MattekarSocial", "NoFriendsTitle", "No friends yet"),
				NSLOCTEXT("MattekarSocial", "NoFriendsDetail",
					"Type a name below and choose Add, or select a player first."));
		}
		Show(FriendsState, !bRows);
		Show(FriendHeader, bRows);
	}
	if (SquelchState != nullptr)
	{
		const bool bValid = Model->IsSquelchValid();
		const bool bRows = bValid && Model->GetSquelches().Num() > 0;
		if (!bValid)
		{
			SquelchState->SetState(EAcUiStateKind::Unavailable,
				NSLOCTEXT("MattekarSocial", "SquelchUnavailableTitle", "Squelches not available"),
				NSLOCTEXT("MattekarSocial", "SquelchUnavailableDetail",
					"Your squelches show here again once the game sends them."));
		}
		else
		{
			SquelchState->SetState(EAcUiStateKind::Empty,
				NSLOCTEXT("MattekarSocial", "NoSquelchesTitle", "No one is squelched"),
				NSLOCTEXT("MattekarSocial", "NoSquelchesDetail",
					"Type a character's name below to squelch them."));
		}
		Show(SquelchState, !bRows);
		Show(SquelchHeader, bRows);
	}
}

void UAcSocialWidget::UpdateTabMarks()
{
	UAcUiTabStrip* Strip = WindowChrome != nullptr ? WindowChrome->GetTabStrip() : nullptr;
	if (Strip == nullptr || Model == nullptr)
	{
		return;
	}
	// Counts: the fellows, friends and squelches each tab lists (none while it lists nothing).
	const auto CountOf = [](bool bValid, int32 Count) { return bValid && Count > 0 ? Count : -1; };
	Strip->SetTabCount(1, CountOf(Model->IsValid() && Model->IsInFellowship(), Model->GetFellowshipMembers().Num()));
	Strip->SetTabCount(2, CountOf(Model->AreFriendsValid(), Model->GetFriends().Num()));
	Strip->SetTabCount(3, CountOf(Model->IsSquelchValid(), Model->GetSquelches().Num()));
	// Alerts: a request waiting on the player.
	Strip->SetTabAlert(0, Model->HasPendingAllegianceInvite());
	Strip->SetTabAlert(1, Model->HasPendingFellowshipInvite());
}

void UAcSocialWidget::UpdateStatus()
{
	if (WindowChrome == nullptr)
	{
		return;
	}
	if (Model == nullptr)
	{
		WindowChrome->SetStatus(FText::GetEmpty());
		return;
	}
	// An action's outcome (or the connection) first, on every tab, in its tone. A list that is not
	// available says so in its own state block, not here.
	const EAcSocialOperationStatus Operation = Model->GetOperationStatus();
	if (Operation != EAcSocialOperationStatus::Idle && !Model->GetStatusMessage().IsEmpty())
	{
		const EAcUiTone Tone = Operation == EAcSocialOperationStatus::Pending ? EAcUiTone::Muted
			: Operation == EAcSocialOperationStatus::Succeeded ? EAcUiTone::Positive
			: Operation == EAcSocialOperationStatus::Rejected ? EAcUiTone::Negative : EAcUiTone::Warning;
		WindowChrome->SetStatus(FText::FromString(Model->GetStatusMessage()), Tone);
		return;
	}
	// Otherwise the tab's own line: how full its list is.
	FText Line;
	if (ActiveTab == 1 && Model->IsValid() && Model->IsInFellowship())
	{
		Line = FText::Format(NSLOCTEXT("MattekarSocial", "MembersStatus", "{0} of {1} members"),
			FText::AsNumber(Model->GetFellowshipMembers().Num()), FText::AsNumber(AC_FELLOWSHIP_MAX_MEMBERS));
	}
	else if (ActiveTab == 2 && Model->AreFriendsValid())
	{
		Line = FText::Format(NSLOCTEXT("MattekarSocial", "FriendsStatus", "{0} of {1} friends"),
			FText::AsNumber(Model->GetFriends().Num()), FText::AsNumber(AC_FRIENDS_MAX_ENTRIES));
	}
	else if (ActiveTab == 3 && Model->IsSquelchValid())
	{
		Line = FText::Format(NSLOCTEXT("MattekarSocial", "SquelchStatus", "{0} of {1} squelched"),
			FText::AsNumber(Model->GetSquelches().Num()), FText::AsNumber(AC_SQUELCH_MAX_ENTRIES));
	}
	WindowChrome->SetStatus(Line, EAcUiTone::Muted);
}
