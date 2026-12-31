// Pre-world character-creation pages, controls, and field adjustment.
// UAcPreWorldScreen is declared once in the public header and implemented across several
// translation units; this file carries the creation pages, the rebuildable creation controls, and creation-field adjustment. Pure code motion split out of
// AcPreWorldScreen.cpp -- behavior is unchanged.

#include "AcPreWorldScreen.h"
#include "AcTooltipWidget.h"

#include "AcPreWorldArt.h"
#include "AcAudioDomain.h"
#include "AcAppearanceEditor.h"
#include "AcAppearanceEditorRows.h"
#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldCreationStep.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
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
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/Texture2D.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MattekarSettingsSubsystem.h"

#include "AcPreWorldScreenInternal.h"

void UAcPreWorldScreen::HandleCreationTabSelected(int32 TabIndex)
{
	SetCreationPage(TabIndex);
}

void UAcPreWorldScreen::RefreshCreation()
{
	if (Domain == nullptr || Domain->GetModel() == nullptr ||
		StatusText == nullptr || CapacityText == nullptr)
	{
		return;
	}
	UAcPreWorldModel* Model = Domain->GetModel();
	const FAcPreWorldCreationCatalogState& Catalog =
		Model->GetCreationCatalog();
	const FAcPreWorldCreationStateState& State =
		Model->GetCreationState();
	FString Status = Model->GetStatusMessage();
	if (Status.IsEmpty())
	{
		Status = Model->HasCreationCatalog() &&
			Model->HasCreationState()
			? NSLOCTEXT("MattekarPreWorld", "CreationStatusReady",
				"Shape your character, then give them a name.").ToString()
			: NSLOCTEXT("MattekarPreWorld", "CreationStatusLoading",
				"Loading character creation...").ToString();
	}
	StatusText->SetText(FText::FromString(Status));
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
		StatusText, FText::FromString(Status));
	AnnounceStatusIfChanged(Status);
	RefreshCreationCredits();

	if (Domain->NativeCreation && Domain->NativeCreationName.IsSet())
	{
		DraftName = Domain->NativeCreationName.GetValue();
	}
	else if (Model->HasCreationState())
	{
		const FString EchoName =
			UTF8_TO_TCHAR(State.Echo.requested_name);
		if (DraftName.IsEmpty() && !EchoName.IsEmpty())
		{
			DraftName = EchoName;
		}
	}
	if (NameBox != nullptr && !NameBox->HasKeyboardFocus() &&
		NameBox->GetText().ToString() != DraftName)
	{
		NameBox->SetText(FText::FromString(DraftName));
	}

	auto FindLabel =
		[&Catalog](
			uint32 Kind, int32 NativeIndex,
			uint32 Heritage, uint32 Gender)
		{
			for (const FAcPreWorldCreationOptionState& Option :
				 Catalog.Options)
			{
				if (Option.Kind == Kind &&
					static_cast<int32>(Option.NativeIndex) ==
						NativeIndex &&
					Option.HeritageKey == Heritage &&
					Option.GenderKey == Gender &&
					(Option.Flags &
					 AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) ==
						0u)
				{
					return !Option.Label.IsEmpty()
						? Option.Label
						: FString::Printf(
							TEXT("Option %d"), NativeIndex);
				}
			}
			return FString::Printf(
				TEXT("Option %d"), NativeIndex);
		};
	if (CreationSummaryText != nullptr &&
		Model->HasCreationState())
	{
		const AcPreWorldCreationProposal& Echo = Domain->GetPresentedCreation();
		const FString Heritage = FindLabel(
			AC_PREWORLD_CREATION_OPTION_HERITAGE,
			static_cast<int32>(Echo.heritage_key),
			Echo.heritage_key, 0u);
		const FString Gender = FindLabel(
			AC_PREWORLD_CREATION_OPTION_GENDER,
			static_cast<int32>(Echo.gender_key),
			Echo.heritage_key, Echo.gender_key);
		const FString Profession = FindLabel(
			AC_PREWORLD_CREATION_OPTION_TEMPLATE,
			Echo.template_index, Echo.heritage_key, 0u);
		CreationSummaryText->SetText(FText::Format(
			NSLOCTEXT("MattekarPreWorld", "CreationSummary",
				"{0} - {1}, {2}, {3}"),
			DraftName.IsEmpty()
				? NSLOCTEXT("MattekarPreWorld", "CreationSummaryUnnamed",
					"Unnamed")
				: FText::FromString(DraftName),
			FText::FromString(Heritage), FText::FromString(Gender),
			FText::FromString(Profession)));
	}

	const bool bPending =
		Model->GetOperationStatus() ==
			EAcPreWorldOperationStatus::Pending;
	const bool bReady =
		Model->HasCreationCatalog() &&
		Model->HasCreationState() && !Model->IsStale() &&
		!bPending;
	// Randomize and Create act on the client's echo (ADR 0020), but they never wait on the draft here: one asked
	// while the draft settles is queued by the domain and goes once it has (#2248), so a click through the
	// choices never flickers them.
	RandomizeButton->SetIsEnabled(bReady);
	// The proved client-owned Cancel path is the recovery escape when an
	// already-open creator loses its authoritative catalog or state.
	CancelCreateButton->SetIsEnabled(!bPending);
	const bool bNameReady =
		!DraftName.TrimStartAndEnd().IsEmpty();
	SubmitCreateButton->SetIsEnabled(bReady && bNameReady);
	ConfirmAttributesButton->SetIsEnabled(
		bReady && bNameReady);
	// #2248: a disabled create action says why on its tooltip; an enabled one has none.
	FText CreateBlocked;
	if (!Model->HasCreationCatalog() || !Model->HasCreationState())
	{
		CreateBlocked = NSLOCTEXT("MattekarPreWorld", "CreateBlockedLoading", "Your character's choices are still loading.");
	}
	else if (Model->IsStale())
	{
		CreateBlocked = NSLOCTEXT("MattekarPreWorld", "CreateBlockedStale", "Waiting for the game to catch up.");
	}
	else if (bPending)
	{
		CreateBlocked = NSLOCTEXT("MattekarPreWorld", "CreateBlockedPending", "Wait for the game to finish.");
	}
	else if (!bNameReady)
	{
		CreateBlocked = NSLOCTEXT("MattekarPreWorld", "CreateBlockedUnnamed", "Your character must be named first.");
	}
	UAcTooltipWidget::Apply(SubmitCreateButton, CreateBlocked);
	UAcTooltipWidget::Apply(ConfirmAttributesButton, CreateBlocked);
	// A Create waiting for the draft goes with the name it was asked with, so the name holds until it has gone.
	const EAcPreWorldQueuedCreationAction Queued = Domain->GetQueuedCreationAction();
	if (NameBox != nullptr)
	{
		NameBox->SetIsReadOnly(Queued == EAcPreWorldQueuedCreationAction::Submit ||
			Queued == EAcPreWorldQueuedCreationAction::ConfirmUnusedAttributes);
	}
	RebuildCreationControls();
	RefreshCreationContext();
	RefreshCreationTabs();
}

void UAcPreWorldScreen::RefreshCreationCredits()
{
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	if (!Model || !CapacityText || !SubmitCreateButton || !ConfirmAttributesButton)
	{
		return;
	}
	// The credits follow the presented draft (predicted from the catalog's costs) until the echo confirms them.
	const FAcPreWorldCreationStateState& State = Model->GetCreationState();
	const int32 AttributeCredits = Model->HasCreationState() ? Domain->GetPresentedRemainingAttributeCredits() : 0;
	const int32 SkillCredits = Model->HasCreationState() ? Domain->GetPresentedRemainingSkillCredits() : 0;
	CapacityText->SetText(FText::FromString(FString::Printf(
		TEXT("Attributes: %d remaining of %u. Skills: %d remaining of %u."),
		AttributeCredits, State.TotalAttributeCredits, SkillCredits, State.TotalSkillCredits)));
	SubmitCreateButton->SetVisibility(AttributeCredits > 0 ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	ConfirmAttributesButton->SetVisibility(AttributeCredits > 0 ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
}

void UAcPreWorldScreen::RebuildCreationControls()
{
	RequestLayoutSettle();
	ShowCreationControls();
}

void UAcPreWorldScreen::ShowCreationControls()
{
	if (Domain == nullptr || Domain->GetModel() == nullptr ||
		CreationStepsBox == nullptr || CreationNoteText == nullptr || WidgetTree == nullptr || AppearanceEditor == nullptr)
	{
		return;
	}
	UAcPreWorldModel* Model = Domain->GetModel();
	if (RandomizeButton != nullptr)
	{
		// #8259: Randomize rolls the face (the Remastered creator's scope), so it shows only on Appearance, where
		// that is what the page is about; elsewhere it changed something the page does not show. Hidden, not
		// collapsed: the create action and Cancel keep their places from page to page.
		// Over the scene it rolls each step's own subject (HandleRandomize), where there is one to roll.
		RandomizeButton->SetVisibility(CreationPage == 3 || (CreateStage && CreationPage < 3) ? ESlateVisibility::Visible : ESlateVisibility::Hidden);
	}
	if (RosterBox != nullptr && RosterBox->GetVisibility() != ESlateVisibility::Collapsed)
	{
		RosterBox->SetVisibility(ESlateVisibility::Collapsed);
		// #2293: a roster row's scroll-into-view runs on the box's next tick, when the row is hidden; a null
		// target is the engine's way to drop that request (it would log "Unable to scroll to descendant").
		if (RosterScroll != nullptr)
		{
			RosterScroll->ScrollWidgetIntoView(nullptr);
		}
	}
	// Focus memory: an arrow that holds the keyboard now is where focus returns after the rebind;
	// any other creation control holding it gives the memory up.
	if ((IsValid(NameBox) &&
		 (NameBox->HasKeyboardFocus() ||
		  NameBox->HasUserFocusedDescendants(GetOwningPlayer()))) ||
		(IsValid(RandomizeButton) && RandomizeButton->HasKeyboardFocus()) ||
		(IsValid(SubmitCreateButton) && SubmitCreateButton->HasKeyboardFocus()) ||
		(IsValid(ConfirmAttributesButton) && ConfirmAttributesButton->HasKeyboardFocus()) ||
		(IsValid(CancelCreateButton) && CancelCreateButton->HasKeyboardFocus()))
	{
		AppearanceEditor->ForgetFocus();
		if (ClothingEditor)
		{
			ClothingEditor->ForgetFocus();
		}
	}
	AppearanceEditor->RememberFocus();
	if (ClothingEditor)
	{
		ClothingEditor->RememberFocus();
	}

	const bool bHasDraft = Model->HasCreationCatalog() && Model->HasCreationState();
	TArray<FAcPreWorldCreationChoiceRow> Rows = bHasDraft ? GatherCreationChoiceRows()
		: TArray<FAcPreWorldCreationChoiceRow>();
	// The page's note: the choices loading, or the summary's review note.
	const FText Note = !bHasDraft
		? NSLOCTEXT("MattekarPreWorld", "CreationChoicesLoading", "Character choices are loading...")
		: CreationPage == AC_PREWORLD_CREATION_PAGE_COUNT - 1 && !CreateStage
			? NSLOCTEXT("MattekarPreWorld", "CreationSummaryNote",
				"Check your choices, the preview, your name and the remaining credits, then create your character.")
			: FText::GetEmpty();
	CreationNoteText->SetText(Note);
	CreationNoteText->SetVisibility(Note.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	RefreshCreationPoints();

	// The Skills page is retail's sectioned list, not choice rows (#2155: AcPreWorldScreenSkills.cpp).
	if (bHasDraft && CreationPage == 2)
	{
		AppearanceEditor->ClearPanel();
		RebuildCreationSkills();
		return;
	}
	ClearCreationSkills();

	// The Appearance page's colour and shade rows each get their swatches under them when the art has their
	// colours (#2156); a row whose colours do not match the catalog keeps its stepper alone.
	TMap<int32, FAcPreWorldAppearancePicker> Pickers;
	if (CreationPage == 3)
	{
		for (const FAcPreWorldCreationChoiceRow& Row : Rows)
		{
			FAcPreWorldAppearancePicker Picker;
			if (GatherAppearancePicker(Row.Field, Picker))
			{
				Pickers.Add(static_cast<int32>(Row.Field), MoveTemp(Picker));
			}
		}
	}
	if (!bHasDraft)
	{
		CreationSettledArrows.Reset();
	}
	// While a heritage, gender or profession edit settles, every arrow holds the state it had at the last
	// settled echo, so scrolling through heritages does not flicker them (review 16); a click meanwhile is
	// kept by the draft and applied once the refit arrives.
	const bool bHoldArrows = Domain->IsCreationIdentityPending();
	for (FAcPreWorldCreationChoiceRow& Row : Rows)
	{
		// An arrow is on only where a step would change the draft: a bound or the credits turn it off. A proposal
		// in flight does not: the draft takes the next click.
		const int32 RowKey = AcAppearanceEditorRows::RowKey(Row.Field, Row.Index);
		const TPair<bool, bool>* Held = bHoldArrows ? CreationSettledArrows.Find(RowKey) : nullptr;
		// With its stops known, a shade's arrows step by stop (AdjustCreationField), off at either end.
		TPair<bool, bool> Arrows = Held ? *Held
			: AcAppearanceEditorRows::ClampToShadeStops(
				TPair<bool, bool>(Domain->CanStepCreation(Row.Field, Row.Index, -1),
					Domain->CanStepCreation(Row.Field, Row.Index, 1)),
				Pickers.Find(static_cast<int32>(Row.Field)));
		if (!Held && Row.Field == EAcPreWorldCreationField::Attribute)
		{
			// A raise past the credits left takes points from the others (#8332), so the credits never turn it off: only
			// the ceiling (every other attribute at 10, or 100) does.
			Arrows.Value = Domain->CanEditCreationNow() && Row.NumericValue < Row.NumericMaximum;
		}
		if (!bHoldArrows)
		{
			CreationSettledArrows.Add(RowKey, Arrows);
		}
		Row.bCanDecrease = Arrows.Key;
		Row.bCanIncrease = Arrows.Value;
	}
	const uint32 Heritage = Domain->GetPresentedCreation().heritage_key;
	if (ClothingEditor)
	{
		const TArray<FAcPreWorldCreationChoiceRow> Worn = Rows.FilterByPredicate(
			[](const FAcPreWorldCreationChoiceRow& Row) { return IsWornField(Row.Field); });
		Rows.RemoveAll([](const FAcPreWorldCreationChoiceRow& Row) { return IsWornField(Row.Field); });
		// Each editor paints only its own rows' swatches: both sit in this screen's tree, under the same names.
		const TMap<int32, FAcPreWorldAppearancePicker> WornPickers = Pickers.FilterByPredicate(
			[](const TPair<int32, FAcPreWorldAppearancePicker>& Entry)
			{ return IsWornField(static_cast<EAcPreWorldCreationField>(Entry.Key)); });
		for (const TPair<int32, FAcPreWorldAppearancePicker>& Entry : WornPickers)
		{
			Pickers.Remove(Entry.Key);
		}
		ClothingEditor->ShowRows(ShortenCreateRows(Worn, Heritage), WornPickers);
	}
	AppearanceEditor->ShowRows(CreateStage ? ShortenCreateRows(Rows, Heritage) : Rows, Pickers);
}

void UAcPreWorldScreen::RefreshCreationPoints()
{
	if (!CreationPointsRow || !CreationPointsLabel || !CreationPointsValue)
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	const bool bHasDraft = Model && Model->GetMode() == EAcPreWorldPresentationMode::Creating &&
		Model->HasCreationCatalog() && Model->HasCreationState();
	const bool bAttributes = CreationPage == 1;
	const bool bSkills = CreationPage == 2;
	if (!bHasDraft || (!bAttributes && !bSkills))
	{
		CreationPointsRow->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	// The presented draft's credits, so the number follows a drag or a typed value at once (the header's line too).
	const int32 Remaining = bAttributes ? Domain->GetPresentedRemainingAttributeCredits()
		: Domain->GetPresentedRemainingSkillCredits();
	CreationPointsLabel->SetText(CreateStage ? (bAttributes
		? NSLOCTEXT("MattekarPreWorld", "CreationAttributePointsLeft", "Attribute Points Left")
		: NSLOCTEXT("MattekarPreWorld", "CreationSkillCreditsLeft", "Skill Credits Left")) : bAttributes
		? NSLOCTEXT("MattekarPreWorld", "CreationAttributePointsRemaining", "Attribute Points Remaining")
		: NSLOCTEXT("MattekarPreWorld", "CreationSkillCreditsRemaining", "Skill Credits Remaining"));
	CreationPointsValue->SetText(FText::AsNumber(Remaining));
	// Points left to spend in horn, all spent in the positive tone, overspent (a draft past the credits) negative.
	// Over the scene, all spent is quiet: there is nothing left to do about it.
	AcTextStyle::RegisterTextColor(CreationPointsValue, Remaining > 0 ? AcTextStyle::EAcPaletteRole::Accent
		: Remaining < 0 ? AcTextStyle::EAcPaletteRole::Negative
		: CreateStage ? AcTextStyle::EAcPaletteRole::TextMuted : AcTextStyle::EAcPaletteRole::Positive);
	const FText Spoken = FText::Format(NSLOCTEXT("MattekarPreWorld", "CreationPointsSpoken", "{0}: {1}"),
		CreationPointsLabel->GetText(), CreationPointsValue->GetText());
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(CreationPointsValue, Spoken);
	CreationPointsRow->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
}

TArray<FAcPreWorldCreationChoiceRow> UAcPreWorldScreen::GatherCreationChoiceRows() const
{
	TArray<FAcPreWorldCreationChoiceRow> Rows;
	const UAcPreWorldModel* Model = Domain != nullptr ? Domain->GetModel() : nullptr;
	if (Model == nullptr)
	{
		return Rows;
	}
	const FAcPreWorldCreationCatalogState& Catalog = Model->GetCreationCatalog();
	// The presented draft: while a heritage, gender or profession edit settles, what depends on it keeps
	// its last values (its arrows are off) and changes in place when the client's refit arrives.
	const AcPreWorldCreationProposal& Echo = Domain->GetPresentedCreation();
	auto AddRow = [&Rows](const FString& Label, const FString& Value, EAcPreWorldCreationField Field, int32 Index)
	{
		Rows.Add(FAcPreWorldCreationChoiceRow{Label, Value, Field, Index});
	};
	auto AddOption = [&](const FString& Label, uint32 Kind, int32 Current, EAcPreWorldCreationField Field,
		uint32 Heritage, uint32 Gender)
	{
		AddRow(Label, AcAppearanceEditorRows::FindOptionLabel(Catalog, Kind, Current, Heritage, Gender), Field, 0);
	};
	// Pages follow the client's own taxonomy: heritage and gender here, profession with its dependent
	// attributes next, exactly as the retail pages group them.
	// Over the scene the heritages, professions and towns are lists (PresentCreateChoices).
	if (CreateStage && (CreationPage == 0 || CreationPage == 4))
	{
		return Rows;
	}
	if (CreationPage == 0)
	{
		AddOption(TEXT("Heritage"), AC_PREWORLD_CREATION_OPTION_HERITAGE, static_cast<int32>(Echo.heritage_key),
			EAcPreWorldCreationField::Heritage, Echo.heritage_key, 0u);
		AddOption(TEXT("Gender"), AC_PREWORLD_CREATION_OPTION_GENDER, static_cast<int32>(Echo.gender_key),
			EAcPreWorldCreationField::Gender, Echo.heritage_key, Echo.gender_key);
	}
	else if (CreationPage == 1)
	{
		if (!CreateStage)
		{
			AddOption(TEXT("Profession"), AC_PREWORLD_CREATION_OPTION_TEMPLATE, Echo.template_index,
				EAcPreWorldCreationField::Template, Echo.heritage_key, 0u);
		}
		static const TCHAR* AttributeNames[6] = {TEXT("Strength"), TEXT("Endurance"), TEXT("Coordination"),
			TEXT("Quickness"), TEXT("Focus"), TEXT("Self")};
		// Their ids in the Character window's catalog, which has Quickness before Coordination.
		static constexpr uint32 AttributeIds[6] = {1u, 2u, 4u, 3u, 5u, 6u};
		// #8259: each attribute is a slider over 10..100, as retail's, beside a number to type or hold an arrow on. #8332:
		// past the credits left a drag, a typed value and an arrow take the points from the other attributes, as retail's
		// sliders do, so each goes as far as the others can give down to 10 (DragCreationAttribute).
		for (int32 Index = 0; Index < 6; ++Index)
		{
			const int32 Value = static_cast<int32>(Echo.attributes[Index]);
			AddRow(AttributeNames[Index], FString::FromInt(Value), EAcPreWorldCreationField::Attribute, Index);
			FAcPreWorldCreationChoiceRow& Row = Rows.Last();
			Row.bNumeric = true;
			if (const FAcCharacterCatalogEntry* Definition = Domain->FindAttributeDefinition(AttributeIds[Index]))
			{
				Row.Help = Definition->Description;
			}
			Row.NumericValue = Value;
			Row.NumericMinimum = MinimumCreationAttribute;
			Row.NumericMaximum = FMath::Clamp(Domain->GetCreationAttributeCeiling(Index), Value,
				FMath::Max(Value, MaximumCreationAttribute));
			Row.SliderMinimum = MinimumCreationAttribute;
			Row.SliderMaximum = MaximumCreationAttribute;
		}
	}
	else if (CreationPage == 3)
	{
		// The appearance editor's rows (#2903): every appearance field the heritage has, in its order.
		Rows = AcAppearanceEditorRows::GatherRows(Catalog, Echo, GetCreationAppearance(),
			AcAppearanceEditorRows::AllFields);
	}
	else if (CreationPage == 4)
	{
		// The map carries the choice; the stepper stays for keyboard and controller users and for the
		// case where the retail map art is not installed.
		AddOption(TEXT("Starting town"), AC_PREWORLD_CREATION_OPTION_START_AREA, static_cast<int32>(Echo.start_area),
			EAcPreWorldCreationField::StartArea, 0u, 0u);
	}
	return Rows;
}

void UAcPreWorldScreen::HandleAppearanceStep(EAcPreWorldCreationField Field, int32 Index, int32 Direction)
{
	if (Field != EAcPreWorldCreationField::Attribute)
	{
		FrameCreationField(Field);
		AdjustCreationField(Field, Index, Direction);
		return;
	}
	// An attribute's arrow moves it a point, a typed value or a slider drag by its difference (#8259). Each is held to
	// 10..100; past the credits left it takes the points from the other attributes as retail's sliders do (#8332:
	// CharGenState::BalanceAttributes, round-robin), so it stops only once every other is at 10.
	if (Domain == nullptr || Index < 0 || Index >= 6)
	{
		return;
	}
	const int32 Current = static_cast<int32>(Domain->GetPresentedCreation().attributes[Index]);
	const int32 Target = FMath::Clamp(Current + Direction, MinimumCreationAttribute,
		FMath::Max(Current, MaximumCreationAttribute));
	// While a heritage, gender or profession edit settles, its refit decides the attributes (a profession sets them), so
	// no change is taken: the draft would keep it as a difference from a value about to move, not as the number asked.
	const bool bAccepted = Target != Current && !Domain->IsCreationIdentityPending() &&
		// The kit shows no locks, so it moves every other attribute: an Original View lock holds none here.
		Domain->DragCreationAttribute(Index, Target, false);
	if (AppearanceEditor && !bAccepted)
	{
		// Nothing moved (every other attribute at 10, a refit settling, or the draft refused the edit): show the value
		// again, and measure the next change from it, so a typed number or a drag that did not take goes back.
		AppearanceEditor->ShowNumber(Field, Index, Current);
	}
}

UAcUiStepper* UAcPreWorldScreen::FindFocusedCreationStepper(int32& OutDirection) const
{
	OutDirection = 0;
	UAcUiStepper* const Stepper = AppearanceEditor ? AppearanceEditor->FindFocusedStepper(OutDirection) : nullptr;
	return Stepper || !ClothingEditor ? Stepper : ClothingEditor->FindFocusedStepper(OutDirection);
}

void UAcPreWorldScreen::AdjustCreationField(
	EAcPreWorldCreationField Field,
	int32 Index, int32 Direction)
{
	if (Domain == nullptr || Domain->GetModel() == nullptr)
	{
		return;
	}
	// With its stops known, a shade's arrow steps by stop (#2156): the 0.05 step cannot reach every stop of a
	// 25-30 stop skin set. Without them it keeps the 0.05 step.
	FAcPreWorldAppearancePicker Picker;
	if (AcPreWorldCreationStep::IsShade(Field) && Direction != 0 && GatherAppearancePicker(Field, Picker) &&
		Picker.bShadeStops)
	{
		const int32 Next = Picker.Selected + (Direction < 0 ? -1 : 1);
		if (Next >= 0 && Next < Picker.Colors.Num())
		{
			Domain->ChooseCreationShade(Field, AcPreWorldCreationAppearance::StopShade(Next, Picker.Colors.Num()));
		}
		return;
	}
	// The step shows in the draft at once and goes to the client when the mailbox is free; the client's
	// echo still decides what it becomes (ADR 0020 optimistic draft).
	Domain->StepCreation(Field, Index, Direction);
}
