// The appearance editor (#2903): pooled choice-stepper rows with their swatches and shade stops, built into a host's
// panel. Moved out of the pre-world screen (AcPreWorldScreenCreation.cpp, AcPreWorldScreenAppearance.cpp) so an
// in-world host reuses the creator's controls; the creator's behavior is unchanged.

#include "AcAppearanceEditor.h"

#include "AcAppearanceEditorRows.h"
#include "AcPreWorldCreationAppearance.h"
#include "AcPreWorldCreationStep.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateColorBrush.h"
#include "Components/Border.h"
#include "Components/ButtonSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiStepper.h"

/** A swatch's colour well height, in layout units (the ring around it is the kit's Swatch inset). */
static constexpr float AppearanceEditorSwatchHeight = 16.0f;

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
	// The rows are pooled by field: re-added (in order) only when the row set changes, else rebound in place, so
	// a stepper clicked now keeps its place and its Slate.
	TArray<int32> Keys;
	for (const FAcPreWorldCreationChoiceRow& Row : Rows)
	{
		Keys.Add(AcAppearanceEditorRows::RowKey(Row.Field, Row.Index));
		if (Pickers.Contains(static_cast<int32>(Row.Field)))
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
			const bool bPicker = Pickers.Contains(static_cast<int32>(Row.Field));
			if (UWidget* RowWidget = StepperRows.FindRef(AcAppearanceEditorRows::RowKey(Row.Field, Row.Index)))
			{
				Panel->AddChildToVerticalBox(RowWidget)->SetPadding(
					FMargin(0.0f, 3.0f, 0.0f, bPicker ? 1.0f : 3.0f));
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
		Stepper->SetChoiceText(FText::FromString(Row.Value));
		// Each arrow on its own (never the whole stepper: the traversal reads each arrow's own enabled state).
		Stepper->SetStepsAvailable(Row.bCanDecrease, Row.bCanIncrease);
		if (bHasPendingFocus && Row.Field == PendingFocusField && Row.Index == PendingFocusIndex)
		{
			RestoreStepper = Stepper;
		}
	}
	if (RestoreStepper)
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
	}
	return nullptr;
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
	Stepper->SetMode(EAcUiStepperMode::Choice);
	// ADR 0046 section 6: only the shell's controls take the keyboard; a window's stay mouse-only.
	Stepper->SetShellFocusable(!bWindowHost);
	FAcUiPayload Payload;
	Payload.Key = TEXT("Creation");
	Payload.Id = static_cast<int64>(Row.Field);
	Payload.Aux = Row.Index;
	Stepper->SetPayload(Payload);
	Stepper->OnStepperStepRequested().AddUObject(this, &UAcAppearanceEditor::HandleStep);
	UHorizontalBoxSlot* LabelSlot = RowBox->AddChildToHorizontalBox(Label);
	LabelSlot->SetSize(AppearanceEditorFill(0.42f));
	LabelSlot->SetVerticalAlignment(VAlign_Center);
	LabelSlot->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	UHorizontalBoxSlot* StepperSlot = RowBox->AddChildToHorizontalBox(Stepper);
	StepperSlot->SetSize(AppearanceEditorFill(0.58f));
	StepperSlot->SetVerticalAlignment(VAlign_Center);
	Steppers.Add(Key, Stepper);
	StepperRows.Add(Key, RowBox);
	StepperLabels.Add(Key, Label);
	return Stepper;
}

UHorizontalBox* UAcAppearanceEditor::FindOrAddPicker(EAcPreWorldCreationField Field)
{
	const int32 Key = static_cast<int32>(Field);
	if (UHorizontalBox* Existing = PickerRows.FindRef(Key))
	{
		return Existing;
	}
	const FString Name = AppearanceEditorPickerStem(Field) + (AcPreWorldCreationStep::IsShade(Field)
		? TEXT("Stops") : TEXT("Swatches"));
	UHorizontalBox* Picker = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Name));
	PickerRows.Add(Key, Picker);
	return Picker;
}

void UAcAppearanceEditor::PaintPickers(const TMap<int32, FAcPreWorldAppearancePicker>& Pickers)
{
	for (const TPair<int32, FAcPreWorldAppearancePicker>& Entry : Pickers)
	{
		const EAcPreWorldCreationField Field = static_cast<EAcPreWorldCreationField>(Entry.Key);
		const FAcPreWorldAppearancePicker& Picker = Entry.Value;
		UHorizontalBox* Row = FindOrAddPicker(Field);
		const FString Stem = AppearanceEditorPickerStem(Field) + (Picker.bShadeStops ? TEXT("Stop") : TEXT("Swatch"));
		// Pooled: a swatch is only ever added at the end and collapsed when not needed, so a click on one never
		// rebuilds the row under the pointer (#1928).
		while (Row->GetChildrenCount() < Picker.Colors.Num())
		{
			const int32 Index = Row->GetChildrenCount();
			UAcUiButton* Swatch = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(),
				FName(FString::Printf(TEXT("%s%d"), *Stem, Index)));
			Swatch->SetRole(EAcUiButtonRole::Swatch);
			// Labelled before it is built (a glyph role needs one); the bind below says which it is.
			Swatch->SetAccessibleLabel(Picker.bShadeStops
				? NSLOCTEXT("MattekarPreWorld", "CreationShadeStopName", "Shade")
				: NSLOCTEXT("MattekarPreWorld", "CreationSwatchName", "Color"));
			USizeBox* Well = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
				FName(FString::Printf(TEXT("%s%dWell"), *Stem, Index)));
			Well->SetHeightOverride(AppearanceEditorSwatchHeight);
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
			UHorizontalBoxSlot* SwatchSlot = Row->AddChildToHorizontalBox(Swatch);
			SwatchSlot->SetSize(AppearanceEditorFill(1.0f));
			SwatchSlot->SetPadding(FMargin(Picker.bShadeStops ? 0.0f : 1.0f, 0.0f));
		}
		const int32 Count = Picker.Colors.Num();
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
