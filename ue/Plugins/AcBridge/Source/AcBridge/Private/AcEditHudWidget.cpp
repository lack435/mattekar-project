#include "AcEditHudWidget.h"

#include "AcEditHudDomain.h"
#include "AcLayoutProfileStore.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"
#include "AcUiHudSnap.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarEditHud"

static const FName GAcEditHudActionKey(TEXT("EditHudAction"));
static constexpr int32 GAcEditHudDone = 0;
static constexpr int32 GAcEditHudReset = 1;
static constexpr int32 GAcEditHudCancel = 2;
static constexpr int32 GAcEditHudResetElement = 3;
/** The gap between the toolbar's buttons, and between its lines. */
static constexpr float GAcEditHudGap = 8.0f;

UAcEditHudWidget::UAcEditHudWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("EditHud");
}

void UAcEditHudWidget::SetEditHudDomain(UAcEditHudDomain* InDomain)
{
	Domain = InDomain;
	SyncGridStrip();
}

UAcUiButton* UAcEditHudWidget::MakeButton(FName Name, const FText& Label, const FText& Tooltip, int32 Action)
{
	UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
	Button->SetRole(Action == GAcEditHudDone ? EAcUiButtonRole::Primary : EAcUiButtonRole::Secondary);
	Button->SetLabel(Label);
	Button->SetAccessibleLabel(Tooltip);
	FAcUiPayload Payload;
	Payload.Key = GAcEditHudActionKey;
	Payload.Id = Action;
	Button->SetPayload(Payload);
	Button->OnPayloadClicked().AddUObject(this, &UAcEditHudWidget::HandleButtonClicked);
	return Button;
}

TSharedRef<SWidget> UAcEditHudWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// Top centre, under the game's centre-screen lines; only the plate takes the pointer.
		Plate = AcTextStyle::MakePanel(WidgetTree, TEXT("EditHudPlate"), AcTextStyle::Panel(), FMargin(14.0f, 10.0f));
		Plate->SetVisibility(ESlateVisibility::Visible);
		if (UCanvasPanelSlot* PlateSlot = Canvas->AddChildToCanvas(Plate))
		{
			PlateSlot->SetAnchors(FAnchors(0.5f, 0.0f));
			PlateSlot->SetAlignment(FVector2D(0.5, 0.0));
			PlateSlot->SetPosition(FVector2D(0.0, TopOffset));
			PlateSlot->SetAutoSize(true);
		}
		SetHudReportFrame(Plate);

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("EditHudStack"));
		Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Plate->SetContent(Stack);
		UTextBlock* Title = AcTextStyle::MakeText(WidgetTree, TEXT("EditHudTitle"), LOCTEXT("Title", "Edit HUD"),
			AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Hud);
		Title->SetJustification(ETextJustify::Center);
		Title->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UVerticalBoxSlot* TitleSlot = Stack->AddChildToVerticalBox(Title))
		{
			TitleSlot->SetHorizontalAlignment(HAlign_Center);
		}
		// #2316: how to move an element (by its name bar), and the user's review 23: "Alt does turn off the grid
		// snapping, that's worth some text in the Edit HUD box".
		const auto AddHint = [this, Stack](const TCHAR* Name, const FText& Text, float Bottom)
		{
			UTextBlock* Hint = AcTextStyle::MakeText(WidgetTree, FName(Name), Text, AcTextStyle::EAcTextRole::Caption,
				AcTextStyle::EAcTextSurface::Hud);
			Hint->SetJustification(ETextJustify::Center);
			Hint->SetColorAndOpacity(FSlateColor(AcTextStyle::TextMuted()));
			Hint->SetVisibility(ESlateVisibility::HitTestInvisible);
			if (UVerticalBoxSlot* HintSlot = Stack->AddChildToVerticalBox(Hint))
			{
				HintSlot->SetHorizontalAlignment(HAlign_Center);
				HintSlot->SetPadding(FMargin(0.0f, 2.0f, 0.0f, Bottom));
			}
		};
		AddHint(TEXT("EditHudHint"), LOCTEXT("Hint", "Drag an element by its name to move it."), 0.0f);
		AddHint(TEXT("EditHudAltHint"), LOCTEXT("AltHint", "Hold Alt to place freely."), GAcEditHudGap);

		// #2316 (approved in review 23): the snap grid's size, a machine setting (Off still snaps to edges).
		UHorizontalBox* GridRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("EditHudGridRow"));
		GridRow->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* GridRowSlot = Stack->AddChildToVerticalBox(GridRow))
		{
			GridRowSlot->SetHorizontalAlignment(HAlign_Center);
			GridRowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcEditHudGap));
		}
		UTextBlock* GridCaption = AcTextStyle::MakeText(WidgetTree, TEXT("EditHudGridCaption"), LOCTEXT("GridCaption", "Grid"),
			AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
		GridCaption->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UHorizontalBoxSlot* CaptionSlot = GridRow->AddChildToHorizontalBox(GridCaption))
		{
			CaptionSlot->SetVerticalAlignment(VAlign_Center);
			CaptionSlot->SetPadding(FMargin(0.0f, 0.0f, GAcEditHudGap, 0.0f));
		}
		GridStrip = WidgetTree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("EditHudGrid"));
		GridStrip->SetStyle(EAcUiTabStripStyle::Segmented);
		TArray<FText> GridLabels;
		for (const int32 Size : AcUiHudSnap::GGridSizes)
		{
			GridLabels.Add(Size == 0 ? LOCTEXT("GridOff", "Off") : FText::AsNumber(Size));
		}
		GridStrip->SetLabels(GridLabels);
		GridStrip->SetToolTipText(LOCTEXT("GridTooltip", "Snap grid size. Off still lines elements up with the edges and each other."));
		GridStrip->OnTabSelected.AddUniqueDynamic(this, &UAcEditHudWidget::HandleGridSelected);
		if (UHorizontalBoxSlot* GridSlot = GridRow->AddChildToHorizontalBox(GridStrip))
		{
			GridSlot->SetVerticalAlignment(VAlign_Center);
		}
		SyncGridStrip();

		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("EditHudActions"));
		Row->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* RowSlot = Stack->AddChildToVerticalBox(Row))
		{
			RowSlot->SetHorizontalAlignment(HAlign_Center);
		}
		DoneButton = MakeButton(TEXT("EditHudDone"), LOCTEXT("Done", "Done"),
			LOCTEXT("DoneTooltip", "Save the HUD layout"), GAcEditHudDone);
		ResetButton = MakeButton(TEXT("EditHudReset"), LOCTEXT("Reset", "Reset"),
			LOCTEXT("ResetTooltip", "Put every HUD element back in its default place"), GAcEditHudReset);
		CancelButton = MakeButton(TEXT("EditHudCancel"), LOCTEXT("Cancel", "Cancel"),
			LOCTEXT("CancelTooltip", "Put the HUD back as it was (Esc)"), GAcEditHudCancel);
		// #2316 (review 23: "reset and cancel could use a confirm step since it can be destructive"): Reset and
		// Cancel ask in place, at the button, as Settings' layout actions do (#2317).
		ResetPrompt = MakePrompt(TEXT("EditHudResetPrompt"), *ResetButton, LOCTEXT("KeepLayout", "Keep"));
		CancelPrompt = MakePrompt(TEXT("EditHudCancelPrompt"), *CancelButton, LOCTEXT("KeepEditing", "Keep editing"));
		int32 Index = 0;
		for (UWidget* Control : {static_cast<UWidget*>(DoneButton.Get()), static_cast<UWidget*>(ResetPrompt.Get()),
			static_cast<UWidget*>(CancelPrompt.Get())})
		{
			if (UHorizontalBoxSlot* ControlSlot = Row->AddChildToHorizontalBox(Control))
			{
				ControlSlot->SetPadding(FMargin(Index == 0 ? 0.0f : GAcEditHudGap, 0.0f, 0.0f, 0.0f));
				ControlSlot->SetVerticalAlignment(VAlign_Center);
			}
			++Index;
		}

		// P5-3: the element menu, a zero-size anchor in the tree (shown above every window while open).
		ElementMenu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("EditHudElementMenu"));
		ElementMenu->SetContent(BuildElementMenu());
		if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(ElementMenu))
		{
			MenuSlot->SetAutoSize(false);
			MenuSlot->SetSize(FVector2D::ZeroVector);
		}
	}
	return Super::RebuildWidget();
}

UWidget* UAcEditHudWidget::BuildElementMenu()
{
	UVerticalBox* Items = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("EditHudElementItems"));
	ElementNameText = AcTextStyle::MakeText(WidgetTree, TEXT("EditHudElementName"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Hud);
	ElementNameText->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UVerticalBoxSlot* NameSlot = Items->AddChildToVerticalBox(ElementNameText))
	{
		NameSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	}
	ElementShownCheck = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("EditHudElementShown"));
	ElementShownCheck->SetLabel(LOCTEXT("ShownLabel", "Show on the HUD"));
	ElementShownCheck->OnPayloadCheckChanged().AddUObject(this, &UAcEditHudWidget::HandleShownChanged);
	if (UVerticalBoxSlot* CheckSlot = Items->AddChildToVerticalBox(ElementShownCheck))
	{
		CheckSlot->SetPadding(FMargin(0.0f, 2.0f));
	}
	// Size and Opacity: a caption over a choice stepper each ("<" 125% ">"), steps of 5%.
	const auto AddStepper = [this, Items](const TCHAR* Name, const TCHAR* CaptionName, const FText& Caption,
		const FText& ValueName, UTextBlock** OutCaption = nullptr)
	{
		UTextBlock* CaptionText = AcTextStyle::MakeText(WidgetTree, FName(CaptionName), Caption,
			AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
		CaptionText->SetColorAndOpacity(FSlateColor(AcTextStyle::TextMuted()));
		CaptionText->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UVerticalBoxSlot* CaptionSlot = Items->AddChildToVerticalBox(CaptionText))
		{
			CaptionSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 2.0f));
		}
		UAcUiStepper* Stepper = WidgetTree->ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(), FName(Name));
		Stepper->SetMode(EAcUiStepperMode::Choice);
		Stepper->SetValueName(ValueName);
		Items->AddChildToVerticalBox(Stepper);
		if (OutCaption)
		{
			*OutCaption = CaptionText;
		}
		return Stepper;
	};
	ElementScaleStepper = AddStepper(TEXT("EditHudElementScale"), TEXT("EditHudElementScaleCaption"),
		LOCTEXT("ScaleCaption", "Size"), LOCTEXT("ScaleValueName", "size"));
	ElementScaleStepper->OnStepperStepRequested().AddUObject(this, &UAcEditHudWidget::HandleScaleStep);
	ElementOpacityStepper = AddStepper(TEXT("EditHudElementOpacity"), TEXT("EditHudElementOpacityCaption"),
		LOCTEXT("OpacityCaption", "Opacity"), LOCTEXT("OpacityValueName", "opacity"));
	ElementOpacityStepper->OnStepperStepRequested().AddUObject(this, &UAcEditHudWidget::HandleOpacityStep);
	// #2402: the element's own options under its look, each a caption over a choice stepper, collapsed until shown.
	ElementOptionCaptions.Reset();
	ElementOptionSteppers.Reset();
	for (int32 Index = 0; Index < MaxElementOptions; ++Index)
	{
		UTextBlock* Caption = nullptr;
		UAcUiStepper* Stepper = AddStepper(*FString::Printf(TEXT("EditHudElementOption%d"), Index),
			*FString::Printf(TEXT("EditHudElementOption%dCaption"), Index), FText::GetEmpty(), FText::GetEmpty(), &Caption);
		Stepper->OnStepperStepRequested().AddUObject(this, &UAcEditHudWidget::HandleOptionStep);
		Caption->SetVisibility(ESlateVisibility::Collapsed);
		Stepper->SetVisibility(ESlateVisibility::Collapsed);
		ElementOptionCaptions.Add(Caption);
		ElementOptionSteppers.Add(Stepper);
	}
	ElementResetButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("EditHudElementReset"));
	ElementResetButton->SetRole(EAcUiButtonRole::Secondary);
	FAcUiPayload ResetPayload;
	ResetPayload.Key = GAcEditHudActionKey;
	ResetPayload.Id = GAcEditHudResetElement;
	ElementResetButton->SetPayload(ResetPayload);
	ElementResetButton->OnPayloadClicked().AddUObject(this, &UAcEditHudWidget::HandleButtonClicked);
	// #2316 (review 23: "could use a confirm on the reset too"): it asks in place, in the menu.
	ElementResetPrompt = MakePrompt(TEXT("EditHudElementResetPrompt"), *ElementResetButton, LOCTEXT("KeepElement", "Keep"));
	if (UVerticalBoxSlot* ResetSlot = Items->AddChildToVerticalBox(ElementResetPrompt))
	{
		ResetSlot->SetPadding(FMargin(0.0f, 10.0f, 0.0f, 0.0f));
		ResetSlot->SetHorizontalAlignment(HAlign_Fill);
	}
	return Items;
}

static FText AcEditHudPercent(double Value)
{
	return FText::Format(LOCTEXT("Percent", "{0}%"), FText::AsNumber(FMath::RoundToInt(Value * 100.0)));
}

void UAcEditHudWidget::ShowElementMenuState(const FAcEditHudElementMenuState& State)
{
	if (!ElementMenu)
	{
		return;
	}
	ElementNameText->SetText(State.Name);
	ElementMenuName = State.Name;
	bElementResetsToAccount = State.bResetsToAccount;
	if (ElementResetPrompt && ElementResetPrompt->IsPending() && !State.bCanReset)
	{
		// Nothing left to reset (the element came back to its default meanwhile): the question goes.
		ElementResetPrompt->Dismiss();
	}
	ElementShownCheck->SetIsChecked(!State.bHidden);
	ElementShownCheck->SetIsEnabled(State.bCanHide);
	ElementShownCheck->SetToolTipText(State.bCanHide ? FText::GetEmpty()
		: FText::Format(LOCTEXT("CantHide", "{0} can't be hidden."), State.Name));
	ElementScaleStepper->SetChoiceText(State.bCanScale ? AcEditHudPercent(State.Scale) : AcEditHudPercent(1.0));
	ElementScaleStepper->SetStepsAvailable(State.bCanScale && State.Scale > AcLayoutProfileFormat::MinElementScale + 0.001,
		State.bCanScale && State.Scale < AcLayoutProfileFormat::MaxElementScale - 0.001);
	ElementScaleStepper->SetIsEnabled(State.bCanScale);
	// Chat keeps its free resize instead (the user's Q6(a) on #2304).
	ElementScaleStepper->SetToolTipText(State.bCanScale ? FText::GetEmpty()
		: FText::Format(LOCTEXT("CantScale", "{0} is resized by its corner instead."), State.Name));
	ElementOpacityStepper->SetChoiceText(AcEditHudPercent(State.Opacity));
	ElementOpacityStepper->SetStepsAvailable(State.Opacity > AcLayoutProfileFormat::MinElementOpacity + 0.001,
		State.Opacity < AcLayoutProfileFormat::MaxElementOpacity - 0.001);
	for (int32 Index = 0; Index < ElementOptionSteppers.Num(); ++Index)
	{
		UTextBlock* Caption = ElementOptionCaptions[Index];
		UAcUiStepper* Stepper = ElementOptionSteppers[Index];
		if (!State.Options.IsValidIndex(Index))
		{
			Caption->SetVisibility(ESlateVisibility::Collapsed);
			Stepper->SetVisibility(ESlateVisibility::Collapsed);
			continue;
		}
		const FAcEditHudElementMenuOption& Option = State.Options[Index];
		Caption->SetText(Option.Caption);
		Caption->SetVisibility(ESlateVisibility::HitTestInvisible);
		// Its arrows read "Previous layout" / "Next layout", as Size's read "Previous size".
		Stepper->SetValueName(Option.Caption.ToLower());
		Stepper->SetChoiceText(Option.ChoiceLabel);
		Stepper->SetStepsAvailable(Option.bHasPrevious, Option.bHasNext);
		Stepper->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	ElementResetButton->SetLabel(State.bResetsToAccount ? LOCTEXT("ResetToAccount", "Reset to account default")
		: LOCTEXT("ResetToGame", "Reset to game default"));
	ElementResetButton->SetIsEnabled(State.bCanReset);
	ElementResetButton->SetToolTipText(State.bCanReset
		? (State.bResetsToAccount ? LOCTEXT("ResetToAccountTooltip", "Use this account's default place and look for it")
			: LOCTEXT("ResetToGameTooltip", "Use the game's default place and look for it"))
		: (State.bResetsToAccount ? LOCTEXT("ResetNothingAccount", "It already follows the account default.")
			: LOCTEXT("ResetNothingGame", "It's already at the game default.")));
}

void UAcEditHudWidget::OpenElementMenu(const FAcEditHudElementMenuState& State, const FVector2D& ScreenPosition)
{
	if (!ElementMenu)
	{
		return;
	}
	ShowElementMenuState(State);
	ElementMenu->OpenAt(ScreenPosition);
}

void UAcEditHudWidget::CloseElementMenu()
{
	if (ElementResetPrompt && ElementResetPrompt->IsPending())
	{
		ElementResetPrompt->Dismiss();
	}
	if (ElementMenu)
	{
		ElementMenu->Close();
	}
}

bool UAcEditHudWidget::IsElementMenuOpen() const
{
	return ElementMenu && ElementMenu->IsOpen();
}

void UAcEditHudWidget::HandleShownChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	if (Domain)
	{
		Domain->SetMenuElementVisible(bChecked);
	}
}

void UAcEditHudWidget::HandleScaleStep(UAcUiStepper& Stepper, int32 Direction)
{
	(void)Stepper;
	if (Domain)
	{
		Domain->StepMenuElementScale(Direction);
	}
}

UAcUiStepper* UAcEditHudWidget::GetElementOptionStepper(int32 Index) const
{
	return ElementOptionSteppers.IsValidIndex(Index) ? ElementOptionSteppers[Index].Get() : nullptr;
}

UTextBlock* UAcEditHudWidget::GetElementOptionCaption(int32 Index) const
{
	return ElementOptionCaptions.IsValidIndex(Index) ? ElementOptionCaptions[Index].Get() : nullptr;
}

void UAcEditHudWidget::HandleOptionStep(UAcUiStepper& Stepper, int32 Direction)
{
	const int32 Index = ElementOptionSteppers.IndexOfByKey(&Stepper);
	if (Domain && Index != INDEX_NONE)
	{
		Domain->StepMenuElementOption(Index, Direction);
	}
}

void UAcEditHudWidget::HandleOpacityStep(UAcUiStepper& Stepper, int32 Direction)
{
	(void)Stepper;
	if (Domain)
	{
		Domain->StepMenuElementOpacity(Direction);
	}
}

void UAcEditHudWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	SyncPointerBlocker();
}

void UAcEditHudWidget::NativeDestruct()
{
	CloseElementMenu();
	if (Plate && bBlockerRegistered)
	{
		UnregisterHudPointerBlocker(Plate);
	}
	bBlockerRegistered = false;
	Super::NativeDestruct();
}

void UAcEditHudWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	SyncPointerBlocker();
}

void UAcEditHudWidget::SyncPointerBlocker()
{
	if (!Plate)
	{
		return;
	}
	// It takes no HUD layout, so the base registers no blocker: the plate is its own (ShowHUD hides it too).
	const bool bShown = IsEffectivelyShown();
	if (bShown != bBlockerRegistered)
	{
		if (bShown)
		{
			RegisterHudPointerBlocker(Plate);
		}
		else
		{
			UnregisterHudPointerBlocker(Plate);
		}
		bBlockerRegistered = bShown;
	}
}

void UAcEditHudWidget::HandleButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	if (!Domain || Payload.Key != GAcEditHudActionKey)
	{
		return;
	}
	switch (Payload.Id)
	{
	case GAcEditHudDone:
		Domain->Done();
		break;
	case GAcEditHudReset:
		AskReset();
		break;
	case GAcEditHudCancel:
		// Nothing to lose: no question (#2316).
		if (!Domain->HasSessionChanges() || !AskCancel())
		{
			Domain->Cancel();
		}
		break;
	case GAcEditHudResetElement:
		AskResetElement();
		break;
	default:
		break;
	}
}

UAcUiConfirmation* UAcEditHudWidget::MakePrompt(FName Name, UAcUiButton& Asker, const FText& KeepLabel)
{
	UAcUiConfirmation* Prompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), Name);
	Prompt->SetContent(&Asker);
	// What a no keeps; set before the prompt is built.
	Prompt->SetCancelLabel(KeepLabel);
	Prompt->OnPayloadConfirmed().AddUObject(this, &UAcEditHudWidget::HandlePromptConfirmed);
	return Prompt;
}

bool UAcEditHudWidget::AskReset()
{
	if (!ResetPrompt || !Domain)
	{
		return false;
	}
	ResetPrompt->Ask(LOCTEXT("ResetQuestion", "Put every HUD element back in its default place?"),
		LOCTEXT("ResetConfirm", "Reset"), EAcUiButtonRole::Destructive);
	return true;
}

bool UAcEditHudWidget::AskCancel()
{
	if (!CancelPrompt || !Domain)
	{
		return false;
	}
	if (!CancelPrompt->IsPending())
	{
		CancelPrompt->Ask(LOCTEXT("CancelQuestion", "Discard your changes to the HUD?"),
			LOCTEXT("CancelConfirm", "Discard"), EAcUiButtonRole::Destructive);
	}
	return true;
}

bool UAcEditHudWidget::AskResetElement()
{
	if (!ElementResetPrompt || !Domain || !ElementResetButton || !ElementResetButton->GetIsEnabled())
	{
		return false;
	}
	ElementResetPrompt->Ask(FText::Format(bElementResetsToAccount
		? LOCTEXT("ResetElementAccountQuestion", "Reset {0} to the account default?")
		: LOCTEXT("ResetElementGameQuestion", "Reset {0} to the game default?"), ElementMenuName),
		LOCTEXT("ResetElementConfirm", "Reset"), EAcUiButtonRole::Destructive);
	return true;
}

bool UAcEditHudWidget::DismissPrompts()
{
	bool bDismissed = false;
	for (UAcUiConfirmation* Prompt : {ResetPrompt.Get(), CancelPrompt.Get(), ElementResetPrompt.Get()})
	{
		if (Prompt && Prompt->IsPending())
		{
			Prompt->Dismiss();
			bDismissed = true;
		}
	}
	return bDismissed;
}

void UAcEditHudWidget::HandlePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Payload;
	if (!Domain)
	{
		return;
	}
	if (&Prompt == ResetPrompt)
	{
		Domain->Reset();
	}
	else if (&Prompt == CancelPrompt)
	{
		// Ends the session: the toolbar goes with it.
		Domain->Cancel();
	}
	else if (&Prompt == ElementResetPrompt)
	{
		Domain->ResetMenuElement();
	}
}

void UAcEditHudWidget::SyncGridStrip()
{
	if (!GridStrip)
	{
		return;
	}
	const int32 Size = Domain ? Domain->GetGridSize() : static_cast<int32>(AcUiHudSnap::GDefaultGrid);
	int32 Index = 0;
	for (const int32 Each : AcUiHudSnap::GGridSizes)
	{
		if (Each == Size)
		{
			GridStrip->SetSelectedIndex(Index);
			return;
		}
		++Index;
	}
}

void UAcEditHudWidget::HandleGridSelected(int32 TabIndex)
{
	if (Domain && TabIndex >= 0 && TabIndex < static_cast<int32>(UE_ARRAY_COUNT(AcUiHudSnap::GGridSizes)))
	{
		Domain->SetGridSize(AcUiHudSnap::GGridSizes[TabIndex]);
	}
	SyncGridStrip();
}

#undef LOCTEXT_NAMESPACE
