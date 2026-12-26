#include "AcSocialWidget.h"

#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcSettingsModel.h"
#include "AcServerFeatures.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcSocialWidgetParts.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/Border.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// The window's size when the registry has no row for it (it always has one; a test build may not).
static const FVector2D GAcSocialFallbackSize(430.0, 570.0);

void UAcSocialWidget::SetSocialDomain(UAcSocialDomain* InDomain)
{
	if (Model != nullptr)
	{
		Model->OnSocialChanged.RemoveDynamic(
			this, &UAcSocialWidget::HandleModelChanged);
	}
	if (SettingsModel != nullptr)
	{
		SettingsModel->OnSettingsChanged.RemoveDynamic(
			this, &UAcSocialWidget::HandleModelChanged);
	}
	if (UiModel != nullptr)
	{
		UiModel->OnSelectionChanged.RemoveDynamic(
			this, &UAcSocialWidget::HandleSelectionChanged);
	}
	Domain = InDomain;
	Model = Domain != nullptr ? Domain->GetModel() : nullptr;
	SettingsModel = Domain != nullptr ? Domain->GetSettingsModel() : nullptr;
	UiModel = Domain != nullptr ? Domain->GetUiModel() : nullptr;
	if (Model != nullptr)
	{
		Model->OnSocialChanged.AddUniqueDynamic(
			this, &UAcSocialWidget::HandleModelChanged);
	}
	if (SettingsModel != nullptr)
	{
		SettingsModel->OnSettingsChanged.AddUniqueDynamic(
			this, &UAcSocialWidget::HandleModelChanged);
	}
	if (UiModel != nullptr)
	{
		UiModel->OnSelectionChanged.AddUniqueDynamic(
			this, &UAcSocialWidget::HandleSelectionChanged);
	}
	ApplyModel();
}

void UAcSocialWidget::SetSocialOpen(bool bOpen)
{
	bSocialOpen = bOpen;
	if (bOpen)
	{
		RefreshOfferedTabs();
	}
	// Only the frame takes clicks; the viewport-sized root passes the rest through (ADR 0046 P2).
	SetVisibility(bSocialOpen
		? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
}

bool UAcSocialWidget::DismissForEscape()
{
	if (!bSocialOpen) return false;
	SetSocialOpen(false);
	return true;
}

void UAcSocialWidget::ActivateFellow(uint32 ObjectIid)
{
	SelectedFellowIid = ObjectIid;
	if (Domain != nullptr) Domain->SelectFellow(ObjectIid);
	ApplyModel();
}

void UAcSocialWidget::ActivateVassal(uint32 ObjectIid)
{
	SelectedVassalIid = ObjectIid;
	if (Domain != nullptr) Domain->SelectFellow(ObjectIid);
	// A question asked about the vassal chosen before no longer stands.
	if (AllegiancePrompt != nullptr) AllegiancePrompt->Dismiss();
	ApplyModel();
}

void UAcSocialWidget::ActivateFriend(uint32 ObjectIid)
{
	SelectedFriendIid = ObjectIid;
	ApplyModel();
}

void UAcSocialWidget::ActivateSquelch(const FString& Name)
{
	SelectedSquelchName = Name;
	ApplyModel();
}

void UAcSocialWidget::SetActiveTabForVerification(int32 Index)
{
	SetActiveTab(Index);
}

UAcSocialWidget::UAcSocialWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Social");
}

void UAcSocialWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// #2495: each member list keeps its scroll bar's room, so one growing past its view, or shrinking back, moves
	// nothing. The creation form scrolls only at a large Text Scale or a small window, not as the model changes.
	for (UScrollBox* List : {Roster.Get(), AllegianceRoster.Get(), FriendsRoster.Get(), SquelchRoster.Get()})
	{
		if (List != nullptr)
		{
			KeepScrollBarRoom(*List);
		}
	}
	SetSocialDomain(Domain);
	SetSocialOpen(bSocialOpen);
	AcShellGamepad::FollowDevice(*this, [this]() { ApplyModel(); });
}

void UAcSocialWidget::NativeDestruct()
{
	SetSocialDomain(nullptr);
	Super::NativeDestruct();
}

TSharedRef<SWidget> UAcSocialWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("SocialCanvas"));
		WidgetTree->RootWidget = Canvas;
		// ADR 0046 P3: the registry gives the window's size, and its minimum (today's size).
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Social"));
		const FVector2D DefaultSize = Descriptor != nullptr && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcSocialFallbackSize;
		const FVector2D MinSize = Descriptor != nullptr && Descriptor->MinSize.X > 0.0
			? Descriptor->MinSize : DefaultSize;
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("SocialFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameCanvasSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Only where the window manager has no placement for it: inside a 1280x720 layout (UI
			// Scale 1.5 at 1080p) at its registry size, as the Journal's.
			FrameCanvasSlot->SetAnchors(FAnchors(0.56f, 0.08f));
			FrameCanvasSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		// The frame draws the grip; a resize never goes below the registry's minimum. A tab strip
		// that wraps at a large Text Scale takes room from the pages, which a resize gives back.
		SetHudResizableRoot(Frame, MinSize);
		// The kit's window frame carries the title, the close control and the tabs; the panel
		// adopts it (UAcHudPanel::RebuildWidget) and drags by its title bar.
		WindowChrome = WidgetTree->ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(),
			TEXT("SocialWindowFrame"));
		WindowChrome->SetTitle(NSLOCTEXT("MattekarSocial", "WindowTitle", "Social"));
		WindowChrome->GetTabStrip()->SetLabels({
			NSLOCTEXT("MattekarSocial", "AllegianceTab", "Allegiance"),
			NSLOCTEXT("MattekarSocial", "FellowshipTab", "Fellowship"),
			NSLOCTEXT("MattekarSocial", "FriendsTab", "Friends"),
			NSLOCTEXT("MattekarSocial", "SquelchTab", "Squelch")});
		WindowChrome->GetTabStrip()->OnTabSelected.AddUniqueDynamic(this, &UAcSocialWidget::HandleTabSelected);
		Frame->AddChild(WindowChrome);
		UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("SocialRoot"));
		WindowChrome->AddChild(Root);
		TabSwitcher = WidgetTree->ConstructWidget<UWidgetSwitcher>(
			UWidgetSwitcher::StaticClass(), TEXT("SocialTabSwitcher"));
		if (UVerticalBoxSlot* SwitcherBoxSlot = Root->AddChildToVerticalBox(TabSwitcher))
		{
			SwitcherBoxSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		TabSwitcher->AddChild(BuildAllegiancePage());
		TabSwitcher->AddChild(BuildFellowshipPage());
		TabSwitcher->AddChild(BuildFriendsPage());
		TabSwitcher->AddChild(BuildSquelchPage());
		RefreshOfferedTabs();
		SetActiveTab(ActiveTab);
	}
	if (!IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// A contrast, Text Scale or theme change repaints what the kit controls leave to the window.
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Super::RebuildWidget();
}

void UAcSocialWidget::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	// An incoming request sits on the confirmation's raised plate.
	const FSlateBrush Plate = AcUiKitStyle::MakeConfirmationPlate(AcUiKitStyle::ResolveConfirmation(bHighContrast));
	for (UBorder* Invite : {InviteArea.Get(), AllegianceInviteArea.Get()})
	{
		if (Invite != nullptr)
		{
			Invite->SetBrush(Plate);
		}
	}
	const FScrollBarStyle Bars = AcUiKitStyle::MakeScrollBarStyle(bHighContrast);
	UScrollBox* CreateScroll = CreateArea != nullptr ? Cast<UScrollBox>(CreateArea->GetParent()) : nullptr;
	for (UScrollBox* List : {Roster.Get(), AllegianceRoster.Get(), FriendsRoster.Get(), SquelchRoster.Get(), CreateScroll})
	{
		if (List != nullptr)
		{
			if (!AcUiKitStyle::ApplyScrollBarSkin(*List))
			{
				List->SetWidgetBarStyle(Bars);
				// The width a skin gave it goes with the skin (a live theme change).
				List->SetScrollbarThickness(GetDefault<UScrollBox>()->GetScrollbarThickness());
			}
		}
	}
	ApplyFooterSpacing();
}

void UAcSocialWidget::ApplyFooterSpacing()
{
	const float ThemeGap = AcUiTheme::Get().Refs.Size.ButtonGap;
	const bool bUseTheme = ThemeGap > 0.0f;
	for (UHorizontalBox* Row : ActionButtonRows)
	{
		if (!Row)
		{
			continue;
		}
		const int32 Count = Row->GetChildrenCount();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (UWidget* Child = Row->GetChildAt(Index))
			{
				if (UHorizontalBoxSlot* ButtonSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
				{
					if (bUseTheme)
					{
						const float HalfGap = ThemeGap * 0.5f;
						ButtonSlot->SetPadding(FMargin(Index > 0 ? HalfGap : 0.0f, 3.0f,
							Index + 1 < Count ? HalfGap : 0.0f, 3.0f));
					}
					else
					{
						ButtonSlot->SetPadding(FMargin(AcSocialWidgetParts::ButtonGap));
					}
				}
			}
		}
	}
	// Under ACUI, add 8 units below the page's bottom controls (on top of the frame's 10-unit body padding -> 14
	// inside the 4-unit bottom frame); Mattekar and Classic stay at 0 extra.
	const float BottomExtra = bUseTheme ? 8.0f : 0.0f;
	for (UWidget* FooterWidget : PageFooterWidgets)
	{
		if (FooterWidget)
		{
			if (UVerticalBoxSlot* FooterSlot = Cast<UVerticalBoxSlot>(FooterWidget->Slot))
			{
				FooterSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomExtra));
			}
		}
	}
}

void UAcSocialWidget::HandleModelChanged() { ApplyModel(); }
void UAcSocialWidget::HandleSelectionChanged(const FAcUiSelection& Selection)
{
	// Swear asks about the player selected in the world: a new selection withdraws the question.
	if (AllegiancePrompt != nullptr && AllegiancePrompt->IsPending() &&
		AllegiancePrompt->GetPayload().Key == AcSocialWidgetParts::SwearKey &&
		(!Selection.bValid || !Selection.bHasTarget || Selection.SelectedIid != AllegiancePrompt->GetPayload().Id))
	{
		AllegiancePrompt->Dismiss();
	}
	ApplyModel();
}
void UAcSocialWidget::HandleTabSelected(int32 TabIndex) { SetActiveTab(TabIndex); }

void UAcSocialWidget::RefreshOfferedTabs()
{
	if (WindowChrome == nullptr)
	{
		return;
	}
	UAcUiTabStrip& Strip = *WindowChrome->GetTabStrip();
	Strip.SetTabShown(2, AcServerFeatures::IsSupportedIn(*this, AcCore::EServerFeature::Friends));
	Strip.SetTabShown(3, AcServerFeatures::IsSupportedIn(*this, AcCore::EServerFeature::Squelch));
	if (!Strip.IsTabShown(ActiveTab))
	{
		SetActiveTab(0);
	}
}

void UAcSocialWidget::SetActiveTab(int32 Index)
{
	// The switcher shows the page, and the frame's strip marks its tab, however the tab changed.
	const int32 PreviousTab = ActiveTab;
	ActiveTab = FMath::Clamp(Index, 0, 3);
	if (WindowChrome != nullptr && !WindowChrome->GetTabStrip()->IsTabShown(ActiveTab))
	{
		ActiveTab = 0;
	}
	// A question left on a hidden page would still hold the keyboard: Enter would answer it unseen.
	if (ActiveTab != PreviousTab)
	{
		DismissPrompts();
		// #2495: the page shown lays out on the paint that shows it.
		RequestLayoutSettle();
	}
	if (TabSwitcher != nullptr) TabSwitcher->SetActiveWidgetIndex(ActiveTab);
	if (WindowChrome != nullptr) WindowChrome->GetTabStrip()->SetSelectedIndex(ActiveTab);
	// From a tab's click too, inside the strip's broadcast: the marks change the tabs' own counts only.
	UpdateTabMarks();
	UpdateStatus();
}

void UAcSocialWidget::HandleCreate()
{
	if (Model != nullptr && FellowshipNameInput != nullptr)
	{
		Model->CreateFellowship(FellowshipNameInput->GetText().ToString(),
			ShareXpCheck != nullptr && ShareXpCheck->IsChecked());
	}
}
void UAcSocialWidget::HandleLeader() { if (Model) Model->AssignLeader(SelectedFellowIid); }
void UAcSocialWidget::HandleQuit()
{
	if (Model != nullptr && Model->CanQuit())
	{
		AskPrompt(FellowshipPrompt, AcSocialWidgetParts::QuitKey, 0, FString(),
			NSLOCTEXT("MattekarSocial", "QuitQuestion", "Quit the fellowship?"),
			NSLOCTEXT("MattekarSocial", "Quit", "Quit"), EAcUiButtonRole::Destructive);
	}
}
void UAcSocialWidget::HandleOpenness() { if (Model) Model->SetFellowshipOpen(!Model->IsFellowshipOpen()); }
void UAcSocialWidget::HandleRecruit()
{
	if (Model != nullptr && Domain != nullptr)
	{
		Model->RecruitFellow(Domain->GetWorldSelectionIid());
	}
}
void UAcSocialWidget::HandleDismiss()
{
	if (Model == nullptr || !Model->CanDismissFellow(SelectedFellowIid))
	{
		return;
	}
	// The model hands out copies: hold one while a member is read from it.
	const TArray<FAcFellowshipMemberValue> Members = Model->GetFellowshipMembers();
	const FAcFellowshipMemberValue* Fellow = Members.FindByPredicate(
		[this](const FAcFellowshipMemberValue& Member) { return Member.ObjectId == SelectedFellowIid; });
	const FString Name = Fellow != nullptr ? Fellow->Name : FString();
	AskPrompt(FellowshipPrompt, AcSocialWidgetParts::DismissKey, SelectedFellowIid, Name,
		FText::Format(NSLOCTEXT("MattekarSocial", "DismissQuestion", "Dismiss {0} from the fellowship?"),
			FText::FromString(Name)),
		NSLOCTEXT("MattekarSocial", "Dismiss", "Dismiss"), EAcUiButtonRole::Destructive);
}
void UAcSocialWidget::HandleDisband()
{
	if (Model != nullptr && Model->CanDisband())
	{
		AskPrompt(FellowshipPrompt, AcSocialWidgetParts::DisbandKey, 0, FString(),
			NSLOCTEXT("MattekarSocial", "DisbandQuestion", "Disband the fellowship? Every fellow leaves it."),
			NSLOCTEXT("MattekarSocial", "Disband", "Disband"), EAcUiButtonRole::Destructive);
	}
}
// #2414: one answer path with the HUD prompt (UAcSocialRequestWidget), which says why a refused answer did not go.
void UAcSocialWidget::HandleInviteAccept()
{
	if (Domain)
	{
		Domain->AnswerFellowshipInvite(true);
	}
}

void UAcSocialWidget::HandleInviteDecline()
{
	if (Domain)
	{
		Domain->AnswerFellowshipInvite(false);
	}
}

void UAcSocialWidget::HandleSwear()
{
	const uint32 Target = Domain != nullptr ? Domain->GetWorldSelectionIid() : 0u;
	if (Model == nullptr || !Model->CanSwearAllegianceTo(Target))
	{
		return;
	}
	if (Domain->UsesNativeSocial())
	{
		Model->SwearAllegiance(Target);
		return;
	}
	const UAcUiModel* SelectionModel = Domain->GetUiModel();
	const FString Name = SelectionModel != nullptr ? SelectionModel->GetSelection().Name : FString();
	AskPrompt(AllegiancePrompt, AcSocialWidgetParts::SwearKey, Target, Name, Name.IsEmpty()
			? NSLOCTEXT("MattekarSocial", "SwearSelectedQuestion", "Swear allegiance to the selected player?")
			: FText::Format(NSLOCTEXT("MattekarSocial", "SwearQuestion", "Swear allegiance to {0}?"),
				FText::FromString(Name)),
		NSLOCTEXT("MattekarSocial", "Swear", "Swear"), EAcUiButtonRole::Primary);
}

void UAcSocialWidget::HandleBreak()
{
	if (Model == nullptr || !Model->CanBreakAllegiance())
	{
		return;
	}
	if (Domain && Domain->UsesNativeSocial())
	{
		Model->BreakAllegiance();
		return;
	}
	const FString Patron = Model->GetPatron().Name;
	AskPrompt(AllegiancePrompt, AcSocialWidgetParts::BreakKey, Model->GetPatronObjectId(), Patron, Patron.IsEmpty()
			? NSLOCTEXT("MattekarSocial", "BreakPatronQuestion", "Break your allegiance to your patron?")
			: FText::Format(NSLOCTEXT("MattekarSocial", "BreakQuestion", "Break your allegiance to {0}?"),
				FText::FromString(Patron)),
		NSLOCTEXT("MattekarSocial", "Break", "Break"), EAcUiButtonRole::Destructive);
}

void UAcSocialWidget::HandleKick()
{
	if (Model == nullptr || !Model->CanKickVassal(SelectedVassalIid))
	{
		return;
	}
	if (Domain && Domain->UsesNativeSocial())
	{
		Model->KickVassal(SelectedVassalIid);
		return;
	}
	const TArray<FAcAllegianceMemberValue> Vassals = Model->GetVassals();
	const FAcAllegianceMemberValue* Vassal = Vassals.FindByPredicate(
		[this](const FAcAllegianceMemberValue& Member) { return Member.ObjectId == SelectedVassalIid; });
	const FString Name = Vassal != nullptr ? Vassal->Name : FString();
	AskPrompt(AllegiancePrompt, AcSocialWidgetParts::KickKey, SelectedVassalIid, Name,
		FText::Format(NSLOCTEXT("MattekarSocial", "KickQuestion", "Kick {0} from your allegiance?"),
			FText::FromString(Name)),
		NSLOCTEXT("MattekarSocial", "Kick", "Kick"), EAcUiButtonRole::Destructive);
}

void UAcSocialWidget::HandleAllegianceInviteAccept()
{
	// #3336: one answer path with the HUD prompt, which says why a refused answer did not go.
	if (Domain)
	{
		Domain->AnswerAllegianceInvite(true);
	}
}

void UAcSocialWidget::HandleAllegianceInviteDecline()
{
	if (Domain)
	{
		Domain->AnswerAllegianceInvite(false);
	}
}

void UAcSocialWidget::HandleIgnoreFellowshipChanged(bool bChecked)
{
	if (!bApplyingOptions && Domain != nullptr &&
		!Domain->RequestGameplayOption(TEXT("gameplay.accept_fellowship_requests"), !bChecked))
		ApplyModel();
}
void UAcSocialWidget::HandleIgnoreAllegianceChanged(bool bChecked)
{
	if (!bApplyingOptions && Domain != nullptr &&
		!Domain->RequestGameplayOption(
			TEXT("gameplay.accept_allegiance_requests"), !bChecked))
		ApplyModel();
}
void UAcSocialWidget::HandleAutoAcceptChanged(bool bChecked)
{
	if (!bApplyingOptions && Domain != nullptr &&
		!Domain->RequestGameplayOption(TEXT("gameplay.auto_accept_fellowship_requests"), bChecked))
		ApplyModel();
}
void UAcSocialWidget::HandleShareXpChanged(bool bChecked)
{
	if (!bApplyingOptions && Domain != nullptr &&
		!Domain->RequestGameplayOption(TEXT("gameplay.fellowship_share_xp"), bChecked))
		ApplyModel();
}
void UAcSocialWidget::HandleShareLootChanged(bool bChecked)
{
	if (!bApplyingOptions && Domain != nullptr &&
		!Domain->RequestGameplayOption(TEXT("gameplay.fellowship_share_loot"), bChecked))
		ApplyModel();
}

void UAcSocialWidget::HandleAppearOfflineChanged(bool bChecked)
{
	if (!bApplyingOptions && Domain != nullptr &&
		!Domain->RequestGameplayOption(TEXT("gameplay.appear_offline"), bChecked))
		ApplyModel();
}

void UAcSocialWidget::HandleFriendAdd()
{
	if (Model == nullptr || FriendNameInput == nullptr) return;
	const FString TypedName = FriendNameInput->GetText().ToString().TrimStartAndEnd();
	if (!TypedName.IsEmpty())
	{
		Model->AddFriend(TypedName, 0);
		return;
	}
	if (UiModel != nullptr)
	{
		const FAcUiSelection& Selection = UiModel->GetSelection();
		if (Selection.bValid && Selection.bHasTarget &&
			Selection.SelectedIid > 0 && Selection.SelectedIid <= MAX_uint32 &&
			!Selection.Name.TrimStartAndEnd().IsEmpty())
		{
			Model->AddFriend(Selection.Name,
				static_cast<int64>(Selection.SelectedIid));
		}
	}
}

void UAcSocialWidget::HandleFriendRemove()
{
	if (Model != nullptr) Model->RemoveFriend(SelectedFriendIid);
}

void UAcSocialWidget::HandleFriendTell()
{
	if (Model != nullptr) Model->SendTellToFriend(SelectedFriendIid);
}

void UAcSocialWidget::HandleSquelchCharacter()
{
	if (Model != nullptr && SquelchNameInput != nullptr)
		Model->SquelchCharacter(SquelchNameInput->GetText().ToString());
}

void UAcSocialWidget::HandleSquelchAccount()
{
	const FString Name = SquelchNameInput != nullptr ? SquelchNameInput->GetText().ToString().TrimStartAndEnd()
		: FString();
	if (Model != nullptr && Model->CanSquelchName(Name))
	{
		AskPrompt(SquelchPrompt, AcSocialWidgetParts::SquelchAccountKey, 0, Name,
			FText::Format(NSLOCTEXT("MattekarSocial", "SquelchAccountQuestion",
				"Squelch every character on {0}'s account?"), FText::FromString(Name)),
			NSLOCTEXT("MattekarSocial", "SquelchAccount", "Squelch Account"), EAcUiButtonRole::Primary);
	}
}

void UAcSocialWidget::HandleSquelchRemove()
{
	if (Model != nullptr) Model->RemoveSquelch(SelectedSquelchName);
}

void UAcSocialWidget::HandleSquelchNameChanged(const FText&)
{
	RefreshSquelchControls();
}

void UAcSocialWidget::ApplyModel()
{
	if (Model == nullptr || FellowshipHeading == nullptr || FellowshipHeadingRow == nullptr || AllegianceHeadingRow == nullptr)
	{
		return;
	}
	// A question is withdrawn once its answer no longer stands: an operation is under way, or the
	// member it names has left.
	DismissStalePrompts();
	const bool bAllegiancePresent = Model->IsAllegianceValid() && Model->IsInAllegiance();
	AllegianceHeading->SetText(FText::FromString(Model->GetAllegianceName()));
	// The row, so ACUI's marker and line go with the name.
	AllegianceHeadingRow->SetVisibility(bAllegiancePresent ? ESlateVisibility::SelfHitTestInvisible
		: ESlateVisibility::Collapsed);
	if (AllegianceSummary != nullptr)
	{
		// Retail's summary line: the followers, and the rank's title with its number.
		AllegianceSummary->SetText(FText::Format(
			NSLOCTEXT("MattekarSocial", "AllegianceSummary", "Followers: {0}    Rank: {1} [{2}]"),
			FText::AsNumber(Model->GetTotalFollowers()), FText::FromString(Model->GetAllegianceTitle()),
			FText::AsNumber(Model->GetAllegianceRank())));
		AllegianceSummary->SetVisibility(bAllegiancePresent ? ESlateVisibility::HitTestInvisible
			: ESlateVisibility::Collapsed);
	}
	if (SwearButton != nullptr)
		SwearButton->SetIsEnabled(Domain != nullptr &&
			Model->CanSwearAllegianceTo(Domain->GetWorldSelectionIid()));
	if (BreakButton != nullptr)
		BreakButton->SetIsEnabled(Model->CanBreakAllegiance());
	if (KickButton != nullptr)
		KickButton->SetIsEnabled(Model->CanKickVassal(SelectedVassalIid));
	const bool bValid = Model->IsValid();
	const bool bPresent = bValid && Model->IsInFellowship();
	FellowshipHeading->SetText(FText::FromString(Model->GetFellowshipName()));
	FellowshipHeadingRow->SetVisibility(bPresent ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (CreateArea != nullptr)
	{
		// The form and the list that scrolls it show together.
		const ESlateVisibility Create = bValid && !bPresent ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
		CreateArea->SetVisibility(Create);
		if (UPanelWidget* CreateScroll = CreateArea->GetParent())
		{
			CreateScroll->SetVisibility(Create);
		}
	}
	if (ActiveArea != nullptr) ActiveArea->SetVisibility(
		bPresent ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (LeaderButton) LeaderButton->SetIsEnabled(Model->CanAssignLeader(SelectedFellowIid));
	if (QuitButton) QuitButton->SetIsEnabled(Model->CanQuit());
	if (OpennessButton)
	{
		OpennessButton->SetIsEnabled(Model->CanChangeOpenness());
		OpennessButton->SetLabel(Model->IsFellowshipOpen() ? NSLOCTEXT("MattekarSocial", "Close", "Close")
			: NSLOCTEXT("MattekarSocial", "Open", "Open"));
	}
	if (RecruitButton)
	{
		RecruitButton->SetIsEnabled(Model->CanRecruit() && Domain != nullptr &&
			Domain->GetWorldSelectionIid() != 0u);
	}
	if (DismissButton) DismissButton->SetIsEnabled(Model->CanDismissFellow(SelectedFellowIid));
	if (DisbandButton) DisbandButton->SetIsEnabled(Model->CanDisband());
	const bool bSelectedFriendPresent = Model->GetFriends().ContainsByPredicate(
		[this](const FAcFriendValue& Row)
		{
			return Row.ObjectId == static_cast<int64>(SelectedFriendIid);
		});
	if (!bSelectedFriendPresent) SelectedFriendIid = 0u;
	if (FriendTellButton != nullptr)
		FriendTellButton->SetIsEnabled(Model->CanSendTellToFriend(SelectedFriendIid));
	if (FriendRemoveButton != nullptr)
		FriendRemoveButton->SetIsEnabled(Model->CanRemoveFriend(SelectedFriendIid));
	if (FriendAddButton != nullptr)
		FriendAddButton->SetIsEnabled(Model->AreFriendsValid() &&
			!Model->IsOperationPending() &&
			Model->GetFriends().Num() < static_cast<int32>(AC_FRIENDS_MAX_ENTRIES));
	const bool bSelectedSquelchPresent = Model->GetSquelches().ContainsByPredicate(
		[this](const FAcSquelchValue& Row)
		{
			return Row.Name.Equals(SelectedSquelchName, ESearchCase::IgnoreCase);
		});
	if (!bSelectedSquelchPresent) SelectedSquelchName.Reset();
	if (SquelchRemoveButton != nullptr)
		SquelchRemoveButton->SetIsEnabled(Model->CanRemoveSquelch(SelectedSquelchName));
	RefreshSquelchControls();
	bApplyingOptions = true;
	bool bValue = false;
	if (SettingsModel != nullptr)
	{
		if (IgnoreAllegianceCheck && SettingsModel->GetGameplayCommittedValue(
			TEXT("gameplay.accept_allegiance_requests"), bValue))
			IgnoreAllegianceCheck->SetIsChecked(!bValue);
		if (IgnoreFellowshipCheck && SettingsModel->GetGameplayCommittedValue(
			TEXT("gameplay.accept_fellowship_requests"), bValue))
			IgnoreFellowshipCheck->SetIsChecked(!bValue);
		if (AutoAcceptCheck && SettingsModel->GetGameplayCommittedValue(
			TEXT("gameplay.auto_accept_fellowship_requests"), bValue))
			AutoAcceptCheck->SetIsChecked(bValue);
		if (ShareXpCheck && SettingsModel->GetGameplayCommittedValue(
			TEXT("gameplay.fellowship_share_xp"), bValue))
			ShareXpCheck->SetIsChecked(bValue);
		if (ShareLootCheck && SettingsModel->GetGameplayCommittedValue(
			TEXT("gameplay.fellowship_share_loot"), bValue))
			ShareLootCheck->SetIsChecked(bValue);
		if (AppearOfflineCheck && SettingsModel->GetGameplayCommittedValue(
			TEXT("gameplay.appear_offline"), bValue))
			AppearOfflineCheck->SetIsChecked(bValue);
	}
	if (ShareXpCheck && Domain && Domain->UsesNativeSocial())
	{
		ShareXpCheck->SetIsChecked(Domain->GetNativeShareExperience());
	}
	bApplyingOptions = false;
	UpdateInvites();
	RebuildAllegianceRoster();
	RebuildRoster();
	RebuildFriendsRoster();
	RebuildSquelchRoster();
	UpdateStates();
	UpdateTabMarks();
	UpdateStatus();
	// #2495: a change of what the pages lay out from (a list's length, a request, a state, a heading) settles the
	// window on the paint that shows it; a snapshot that only moves a fellow's meters does not.
	FString Layout = DescribeLayout();
	if (Layout != AppliedLayout)
	{
		AppliedLayout = MoveTemp(Layout);
		RequestLayoutSettle();
	}
}

void UAcSocialWidget::RefreshSquelchControls()
{
	const FString Input = SquelchNameInput != nullptr
		? SquelchNameInput->GetText().ToString() : FString();
	const bool bCanSquelch = Model != nullptr && Model->CanSquelchName(Input);
	if (SquelchCharacterButton != nullptr)
		SquelchCharacterButton->SetIsEnabled(bCanSquelch);
	if (SquelchAccountButton != nullptr)
		SquelchAccountButton->SetIsEnabled(bCanSquelch);
}
