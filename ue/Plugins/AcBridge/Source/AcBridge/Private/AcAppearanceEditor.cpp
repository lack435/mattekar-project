// The appearance editor (#2903): pooled choice-stepper rows with their swatches and shade stops, built into a host's
// panel. Moved out of the pre-world screen (AcPreWorldScreenCreation.cpp, AcPreWorldScreenAppearance.cpp) so an
// in-world host reuses the creator's controls; the creator's behavior is unchanged.

#include "AcAppearanceEditor.h"

#include "AcAppearanceEditorRows.h"
#include "AcPadRow.h"
#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldCreationStep.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateColorBrush.h"
#include "Components/Border.h"
#include "Components/ButtonSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiChevron.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiRichTooltip.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "Rendering/SlateRenderer.h"
#include "Templates/UnrealTemplate.h"

/** A swatch's colour well height, in layout units (the ring around it is the kit's Swatch inset). */
static constexpr float AppearanceEditorSwatchHeight = 16.0f;
/** Its height in a compact editor, where the swatches are the row's only control, and the drawn arrows' beside them. */
static constexpr float AppearanceEditorCompactSwatchHeight = 24.0f;
/** More than this many are too narrow for the mouse on one line of a compact row. */
static constexpr int32 AppearanceEditorMostSwatchesInLine = 20;
static constexpr float AppearanceEditorChevronHeight = 25.0f;

/** The panel key of a row's picker (#2156): its row's key with a bit no row index reaches. */
static int32 AppearanceEditorPickerKey(EAcPreWorldCreationField Field)
{
	return AcAppearanceEditorRows::RowKey(Field, 0) | 0x8000;
}

/** A choice row's name stem: CreationHeritage, CreationAttribute2, CreationSkill14, CreationStartingTown. */
static FString AppearanceEditorRowName(EAcPreWorldCreationField Field, int32 Index)
{
	switch (Field)
	{
	case EAcPreWorldCreationField::Heritage: return TEXT("CreationHeritage");
	case EAcPreWorldCreationField::Gender: return TEXT("CreationGender");
	case EAcPreWorldCreationField::Template: return TEXT("CreationProfession");
	case EAcPreWorldCreationField::StartArea: return TEXT("CreationStartingTown");
	case EAcPreWorldCreationField::Eyes: return TEXT("CreationEyes");
	case EAcPreWorldCreationField::Nose: return TEXT("CreationNose");
	case EAcPreWorldCreationField::Mouth: return TEXT("CreationMouth");
	case EAcPreWorldCreationField::HairColor: return TEXT("CreationHairColor");
	case EAcPreWorldCreationField::EyeColor: return TEXT("CreationEyeColor");
	case EAcPreWorldCreationField::HairStyle: return TEXT("CreationHairStyle");
	case EAcPreWorldCreationField::HeadgearStyle: return TEXT("CreationHeadgearStyle");
	case EAcPreWorldCreationField::HeadgearColor: return TEXT("CreationHeadgearColor");
	case EAcPreWorldCreationField::ShirtStyle: return TEXT("CreationShirtStyle");
	case EAcPreWorldCreationField::ShirtColor: return TEXT("CreationShirtColor");
	case EAcPreWorldCreationField::TrousersStyle: return TEXT("CreationTrousersStyle");
	case EAcPreWorldCreationField::TrousersColor: return TEXT("CreationTrousersColor");
	case EAcPreWorldCreationField::FootwearStyle: return TEXT("CreationFootwearStyle");
	case EAcPreWorldCreationField::FootwearColor: return TEXT("CreationFootwearColor");
	case EAcPreWorldCreationField::SkinShade: return TEXT("CreationSkinShade");
	case EAcPreWorldCreationField::HairShade: return TEXT("CreationHairShade");
	case EAcPreWorldCreationField::HeadgearShade: return TEXT("CreationHeadgearShade");
	case EAcPreWorldCreationField::ShirtShade: return TEXT("CreationShirtShade");
	case EAcPreWorldCreationField::TrousersShade: return TEXT("CreationTrousersShade");
	case EAcPreWorldCreationField::FootwearShade: return TEXT("CreationFootwearShade");
	case EAcPreWorldCreationField::Attribute: return FString::Printf(TEXT("CreationAttribute%d"), Index);
	case EAcPreWorldCreationField::Skill: return FString::Printf(TEXT("CreationSkill%d"), Index);
	default: return FString::Printf(TEXT("CreationField%d_%d"), static_cast<int32>(Field), Index);
	}
}

/** The picker row's name stem for a field: CreationHairColor -> CreationHairColorSwatch<n>. */
static FString AppearanceEditorPickerStem(EAcPreWorldCreationField Field)
{
	switch (Field)
	{
	case EAcPreWorldCreationField::HairColor: return TEXT("CreationHairColor");
	case EAcPreWorldCreationField::EyeColor: return TEXT("CreationEyeColor");
	case EAcPreWorldCreationField::HeadgearColor: return TEXT("CreationHeadgearColor");
	case EAcPreWorldCreationField::ShirtColor: return TEXT("CreationShirtColor");
	case EAcPreWorldCreationField::TrousersColor: return TEXT("CreationTrousersColor");
	case EAcPreWorldCreationField::FootwearColor: return TEXT("CreationFootwearColor");
	case EAcPreWorldCreationField::SkinShade: return TEXT("CreationSkinShade");
	case EAcPreWorldCreationField::HairShade: return TEXT("CreationHairShade");
	case EAcPreWorldCreationField::HeadgearShade: return TEXT("CreationHeadgearShade");
	case EAcPreWorldCreationField::ShirtShade: return TEXT("CreationShirtShade");
	case EAcPreWorldCreationField::TrousersShade: return TEXT("CreationTrousersShade");
	case EAcPreWorldCreationField::FootwearShade: return TEXT("CreationFootwearShade");
	default: return FString::Printf(TEXT("CreationField%d"), static_cast<int32>(Field));
	}
}

/** A fill slot size with the given share. */
static FSlateChildSize AppearanceEditorFill(float Share)
{
	FSlateChildSize Size(ESlateSizeRule::Fill);
	Size.Value = Share;
	return Size;
}

void UAcAppearanceEditor::Initialize(UWidgetTree& InWidgetTree, UVerticalBox& InPanel, bool bInWindow)
{
	WidgetTree = &InWidgetTree;
	Panel = &InPanel;
	bWindowHost = bInWindow;
}

void UAcAppearanceEditor::ShowRows(const TArray<FAcPreWorldCreationChoiceRow>& Rows,
	const TMap<int32, FAcPreWorldAppearancePicker>& Pickers)
{
	if (!WidgetTree || !Panel)
	{
		return;
	}
	// A move not passed on yet was of the rows as they were: another page or heritage never takes it.
	HeldSlider.Reset();
	// The rows are pooled by field: re-added (in order) only when the row set changes, else rebound in place, so
	// a stepper clicked now keeps its place and its Slate.
	TArray<int32> Keys;
	for (const FAcPreWorldCreationChoiceRow& Row : Rows)
	{
		Keys.Add(AcAppearanceEditorRows::RowKey(Row.Field, Row.Index));
		if (!bCompact && Pickers.Contains(static_cast<int32>(Row.Field)))
		{
			Keys.Add(AppearanceEditorPickerKey(Row.Field));
		}
	}
	if (Keys != LaidOutKeys)
	{
		Panel->ClearChildren();
		for (const FAcPreWorldCreationChoiceRow& Row : Rows)
		{
			FindOrAddStepper(Row);
			const bool bPicker = !bCompact && Pickers.Contains(static_cast<int32>(Row.Field));
			const int32 Key = AcAppearanceEditorRows::RowKey(Row.Field, Row.Index);
			UWidget* const Whole = PadRows.FindRef(Key);
			if (UWidget* RowWidget = Whole ? Whole : StepperRows.FindRef(Key).Get())
			{
				Panel->AddChildToVerticalBox(RowWidget)->SetPadding(
					FMargin(0.0f, Row.bStartsGroup && &Row != &Rows[0] ? 14.0f : 3.0f, 0.0f, bPicker ? 1.0f : 3.0f));
			}
			if (bPicker)
			{
				Panel->AddChildToVerticalBox(FindOrAddPicker(Row.Field))->SetPadding(FMargin(0.0f, 1.0f, 0.0f, 4.0f));
			}
		}
		LaidOutKeys = Keys;
	}
	Panel->SetVisibility(Rows.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);

	UAcUiStepper* RestoreStepper = nullptr;
	for (const FAcPreWorldCreationChoiceRow& Row : Rows)
	{
		UAcUiStepper* Stepper = FindOrAddStepper(Row);
		if (UTextBlock* Label = StepperLabels.FindRef(AcAppearanceEditorRows::RowKey(Row.Field, Row.Index)))
		{
			Label->SetText(FText::FromString(Row.Label));
		}
		Stepper->SetValueName(FText::FromString(Row.Label.ToLower()));
		ShowHelp(Row);
		if (bCompact && !Row.bNumeric)
		{
			// Its swatches in the stepper's place, where it has them.
			const bool bPicker = Pickers.Contains(static_cast<int32>(Row.Field));
			UHorizontalBox* RowBox = Cast<UHorizontalBox>(StepperRows.FindRef(
				AcAppearanceEditorRows::RowKey(Row.Field, Row.Index)));
			// A picker may exist and stand in no row: every one given is painted, a row left out or not (#10192).
			if (UPanelWidget* Added = bPicker && RowBox ? FindOrAddPicker(Row.Field) : nullptr; Added && Added->GetParent() != RowBox)
			{
				UHorizontalBoxSlot* PickerSlot = RowBox->AddChildToHorizontalBox(Added);
				PickerSlot->SetSize(AppearanceEditorFill(1.0f));
				PickerSlot->SetVerticalAlignment(VAlign_Center);
			}
			Stepper->SetVisibility(bPicker ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
			if (UPanelWidget* Picker = PickerRows.FindRef(static_cast<int32>(Row.Field)))
			{
				Picker->SetVisibility(bPicker ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
			}
		}
		if (Row.bNumeric)
		{
			// The range is what the arrows may reach: an arrow that has nowhere to go holds its end at the value.
			const int32 Lowest = Row.bCanDecrease ? FMath::Min(Row.NumericMinimum, Row.NumericValue) : Row.NumericValue;
			const int32 Highest = Row.bCanIncrease ? FMath::Max(Row.NumericMaximum, Row.NumericValue) : Row.NumericValue;
			Stepper->SetRange(Lowest, Highest);
			// Every row's field keeps room for the slider's whole span, so the fields, and the slider tracks beside
			// them, are one width down the column whatever each row's credits allow (#8332).
			Stepper->SetWidestValue(FMath::Max(Row.SliderMaximum, Row.NumericMaximum));
			Stepper->SetValue(Row.NumericValue);
			const int32 Key = AcAppearanceEditorRows::RowKey(Row.Field, Row.Index);
			if (UAcUiSlider* Slider = Sliders.FindRef(Key))
			{
				// The slider spans the whole range; a drag past what the credits allow comes back to where they stop.
				TGuardValue<bool> Setting(bSettingSliders, true);
				Slider->SetMinValue(static_cast<float>(Row.SliderMinimum));
				Slider->SetMaxValue(static_cast<float>(FMath::Max(Row.SliderMaximum, Row.SliderMinimum + 1)));
				Slider->SetValue(static_cast<float>(Row.NumericValue));
				Slider->SetIsEnabled(Row.bCanDecrease || Row.bCanIncrease);
			}
			ShownNumbers.Add(Key, Row.NumericValue);
		}
		else
		{
			Stepper->SetChoiceText(FText::FromString(Row.Value));
			// Each arrow on its own (never the whole stepper: the traversal reads each arrow's own enabled state).
			Stepper->SetStepsAvailable(Row.bCanDecrease, Row.bCanIncrease);
		}
		if (bHasPendingFocus && Row.Field == PendingFocusField && Row.Index == PendingFocusIndex)
		{
			RestoreStepper = Stepper;
		}
	}
	UAcPadRow* const RestoreRow = RestoreStepper && PendingFocusDirection == 0 ? FindPadRow(*RestoreStepper) : nullptr;
	if (RestoreRow)
	{
		if (!RestoreRow->HasKeyboardFocus())
		{
			FocusRequested.ExecuteIfBound(*RestoreRow);
		}
		bHasPendingFocus = false;
	}
	else if (RestoreStepper)
	{
		// The same arrow, or its sibling once it stops at a bound; while both are off (an operation
		// pending) the memory waits for the next rebind.
		UAcUiButton* Same = PendingFocusDirection < 0 ? RestoreStepper->GetDecreaseButton()
			: RestoreStepper->GetIncreaseButton();
		UAcUiButton* Sibling = PendingFocusDirection < 0 ? RestoreStepper->GetIncreaseButton()
			: RestoreStepper->GetDecreaseButton();
		UAcUiButton* Target = Same && Same->GetIsEnabled() ? Same
			: Sibling && Sibling->GetIsEnabled() ? Sibling : nullptr;
		if (Target)
		{
			if (!Target->HasKeyboardFocus())
			{
				FocusRequested.ExecuteIfBound(*Target);
			}
			PendingFocusDirection = Target == RestoreStepper->GetDecreaseButton() ? -1 : 1;
			bHasPendingFocus = false;
		}
	}
	ShownPickers = Pickers;
	PaintPickers(Pickers);

	// Track the widest choice label and choice value (including the widest shade stop text, e.g. "Shade 25 of 25")
	// so large text scales widen the stepper share instead of crushing the value between arrows.
	WidestChoiceLabel.Reset();
	WidestChoiceValue.Reset();
	for (const FAcPreWorldCreationChoiceRow& Row : Rows)
	{
		if (Row.bNumeric)
		{
			continue;
		}
		if (Row.Label.Len() > WidestChoiceLabel.Len())
		{
			WidestChoiceLabel = Row.Label;
		}
		if (Row.Value.Len() > WidestChoiceValue.Len())
		{
			WidestChoiceValue = Row.Value;
		}
		if (const FAcPreWorldAppearancePicker* Picker = Pickers.Find(static_cast<int32>(Row.Field));
			Picker && Picker->bShadeStops && Picker->Colors.Num() > 0)
		{
			const FString WidestShade = FString::Printf(TEXT("Shade %d of %d"),
				Picker->Colors.Num(), Picker->Colors.Num());
			if (WidestShade.Len() > WidestChoiceValue.Len())
			{
				WidestChoiceValue = WidestShade;
			}
		}
	}
	RefreshChoiceRowSizing();
}

void UAcAppearanceEditor::RefreshChoiceRowSizing()
{
	if (bCompact)
	{
		if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer())
		{
			return;
		}
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		// Short labels keep a common column, so two editors side by side read as one.
		float Widest = 84.0f * AcUiPresentation::GetTextScale();
		for (const int32 Key : LaidOutKeys)
		{
			if (const UTextBlock* Label = StepperLabels.FindRef(Key))
			{
				Widest = FMath::Max(Widest, static_cast<float>(Measure->Measure(Label->GetText(), Label->GetFont()).X));
			}
		}
		for (const int32 Key : LaidOutKeys)
		{
			if (UTextBlock* Label = StepperLabels.FindRef(Key))
			{
				Label->SetMinDesiredWidth(FMath::CeilToFloat(Widest));
				CastChecked<UHorizontalBoxSlot>(Label->Slot)->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
			}
		}
		return;
	}
	float StepperShare = 0.58f;
	if (!WidestChoiceValue.IsEmpty() && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
	{
		const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body,
			bWindowHost ? AcTextStyle::EAcTextSurface::Hud : AcTextStyle::EAcTextSurface::Shell);
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const float ValueWidth = static_cast<float>(Measure->Measure(WidestChoiceValue, Font).X);
		const float LabelWidth = WidestChoiceLabel.IsEmpty()
			? 0.0f : static_cast<float>(Measure->Measure(WidestChoiceLabel, Font).X);
		// Two compact step buttons (~30 each) + two gaps (StepperGap = 4 each) + 4 breathing room.
		const float NeededStepper = ValueWidth + 2.0f * (30.0f + AcUiKitMetrics::StepperGap) + 4.0f;
		const float NeededLabel = LabelWidth + 8.0f;
		// Keep the default 0.42/0.58 split whenever the widest value comfortably fits (Mattekar/Classic 1.0/1.0);
		// widen the stepper share up to 0.70 when large text scales need more room for shade/style values.
		if (NeededStepper > 195.0f && NeededStepper + NeededLabel > 1.0f)
		{
			const float Ratio = NeededStepper / (NeededStepper + NeededLabel);
			StepperShare = FMath::Clamp(FMath::Max(0.58f, Ratio + 0.04f), 0.58f, 0.70f);
		}
	}
	const float LabelShare = 1.0f - StepperShare;
	for (const TPair<int32, TObjectPtr<UAcUiStepper>>& Entry : Steppers)
	{
		UAcUiStepper* Stepper = Entry.Value;
		if (!Stepper || Stepper->GetMode() != EAcUiStepperMode::Choice)
		{
			continue;
		}
		if (UHorizontalBoxSlot* StepperSlot = Cast<UHorizontalBoxSlot>(Stepper->Slot))
		{
			StepperSlot->SetSize(AppearanceEditorFill(StepperShare));
		}
		if (UTextBlock* Label = StepperLabels.FindRef(Entry.Key))
		{
			if (UHorizontalBoxSlot* LabelSlot = Cast<UHorizontalBoxSlot>(Label->Slot))
			{
				LabelSlot->SetSize(AppearanceEditorFill(LabelShare));
			}
		}
	}
}

void UAcAppearanceEditor::ShowAppearance(const FAcPreWorldCreationCatalogState& Catalog,
	const AcPreWorldCreationProposal& Proposal, const FAcPreWorldArtAppearance* Appearance,
	TConstArrayView<EAcPreWorldCreationField> Fields,
	TFunctionRef<bool(EAcPreWorldCreationField Field, int32 Direction)> CanStep)
{
	TArray<FAcPreWorldCreationChoiceRow> Rows = AcAppearanceEditorRows::GatherRows(Catalog, Proposal, Appearance, Fields);
	TMap<int32, FAcPreWorldAppearancePicker> Pickers;
	for (FAcPreWorldCreationChoiceRow& Row : Rows)
	{
		FAcPreWorldAppearancePicker Picker;
		if (AcAppearanceEditorRows::GatherPicker(Catalog, Proposal, Appearance, Row.Field, Picker))
		{
			Pickers.Add(static_cast<int32>(Row.Field), MoveTemp(Picker));
		}
		const TPair<bool, bool> Arrows = AcAppearanceEditorRows::ClampToShadeStops(
			TPair<bool, bool>(CanStep(Row.Field, -1), CanStep(Row.Field, 1)), Pickers.Find(static_cast<int32>(Row.Field)));
		Row.bCanDecrease = Arrows.Key;
		Row.bCanIncrease = Arrows.Value;
	}
	ShowRows(Rows, Pickers);
}

void UAcAppearanceEditor::ClearPanel()
{
	HeldSlider.Reset();
	if (Panel && !LaidOutKeys.IsEmpty())
	{
		Panel->ClearChildren();
	}
	LaidOutKeys.Reset();
	ShownPickers.Reset();
}

void UAcAppearanceEditor::RememberFocus()
{
	int32 FocusedDirection = 0;
	if (const UAcUiStepper* Focused = FindFocusedStepper(FocusedDirection))
	{
		bHasPendingFocus = true;
		PendingFocusField = static_cast<EAcPreWorldCreationField>(Focused->GetPayload().Id);
		PendingFocusIndex = Focused->GetPayload().Aux;
		PendingFocusDirection = FocusedDirection;
	}
}

void UAcAppearanceEditor::ForgetFocus()
{
	bHasPendingFocus = false;
}

void UAcAppearanceEditor::ShowHelp(const FAcPreWorldCreationChoiceRow& Row)
{
	const int32 Key = AcAppearanceEditorRows::RowKey(Row.Field, Row.Index);
	UWidget* const RowWidget = StepperRows.FindRef(Key);
	if (!RowWidget || RowHelp.FindRef(Key) == Row.Help)
	{
		return;
	}
	RowHelp.Add(Key, Row.Help);
	if (Row.Help.IsEmpty())
	{
		UAcTooltipWidget::Apply(RowWidget, FText::GetEmpty());
		return;
	}
	// The whole row takes the pointer: its name does not by itself.
	RowWidget->SetVisibility(ESlateVisibility::Visible);
	UAcTooltipWidget::ApplyRichBeside(RowWidget, FAcUiRichTooltipProvider::CreateLambda(
		[Title = Row.Label, Help = Row.Help]()
		{
			FAcUiRichTooltipContent Content;
			Content.AddTitle(FText::FromString(Title));
			Content.AddNote(FText::FromString(Help));
			return Content;
		}));
}

UWidget* UAcAppearanceEditor::FindFocusedHelp() const
{
	int32 Direction = 0;
	const UAcUiStepper* const Stepper = FindFocusedStepper(Direction);
	const int32* const Key = Steppers.FindKey(const_cast<UAcUiStepper*>(Stepper));
	if (!Stepper || !Key || RowHelp.FindRef(*Key).IsEmpty())
	{
		return nullptr;
	}
	const UWidget* const Control = Direction < 0 ? static_cast<const UWidget*>(Stepper->GetDecreaseButton())
		: Direction > 0 ? Stepper->GetIncreaseButton() : static_cast<const UWidget*>(PadRows.FindRef(*Key).Get());
	const TSharedPtr<SWidget> Focused = Control ? Control->GetCachedWidget() : nullptr;
	const TOptional<EFocusCause> Cause = Focused ? Focused->HasAnyUserFocus() : TOptional<EFocusCause>();
	return Cause && *Cause != EFocusCause::Mouse ? StepperRows.FindRef(*Key).Get() : nullptr;
}

UAcUiStepper* UAcAppearanceEditor::FindFocusedStepper(int32& OutDirection) const
{
	OutDirection = 0;
	for (const TPair<int32, TObjectPtr<UAcUiStepper>>& Entry : Steppers)
	{
		UAcUiStepper* Stepper = Entry.Value;
		if (!IsValid(Stepper) || !LaidOutKeys.Contains(Entry.Key))
		{
			continue;
		}
		if (const UAcUiButton* Decrease = Stepper->GetDecreaseButton(); Decrease && Decrease->HasKeyboardFocus())
		{
			OutDirection = -1;
			return Stepper;
		}
		if (const UAcUiButton* Increase = Stepper->GetIncreaseButton(); Increase && Increase->HasKeyboardFocus())
		{
			OutDirection = 1;
			return Stepper;
		}
		if (const UAcPadRow* const Row = PadRows.FindRef(Entry.Key); Row && Row->HasKeyboardFocus())
		{
			return Stepper;
		}
	}
	return nullptr;
}

TArray<UAcPadRow*> UAcAppearanceEditor::GetShownPadRows() const
{
	TArray<UAcPadRow*> Shown;
	for (const int32 Key : LaidOutKeys)
	{
		if (UAcPadRow* const Row = PadRows.FindRef(Key))
		{
			Shown.Add(Row);
		}
	}
	return Shown;
}

UAcPadRow* UAcAppearanceEditor::FindFocusedPadRow() const
{
	const TArray<UAcPadRow*> Shown = GetShownPadRows();
	UAcPadRow* const* const Row = Shown.FindByPredicate([](const UAcPadRow* Each) { return Each->HasKeyboardFocus(); });
	return Row ? *Row : nullptr;
}

UAcPadRow* UAcAppearanceEditor::FindPadRow(const UWidget& Control) const
{
	const UWidget* Up = &Control;
	while (Up && !Up->IsA<UAcPadRow>())
	{
		// An arrow is its stepper's, which is no panel.
		const UWidget* const Parent = Up->GetParent();
		Up = Parent ? Parent : Up->GetTypedOuter<UAcUiStepper>();
	}
	const TArray<UAcPadRow*> Shown = GetShownPadRows();
	UAcPadRow* const* const Mine = Shown.FindByPredicate([Up](const UAcPadRow* Each) { return Each == Up; });
	return Mine ? *Mine : nullptr;
}

UWidget* UAcAppearanceEditor::FindPadRowControl(const UAcPadRow& Row) const
{
	for (const int32 Key : LaidOutKeys)
	{
		const UAcUiStepper* const Stepper = PadRows.FindRef(Key) == &Row ? Steppers.FindRef(Key) : nullptr;
		if (!Stepper)
		{
			continue;
		}
		const int32 Field = static_cast<int32>(Stepper->GetPayload().Id);
		if (const FAcPreWorldAppearancePicker* const Picker = ShownPickers.Find(Field))
		{
			const UPanelWidget* const Swatches = PickerRows.FindRef(Field);
			return Swatches ? Swatches->GetChildAt(FMath::Max(Picker->Selected, 0)) : nullptr;
		}
		return Stepper->GetIncreaseButton()->GetIsEnabled() ? Stepper->GetIncreaseButton() : Stepper->GetDecreaseButton();
	}
	return nullptr;
}

bool UAcAppearanceEditor::StepFocusedSwatches(int32 Direction)
{
	const UAcPadRow* const Row = FindFocusedPadRow();
	const UWidget* const Chosen = Row ? FindPadRowControl(*Row) : nullptr;
	if (!Chosen || !FindChosenSwatch(*Chosen))
	{
		return false;
	}
	if (UAcUiButton* const Beside = FindSwatchBeside(*Chosen, Direction))
	{
		PickSwatch(*Beside);
	}
	return true;
}

void UAcAppearanceEditor::ShowNumber(EAcPreWorldCreationField Field, int32 Index, int32 Value)
{
	const int32 Key = AcAppearanceEditorRows::RowKey(Field, Index);
	if (UAcUiStepper* Stepper = Steppers.FindRef(Key))
	{
		Stepper->SetValue(Value);
	}
	if (UAcUiSlider* Slider = Sliders.FindRef(Key))
	{
		TGuardValue<bool> Setting(bSettingSliders, true);
		Slider->SetValue(static_cast<float>(Value));
	}
	ShownNumbers.Add(Key, Value);
}

TArray<UAcUiStepper*> UAcAppearanceEditor::GetShownSteppers() const
{
	TArray<UAcUiStepper*> Shown;
	for (const int32 Key : LaidOutKeys)
	{
		if (UAcUiStepper* Stepper = Steppers.FindRef(Key))
		{
			Shown.Add(Stepper);
		}
	}
	return Shown;
}

TArray<UAcUiButton*> UAcAppearanceEditor::GetShownSwatches() const
{
	TArray<UAcUiButton*> Shown;
	for (const int32 Key : LaidOutKeys)
	{
		const UAcUiStepper* Stepper = bCompact ? Steppers.FindRef(Key) : nullptr;
		const int32 Field = Stepper ? static_cast<int32>(Stepper->GetPayload().Id) : INDEX_NONE;
		const FAcPreWorldAppearancePicker* Picker = ShownPickers.Find(Field);
		const UPanelWidget* Row = PickerRows.FindRef(Field);
		for (int32 Index = 0; Picker && Row && Index < Picker->Colors.Num(); ++Index)
		{
			Shown.Add(CastChecked<UAcUiButton>(Row->GetChildAt(Index)));
		}
	}
	return Shown;
}

UAcUiButton* UAcAppearanceEditor::FindChosenSwatch(const UWidget& Swatch) const
{
	for (const TPair<int32, FAcPreWorldAppearancePicker>& Entry : ShownPickers)
	{
		const UPanelWidget* Row = PickerRows.FindRef(Entry.Key);
		if (bCompact && Row && Row == Swatch.GetParent())
		{
			return Cast<UAcUiButton>(Row->GetChildAt(FMath::Max(Entry.Value.Selected, 0)));
		}
	}
	return nullptr;
}

UAcUiButton* UAcAppearanceEditor::FindSwatchBeside(const UWidget& Swatch, int32 Direction) const
{
	const TArray<UAcUiButton*> Shown = GetShownSwatches();
	const int32 Index = Shown.IndexOfByPredicate([&Swatch](const UAcUiButton* Each) { return Each == &Swatch; });
	const int32 Beside = Index + Direction;
	return Index != INDEX_NONE && Shown.IsValidIndex(Beside) && Shown[Beside]->GetParent() == Swatch.GetParent()
		? Shown[Beside] : nullptr;
}

void UAcAppearanceEditor::PickSwatch(UAcUiButton& Swatch)
{
	HandleSwatchClicked(Swatch, Swatch.GetPayload());
}

UAcUiStepper* UAcAppearanceEditor::FindOrAddStepper(const FAcPreWorldCreationChoiceRow& Row)
{
	const int32 Key = AcAppearanceEditorRows::RowKey(Row.Field, Row.Index);
	if (UAcUiStepper* Existing = Steppers.FindRef(Key))
	{
		return Existing;
	}
	// [Label .42][< choice >  .58], both in body text at the shell's size (the HUD's in a window).
	const FString Stem = AppearanceEditorRowName(Row.Field, Row.Index);
	UHorizontalBox* RowBox = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		FName(Stem + TEXT("Row")));
	UTextBlock* Label = AcTextStyle::MakeText(WidgetTree, FName(Stem + TEXT("Label")), FText::FromString(Row.Label),
		AcTextStyle::EAcTextRole::Body, bWindowHost ? AcTextStyle::EAcTextSurface::Hud : AcTextStyle::EAcTextSurface::Shell);
	Label->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	UAcUiStepper* Stepper = WidgetTree->ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(), FName(Stem));
	// A number (an attribute) is typed or held (#8259: a point a click was 200 clicks a character); a choice steps.
	Stepper->SetMode(Row.bNumeric ? EAcUiStepperMode::Numeric : EAcUiStepperMode::Choice);
	Stepper->SetRepeatOnHold(Row.bNumeric);
	// ADR 0046 section 6: only the shell's controls take the keyboard; a window's stay mouse-only.
	Stepper->SetShellFocusable(!bWindowHost);
	FAcUiPayload Payload;
	Payload.Key = TEXT("Creation");
	Payload.Id = static_cast<int64>(Row.Field);
	Payload.Aux = Row.Index;
	Stepper->SetPayload(Payload);
	if (bCompact && !Row.bNumeric)
	{
		Stepper->BuildControls();
		Stepper->SetShrinksChoice();
		for (UAcUiButton* Arrow : {Stepper->GetDecreaseButton(), Stepper->GetIncreaseButton()})
		{
			UAcUiChevron* Chevron = WidgetTree->ConstructWidget<UAcUiChevron>(UAcUiChevron::StaticClass(),
				FName(Stem + Arrow->GetName() + TEXT("Chevron")));
			Chevron->Configure(Arrow == Stepper->GetIncreaseButton(), AppearanceEditorChevronHeight);
			Arrow->SetRole(EAcUiButtonRole::Icon);
			Arrow->SetSkinFamily(NAME_None, false);
			Arrow->SetContent(Chevron);
		}
	}
	Stepper->OnStepperStepRequested().AddUObject(this, &UAcAppearanceEditor::HandleStep);
	Stepper->OnStepperValueChanged().AddUObject(this, &UAcAppearanceEditor::HandleNumberChanged);
	UHorizontalBoxSlot* LabelSlot = RowBox->AddChildToHorizontalBox(Label);
	LabelSlot->SetSize(AppearanceEditorFill(0.42f));
	LabelSlot->SetVerticalAlignment(VAlign_Center);
	LabelSlot->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	if (Row.bNumeric)
	{
		// [Label .42][slider .58][- value +]: the slider drags the number as retail's attribute sliders do, the
		// stepper beside it types or steps it (and is the keyboard's way: the slider is mouse-only, as a swatch is).
		UAcUiSlider* Slider = WidgetTree->ConstructWidget<UAcUiSlider>(UAcUiSlider::StaticClass(),
			FName(Stem + TEXT("Slider")));
		Slider->SetStepSize(1.0f);
		// A mouse sends bursts of moves: only one that crosses a whole point should ask for a change.
		Slider->MouseUsesStep = true;
		Slider->OnValueChanged.AddUniqueDynamic(this, &UAcAppearanceEditor::HandleSliderChanged);
		UHorizontalBoxSlot* SliderSlot = RowBox->AddChildToHorizontalBox(Slider);
		SliderSlot->SetSize(AppearanceEditorFill(0.58f));
		SliderSlot->SetVerticalAlignment(VAlign_Center);
		SliderSlot->SetPadding(FMargin(4.0f, 0.0f, 10.0f, 0.0f));
		Sliders.Add(Key, Slider);
		UHorizontalBoxSlot* StepperSlot = RowBox->AddChildToHorizontalBox(Stepper);
		StepperSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
		StepperSlot->SetVerticalAlignment(VAlign_Center);
	}
	else
	{
		UHorizontalBoxSlot* StepperSlot = RowBox->AddChildToHorizontalBox(Stepper);
		StepperSlot->SetSize(AppearanceEditorFill(0.58f));
		StepperSlot->SetVerticalAlignment(VAlign_Center);
	}
	if (bCompact && !bWindowHost)
	{
		UAcPadRow* const Whole = WidgetTree->ConstructWidget<UAcPadRow>(UAcPadRow::StaticClass(), FName(Stem + TEXT("PadRow")));
		Whole->SetContent(RowBox);
		PadRows.Add(Key, Whole);
	}
	Steppers.Add(Key, Stepper);
	StepperRows.Add(Key, RowBox);
	StepperLabels.Add(Key, Label);
	return Stepper;
}

UPanelWidget* UAcAppearanceEditor::FindOrAddPicker(EAcPreWorldCreationField Field)
{
	const int32 Key = static_cast<int32>(Field);
	if (UPanelWidget* Existing = PickerRows.FindRef(Key))
	{
		return Existing;
	}
	const FString Name = AppearanceEditorPickerStem(Field) + (AcPreWorldCreationStep::IsShade(Field)
		? TEXT("Stops") : TEXT("Swatches"));
	UPanelWidget* Picker = nullptr;
	if (bCompact)
	{
		// Many of them take a second line.
		Picker = WidgetTree->ConstructWidget<UUniformGridPanel>(UUniformGridPanel::StaticClass(), FName(Name));
	}
	else
	{
		Picker = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Name));
	}
	PickerRows.Add(Key, Picker);
	return Picker;
}

void UAcAppearanceEditor::PaintPickers(const TMap<int32, FAcPreWorldAppearancePicker>& Pickers)
{
	for (const TPair<int32, FAcPreWorldAppearancePicker>& Entry : Pickers)
	{
		const EAcPreWorldCreationField Field = static_cast<EAcPreWorldCreationField>(Entry.Key);
		const FAcPreWorldAppearancePicker& Picker = Entry.Value;
		UPanelWidget* Row = FindOrAddPicker(Field);
		const FString Stem = AppearanceEditorPickerStem(Field) + (Picker.bShadeStops ? TEXT("Stop") : TEXT("Swatch"));
		// Pooled: a swatch is only ever added at the end and collapsed when not needed, so a click on one never
		// rebuilds the row under the pointer (#1928).
		while (Row->GetChildrenCount() < Picker.Colors.Num())
		{
			const int32 Index = Row->GetChildrenCount();
			UAcUiButton* Swatch = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(),
				FName(FString::Printf(TEXT("%s%d"), *Stem, Index)));
			Swatch->SetShellFocusable(bCompact);
			Swatch->SetRole(EAcUiButtonRole::Swatch);
			// Labelled before it is built (a glyph role needs one); the bind below says which it is.
			Swatch->SetAccessibleLabel(Picker.bShadeStops
				? NSLOCTEXT("MattekarPreWorld", "CreationShadeStopName", "Shade")
				: NSLOCTEXT("MattekarPreWorld", "CreationSwatchName", "Color"));
			USizeBox* Well = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
				FName(FString::Printf(TEXT("%s%dWell"), *Stem, Index)));
			Well->SetHeightOverride(bCompact ? AppearanceEditorCompactSwatchHeight : AppearanceEditorSwatchHeight);
			Well->SetVisibility(ESlateVisibility::HitTestInvisible);
			UBorder* Fill = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(),
				FName(FString::Printf(TEXT("%s%dColor"), *Stem, Index)));
			Fill->SetBrush(FSlateColorBrush(FLinearColor::White));
			Fill->SetVisibility(ESlateVisibility::HitTestInvisible);
			Well->SetContent(Fill);
			// The colour fills the button inside its ring (a button centres its content by default).
			if (UButtonSlot* WellSlot = Cast<UButtonSlot>(Swatch->SetContent(Well)))
			{
				WellSlot->SetHorizontalAlignment(HAlign_Fill);
				WellSlot->SetVerticalAlignment(VAlign_Fill);
				WellSlot->SetPadding(FMargin(0.0f));
			}
			Swatch->OnPayloadClicked().AddUObject(this, &UAcAppearanceEditor::HandleSwatchClicked);
			UPanelSlot* SwatchSlot = Row->AddChild(Swatch);
			if (UHorizontalBoxSlot* InLine = Cast<UHorizontalBoxSlot>(SwatchSlot))
			{
				InLine->SetSize(AppearanceEditorFill(1.0f));
				InLine->SetPadding(FMargin(Picker.bShadeStops ? 0.0f : 1.0f, 0.0f));
			}
			else if (UUniformGridSlot* InGrid = Cast<UUniformGridSlot>(SwatchSlot))
			{
				InGrid->SetHorizontalAlignment(HAlign_Fill);
				InGrid->SetVerticalAlignment(VAlign_Fill);
			}
		}
		const int32 Count = Picker.Colors.Num();
		const int32 Columns = Count > AppearanceEditorMostSwatchesInLine ? FMath::DivideAndRoundUp(Count, 2) : FMath::Max(Count, 1);
		if (UUniformGridPanel* Grid = Cast<UUniformGridPanel>(Row))
		{
			Grid->SetSlotPadding(FMargin(Picker.bShadeStops ? 0.0f : 1.0f, Columns < Count ? 1.0f : 0.0f));
		}
		for (int32 Index = 0; Index < Row->GetChildrenCount(); ++Index)
		{
			UAcUiButton* Swatch = Cast<UAcUiButton>(Row->GetChildAt(Index));
			if (!Swatch)
			{
				continue;
			}
			if (Index >= Count)
			{
				Swatch->SetVisibility(ESlateVisibility::Collapsed);
				continue;
			}
			Swatch->SetVisibility(ESlateVisibility::Visible);
			if (UUniformGridSlot* InGrid = Cast<UUniformGridSlot>(Swatch->Slot))
			{
				InGrid->SetRow(Index / Columns);
				InGrid->SetColumn(Index % Columns);
			}
			FAcUiPayload Payload;
			Payload.Key = Picker.bShadeStops ? TEXT("CreationShadeStop") : TEXT("CreationSwatch");
			Payload.Id = static_cast<int64>(Field);
			Payload.Aux = Picker.Values[Index];
			Swatch->SetPayload(Payload);
			Swatch->SetToggled(Index == Picker.Selected);
			const FText Position = FText::Format(
				NSLOCTEXT("MattekarPreWorld", "CreationSwatchPosition", "{0} of {1}"),
				FText::AsNumber(Index + 1), FText::AsNumber(Count));
			Swatch->SetAccessibleLabel(Picker.bShadeStops
				? FText::Format(NSLOCTEXT("MattekarPreWorld", "CreationShadeStopLabel", "Shade {0}"), Position)
				: FText::Format(NSLOCTEXT("MattekarPreWorld", "CreationSwatchLabel", "Color {0}"), Position));
			// The stop is the palette the client picks there; a choice's swatch is its colour at the current shade.
			if (USizeBox* Well = Cast<USizeBox>(Swatch->GetContent()))
			{
				if (UBorder* Fill = Cast<UBorder>(Well->GetContent()))
				{
					Fill->SetBrushColor(FLinearColor(Picker.Colors[Index]));
				}
			}
		}
	}
}

void UAcAppearanceEditor::HandleStep(UAcUiStepper& Stepper, int32 Direction)
{
	const FAcUiPayload& Payload = Stepper.GetPayload();
	StepRequested.ExecuteIfBound(static_cast<EAcPreWorldCreationField>(Payload.Id), Payload.Aux, Direction);
}

void UAcAppearanceEditor::HandleNumberChanged(UAcUiStepper& Stepper, int32 Value)
{
	const FAcUiPayload& Payload = Stepper.GetPayload();
	RequestNumber(static_cast<EAcPreWorldCreationField>(Payload.Id), static_cast<int32>(Payload.Aux), Value);
}

void UAcAppearanceEditor::HandleSliderChanged(float Value)
{
	if (bSettingSliders)
	{
		return;
	}
	HeldSlider.Reset();
	const int32 Wanted = FMath::RoundToInt(Value);
	for (const TPair<int32, TObjectPtr<UAcUiSlider>>& Entry : Sliders)
	{
		const int32* Shown = ShownNumbers.Find(Entry.Key);
		const UAcUiStepper* Stepper = Steppers.FindRef(Entry.Key);
		if (Entry.Value && Stepper && Shown && FMath::RoundToInt(Entry.Value->GetValue()) == Wanted && Wanted != *Shown)
		{
			HeldSlider = Entry.Key;
			HeldSliderValue = Wanted;
			return;
		}
	}
}

void UAcAppearanceEditor::ApplyHeldSlider()
{
	const UAcUiStepper* Stepper = HeldSlider ? Steppers.FindRef(*HeldSlider) : nullptr;
	HeldSlider.Reset();
	if (Stepper)
	{
		const FAcUiPayload& Payload = Stepper->GetPayload();
		RequestNumber(static_cast<EAcPreWorldCreationField>(Payload.Id), static_cast<int32>(Payload.Aux), HeldSliderValue);
	}
}

void UAcAppearanceEditor::RequestNumber(EAcPreWorldCreationField Field, int32 Index, int32 Value)
{
	const int32 Key = AcAppearanceEditorRows::RowKey(Field, Index);
	const int32* Shown = ShownNumbers.Find(Key);
	if (!Shown || Value == *Shown)
	{
		return;
	}
	const int32 Delta = Value - *Shown;
	// Measured from what this change asked for: a held arrow's next step goes on from here, not from the echo.
	ShownNumbers.Add(Key, Value);
	StepRequested.ExecuteIfBound(Field, Index, Delta);
}

void UAcAppearanceEditor::HandleSwatchClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	const EAcPreWorldCreationField Field = static_cast<EAcPreWorldCreationField>(Payload.Id);
	if (Payload.Key == TEXT("CreationShadeStop"))
	{
		// The stop's centre, so the client picks exactly that palette (AcPreWorldCreationAppearance::StopShade).
		const FAcPreWorldAppearancePicker* Picker = ShownPickers.Find(static_cast<int32>(Field));
		if (Picker && Picker->bShadeStops)
		{
			ShadeRequested.ExecuteIfBound(Field,
				AcPreWorldCreationAppearance::StopShade(static_cast<int32>(Payload.Aux), Picker->Colors.Num()));
		}
		return;
	}
	// The host shows the colour at once and sends it; the swatch already chosen sends nothing.
	ChooseRequested.ExecuteIfBound(Field, static_cast<int32>(Payload.Aux));
}
