// Pre-world screen state refresh. UAcPreWorldScreen is declared once in the public header and
// implemented across several translation units; this file carries Refresh and the roster half it
// hands to: RefreshRosterStatus (the status line), RefreshRoster (the rows, the actions they allow
// and where focus lands) and RefreshDeleteConfirmation. Pure code motion split out of
// AcPreWorldScreen.cpp -- behavior is unchanged.

#include "AcPreWorldScreen.h"
#include "AcAppearanceEditor.h"
#include "Kit/AcUiButton.h"
#include "AcCharacterLeaveQuestion.h"
#include "AcCharacterScreens.h"
#include "AcTooltipWidget.h"

#include "AcPreWorldArt.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcServerFeatures.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SafeZone.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MattekarSettingsSubsystem.h"

#include "AcPreWorldScreenInternal.h"
#include "AcCharacterSelectStage.h"

void UAcPreWorldScreen::ResetRosterFocusToSelection()
{
	RosterFocusGid = 0;
	if (SelectStage && HasFocusedDescendants())
	{
		FocusSelectedRow();
	}
	Refresh();
}

void UAcPreWorldScreen::Refresh()
{
	// What the screen shows may change: its next paint lays it out again (#2475 S3).
	RequestLayoutSettle();
	if (StatusText == nullptr || RosterBox == nullptr)
	{
		return;
	}
	// Between the character screens the old one leaves as it was; TickScene refreshes once it has.
	bRefreshHeld = IsChangingStage();
	if (bRefreshHeld)
	{
		return;
	}
	UAcPreWorldModel* Model =
		Domain != nullptr ? Domain->GetModel() : nullptr;
	const bool bCreating = Model && Model->GetMode() == EAcPreWorldPresentationMode::Creating;
	if (BuildStamp)
	{
		BuildStamp->SetVisibility(bCreating ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
	if (bWasCreating && !bCreating)
	{
		// Creation can select the new character. Let the roster focus that selection.
		RosterFocusGid = 0;
	}
	if (!bCreating && IsCreationFocused())
	{
		// Out of the creator its controls collapse but keep the keyboard (#2105). The screen takes it,
		// so RefreshRoster places it as it does on the way into the roster (the remembered or selected
		// row, else the first usable action); a waiting state keeps it on the screen until then.
		FocusControl(this);
	}
	if (Model == nullptr)
	{
		const FText Waiting = NSLOCTEXT("MattekarPreWorld", "WaitingForGame", "Waiting for the game...");
		StatusText->SetText(Waiting);
		if (BrandStatusText != nullptr)
		{
			BrandStatusText->SetText(Waiting);
		}
		ApplyWaitingState(true);
		UpdateSceneLayer();
		return;
	}
	const bool bEnteredCreation = bCreating && !bWasCreating;
	if (bEnteredCreation && Domain->NativeCreation)
	{
		CreationPage = Domain->NativeCreationPage;
	}
	bWasCreating = bCreating;
	if (IsLeaveQuestionOpen() && (!bCreating || !AcCharacterScreens::IsEnabled()))
	{
		LeaveQuestion->Withdraw();
	}
	if (TitleText != nullptr)
	{
		const FText Title = FText::FromString(
			bCreating
				? TEXT("Create a Character")
				: TEXT("Choose a Character"));
		TitleText->SetText(Title);
		AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
			TitleText,
			FText::FromString(
				bCreating
					? TEXT("Project Mattekar character creation")
					: TEXT("Project Mattekar character selection")));
	}
	if (CreationPreviewColumn != nullptr &&
		PreviewImage != nullptr && PreviewFrame != nullptr)
	{
		CreationPreviewColumn->SetVisibility(
			bCreating ? ESlateVisibility::Visible :
				ESlateVisibility::Collapsed);
		if (RosterBrandColumn != nullptr)
		{
			RosterBrandColumn->SetVisibility(
				bCreating ? ESlateVisibility::Collapsed :
					ESlateVisibility::Visible);
		}
		PreviewImage->SetVisibility(ESlateVisibility::Visible);
		CreationSummaryText->SetVisibility(
			bCreating ? ESlateVisibility::Visible :
				ESlateVisibility::Collapsed);
		CreationNav->SetVisibility(
			bCreating ? ESlateVisibility::SelfHitTestInvisible :
				ESlateVisibility::Collapsed);
		// A short Skills page leaves the name field out (#2192, UpdateCreatorCompactLayout).
		NameBox->SetVisibility(
			bCreating && !bCompactCreatorSkills ? ESlateVisibility::Visible :
				ESlateVisibility::Collapsed);
		CreationActions->SetVisibility(
			bCreating ? ESlateVisibility::Visible :
				ESlateVisibility::Collapsed);
		if (RosterActions)
		{
			RosterActions->GetParent()->SetVisibility(
				bCreating ? ESlateVisibility::Collapsed :
					ESlateVisibility::SelfHitTestInvisible);
		}
		// Every creation-only surface collapses on the way back to the roster;
		// RefreshCreation is not reached in that direction.
		if (!bCreating)
		{
			if (PageTipText != nullptr)
			{
				PageTipText->SetVisibility(ESlateVisibility::Collapsed);
			}
			// Leaving creation gives up the marker focus memory outright.
			FocusedStartArea = INDEX_NONE;
			RefreshCreationContext();
		}
	}
	ApplyWaitingState(!bCreating && IsWaitingState(Model));
	RefreshPluginChoices(!bCreating);
	UpdateSceneLayer();
	if (bCreating)
	{
		RefreshCreation();
		if (bEnteredCreation)
		{
			FocusCreationPage();
		}
		return;
	}
	if (AppearanceEditor != nullptr)
	{
		AppearanceEditor->ForgetFocus();
	}
	DraftName.Reset();
	RosterBox->SetVisibility(ESlateVisibility::Visible);
	if (CreationStepsBox != nullptr && CreationNoteText != nullptr)
	{
		// #2293: as the roster hides for the creator, a creator control's pending scroll-into-view is dropped
		// with its page (the roster's own scroll, below, replaces it anyway).
		if (CreationStepsBox->GetVisibility() != ESlateVisibility::Collapsed && RosterScroll != nullptr)
		{
			RosterScroll->ScrollWidgetIntoView(nullptr);
		}
		CreationStepsBox->SetVisibility(ESlateVisibility::Collapsed);
		CreationNoteText->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (CreationPointsRow)
	{
		CreationPointsRow->SetVisibility(ESlateVisibility::Collapsed);
	}
	// The next creator starts on its skills afresh: nothing selected, every section expanded.
	ClearCreationSkills();
	SelectedCreationSkill = INDEX_NONE;
	CollapsedCreationSkillSections.Reset();

	RefreshRosterStatus(Model);
	RefreshRoster(Model);
}

void UAcPreWorldScreen::RefreshRosterStatus(UAcPreWorldModel* Model)
{
	FString Status = Model->GetStatusMessage();
	if (Status.IsEmpty())
	{
		if (!Model->IsConnected())
		{
			Status = NSLOCTEXT("MattekarPreWorld", "Reconnecting", "Reconnecting to the game...").ToString();
		}
		else if (!Model->IsValid())
		{
			Status = NSLOCTEXT("MattekarPreWorld", "LoadingCharacters", "Loading your characters...").ToString();
		}
		else if (Model->GetMode() ==
			EAcPreWorldPresentationMode::Creating)
		{
			Status = NSLOCTEXT("MattekarPreWorld", "CreationNotAvailable",
				"Character creation is not available right now.").ToString();
		}
		else if (Model->GetIdentities().IsEmpty())
		{
			Status = TEXT("This account has no characters.");
		}
		else
		{
			Status = TEXT("Select a character, then choose Enter World.");
		}
	}
	StatusText->SetText(FText::FromString(Status));
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
		StatusText, FText::FromString(Status));
	// The Codex block carries the same line while the screen waits (ApplyWaitingState shows it).
	if (BrandStatusText != nullptr)
	{
		BrandStatusText->SetText(FText::FromString(Status));
	}
	AnnounceStatusIfChanged(Status);
}

bool UAcPreWorldScreen::IsWaitingState(const UAcPreWorldModel* Model)
{
	if (Model == nullptr || !Model->IsConnected() || !Model->IsValid())
	{
		return true;
	}
	const EAcPreWorldPresentationMode Mode = Model->GetMode();
	return Mode == EAcPreWorldPresentationMode::Entering ||
		Mode == EAcPreWorldPresentationMode::Unavailable ||
		Mode == EAcPreWorldPresentationMode::Disconnected;
}

void UAcPreWorldScreen::ApplyWaitingState(bool bWaiting)
{
	RequestLayoutSettle();
	if (bWaiting && (SelectStage ? HasFocusedDescendants()
		: ControlsPanel != nullptr && ControlsPanel->HasFocusedDescendants()))
	{
		// A hidden control must not keep the keyboard: the screen takes it, so Escape still reaches
		// the System Menu, and the roster's remembered focus comes back with the roster.
		FocusControl(this);
	}
	const ESlateVisibility Controls = bWaiting ? ESlateVisibility::Collapsed : ESlateVisibility::Visible;
	for (UWidget* Widget : {static_cast<UWidget*>(ControlsPanel), static_cast<UWidget*>(StatusText),
		static_cast<UWidget*>(CapacityText)})
	{
		if (Widget != nullptr)
		{
			Widget->SetVisibility(Controls);
		}
	}
	// A short creator leaves its title out (#2192, UpdateCreatorCompactLayout).
	const ESlateVisibility Title = bWaiting || IsCreatorCompact() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible;
	for (UWidget* Widget : {static_cast<UWidget*>(TitleText), static_cast<UWidget*>(TitleRule)})
	{
		if (Widget != nullptr)
		{
			Widget->SetVisibility(Title);
		}
	}
	if (bWaiting && RosterBrandColumn != nullptr)
	{
		RosterBrandColumn->SetVisibility(ESlateVisibility::Visible);
	}
	if (RosterBrandSelectionText != nullptr)
	{
		RosterBrandSelectionText->SetVisibility(
			bWaiting ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
	if (BrandStatusText != nullptr)
	{
		BrandStatusText->SetVisibility(
			bWaiting ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	bTipWaiting = bWaiting;
	UpdateTipVisibility();
}

UAcPreWorldRosterButton* UAcPreWorldScreen::FindOrAddRosterRow(int32 RowSlot)
{
	while (RosterRowPool.Num() <= RowSlot)
	{
		const int32 NewSlot = RosterRowPool.Num();
		const FString Stem = FString::Printf(TEXT("PreWorldRosterRow%d"), NewSlot);
		UAcPreWorldRosterButton* Button = WidgetTree->ConstructWidget<UAcPreWorldRosterButton>(
			UAcPreWorldRosterButton::StaticClass(), FName(Stem));
		AcTextStyle::BindShellFocus(Button);
		UVerticalBox* RowBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			FName(Stem + TEXT("Lines")));
		UTextBlock* NameText = AcTextStyle::MakeText(WidgetTree, FName(Stem + TEXT("Name")), FText(),
			AcTextStyle::EAcTextRole::Identity, 20);
		NameText->SetAutoWrapText(false);
		UTextBlock* StatusLine = AcTextStyle::MakeText(WidgetTree, FName(Stem + TEXT("Status")), FText(),
			AcTextStyle::EAcTextRole::Caption, 13);
		StatusLine->SetVisibility(ESlateVisibility::Collapsed);
		if (SelectStage)
		{
			SelectStage->DressRow(*Button, NewSlot, *NameText, *StatusLine);
		}
		else
		{
			RowBox->AddChildToVerticalBox(NameText);
			RowBox->AddChildToVerticalBox(StatusLine);
			Button->SetContent(RowBox);
		}
		Button->SetNameTextBlock(NameText);
		RosterRowPool.Add(Button);
		RosterRowNames.Add(NameText);
		RosterRowStatuses.Add(StatusLine);
	}
	return RosterRowPool[RowSlot];
}

void UAcPreWorldScreen::ApplyCreateTooltip()
{
	UAcTooltipWidget::Apply(CreateButton, bToldAccountFull
		? NSLOCTEXT("MattekarPreWorld", "CreateFullTooltip", "All of this account's character slots are in use. "
			"A deleted character keeps its slot until the server removes it.")
		: NSLOCTEXT("MattekarPreWorld", "CreateTooltip", "Create a new character."));
}

void UAcPreWorldScreen::RefreshRoster(UAcPreWorldModel* Model)
{
	const TArray<FAcPreWorldIdentityValue> Identities =
		Model->GetIdentities();
	int32 ActiveIdentityCount = 0;
	for (const FAcPreWorldIdentityValue& Identity : Identities)
	{
		if (!Identity.bDeletedSet)
		{
			++ActiveIdentityCount;
		}
	}
	CapacityText->SetText(FText::FromString(FString::Printf(
		TEXT("%d of %d character slots used"),
		ActiveIdentityCount, Model->GetAllowedCharacters())));
	const bool bHadFocusedDescendant = HasFocusedDescendants();
	bool bRosterHadFocus =
		AcPreWorldShouldRestoreRememberedRosterFocus(
			static_cast<uint64>(RosterFocusGid),
			bHadFocusedDescendant);
	int64 FocusedRosterGid = RosterFocusGid;
	for (UWidget* Child : RosterBox->GetAllChildren())
	{
		if (UAcPreWorldRosterButton* ExistingButton =
				Cast<UAcPreWorldRosterButton>(Child);
			ExistingButton != nullptr &&
			ExistingButton->HasKeyboardFocus())
		{
			bRosterHadFocus = true;
			FocusedRosterGid =
				ExistingButton->GetCharacterGid();
			RosterFocusGid = FocusedRosterGid;
			break;
		}
	}
	// The rows are pooled by slot and re-added only when the row count changes, else rebound in place.
	const bool bRowCountChanged = RosterButtons.Num() != Identities.Num() ||
		RosterBox->GetChildrenCount() != Identities.Num();
	if (bRowCountChanged)
	{
		RosterBox->ClearChildren();
	}
	RosterButtons.Reset();
	UAcPreWorldRosterButton* FocusButton = nullptr;
	UAcPreWorldRosterButton* RestoredFocusButton = nullptr;
	const bool bOperationPending =
		Model->GetOperationStatus() ==
			EAcPreWorldOperationStatus::Pending &&
		!(Domain != nullptr && Domain->IsSelectionPending());
	const int64 PresentedSelectedGid =
		Domain != nullptr
			? static_cast<int64>(Domain->GetPresentedSelectedGid())
			: Model->GetSelectedGid();
	const bool bCharacterList =
		Model->GetMode() ==
			EAcPreWorldPresentationMode::CharacterList;
	for (int32 RowSlot = 0; RowSlot < Identities.Num(); ++RowSlot)
	{
		const FAcPreWorldIdentityValue& Identity = Identities[RowSlot];
		UAcPreWorldRosterButton* Button = FindOrAddRosterRow(RowSlot);
		const bool bSelected =
			Identity.Gid == PresentedSelectedGid;
		FString Label = Identity.DisplayName;
		FString AccessibleLabel = Identity.DisplayName;
		if (bSelected)
		{
			AccessibleLabel += TEXT(", selected");
		}
		const bool bUnavailable =
			Identity.bSoftDeleted || Identity.bDeletedSet;
		const FText UnavailableNote = Identity.bDeletedSet
			? NSLOCTEXT("MattekarPreWorld", "RosterRowDeleted", "Deleted")
			: NSLOCTEXT("MattekarPreWorld", "RosterRowScheduledForDeletion",
				"Scheduled for deletion");
		if (bUnavailable)
		{
			AccessibleLabel += TEXT(", ") + UnavailableNote.ToString();
		}
		AcTextStyle::StyleRosterRow(Button, bSelected, bUnavailable);
		// The authoritative character name is presented on its own line; the
		// unavailable state is annotation beneath it, never part of the name.
		UTextBlock* NameText = RosterRowNames[RowSlot];
		NameText->SetText(FText::FromString(Label));
		const bool bGoldSelected = Button->IsSkinRow() && bSelected && !bUnavailable;
		NameText->SetColorAndOpacity(FSlateColor(
			bUnavailable
				? AcTextStyle::TextMuted()
				: bGoldSelected ? AcTextStyle::Accent() : AcTextStyle::Text()));
		NameText->SetShadowOffset(FVector2D(0.0, 1.0));
		NameText->SetShadowColorAndOpacity(bGoldSelected
			? FLinearColor(0.0f, 0.0f, 0.0f, 0.85f) : FLinearColor::Transparent);
		UTextBlock* StatusLine = RosterRowStatuses[RowSlot];
		StatusLine->SetText(bUnavailable ? UnavailableNote : FText::GetEmpty());
		StatusLine->SetVisibility(bUnavailable ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		Button->SetIsEnabled(
			bCharacterList && (Identity.bEnterEligible || Identity.bRestoreEligible) &&
			!Model->IsStale() &&
			!bOperationPending);
		Button->Configure(this, Identity.Gid);
		RosterButtons.Add(Button);
		AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
			Button, FText::FromString(AccessibleLabel));
		if (bRowCountChanged)
		{
			RosterBox->AddChildToVerticalBox(Button)->SetPadding(
				FMargin(0.0f, SelectStage ? 1.0f : 4.0f));
		}
		if (SelectStage)
		{
			PresentSceneRow(RowSlot, Identity, bSelected);
		}
		if (bSelected || FocusButton == nullptr)
		{
			FocusButton = Button;
		}
		if (bRosterHadFocus && Identity.Gid == FocusedRosterGid)
		{
			RestoredFocusButton = Button;
		}
	}
	const UAcPreWorldRosterButton* PlannedFocusButton =
		RestoredFocusButton != nullptr
			? RestoredFocusButton
			: FocusButton;
	RosterFocusGid = static_cast<int64>(
		AcPreWorldResolveRosterFocusGidForRefresh(
			static_cast<uint64>(RosterFocusGid),
			PlannedFocusButton != nullptr
				? static_cast<uint64>(
					PlannedFocusButton->GetCharacterGid())
				: 0u,
			bHadFocusedDescendant));

	FAcPreWorldIdentityValue Selected;
	const bool bSelectedEligible =
		Model->FindIdentity(PresentedSelectedGid, Selected) &&
		Selected.bEnterEligible;
	const bool bSelectedDeleteEligible =
		Model->FindIdentity(PresentedSelectedGid, Selected) &&
		Selected.bDeleteEligible &&
		!Selected.bSoftDeleted && !Selected.bDeletedSet &&
		Selected.GreyedSeconds == 0;
	const bool bFocusedSelectionReady =
		AcPreWorldCanUseFocusedIdentityActions(
			static_cast<uint64>(RosterFocusGid),
			static_cast<uint64>(PresentedSelectedGid),
			bOperationPending);
	if (RosterBrandSelectionText != nullptr)
	{
		FAcPreWorldIdentityValue PresentedIdentity;
		RosterBrandSelectionText->SetText(FText::FromString(
			Model->FindIdentity(PresentedSelectedGid, PresentedIdentity)
				? FString::Printf(
					TEXT("Selected: %s"),
					*PresentedIdentity.DisplayName)
				: TEXT("Choose your character")));
	}
	EnterButton->SetIsEnabled(
		bCharacterList && Model->IsValid() && !Model->IsStale() &&
		bSelectedEligible && bFocusedSelectionReady);
	const bool bQuitMode =
		bCharacterList ||
		Model->GetMode() ==
			EAcPreWorldPresentationMode::Creating;
	QuitButton->SetIsEnabled(
		bQuitMode && Model->IsValid() && !Model->IsStale() &&
		!bOperationPending);
	CreateButton->SetIsEnabled(
		bCharacterList && Model->IsValid() &&
		!Model->IsStale() && Model->CanCreate() &&
		ActiveIdentityCount < Model->GetAllowedCharacters() &&
		!bOperationPending);
	if (const bool bFull = SelectStage && Model->IsValid() && Model->GetAllowedCharacters() > 0 &&
			ActiveIdentityCount >= Model->GetAllowedCharacters();
		bFull != bToldAccountFull)
	{
		bToldAccountFull = bFull;
		ApplyCreateTooltip();
	}
	const bool bShowRestore = bCharacterList && Selected.bRestoreEligible;
	// An empty scene layout offers only what can be done there: Create.
	const bool bShowDelete = !bShowRestore && !(SelectStage && Model->GetIdentities().IsEmpty());
	DeleteButton->SetVisibility(bShowDelete ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	RestoreButton->SetVisibility(bShowRestore ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	RestoreButton->SetIsEnabled(bShowRestore && bFocusedSelectionReady && !bDeleteConfirmationOpen &&
		Domain && Domain->CanRestoreSelectedCharacter());
	DeleteButton->SetIsEnabled(
		bCharacterList && Model->IsValid() &&
		!Model->IsStale() && Model->CanDelete() &&
		bSelectedDeleteEligible && bFocusedSelectionReady &&
		!bDeleteConfirmationOpen);
	const bool bDeleteConfirmationHadFocus =
		bDeleteConfirmationOpen &&
		((DeleteNameBox != nullptr &&
		  DeleteNameBox->HasKeyboardFocus()) ||
		 (ConfirmDeleteButton != nullptr &&
		  ConfirmDeleteButton->HasKeyboardFocus()) ||
		 (CancelDeleteButton != nullptr &&
		  CancelDeleteButton->HasKeyboardFocus()));
	RefreshDeleteConfirmation(Model, bOperationPending);
	if (SelectStage)
	{
		PresentSceneSelection();
	}
	// While waiting the controls are hidden: the rows and actions keep up with the model, but focus
	// stays where ApplyWaitingState put it, and the remembered row takes it back when the roster returns.
	// The same while the brightness calibration covers them: its buttons keep the keyboard.
	if (IsWaitingState(Model) || IsBrightnessCalibrationOpen())
	{
		return;
	}
	bool bFocusHandled = false;
	if (bDeleteConfirmationHadFocus &&
		!bDeleteConfirmationOpen)
	{
		FocusAfterDeleteConfirmation();
		bFocusHandled = true;
	}
	else if (bRosterHadFocus && RestoredFocusButton == nullptr)
	{
		RestoredFocusButton = FocusButton;
	}
	if (!bFocusHandled)
	{
		if (RestoredFocusButton != nullptr)
		{
			RosterFocusGid =
				RestoredFocusButton->GetCharacterGid();
			FocusControl(RestoredFocusButton);
			if (RosterListScroll != nullptr)
			{
				RosterListScroll->ScrollWidgetIntoView(
					RestoredFocusButton);
			}
		}
		else if (FocusButton != nullptr &&
			!bHadFocusedDescendant)
		{
			RosterFocusGid = FocusButton->GetCharacterGid();
			FocusControl(FocusButton);
			if (RosterListScroll != nullptr)
			{
				RosterListScroll->ScrollWidgetIntoView(FocusButton);
			}
		}
		else if (AcPreWorldShouldFocusEmptyRosterAction(
			FocusButton != nullptr, bRosterHadFocus,
			bHadFocusedDescendant))
		{
			const TArray<UButton*> ActionButtons = {
				EnterButton, CreateButton, DeleteButton, RestoreButton, SettingsButton, QuitButton};
			for (UButton* ActionButton : ActionButtons)
			{
				if (ActionButton != nullptr &&
					ActionButton->GetIsEnabled())
				{
					FocusControl(ActionButton);
					break;
				}
			}
		}
	}
}

void UAcPreWorldScreen::RefreshDeleteConfirmation(
	UAcPreWorldModel* Model, bool bOperationPending)
{
	if (bDeleteConfirmationOpen)
	{
		FAcPreWorldIdentityValue CurrentDeleteIdentity;
		const bool bConfirmationStillCurrent =
			Model->IsValid() && !Model->IsStale() &&
			Model->GetMode() ==
				EAcPreWorldPresentationMode::CharacterList &&
			Model->CanDelete() &&
			Model->GetBridgeEpoch() ==
				DeleteConfirmationBridgeEpoch &&
			Model->GetGeneration() ==
				DeleteConfirmationGeneration &&
			Model->FindIdentity(
				DeleteConfirmationGid,
				CurrentDeleteIdentity) &&
			CurrentDeleteIdentity.bDeleteEligible &&
			!CurrentDeleteIdentity.bSoftDeleted &&
			!CurrentDeleteIdentity.bDeletedSet &&
			CurrentDeleteIdentity.GreyedSeconds == 0 &&
			CurrentDeleteIdentity.DisplayName.Equals(DeleteConfirmationName, ESearchCase::CaseSensitive);
		if (!bConfirmationStillCurrent)
		{
			bDeleteConfirmationOpen = false;
			DeleteConfirmationBridgeEpoch = 0u;
			DeleteConfirmationGid = 0;
			DeleteConfirmationGeneration = 0;
			DeleteConfirmationName.Reset();
			DeleteConfirmationDraft.Reset();
			DeleteNameBox->SetText(FText());
		}
	}
	DeleteConfirmationPanel->SetVisibility(
		bDeleteConfirmationOpen
			? ESlateVisibility::Visible
			: ESlateVisibility::Collapsed);
	if (bDeleteConfirmationOpen)
	{
		DeleteTitleText->SetText(FText::Format(
			NSLOCTEXT("MattekarPreWorld", "DeleteConfirmationTitle", "Delete {0}?"),
			FText::FromString(DeleteConfirmationName)));
		const UWorld* World = GetWorld();
		const bool bAtOnce = AcServerFeatures::GetRules(World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr)
			.bDeletesCharactersAtOnce;
		DeleteWarningText->SetText(FText::Format(bAtOnce
			? NSLOCTEXT("MattekarPreWorld", "DeleteConfirmationDetailAtOnce",
				"Type the name to confirm. {0} is deleted for good: this server keeps nothing to restore.")
			: UsesSceneLayout()
			? NSLOCTEXT("MattekarPreWorld", "DeleteConfirmationDetailScene",
				"Type the name to confirm. {0} stays on the list, grayed out, until the deletion completes.")
			: NSLOCTEXT("MattekarPreWorld", "DeleteConfirmationDetail",
				"Type the name to confirm. {0} stays on the list, greyed out, until the deletion completes."),
			FText::FromString(DeleteConfirmationName)));
		ConfirmDeleteButton->SetIsEnabled(
			!bOperationPending &&
			DeleteConfirmationDraft.Equals(DeleteConfirmationName, ESearchCase::CaseSensitive));
	}
}
