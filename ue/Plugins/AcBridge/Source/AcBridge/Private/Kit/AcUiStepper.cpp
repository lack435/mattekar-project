#include "Kit/AcUiStepper.h"

#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "AcUiTextCheck.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiLabelFit.h"
#include "Kit/AcUiTextField.h"

#include "Components/TextBlock.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Templates/UnrealTemplate.h"
#include "Types/ISlateMetaData.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiStepper::UAcUiStepper(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// The field and the buttons take their own clicks; the stepper passes the rest through.
	SetVisibilityInternal(ESlateVisibility::SelfHitTestInvisible);
}

void UAcUiStepper::SetRange(int32 InMinimum, int32 InMaximum)
{
	Minimum = InMinimum;
	Maximum = FMath::Max(InMinimum, InMaximum);
	Value = Clamp(Value);
	ApplyValue();
}

int32 UAcUiStepper::Clamp(int64 Candidate) const
{
	return static_cast<int32>(FMath::Clamp<int64>(Candidate, Minimum, Maximum));
}

void UAcUiStepper::SetValue(int32 InValue)
{
	Value = Clamp(InValue);
	ApplyValue();
}

int32 UAcUiStepper::GetValue() const
{
	if (ValueField == nullptr)
	{
		return Value;
	}
	// The field refuses anything but digits and digit grouping (#2320: it shows "12,345", and the player
	// may type either form), so its digits are a whole number or nothing. Leading zeroes say nothing;
	// more than 18 digits after them is past any int64, which the range clamps.
	// A value below zero shows (and reads) its leading minus sign.
	const FString Shown = ValueField->GetText().ToString().TrimStartAndEnd();
	const bool bNegative = Shown.StartsWith(TEXT("-"));
	FString Typed;
	for (const TCHAR Character : Shown)
	{
		if (FChar::IsDigit(Character))
		{
			Typed.AppendChar(Character);
		}
	}
	if (Typed.IsEmpty())
	{
		return Minimum;
	}
	int32 FirstSignificant = 0;
	while (FirstSignificant < Typed.Len() - 1 && Typed[FirstSignificant] == TEXT('0'))
	{
		++FirstSignificant;
	}
	Typed.RightChopInline(FirstSignificant, EAllowShrinking::No);
	const int64 Magnitude = Typed.Len() > 18 ? MAX_int64 : FCString::Atoi64(*Typed);
	return Clamp(bNegative ? -Magnitude : Magnitude);
}

void UAcUiStepper::Step(int32 Delta)
{
	if (Mode == EAcUiStepperMode::Choice)
	{
		// A request only: the window moves the choice and sets what the stepper shows.
		const int32 Direction = Delta < 0 ? -1 : Delta > 0 ? 1 : 0;
		if (Direction == 0 || !(Direction < 0 ? bDecreaseAvailable : bIncreaseAvailable))
		{
			return;
		}
		// A handler may re-add the stepper inside this broadcast; ReleaseSlateResources keeps its tree then.
		TGuardValue<bool> InOwnBroadcast(bBroadcasting, true);
		OnStepRequested.Broadcast(this, Direction);
		StepRequested.Broadcast(*this, Direction);
		return;
	}
	// From what the field shows: a typed value that was not committed yet is where the step starts.
	CommitValue(Clamp(static_cast<int64>(GetValue()) + Delta));
}

void UAcUiStepper::CommitValue(int32 NewValue)
{
	const bool bChanged = NewValue != Value;
	Value = NewValue;
	// Shown clamped even when it did not move (a typed 99 in a 0-23 field reads back 23).
	ApplyValue();
	if (bChanged)
	{
		TGuardValue<bool> InOwnBroadcast(bBroadcasting, true);
		OnValueChanged.Broadcast(this, Value);
		ValueChanged.Broadcast(*this, Value);
	}
}

void UAcUiStepper::SetValueName(const FText& InValueName)
{
	ValueName = InValueName;
	ApplyLabels();
}

void UAcUiStepper::SetMode(EAcUiStepperMode InMode)
{
	if (DecreaseButton != nullptr)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Kit: %s already has its controls; SetMode is build time only and was "
			"refused"), *GetPathName());
		return;
	}
	Mode = InMode;
}

void UAcUiStepper::SetShellFocusable(bool bInShellFocusable)
{
	SetShellFocusable(bInShellFocusable, AcTextStyle::EAcTextSurface::Shell);
}

void UAcUiStepper::SetShellFocusable(bool bInShellFocusable, AcTextStyle::EAcTextSurface InShellSurface)
{
	if (DecreaseButton != nullptr)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Kit: %s already has its controls; SetShellFocusable is build time only and "
			"was refused"), *GetPathName());
		return;
	}
	bShellFocusable = bInShellFocusable;
	ShellSurface = InShellSurface;
}

void UAcUiStepper::SetChoiceText(const FText& InChoiceText)
{
	ChoiceText = InChoiceText;
	ApplyValue();
}

void UAcUiStepper::SetStepsAvailable(bool bDecrease, bool bIncrease)
{
	bDecreaseAvailable = bDecrease;
	bIncreaseAvailable = bIncrease;
	ApplyBounds();
}

void UAcUiStepper::SetPayload(const FAcUiPayload& InPayload)
{
	Payload = InPayload;
}

void UAcUiStepper::SetSurface(EAcUiSurface InSurface)
{
	Surface = InSurface;
	if (ValueField != nullptr)
	{
		ValueField->SetSurface(Surface);
	}
}

void UAcUiStepper::EnsureControls()
{
	if (DecreaseButton != nullptr || IsTemplate())
	{
		return;
	}
	const bool bChoice = Mode == EAcUiStepperMode::Choice;
	// The stepper's own controls: tooling finds them as <Stepper>/Decrease, /Value, /Increase.
	DecreaseButton = NewObject<UAcUiButton>(this, TEXT("Decrease"), RF_Transient);
	DecreaseButton->SetShellFocusable(bShellFocusable, ShellSurface);
	DecreaseButton->SetRole(EAcUiButtonRole::Compact);
	DecreaseButton->SetLabel(FText::AsCultureInvariant(bChoice ? TEXT("<") : TEXT("-")));
	// #8689: a skin's stepper arrows (and page arrows for choice steppers) draw their own glyphs.
	DecreaseButton->SetSkinFamily(bChoice ? TEXT("page_arrow_left") : TEXT("stepper_down"), true);
	DecreaseButton->OnPayloadClicked().AddUObject(this, &UAcUiStepper::HandleDecreaseClicked);
	DecreaseButton->OnPressed.AddUniqueDynamic(this, &UAcUiStepper::HandleDecreasePressed);
	DecreaseButton->OnReleased.AddUniqueDynamic(this, &UAcUiStepper::HandleArrowReleased);
	if (bChoice)
	{
		// The choice's name: the window's words on one line, clipped and ellipsized inside the room between arrows
		// so centered text never paints across Decrease or Increase.
		ChoiceBlock = NewObject<UTextBlock>(this, TEXT("Value"), RF_Transient);
		ChoiceBlock->SetJustification(ETextJustify::Center);
		ChoiceBlock->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
		ChoiceBlock->SetClipping(EWidgetClipping::ClipToBounds);
		ChoiceBlock->SetVisibility(ESlateVisibility::HitTestInvisible);
		AcTextStyle::RegisterText(ChoiceBlock, AcTextStyle::EAcTextRole::Body,
			bShellFocusable ? ShellSurface : AcTextStyle::EAcTextSurface::Hud);
	}
	else
	{
		ValueField = NewObject<UAcUiTextField>(this, TEXT("Value"), RF_Transient);
		ValueField->SetRole(EAcUiTextFieldRole::Numeric);
		ValueField->SetSurface(Surface);
		// A click into the number selects it, so what the player types replaces it rather than joining it
		// ("10" then 75 read as 1075, #8259).
		ValueField->SetSelectAllTextWhenFocused(true);
		// #8689: a skin's stepper field, beside its arrows.
		ValueField->SetSkinFamily(TEXT("stepper_field"));
		ValueField->OnTextChanged.AddUniqueDynamic(this, &UAcUiStepper::HandleFieldChanged);
		ValueField->OnTextCommitted.AddUniqueDynamic(this, &UAcUiStepper::HandleFieldCommitted);
	}
	IncreaseButton = NewObject<UAcUiButton>(this, TEXT("Increase"), RF_Transient);
	IncreaseButton->SetShellFocusable(bShellFocusable, ShellSurface);
	IncreaseButton->SetRole(EAcUiButtonRole::Compact);
	IncreaseButton->SetLabel(FText::AsCultureInvariant(bChoice ? TEXT(">") : TEXT("+")));
	IncreaseButton->SetSkinFamily(bChoice ? TEXT("page_arrow_right") : TEXT("stepper_up"), true);
	IncreaseButton->OnPayloadClicked().AddUObject(this, &UAcUiStepper::HandleIncreaseClicked);
	IncreaseButton->OnPressed.AddUniqueDynamic(this, &UAcUiStepper::HandleIncreasePressed);
	IncreaseButton->OnReleased.AddUniqueDynamic(this, &UAcUiStepper::HandleArrowReleased);
	ApplyLabels();
	ApplyValue();
}

void UAcUiStepper::SetShrinksChoice()
{
	EnsureControls();
	if (!ChoiceBlock || ChoiceFit)
	{
		return;
	}
	ChoiceBlock->SetTextOverflowPolicy(ETextOverflowPolicy::Clip);
	ChoiceFit = NewObject<UAcUiLabelFit>(this, TEXT("ValueFit"), RF_Transient);
	ChoiceFit->SetVisibility(ESlateVisibility::HitTestInvisible);
	ChoiceFit->SetContent(ChoiceBlock);
}

void UAcUiStepper::ApplyValue()
{
	if (ChoiceBlock != nullptr)
	{
		ChoiceBlock->SetText(ChoiceText);
		ApplyBounds();
		return;
	}
	if (ValueField == nullptr)
	{
		return;
	}
	// #2320: grouped as an item slot's count is ("12,345").
	ValueField->SetText(FText::AsNumber(Value));
	ApplyBounds();
}

void UAcUiStepper::ApplyBounds()
{
	if (Mode == EAcUiStepperMode::Choice)
	{
		if (DecreaseButton != nullptr)
		{
			DecreaseButton->SetIsEnabled(bDecreaseAvailable);
			IncreaseButton->SetIsEnabled(bIncreaseAvailable);
		}
		return;
	}
	if (ValueField == nullptr)
	{
		return;
	}
	// From what the field shows, typed or not: a step starts there.
	const int32 Shown = GetValue();
	DecreaseButton->SetIsEnabled(Shown > Minimum);
	IncreaseButton->SetIsEnabled(Shown < Maximum);
}

void UAcUiStepper::ApplyLabels()
{
	if (DecreaseButton == nullptr)
	{
		return;
	}
	if (Mode == EAcUiStepperMode::Choice)
	{
		DecreaseButton->SetAccessibleLabel(ValueName.IsEmpty() ? LOCTEXT("StepperPrevious", "Previous")
			: FText::Format(LOCTEXT("StepperPreviousNamed", "Previous {0}"), ValueName));
		IncreaseButton->SetAccessibleLabel(ValueName.IsEmpty() ? LOCTEXT("StepperNext", "Next")
			: FText::Format(LOCTEXT("StepperNextNamed", "Next {0}"), ValueName));
		return;
	}
	DecreaseButton->SetAccessibleLabel(ValueName.IsEmpty() ? LOCTEXT("StepperDecrease", "Decrease")
		: FText::Format(LOCTEXT("StepperDecreaseNamed", "Decrease {0}"), ValueName));
	IncreaseButton->SetAccessibleLabel(ValueName.IsEmpty() ? LOCTEXT("StepperIncrease", "Increase")
		: FText::Format(LOCTEXT("StepperIncreaseNamed", "Increase {0}"), ValueName));
}

TSharedRef<SWidget> UAcUiStepper::RebuildWidget()
{
	EnsureControls();
	if (ChoiceBlock != nullptr)
	{
		const TSharedRef<SWidget> ChoiceSlate = ChoiceFit ? ChoiceFit->TakeWidget() : ChoiceBlock->TakeWidget();
		if (!ChoiceFit)
		{
			ChoiceSlate->AddMetadata(MakeShared<FTagMetaData>(FName(AcUiTextCheck::ElidingTextTag)));
		}
		// [<] the choice's name, centred in the room between the arrows [>].
		TSharedRef<SHorizontalBox> ChoiceRow = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				DecreaseButton->TakeWidget()
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(FMargin(AcUiKitMetrics::StepperGap, 0.0f))
			[
				ChoiceSlate
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				IncreaseButton->TakeWidget()
			];
		ApplyValue();
		return ChoiceRow;
	}
	if (ValueField == nullptr)
	{
		return SNew(SBox);
	}
	const TWeakObjectPtr<UAcUiStepper> WeakThis(this);
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			DecreaseButton->TakeWidget()
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(MakeAttributeLambda([]()
		{
			// A skin's arrows and field each carry a frame, so they stand apart (#8689).
			return FMargin(AcUiKitSkin::HasFamily(TEXT("stepper_field")) ? AcUiKitMetrics::StepperSkinGap
				: AcUiKitMetrics::StepperGap, 0.0f);
		}))
		[
			SAssignNew(FieldBox, SBox)
			.MinDesiredWidth(MakeAttributeLambda([WeakThis]()
			{
				// Room for the widest value in the field's own font (Text Scale included), so the
				// field does not change width as the value does.
				const UAcUiStepper* Self = WeakThis.Get();
				if (Self == nullptr || !FSlateApplication::IsInitialized())
				{
					return FOptionalSize();
				}
				// The widest value as it shows (grouped), each digit a zero: the range's ends, or the window's
				// SetWidestValue when that is wider (#8332).
				int32 WidestValue = FMath::Abs(Self->Maximum) >= FMath::Abs(Self->Minimum) ? Self->Maximum : Self->Minimum;
				if (FMath::Abs(static_cast<int64>(Self->WidestValue)) > FMath::Abs(static_cast<int64>(WidestValue)))
				{
					WidestValue = Self->WidestValue;
				}
				FString Widest = FText::AsNumber(WidestValue).ToString();
				for (TCHAR& Character : Widest)
				{
					Character = FChar::IsDigit(Character) ? TEXT('0') : Character;
				}
				const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body,
					AcTextStyle::EAcTextSurface::Hud);
				const float TextWidth = static_cast<float>(FSlateApplication::Get().GetRenderer()->
					GetFontMeasureService()->Measure(Widest, Font).X);
				return FOptionalSize(TextWidth + 2.0f * (AcUiKitMetrics::FieldPaddingX +
					AcUiKitMetrics::FieldFocusEdgeWidth));
			}))
			[
				ValueField->TakeWidget()
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			IncreaseButton->TakeWidget()
		];
	ApplyValue();
	return Row;
}

void UAcUiStepper::HandleDecreaseClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload)
{
	(void)Button;
	(void)ButtonPayload;
	// A held press that repeated has had its steps; its release is not one more.
	if (bHoldRepeated)
	{
		bHoldRepeated = false;
		return;
	}
	Step(-1);
}

void UAcUiStepper::HandleIncreaseClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload)
{
	(void)Button;
	(void)ButtonPayload;
	if (bHoldRepeated)
	{
		bHoldRepeated = false;
		return;
	}
	Step(1);
}

void UAcUiStepper::HandleDecreasePressed()
{
	BeginHold(-1);
}

void UAcUiStepper::HandleIncreasePressed()
{
	BeginHold(1);
}

void UAcUiStepper::HandleArrowReleased()
{
	EndHold();
}

void UAcUiStepper::BeginHold(int32 Direction)
{
	EndHold();
	bHoldRepeated = false;
	if (!bRepeatOnHold || Direction == 0)
	{
		return;
	}
	HeldDirection = Direction < 0 ? -1 : 1;
	HeldSeconds = 0.0f;
	NextRepeatSeconds = RepeatDelaySeconds;
	// Only a live widget's arrows are held; tests drive AdvanceHold themselves.
	if (!IsTemplate() && FSlateApplication::IsInitialized())
	{
		HoldTicker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateUObject(this, &UAcUiStepper::TickHold));
	}
}

void UAcUiStepper::EndHold()
{
	HeldDirection = 0;
	if (HoldTicker.IsValid())
	{
		FTSTicker::RemoveTicker(HoldTicker);
		HoldTicker.Reset();
	}
}

int32 UAcUiStepper::AdvanceHold(float DeltaSeconds)
{
	int32 Steps = 0;
	if (HeldDirection == 0 || DeltaSeconds <= 0.0f)
	{
		return Steps;
	}
	HeldSeconds += DeltaSeconds;
	// A slow frame takes its repeats all at once, but never more than a frame's worth at the fastest rate.
	constexpr int32 MaximumStepsPerAdvance = 8;
	while (HeldDirection != 0 && HeldSeconds >= NextRepeatSeconds && Steps < MaximumStepsPerAdvance)
	{
		const UAcUiButton* Arrow = HeldDirection < 0 ? DecreaseButton.Get() : IncreaseButton.Get();
		if (Arrow != nullptr && !Arrow->GetIsEnabled())
		{
			// At a bound (or out of credits): the hold is over.
			EndHold();
			break;
		}
		const int32 Direction = HeldDirection;
		bHoldRepeated = true;
		++Steps;
		Step(Direction);
		// The interval eases from the first to the fastest over the ramp, from the first repeat on.
		const float Ramp = FMath::Clamp((HeldSeconds - RepeatDelaySeconds) / RepeatRampSeconds, 0.0f, 1.0f);
		NextRepeatSeconds += FMath::Lerp(RepeatFirstIntervalSeconds, RepeatFastestIntervalSeconds, Ramp);
	}
	if (HeldDirection != 0 && HeldSeconds >= NextRepeatSeconds)
	{
		// Behind by more than a frame's worth: catch the schedule up rather than burst next frame.
		NextRepeatSeconds = HeldSeconds;
	}
	return Steps;
}

bool UAcUiStepper::TickHold(float DeltaSeconds)
{
	const UAcUiButton* Arrow = HeldDirection < 0 ? DecreaseButton.Get() : IncreaseButton.Get();
	if (HeldDirection == 0 || Arrow == nullptr || !Arrow->IsPressed())
	{
		// Let go somewhere the release did not reach (the pointer left the window), or the stepper was rebuilt.
		HeldDirection = 0;
		HoldTicker.Reset();
		return false;
	}
	AdvanceHold(DeltaSeconds);
	if (HeldDirection == 0)
	{
		HoldTicker.Reset();
		return false;
	}
	return true;
}

void UAcUiStepper::HandleFieldChanged(const FText& Text)
{
	(void)Text;
	// Typing moves the bounds, not the value: OnValueChanged waits for the commit.
	ApplyBounds();
}

void UAcUiStepper::HandleFieldCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	(void)Text;
	(void)CommitMethod;
	// Enter, or the field losing the keyboard: what was typed becomes the value, clamped.
	CommitValue(GetValue());
}

void UAcUiStepper::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	for (UWidget* Control : {static_cast<UWidget*>(DecreaseButton.Get()), static_cast<UWidget*>(ValueField.Get()),
		static_cast<UWidget*>(ChoiceBlock.Get()), static_cast<UWidget*>(IncreaseButton.Get())})
	{
		if (Control != nullptr)
		{
			Visitor(*Control);
		}
	}
}

void UAcUiStepper::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the range, value or name reaches a built stepper here.
	Maximum = FMath::Max(Minimum, Maximum);
	Value = Clamp(Value);
	if (ValueField != nullptr)
	{
		ValueField->SetSurface(Surface);
	}
	ApplyLabels();
	ApplyValue();
}

void UAcUiStepper::ReleaseSlateResources(bool bReleaseChildren)
{
	if (bBroadcasting && GetCachedWidget().IsValid())
	{
		// Released from inside its own step or value broadcast (#1922, as UAcUiSection): a window that
		// rebuilds its rows there (the pre-world creator) takes the stepper out of its panel while the
		// click's widget path still holds the tree, then adds it back, and TakeWidget reuses that tree.
		// Dropping the controls' Slate here would leave the reused stepper blank, so keep them. Any
		// other release tears the tree down as usual.
		return;
	}
	Super::ReleaseSlateResources(bReleaseChildren);
	EndHold();
	for (UWidget* Control : {static_cast<UWidget*>(DecreaseButton.Get()), static_cast<UWidget*>(ValueField.Get()),
		static_cast<UWidget*>(ChoiceBlock.Get()), static_cast<UWidget*>(ChoiceFit.Get()),
		static_cast<UWidget*>(IncreaseButton.Get())})
	{
		if (Control != nullptr)
		{
			Control->ReleaseSlateResources(bReleaseChildren);
		}
	}
	FieldBox.Reset();
}

#if WITH_EDITOR
const FText UAcUiStepper::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
