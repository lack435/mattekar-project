// Character select over the character's scene (#9476). UAcPreWorldScreen is declared once in the public header and
// implemented across several translation units; this file carries the scene layout: which layer shows, what the rows
// and the selected character's words say, how far the scene shows through, and the keys and drag that belong to it.
// UAcCharacterSelectStage lays it out.

#include "AcPreWorldScreen.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterCreateStage.h"
#include "AcCharacterLeaveQuestion.h"
#include "AcCharacterLookDomain.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSceneFraming.h"
#include "AcCharacterScreens.h"
#include "AcCharacterScreenStyle.h"
#include "AcCharacterSelectStage.h"
#include "AcItemTooltipText.h"
#include "AcLobbyDomain.h"
#include "AcNotificationsDomain.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcPreWorldScreenInternal.h"
#include "AcPreWorldSnowfall.h"
#include "AcProjectLinks.h"
#include "AcTeleportGate.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/World.h"
#include "Input/Events.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

bool UAcPreWorldScreen::IsLeaveQuestionOpen() const
{
	return LeaveQuestion && LeaveQuestion->IsOpen();
}

bool UAcPreWorldScreen::LeavesStartToSystemMenu() const
{
	return CreateStage && bWasCreating && !IsLeaveQuestionOpen() && !IsBrightnessCalibrationOpen() &&
		!IsKeybindPresetOpen() && !IsThemePickerOpen();
}

bool UAcPreWorldScreen::WantsSceneLayout(const UWorld* World)
{
	if (!AcCharacterScreens::IsEnabled())
	{
		return false;
	}
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
	return !Lobby || Lobby->IsNativeBackend();
}

void UAcPreWorldScreen::BuildSceneLayer(UOverlay& FrameStack)
{
	SelectStage = NewObject<UAcCharacterSelectStage>(this);
	SelectStage->Build(*WidgetTree, FrameStack);
	SelectStage->GetPrevious().OnClicked.AddUniqueDynamic(this, &UAcPreWorldScreen::HandlePreviousCharacter);
	SelectStage->GetNext().OnClicked.AddUniqueDynamic(this, &UAcPreWorldScreen::HandleNextCharacter);
	CreateStage = NewObject<UAcCharacterCreateStage>(this);
	CreateStage->Build(*WidgetTree, FrameStack);
	LeaveQuestion = NewObject<UAcCharacterLeaveQuestion>(this);
	LeaveQuestion->Build(*WidgetTree, FrameStack,
		[WeakScreen = MakeWeakObjectPtr(this)](UWidget& Target)
		{
			if (UAcPreWorldScreen* Screen = WeakScreen.Get())
			{
				Screen->FocusControl(&Target);
			}
		},
		[WeakScreen = MakeWeakObjectPtr(this)](bool bLeave)
		{
			UAcPreWorldScreen* Screen = WeakScreen.Get();
			// Staying, or a leave that was refused: the creator has the keys again.
			if (Screen && !(bLeave && Screen->Domain && Screen->Domain->RequestCancelCreation(AcCharacterScreens::IsEnabled())))
			{
				Screen->FocusCreationPage();
			}
		});
}

void UAcPreWorldScreen::PlaceSceneControls()
{
	MakeRosterControls();
	SelectStage->PlaceEnter(*EnterButton);
	SelectStage->PlaceCreate(*CreateButton);

	// Under the list: the free slot it offers, and the one thing to do to the selected character. Deleting is a quiet
	// action until it is asked for; its confirmation is the red one.
	UVerticalBox& Foot = SelectStage->GetListFoot();
	DeleteButton->SetRole(EAcUiButtonRole::Ghost);
	RestoreButton->SetRole(EAcUiButtonRole::Ghost);
	DeleteButton->SetQuietLabel(true);
	DeleteButton->SetLabelSize(AcCharacterScreenStyle::CaptionSize);
	for (UAcUiButton* Button : {DeleteButton.Get(), RestoreButton.Get()})
	{
		Foot.AddChildToVerticalBox(Button)->SetPadding(FMargin(0.0f, AcCharacterScreenStyle::RowGap, 0.0f, 0.0f));
	}
	BuildDeleteConfirmation(&SelectStage->GetQuestionSlot());
	DressDeleteConfirmation();

	UVerticalBox& Utilities = SelectStage->GetUtilityColumn();
	BuildSeasonsNotice(&Utilities);
	BuildTipCard(Utilities);
	UndressTipCard();
	AcTextStyle::RegisterText(TipText, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell,
		AcCharacterScreenStyle::CaptionSize + 1);
	CastChecked<UVerticalBoxSlot>(TipCard->Slot)->SetHorizontalAlignment(HAlign_Left);
	CastChecked<UVerticalBoxSlot>(TipCard->Slot)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::GroupGap));
	BuildPluginChoices(Utilities);
	UHorizontalBox* Quiet = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("PreWorldSelectQuietActions"));
	for (UAcUiButton* Button : {SettingsButton.Get(), ServerListButton.Get(), QuitButton.Get()})
	{
		Button->SetRole(EAcUiButtonRole::Ghost);
		Quiet->AddChildToHorizontalBox(Button)->SetPadding(FMargin(0.0f, 0.0f, AcCharacterScreenStyle::RowGap, 0.0f));
	}
	Utilities.AddChildToVerticalBox(Quiet);
}

void UAcPreWorldScreen::DressDeleteConfirmation()
{
	using namespace AcCharacterScreenStyle;
	DeleteConfirmationPanel->SetPadding(FMargin(PanelPadding + 4.0f, PanelPadding));
	CastChecked<UVerticalBoxSlot>(DeleteConfirmationPanel->Slot)->SetPadding(FMargin(0.0f));
	AcTextStyle::RegisterText(DeleteTitleText, AcTextStyle::EAcTextRole::WindowTitle, AcTextStyle::EAcTextSurface::Shell,
		HeadingSize);
	AcTextStyle::RegisterText(DeleteWarningText, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell,
		CaptionSize + 1);
	AcTextStyle::RegisterTextColor(DeleteWarningText, AcTextStyle::EAcPaletteRole::TextMuted);
	for (UTextBlock* Text : {DeleteTitleText.Get(), DeleteWarningText.Get()})
	{
		Text->SetAutoWrapText(true);
		Text->SetJustification(ETextJustify::Center);
	}
	CastChecked<UVerticalBoxSlot>(DeleteWarningText->Slot)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GroupGap));
	DeleteNameBox->SetHintText(NSLOCTEXT("MattekarPreWorld", "DeleteNameHintQuiet", "Character name"));
	DeleteNameBox->SetJustification(ETextJustify::Center);
	CastChecked<UVerticalBoxSlot>(DeleteNameBox->Slot)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GroupGap));
	for (UAcUiButton* Button : {ConfirmDeleteButton.Get(), CancelDeleteButton.Get()})
	{
		UHorizontalBoxSlot* ButtonSlot = CastChecked<UHorizontalBoxSlot>(Button->Slot);
		ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		ButtonSlot->SetPadding(FMargin(Button == CancelDeleteButton ? GroupGap : 0.0f, 0.0f, 0.0f, 0.0f));
	}
}

void UAcPreWorldScreen::UndressTipCard()
{
	// Words on the scene, not a second panel beside the list's.
	TipCard->SetMaxDesiredWidth(AcCharacterScreenStyle::TipWidth);
	UWidget* Words = CastChecked<UBorder>(TipCard->GetContent())->GetContent();
	Words->RemoveFromParent();
	TipCard->SetContent(AcCharacterScreenStyle::ShadeBehind(*WidgetTree, *Words, 0.62f, EAcCharacterScreenEdge::Pool));
	AcCharacterScreenStyle::ShadeOverScene(*TipText);
	if (UTextBlock* Label = WidgetTree->FindWidget<UTextBlock>(TEXT("PreWorldTipLabel")))
	{
		AcCharacterScreenStyle::ShadeOverScene(*Label);
	}
}

void UAcPreWorldScreen::PresentTipSteps(TConstArrayView<FText> Steps)
{
	// Each its own block, half a line apart: an empty line between them would be a whole one.
	static constexpr float StepGap = 11.0f;
	UPanelWidget* const Words = TipText->GetParent();
	while (TipSteps.Num() < Steps.Num())
	{
		UTextBlock* Step = AcTextStyle::MakeText(WidgetTree, FName(*FString::Printf(TEXT("PreWorldTipStep%d"), TipSteps.Num())),
			FText(), AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, AcCharacterScreenStyle::CaptionSize + 1);
		Step->SetAutoWrapText(true);
		AcCharacterScreenStyle::ShadeOverScene(*Step);
		CastChecked<UVerticalBoxSlot>(Words->AddChild(Step))->SetPadding(FMargin(0.0f, StepGap, 0.0f, 0.0f));
		TipSteps.Add(Step);
	}
	for (int32 Index = 0; Index < TipSteps.Num(); ++Index)
	{
		const bool bUsed = Steps.IsValidIndex(Index);
		TipSteps[Index]->SetText(bUsed ? Steps[Index] : FText());
		AcPreWorldScreenPrivate::SetPreWorldAccessibleText(TipSteps[Index], TipSteps[Index]->GetText());
		TipSteps[Index]->SetVisibility(bUsed ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

/** The way in says what it is doing once it has taken this long, and then that it is slow. */
static constexpr float QuietEntrySeconds = 3.0f;
static constexpr float LongEntrySeconds = 8.0f;

FText UAcPreWorldScreen::FindLongEntryStatus() const
{
	return EnteringSeconds >= LongEntrySeconds ? LOCTEXT("SelectLongEntry", "Still waiting for the server...") : FText::GetEmpty();
}

UAcCharacterSceneDomain* UAcPreWorldScreen::FindScene() const
{
	return Domain && Domain->Subsystem ? Domain->Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
}

bool UAcPreWorldScreen::IsSceneThrough() const
{
	const UAcCharacterSceneDomain* Scene = FindScene();
	return Scene && ((Scene->DrawsView() && Scene->IsReady()) || Scene->IsStageInView());
}

bool UAcPreWorldScreen::IsChangingStage() const
{
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	if (!SelectStage || !Model || IsWaitingState(Model) || !IsSceneThrough())
	{
		return false;
	}
	return Model->GetMode() == EAcPreWorldPresentationMode::Creating
		? SelectStage->IsShown() && !SelectStage->GetPresence().HasLeft()
		: CreateStage->IsShown() && !CreateStage->GetPresence().HasLeft();
}

bool UAcPreWorldScreen::AreStagesUnready() const
{
	return IsChangingStage() || (SelectStage && (SelectStage->GetPresence().IsWaiting() || CreateStage->GetPresence().IsWaiting()));
}

void UAcPreWorldScreen::UpdateSceneLayer()
{
	if (!SelectStage || IsChangingStage())
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	const UAcCharacterSceneDomain* Scene = FindScene();
	const bool bSceneWhole = Scene && Scene->DrawsView() && Scene->IsReady();
	const bool bThrough = IsSceneThrough();
	const bool bCreating = Model && Model->GetMode() == EAcPreWorldPresentationMode::Creating;
	const bool bEntering = Model && Model->GetMode() == EAcPreWorldPresentationMode::Entering;
	// Select over its scene, and the way into the world over the last of it; the creator over its own. A wait with
	// nothing to look at is Root's.
	const bool bStage = !bCreating && (!IsWaitingState(Model) || (bEntering && bSceneWhole));
	if (bStage != SelectStage->IsShown() || bCreating != CreateStage->IsShown())
	{
		if (!SelectStage->IsShown() && !CreateStage->IsShown() && Scene && Scene->IsStageInView())
		{
			// The server list was over the same scene, and leaves it in view: no ground comes between.
			BackdropOpacity = SnowLight = 0.0f;
		}
		const bool bPassing = bThrough && (bStage || bCreating) && (SelectStage->IsShown() || CreateStage->IsShown());
		SelectStage->Show(bStage, bPassing);
		CreateStage->Show(bCreating, bPassing);
		RootBox->SetVisibility(
			bStage || bCreating ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
		PresentSceneSelection();
		RequestLayoutSettle();
	}
	if ((!bStage && !bCreating) || !bThrough)
	{
		BackdropOpacity = 1.0f;
	}
}

void UAcPreWorldScreen::TickScene(float DeltaSeconds)
{
	if (!SelectStage)
	{
		return;
	}
	UAcCharacterLookDomain* Looks = Domain && Domain->Subsystem
		? Domain->Subsystem->GetDomain<UAcCharacterLookDomain>() : nullptr;
	if (Looks && Looks->GetRevision() != PresentedLookRevision)
	{
		PresentedLookRevision = Looks->GetRevision();
		Refresh();
	}
	const bool bChanging = IsChangingStage();
	SelectStage->GetPresence().SetLeaving(bChanging && SelectStage->IsShown());
	CreateStage->GetPresence().SetLeaving(bChanging && CreateStage->IsShown());
	UpdateSceneLayer();
	UAcCharacterSceneDomain* Scene = FindScene();
	const bool bOverScene = SelectStage->IsShown() || CreateStage->IsShown();
	const UAcTeleportGate* Portal = Domain && Domain->Subsystem ? Domain->Subsystem->GetTeleportGate() : nullptr;
	if (Portal && Portal->IsOpeningOntoRoster() && bOverScene)
	{
		// Portal space clears over the character standing there: the backdrop never comes between.
		BackdropOpacity = SnowLight = 0.0f;
	}
	// The figure shows first, the interface with it and a little behind.
	SelectStage->SetMostShown(Portal ? FMath::SmoothStep(0.35f, 1.0f, Portal->GetRosterShare()) : 1.0f);
	if (Snowfall)
	{
		// Over a scene, the snow is the place's own, behind the figure.
		const bool bSnows = !bOverScene || !Scene || !Scene->DrawsView();
		SnowLight = FMath::FInterpConstantTo(SnowLight, bSnows ? 1.0f : 0.0f, DeltaSeconds,
			1.0f / AcCharacterScreenStyle::SceneFadeSeconds);
		Snowfall->SetRenderOpacity(SnowLight);
	}
	const bool bOnTheWay = Scene && bOverScene && Scene->IsOnTheWay();
	const FText PlaceOnTheWay = bOnTheWay ? Scene->FindPlaceOnTheWay() : FText::GetEmpty();
	if (!bChanging && (bOnTheWay != bSceneOnTheWay || !PlaceOnTheWay.EqualTo(ScenePlaceOnTheWay)))
	{
		bSceneOnTheWay = bOnTheWay;
		ScenePlaceOnTheWay = PlaceOnTheWay;
		if (CreateStage->IsShown())
		{
			PresentCreateStage();
		}
		else
		{
			PresentSceneSelection();
		}
	}
	// From one screen to the other the figure goes first: neither's words stand over the other's.
	const bool bHeld = Scene && Scene->DrawsView() && Scene->IsReady() &&
		(Scene->IsFigureLeaving() || Scene->IsShowingLook() != CreateStage->IsShown());
	SelectStage->GetPresence().SetHeld(bHeld);
	CreateStage->GetPresence().SetHeld(bHeld);
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	if (Model && Model->GetMode() == EAcPreWorldPresentationMode::Creating)
	{
		// The creator's zoom is its own; the list opens anew after it.
		SelectCloseness = AcCharacterSceneFraming::FullFigure;
	}
	else if (Scene && Model && Model->GetMode() == EAcPreWorldPresentationMode::CharacterList)
	{
		Scene->SetCloseUp(SelectCloseness);
	}
	const float EnteringBefore = EnteringSeconds;
	EnteringSeconds = Domain && Domain->IsEntering() ? EnteringSeconds + DeltaSeconds : 0.0f;
	const auto Passed = [EnteringBefore, this](float Seconds) { return EnteringBefore < Seconds && EnteringSeconds >= Seconds; };
	if (Passed(QuietEntrySeconds) || Passed(LongEntrySeconds))
	{
		if (CreateStage->IsShown())
		{
			PresentCreateStage();
		}
		else
		{
			PresentSceneSelection();
		}
	}
	EnterButton->SetLuminous(true, UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion());
	if (bOverScene && Scene)
	{
		Scene->SetFigureFraction(
			CreateStage->IsShown() ? CreateStage->GetFigureFraction() : SelectStage->GetFigureFraction());
		Scene->SetCover(CreateStage->IsShown() ? CreateStage->GetHeadCover() : SelectStage->GetHeadCover(),
			CreateStage->IsShown() ? CreateStage->GetFootCover() : SelectStage->GetFootCover());
		if ((Scene->DrawsView() && Scene->IsReady()) || Scene->IsStageInView())
		{
			BackdropOpacity = FMath::Max(0.0f, BackdropOpacity - DeltaSeconds / AcCharacterScreenStyle::SceneFadeSeconds);
		}
	}
	const float Ground = FMath::SmoothStep(0.0f, 1.0f, BackdropOpacity);
	Backdrop->SetBrushColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Backdrop, Ground));
	BackdropArt->SetRenderOpacity(Ground);
	const UAcNotificationsDomain* Notices = Domain && Domain->Subsystem
		? Domain->Subsystem->GetDomain<UAcNotificationsDomain>() : nullptr;
	KeepSelectedRowInView();
	SelectStage->Tick(DeltaSeconds, Notices && !Notices->GetStack().IsEmpty());
	CreateStage->Tick(DeltaSeconds);
	TickCreateGear(DeltaSeconds);
	if (bRefreshHeld && !IsChangingStage())
	{
		// Out of sight, the old screen gives way.
		Refresh();
	}
}

const FAcCharacterLook* UAcPreWorldScreen::FindLook(const FAcPreWorldIdentityValue& Identity, bool& bOutLoading) const
{
	UAcCharacterLookDomain* Looks = Domain && Domain->Subsystem
		? Domain->Subsystem->GetDomain<UAcCharacterLookDomain>() : nullptr;
	bOutLoading = Looks && Looks->IsLoading();
	return Looks ? Looks->FindLook(static_cast<uint32>(Identity.Gid), Identity.RawName) : nullptr;
}

static FText DescribeUnavailable(const FAcPreWorldIdentityValue& Identity)
{
	return Identity.bDeletedSet ? LOCTEXT("RosterRowDeleted", "Deleted")
		: LOCTEXT("RosterRowScheduledForDeletion", "Scheduled for deletion");
}

void UAcPreWorldScreen::PresentSceneRow(int32 RowSlot, const FAcPreWorldIdentityValue& Identity, bool bSelected)
{
	FAcCharacterSelectRow Row;
	Row.bSelected = bSelected;
	Row.bUnavailable = Identity.bSoftDeleted || Identity.bDeletedSet;
	bool bLoading = false;
	const FAcCharacterLook* Look = FindLook(Identity, bLoading);
	if (Look)
	{
		Row.Level = Look->Look.Level;
	}
	if (Row.bUnavailable)
	{
		Row.Detail = DescribeUnavailable(Identity);
	}
	else if (Look)
	{
		const FText Heritage = AcItemTooltipText::HeritageName(Look->Look.Heritage);
		const FText Place = AcCharacterLooks::DescribePlace(Look->Place);
		Row.Detail = Heritage.IsEmpty() ? Place : Place.IsEmpty() ? Heritage
			: FText::Format(INVTEXT("{0}  \u00B7  {1}"), Heritage, Place);
		Row.When = AcCharacterLooks::DescribeLastPlayed(Look->LastPlayedUtc, FDateTime::UtcNow());
	}
	else if (!bLoading)
	{
		Row.Detail = LOCTEXT("RosterRowNotPlayedHere", "Not played on this PC yet");
	}
	SelectStage->PresentRow(RowSlot, Row);
	RosterRowStatuses[RowSlot]->SetText(Row.Detail);
	RosterRowStatuses[RowSlot]->SetVisibility(ESlateVisibility::HitTestInvisible);
}

FText UAcPreWorldScreen::DescribeSceneOnTheWay() const
{
	return !bSceneOnTheWay ? FText::GetEmpty() : ScenePlaceOnTheWay.IsEmpty() ? LOCTEXT("CreateLoading", "Loading")
		: FText::Format(LOCTEXT("CreateLoadingPlace", "Loading {0}"), ScenePlaceOnTheWay);
}

void UAcPreWorldScreen::PresentSceneSelection()
{
	if (!SelectStage)
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	FAcCharacterSelectView View;
	View.bWaiting = IsWaitingState(Model);
	View.bAsking = bDeleteConfirmationOpen;
	if (!Model)
	{
		SelectStage->Present(View);
		return;
	}
	// The name the player gave the server on the server list, else the world's own.
	const UAcLobbyDomain* Lobby = Domain->Subsystem ? Domain->Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	const FString SavedName = Lobby ? Lobby->GetSessionServerName() : FString();
	View.ServerName = FText::FromString(SavedName.IsEmpty() ? Domain->GetServerName() : SavedName);
	const TArray<FAcPreWorldIdentityValue> Identities = Model->GetIdentities();
	int32 Used = 0;
	int32 Usable = 0;
	for (const FAcPreWorldIdentityValue& Identity : Identities)
	{
		Used += Identity.bDeletedSet ? 0 : 1;
		Usable += Identity.bEnterEligible || Identity.bRestoreEligible ? 1 : 0;
	}
	View.Count = FText::Format(LOCTEXT("SelectCount", "{0} of {1}"), Used, Model->GetAllowedCharacters());
	View.bHasCharacters = !Identities.IsEmpty();
	View.bCanStep = Usable > 1;
	FAcPreWorldIdentityValue Selected;
	if (Model->FindIdentity(Domain->GetPresentedSelectedGid(), Selected))
	{
		View.Name = FText::FromString(Selected.DisplayName);
		bool bLoading = false;
		const FAcCharacterLook* Look = FindLook(Selected, bLoading);
		if (Selected.bSoftDeleted || Selected.bDeletedSet)
		{
			View.Detail = DescribeUnavailable(Selected);
		}
		else if (Look)
		{
			const FText Heritage = AcItemTooltipText::HeritageName(Look->Look.Heritage);
			View.Detail = Look->Look.Level > 0
				? FText::Format(LOCTEXT("SelectDetail", "Level {0} {1}"), Look->Look.Level, Heritage) : Heritage;
		}
		else if (!bLoading)
		{
			View.Detail = LOCTEXT("SelectNotPlayedHere", "We'll show this character here once you've played them on this PC.");
		}
	}
	else if (!View.bHasCharacters)
	{
		View.Name = LOCTEXT("SelectNoCharacters", "A new story");
		View.Detail = LOCTEXT("SelectNoCharactersDetail", "Create your first character to begin.");
	}
	// Not where: over the name and Enter World, a place would read as the one they enter the world at.
	View.OnTheWay = bSceneOnTheWay ? LOCTEXT("SelectLoading", "Loading") : FText::GetEmpty();
	const EAcPreWorldOperationStatus Operation = Model->GetOperationStatus();
	if (View.bWaiting)
	{
		const bool bEntering = Model->GetMode() == EAcPreWorldPresentationMode::Entering;
		const FText Long = FindLongEntryStatus();
		View.Status = !Long.IsEmpty() ? Long
			: bEntering && EnteringSeconds < QuietEntrySeconds ? FText::GetEmpty() : BrandStatusText->GetText();
	}
	else if (Model->IsStale() || (Operation != EAcPreWorldOperationStatus::Idle &&
		Operation != EAcPreWorldOperationStatus::Succeeded && !Domain->IsSelectionPending()))
	{
		View.Status = FText::FromString(Model->GetStatusMessage());
	}
	SelectStage->Present(View);
}

bool UAcPreWorldScreen::AreRosterControlsHidden() const
{
	return SelectStage ? !SelectStage->AreControlsShown()
		: ControlsPanel && ControlsPanel->GetVisibility() == ESlateVisibility::Collapsed;
}

bool UAcPreWorldScreen::FocusSelectedRow()
{
	UAcPreWorldRosterButton* Chosen = nullptr;
	const int64 Gid = Domain ? static_cast<int64>(Domain->GetPresentedSelectedGid()) : 0;
	for (UAcPreWorldRosterButton* Row : RosterButtons)
	{
		if (Row && Row->GetIsEnabled() && (!Chosen || Row->GetCharacterGid() == Gid))
		{
			Chosen = Row;
		}
	}
	if (Chosen)
	{
		FocusControl(Chosen);
		AcCharacterScreenStyle::ScrollIntoView(*RosterListScroll, *Chosen);
	}
	return Chosen != nullptr;
}

void UAcPreWorldScreen::KeepSelectedRowInView()
{
	if (!SelectStage || !SelectStage->AreControlsShown() || !Domain)
	{
		return;
	}
	const int64 Gid = static_cast<int64>(Domain->GetPresentedSelectedGid());
	FVector2D Size(RosterListScroll->GetCachedGeometry().GetLocalSize().Y, 0.0);
	UAcPreWorldRosterButton* Selected = nullptr;
	for (UAcPreWorldRosterButton* Row : RosterButtons)
	{
		if (Row && !Selected && Row->GetVisibility() != ESlateVisibility::Collapsed)
		{
			Size.Y += Row->GetDesiredSize().Y;
			Selected = Row->GetCharacterGid() == Gid ? Row : nullptr;
		}
	}
	if (!Selected || Size.X <= 1.0 || (Gid == RowInViewGid && Size.Equals(RowInViewSize, 0.5)))
	{
		return;
	}
	// It glides to another character; where only the room changed, the row is simply there.
	const bool bAnotherChosen = RowInViewGid != 0 && Gid != RowInViewGid;
	RowInViewGid = Gid;
	RowInViewSize = Size;
	AcCharacterScreenStyle::ScrollIntoView(*RosterListScroll, *Selected, bAnotherChosen);
}

bool UAcPreWorldScreen::StepSelection(int32 Direction, bool bFocusRow)
{
	if (!SelectStage || !SelectStage->AreControlsShown() || bDeleteConfirmationOpen || !Domain || RosterButtons.IsEmpty())
	{
		return false;
	}
	const int64 Gid = static_cast<int64>(Domain->GetPresentedSelectedGid());
	const int32 Count = RosterButtons.Num();
	const int32 From = FMath::Max(0, RosterButtons.IndexOfByPredicate(
		[Gid](const UAcPreWorldRosterButton* Row) { return Row && Row->GetCharacterGid() == Gid; }));
	for (int32 Step = 1; Step < Count; ++Step)
	{
		UAcPreWorldRosterButton* Row = RosterButtons[((From + Direction * Step) % Count + Count) % Count];
		if (Row && Row->GetIsEnabled())
		{
			if (bFocusRow)
			{
				// First: what Enter World may do is decided for the row with the focus.
				FocusControl(Row);
			}
			ActivateRosterIdentity(Row->GetCharacterGid());
			AcCharacterScreenStyle::ScrollIntoView(*RosterListScroll, *Row);
			return true;
		}
	}
	return false;
}

void UAcPreWorldScreen::HandlePreviousCharacter()
{
	StepSelection(-1, false);
}

void UAcPreWorldScreen::HandleNextCharacter()
{
	StepSelection(1, false);
}

bool UAcPreWorldScreen::HandleSceneKey(const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	if (AreRosterControlsHidden())
	{
		return false;
	}
	// Enter World keeps the keyboard while the player steps past it; otherwise the list has it.
	if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::PageUp)
	{
		return StepSelection(-1, !EnterButton->HasKeyboardFocus());
	}
	if (Key == EKeys::Gamepad_RightShoulder || Key == EKeys::PageDown)
	{
		return StepSelection(1, !EnterButton->HasKeyboardFocus());
	}
	if (Key == EKeys::Left || Key == EKeys::Gamepad_DPad_Left)
	{
		return MoveSceneFocus(FIntPoint(-1, 0));
	}
	if (Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Right)
	{
		return MoveSceneFocus(FIntPoint(1, 0));
	}
	if (Key == EKeys::Up || Key == EKeys::Gamepad_DPad_Up)
	{
		return MoveSceneFocus(FIntPoint(0, -1));
	}
	if (Key == EKeys::Down || Key == EKeys::Gamepad_DPad_Down)
	{
		return MoveSceneFocus(FIntPoint(0, 1));
	}
	if ((Key == EKeys::Enter || Key == EKeys::Gamepad_FaceButton_Bottom) && !KeyEvent.IsRepeat() && !bDeleteConfirmationOpen &&
		EnterButton->GetIsEnabled())
	{
		// The selected row's own action is to play them.
		const int64 Gid = Domain ? static_cast<int64>(Domain->GetPresentedSelectedGid()) : 0;
		for (const UAcPreWorldRosterButton* Row : RosterButtons)
		{
			if (Row && Row->HasKeyboardFocus() && Row->GetCharacterGid() == Gid)
			{
				HandleEnter();
				return true;
			}
		}
	}
	return false;
}

bool UAcPreWorldScreen::MoveSceneFocus(const FIntPoint& Direction)
{
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	if (!Model || bDeleteConfirmationOpen)
	{
		return false;
	}
	if (Model->GetOperationStatus() == EAcPreWorldOperationStatus::Pending)
	{
		return true;
	}
	const auto Usable = [](std::initializer_list<UWidget*> Widgets)
	{
		TArray<UWidget*> Found;
		for (UWidget* Widget : Widgets)
		{
			if (Widget && Widget->IsVisible() && Widget->GetIsEnabled())
			{
				Found.Add(Widget);
			}
		}
		return Found;
	};
	const auto FindFocused = [](const TArray<UWidget*>& Widgets)
	{
		return Widgets.IndexOfByPredicate([](const UWidget* Widget) { return Widget->HasKeyboardFocus(); });
	};
	// The view's groups, as the player sees them: the list and what is under it at the right, Mattekar's links in the
	// corner below that, Enter World in the middle, and at the left the quiet actions in a row with the notices and ticks
	// above them.
	TArray<UWidget*> List;
	for (UAcPreWorldRosterButton* Row : RosterButtons)
	{
		if (Row && Row->GetIsEnabled())
		{
			List.Add(Row);
		}
	}
	const int32 RowCount = List.Num();
	List.Append(Usable({CreateButton, DeleteButton, RestoreButton}));
	const TArray<UWidget*> Middle = SelectStage->AreControlsShown() ? Usable({EnterButton}) : TArray<UWidget*>();
	const TArray<UWidget*> Quiet = Usable({SettingsButton, ServerListButton, QuitButton});
	const TArray<UWidget*> Above = Usable({bSeasonsNoticeShowing ? SeasonsNoticeOptionsButton.Get() : nullptr,
		bSeasonsNoticeShowing ? SeasonsNoticeDismissButton.Get() : nullptr, LoadDecalCheck, LoadRynthCoreCheck});
	const TArray<UWidget*> Links = SelectStage->AreControlsShown()
		? Usable({&SelectStage->GetLinks().GetWebsite(), &SelectStage->GetLinks().GetDiscord()}) : TArray<UWidget*>();
	const auto Take = [this](const TArray<UWidget*>& Widgets, bool bLast)
	{
		if (!Widgets.IsEmpty())
		{
			FocusControl(bLast ? Widgets.Last() : Widgets[0]);
		}
		return !Widgets.IsEmpty();
	};
	const auto ToList = [this, &List, &Take]() { return FocusSelectedRow() || Take(List, false); };

	if (const int32 At = FindFocused(List); At != INDEX_NONE)
	{
		if (Direction.X < 0)
		{
			return Take(Middle, false) || Take(Quiet, true) || true;
		}
		const int32 To = At + Direction.Y;
		if (Direction.Y != 0 && List.IsValidIndex(To))
		{
			if (At >= RowCount && To < RowCount)
			{
				// Back up from the foot: to the character still selected, not the last one.
				return ToList();
			}
			FocusControl(List[To]);
			if (UAcPreWorldRosterButton* Row = To < RowCount ? Cast<UAcPreWorldRosterButton>(List[To]) : nullptr)
			{
				AcCharacterScreenStyle::ScrollIntoView(*RosterListScroll, *Row);
				ActivateRosterIdentity(Row->GetCharacterGid());
			}
			return true;
		}
		// Under the list; with nobody listed, Create stands in the middle and they are beside it.
		if (Direction.Y > 0 || (Direction.X > 0 && RowCount == 0))
		{
			Take(Links, false);
		}
		return true;
	}
	if (const int32 At = FindFocused(Links); At != INDEX_NONE)
	{
		if (Direction.X != 0)
		{
			if (Links.IsValidIndex(At + Direction.X))
			{
				FocusControl(Links[At + Direction.X]);
				return true;
			}
			return Direction.X > 0 || Take(Middle, false) || ToList() || true;
		}
		return Direction.Y > 0 || Take(List, true) || true;
	}
	if (FindFocused(Middle) != INDEX_NONE)
	{
		return Direction.X < 0 ? Take(Quiet, true) || true : Direction.Y > 0 || ToList() || true;
	}
	if (const int32 At = FindFocused(Quiet); At != INDEX_NONE)
	{
		if (Direction.X != 0)
		{
			if (Quiet.IsValidIndex(At + Direction.X))
			{
				FocusControl(Quiet[At + Direction.X]);
				return true;
			}
			return Direction.X < 0 || Take(Middle, false) || ToList() || true;
		}
		return Direction.Y > 0 || Take(Above, true) || true;
	}
	if (const int32 At = FindFocused(Above); At != INDEX_NONE)
	{
		if (Direction.X != 0)
		{
			return Direction.X < 0 || Take(Middle, false) || ToList() || true;
		}
		if (Above.IsValidIndex(At + Direction.Y))
		{
			FocusControl(Above[At + Direction.Y]);
			return true;
		}
		return Direction.Y < 0 || Take(Quiet, false) || true;
	}
	return ToList();
}

bool UAcPreWorldScreen::MayTurnFigureFrom(const FVector2D& ScreenPosition) const
{
	// A question over the scene has the pointer to itself.
	return SelectStage && !bDeleteConfirmationOpen && !IsLeaveQuestionOpen() &&
		((SelectStage->AreControlsShown() && !SelectStage->IsOverPanels(ScreenPosition)) ||
		(CreateStage->IsShown() && !CreateStage->IsOverPanels(ScreenPosition)));
}

#undef LOCTEXT_NAMESPACE
