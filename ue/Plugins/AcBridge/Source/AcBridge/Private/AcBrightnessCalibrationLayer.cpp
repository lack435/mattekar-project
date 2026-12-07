#include "AcBrightnessCalibrationLayer.h"

#include "AcPreWorldScreenInternal.h"
#include "AcSettingsModel.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiBrandImage.h"
#include "AcUiPresentation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Kit/AcUiSlider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Blueprint/UserWidget.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Input/Events.h"
#include "Kismet/GameplayStatics.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

static constexpr float CalibrationWidth = 960.0f;
static constexpr float SymbolSize = 112.0f;

static const TCHAR* AnswerName(EAcBrightnessCalibrationAnswer Answer)
{
	switch (Answer)
	{
	case EAcBrightnessCalibrationAnswer::Continue:
		return TEXT("continue");
	case EAcBrightnessCalibrationAnswer::Skip:
		return TEXT("skip");
	default:
		return TEXT("none");
	}
}

FName UAcBrightnessCalibrationLayer::MakeName(const TCHAR* Suffix) const
{
	return FName(*(Host.NamePrefix + Suffix));
}

void UAcBrightnessCalibrationLayer::Build(UUserWidget& InOwner, UWidgetTree& Tree, UOverlay& Stack, UWidget& InFrame,
	FAcBrightnessCalibrationHost InHost)
{
	if (Layer)
	{
		return;
	}
	Owner = &InOwner;
	Frame = &InFrame;
	Host = MoveTemp(InHost);
	// Fitted to the screen as a whole, never scaled up: a small window shrinks it rather than clipping.
	UScaleBox* Fit = Tree.ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), MakeName(TEXT("")));
	Fit->SetStretch(EStretch::ScaleToFit);
	Fit->SetStretchDirection(EStretchDirection::DownOnly);
	Fit->SetVisibility(ESlateVisibility::Collapsed);
	Layer = Fit;
	if (UOverlaySlot* LayerSlot = Stack.AddChildToOverlay(Fit))
	{
		LayerSlot->SetHorizontalAlignment(HAlign_Fill);
		LayerSlot->SetVerticalAlignment(VAlign_Fill);
	}
	USizeBox* Width = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("Width")));
	Width->SetWidthOverride(CalibrationWidth);
	Fit->SetContent(Width);
	// The kit confirmation's dark plate (raised, in a 1 px horn edge), as the delete prompt's.
	Plate = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), MakeName(TEXT("Plate")));
	Plate->SetPadding(FMargin(32.0f, 24.0f));
	Width->SetContent(Plate);
	Paint();
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Paint(); });
	UVerticalBox* Column = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), MakeName(TEXT("Column")));
	Plate->SetContent(Column);

	UTextBlock* Title = AcTextStyle::MakeText(&Tree, MakeName(TEXT("Title")),
		NSLOCTEXT("MattekarPreWorld", "CalibrationTitle", "Brightness"), AcTextStyle::EAcTextRole::Title);
	Title->SetJustification(ETextJustify::Center);
	Column->AddChildToVerticalBox(Title)->SetHorizontalAlignment(HAlign_Center);
	USizeBox* RuleWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("RuleWidth")));
	RuleWidth->SetWidthOverride(260.0f);
	RuleWidth->SetContent(AcPreWorldScreenPrivate::MakeBrandDoubleRule(Tree, MakeName(TEXT("Rule"))));
	UVerticalBoxSlot* RuleSlot = Column->AddChildToVerticalBox(RuleWidth);
	RuleSlot->SetHorizontalAlignment(HAlign_Center);
	RuleSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 20.0f));

	// The symbols stand on pure black in every theme and in High Contrast: the strip is the reference
	// the player judges the darkest symbol against, so it follows no palette.
	UScaleBox* SymbolsFit = Tree.ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), MakeName(TEXT("SymbolsFit")));
	SymbolsFit->SetStretch(EStretch::ScaleToFit);
	SymbolsFit->SetStretchDirection(EStretchDirection::DownOnly);
	UBorder* Strip = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), MakeName(TEXT("Symbols")));
	Strip->SetBrushColor(FLinearColor::Black);
	Strip->SetPadding(FMargin(20.0f));
	Strip->SetVisibility(ESlateVisibility::HitTestInvisible);
	SymbolsFit->SetContent(Strip);
	UHorizontalBox* SymbolRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), MakeName(TEXT("SymbolRow")));
	Strip->SetContent(SymbolRow);
	// The emblem's plain white silhouette, tinted to one grey per symbol; without its file, plain squares.
	FSlateBrush SymbolBrush;
	SymbolBrush.ImageSize = FVector2D(SymbolSize, SymbolSize);
	AcUiBrandImage::MakeMonoEmblemBrush(AcUiBrandImage::BrandDirectory(), SymbolSize, SymbolBrush);
	for (int32 Index = 0; Index < AcBrightnessCalibration::SymbolCount; ++Index)
	{
		UImage* Symbol = Tree.ConstructWidget<UImage>(UImage::StaticClass(),
			FName(*FString::Printf(TEXT("%sSymbol%d"), *Host.NamePrefix, Index)));
		Symbol->SetBrush(SymbolBrush);
		Symbol->SetVisibility(ESlateVisibility::HitTestInvisible);
		SymbolRow->AddChildToHorizontalBox(Symbol)->SetPadding(FMargin(8.0f, 0.0f));
		Symbols.Add(Symbol);
	}
	UVerticalBoxSlot* SymbolsSlot = Column->AddChildToVerticalBox(SymbolsFit);
	SymbolsSlot->SetHorizontalAlignment(HAlign_Center);

	UTextBlock* Prompt = AcTextStyle::MakeText(&Tree, MakeName(TEXT("Prompt")),
		NSLOCTEXT("MattekarPreWorld", "CalibrationPrompt", "Adjust until the darkest symbol is barely visible."),
		AcTextStyle::EAcTextRole::Body);
	Prompt->SetJustification(ETextJustify::Center);
	Prompt->SetAutoWrapText(true);
	UVerticalBoxSlot* PromptSlot = Column->AddChildToVerticalBox(Prompt);
	PromptSlot->SetHorizontalAlignment(HAlign_Fill);
	PromptSlot->SetPadding(FMargin(0.0f, 20.0f, 0.0f, 12.0f));

	// The kit slider (#2397). It never takes the keyboard (the screen steps it with Left and Right): the kit's
	// default, so it is not built shell-focusable.
	Slider = Tree.ConstructWidget<UAcUiSlider>(UAcUiSlider::StaticClass(), MakeName(TEXT("Slider")));
	Slider->MouseUsesStep = true;
	Slider->SetMinValue(FMattekarLocalSettingsValues::MinBrightnessEV);
	Slider->SetMaxValue(FMattekarLocalSettingsValues::MaxBrightnessEV);
	Slider->SetStepSize(AcBrightnessCalibration::StepEV);
	Slider->SetValue(Value);
	Slider->OnValueChanged.AddUniqueDynamic(this, &UAcBrightnessCalibrationLayer::HandleSliderChanged);
	USizeBox* SliderWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("SliderWidth")));
	SliderWidth->SetWidthOverride(560.0f);
	SliderWidth->SetContent(Slider);
	UVerticalBoxSlot* SliderSlot = Column->AddChildToVerticalBox(SliderWidth);
	SliderSlot->SetHorizontalAlignment(HAlign_Center);
	SliderSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 20.0f));

	UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), MakeName(TEXT("Actions")));
	ContinueButton = AcPreWorldScreenPrivate::MakeShellButton(Tree, MakeName(TEXT("Continue")),
		NSLOCTEXT("MattekarPreWorld", "CalibrationContinue", "Continue"), EAcUiButtonRole::Primary);
	DeclineButton = AcPreWorldScreenPrivate::MakeShellButton(Tree, MakeName(*Host.DeclineName), Host.DeclineLabel,
		EAcUiButtonRole::Secondary);
	if (!Host.DeclineTooltip.IsEmpty())
	{
		UAcTooltipWidget::Apply(DeclineButton, Host.DeclineTooltip);
	}
	for (UAcUiButton* Button : {ContinueButton.Get(), DeclineButton.Get()})
	{
		Actions->AddChildToHorizontalBox(Button)->SetPadding(FMargin(6.0f, 0.0f));
		Button->OnPayloadClicked().AddUObject(this, &UAcBrightnessCalibrationLayer::HandleButton);
	}
	Column->AddChildToVerticalBox(Actions)->SetHorizontalAlignment(HAlign_Center);
	RefreshAccessibleText();
	Repaint(true);
}

void UAcBrightnessCalibrationLayer::Paint()
{
	if (Plate)
	{
		Plate->SetBrush(AcUiKitStyle::MakeConfirmationPlate(
			AcUiKitStyle::ResolveConfirmation(AcUiPresentation::IsHighContrast())));
	}
}

void UAcBrightnessCalibrationLayer::Open(float BrightnessEV)
{
	if (!Layer || bOpen)
	{
		return;
	}
	bOpen = true;
	LastAnswer = EAcBrightnessCalibrationAnswer::None;
	bLastSaved = false;
	SetValue(BrightnessEV);
	if (Frame)
	{
		FrameVisibility = Frame->GetVisibility();
		Frame->SetVisibility(ESlateVisibility::Collapsed);
	}
	Layer->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Focus(ContinueButton);
	UGameplayStatics::AnnounceAccessibleString(TEXT("Brightness. Adjust until the darkest symbol is barely visible."));
}

void UAcBrightnessCalibrationLayer::Close()
{
	bOpen = false;
	if (Layer)
	{
		Layer->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (Frame)
	{
		Frame->SetVisibility(FrameVisibility);
	}
	if (Host.OnClosed)
	{
		Host.OnClosed();
	}
}

void UAcBrightnessCalibrationLayer::SetValue(float BrightnessEV)
{
	const float Clamped = FMath::IsFinite(BrightnessEV)
		? FMath::Clamp(BrightnessEV, FMattekarLocalSettingsValues::MinBrightnessEV,
			FMattekarLocalSettingsValues::MaxBrightnessEV)
		: 0.0f;
	const bool bChanged = !FMath::IsNearlyEqual(Clamped, Value);
	Value = Clamped;
	if (Slider && !FMath::IsNearlyEqual(Slider->GetValue(), Value))
	{
		Slider->SetValue(Value);
	}
	if (bChanged)
	{
		RefreshAccessibleText();
	}
	Repaint(false);
}

void UAcBrightnessCalibrationLayer::HandleSliderChanged(float NewValue)
{
	SetValue(NewValue);
}

void UAcBrightnessCalibrationLayer::HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Payload;
	Answer(&Button == ContinueButton);
}

void UAcBrightnessCalibrationLayer::Answer(bool bContinue)
{
	if (!bOpen)
	{
		return;
	}
	LastAnswer = bContinue ? EAcBrightnessCalibrationAnswer::Continue : EAcBrightnessCalibrationAnswer::Skip;
	bLastSaved = Host.Answer ? Host.Answer(bContinue, Value) : false;
	Close();
}

bool UAcBrightnessCalibrationLayer::HandleKey(const FKeyEvent& KeyEvent)
{
	if (!bOpen)
	{
		return false;
	}
	const FKey Key = KeyEvent.GetKey();
	const int32 Step = Key == EKeys::Left || Key == EKeys::Gamepad_DPad_Left ? -1
		: Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Right ? 1 : 0;
	if (Step != 0)
	{
		// On the 0.05 grid, as the Settings row steps.
		const float Steps = FMath::RoundToFloat(Value / AcBrightnessCalibration::StepEV) + Step;
		SetValue(Steps * AcBrightnessCalibration::StepEV);
		return true;
	}
	if (Key == EKeys::Up || Key == EKeys::Down || Key == EKeys::Tab ||
		Key == EKeys::Gamepad_DPad_Up || Key == EKeys::Gamepad_DPad_Down)
	{
		const bool bOnContinue = ContinueButton && ContinueButton->HasKeyboardFocus();
		Focus(bOnContinue ? static_cast<UWidget*>(DeclineButton) : static_cast<UWidget*>(ContinueButton));
		return true;
	}
	return false;
}

void UAcBrightnessCalibrationLayer::Tick()
{
	if (bOpen)
	{
		Repaint(false);
	}
}

void UAcBrightnessCalibrationLayer::Repaint(bool bForce)
{
	const AcBrightnessCalibration::FTuning Tuning = AcBrightnessCalibration::ReadTuning();
	TArray<float> NewLevels;
	for (int32 Index = 0; Index < AcBrightnessCalibration::SymbolCount; ++Index)
	{
		NewLevels.Add(AcBrightnessCalibration::SymbolLevel(Index, Value, Tuning));
	}
	if (!bForce && NewLevels == Levels)
	{
		return;
	}
	Levels = MoveTemp(NewLevels);
	for (int32 Index = 0; Index < Symbols.Num() && Index < Levels.Num(); ++Index)
	{
		if (Symbols[Index])
		{
			const float Level = Levels[Index];
			Symbols[Index]->SetColorAndOpacity(FLinearColor(Level, Level, Level, 1.0f));
		}
	}
}

void UAcBrightnessCalibrationLayer::RefreshAccessibleText()
{
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(Slider, FText::Format(
		NSLOCTEXT("MattekarPreWorld", "CalibrationSliderAccessible", "Brightness, currently {0}. Left and Right adjust it."),
		FText::FromString(FString::Printf(TEXT("%+.2f"), Value))));
}

void UAcBrightnessCalibrationLayer::Focus(UWidget* Widget) const
{
	if (!Widget)
	{
		return;
	}
	const UUserWidget* OwnerWidget = Owner.Get();
	if (APlayerController* Player = OwnerWidget ? OwnerWidget->GetOwningPlayer() : nullptr)
	{
		Widget->SetUserFocus(Player);
	}
	else
	{
		// No player (the automation tests): Slate's own keyboard focus, as a player's would move.
		Widget->SetKeyboardFocus();
	}
}

FString UAcBrightnessCalibrationLayer::GetFocusedControlName() const
{
	if (!bOpen)
	{
		return FString();
	}
	for (const UWidget* Widget : {static_cast<const UWidget*>(ContinueButton), static_cast<const UWidget*>(DeclineButton)})
	{
		if (Widget && Widget->HasKeyboardFocus())
		{
			return Widget->GetName();
		}
	}
	return FString();
}

bool UAcBrightnessCalibrationLayer::RestoreFocus()
{
	if (!bOpen)
	{
		return false;
	}
	if (GetFocusedControlName().IsEmpty())
	{
		Focus(ContinueButton);
	}
	return true;
}

FString UAcBrightnessCalibrationLayer::Describe() const
{
	FString LevelText;
	for (const float Level : Levels)
	{
		LevelText += FString::Printf(TEXT("%s%.4f"), LevelText.IsEmpty() ? TEXT("") : TEXT(","), Level);
	}
	// The player's answer is read only where the player's settings are live (a game instance with
	// its settings subsystem); without them (the automation tests) it is unknown, -1.
	int32 Calibrated = -1;
	const UUserWidget* OwnerWidget = Owner.Get();
	const UGameInstance* GameInstance = OwnerWidget ? OwnerWidget->GetGameInstance() : nullptr;
	if (GameInstance && GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
	{
		Calibrated = UMattekarPlayerSettings::Get()->IsBrightnessCalibrated() ? 1 : 0;
	}
	return FString::Printf(TEXT("open=%d ev=%.2f calibrated=%d answer=%s saved=%d levels=%s"),
		bOpen ? 1 : 0, Value, Calibrated, AnswerName(LastAnswer), bLastSaved ? 1 : 0, *LevelText);
}
