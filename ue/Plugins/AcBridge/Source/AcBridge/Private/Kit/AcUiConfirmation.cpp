#include "Kit/AcUiConfirmation.h"

#include "AcConfirmationFocusScope.h"
#include "AcHudPanel.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiScrollIntoView.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/SAcUiKitRoot.h"
#include "Kit/SAcUiResponsiveRow.h"

#include "Blueprint/WidgetTree.h"
#include "Components/PanelSlot.h"
#include "Components/TextBlock.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** Minimum inline width left for the question before the prompt stacks its buttons below it (layout units at Text Scale 1.0). */
static constexpr float GAcUiConfirmationMinInlineQuestionWidth = 220.0f;

UAcUiConfirmation::UAcUiConfirmation(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// The content and the prompt take their own clicks; the confirmation passes the rest through.
	SetVisibilityInternal(ESlateVisibility::SelfHitTestInvisible);
}

/** #9506: a gamepad answers the open question, wherever its window keeps it. */
static TArray<TWeakObjectPtr<UAcUiConfirmation>> GPendingConfirmations;

void UAcUiConfirmation::Ask(const FText& InQuestion, const FText& InConfirmLabel, EAcUiButtonRole InConfirmRole,
	const FAcUiPayload& InPayload, EAcUiClaim InClaim)
{
	if (bPending)
	{
		// Replaced without an answer: the new question claims afresh.
		ReleaseClaim();
	}
	Question = InQuestion;
	ConfirmLabel = InConfirmLabel;
	ConfirmRole = InConfirmRole;
	Payload = InPayload;
	Claim = InClaim;
	bPending = true;
	GPendingConfirmations.Remove(this);
	GPendingConfirmations.Add(this);
	bAskingQuantity = false;
	bAskingText = false;
	EnsurePrompt();
	// The prompt is shown before the claim, so the focus the claim moves lands on it.
	ApplyContent();
	RemeasurePrompt();
	RequestOwnerLayoutSettle();
	if (Claim == EAcUiClaim::Confirmation)
	{
		RequestClaim();
	}
	ScrollPromptIntoView();
	if (bPadFocusable && AcShellGamepad::IsLeading() && CancelButton)
	{
		CancelButton->SetKeyboardFocus();
	}
}

void UAcUiConfirmation::SetPadFocusable(bool bInPadFocusable)
{
	bPadFocusable = bInPadFocusable;
	EnsurePrompt();
	for (UAcUiButton* Button : {ConfirmButton.Get(), CancelButton.Get()})
	{
		if (Button)
		{
			Button->SetPadFocusable(bPadFocusable);
		}
	}
}

void UAcUiConfirmation::ScrollPromptIntoView()
{
	const TSharedPtr<SWidget> Prompt = FocusScope != nullptr ? FocusScope->GetCachedWidget() : nullptr;
	if (!Prompt.IsValid() || !AcUiScrollIntoView::FindScrollBox(Prompt).IsValid())
	{
		return;
	}
	// Each frame, before Slate lays it out (a prompt under the fold is never painted, so not on its paint):
	// the prompt was collapsed until now, so the first frames find it unarranged; once it is, a few frames
	// bring it into view while its wrapped question settles its height, then the offset is kept within the
	// box's end. A question asked again meanwhile starts its own run; this one ends with its passes.
	constexpr int32 Passes = 3;
	constexpr int32 MaxFrames = 30;
	const TWeakObjectPtr<UAcUiConfirmation> WeakThis(this);
	const TWeakPtr<SWidget> WeakPrompt(Prompt);
	int32 Measured = 0;
	int32 Frames = 0;
	FTSTicker::GetCoreTicker().AddTicker(TEXT("AcUiConfirmation scroll into view"), 0.0f,
		[WeakThis, WeakPrompt, Measured, Frames](float) mutable
		{
			const UAcUiConfirmation* Self = WeakThis.Get();
			const TSharedPtr<SWidget> Target = WeakPrompt.Pin();
			const TSharedPtr<SScrollBox> Box = AcUiScrollIntoView::FindScrollBox(Target);
			if (Self == nullptr || !Self->IsPending() || !Target.IsValid() || !Box.IsValid() || ++Frames > MaxFrames)
			{
				return false;
			}
			if (AcUiScrollIntoView::BringIntoView(*Box, Target.ToSharedRef()) && ++Measured >= Passes)
			{
				AcUiScrollIntoView::ClampToEnd(*Box);
				return false;
			}
			return true;
		});
}

void UAcUiConfirmation::AskQuantity(const FText& InQuestion, const FText& InConfirmLabel, int32 Minimum,
	int32 Maximum, int32 Value, const FText& ValueName, EAcUiButtonRole InConfirmRole, const FAcUiPayload& InPayload,
	EAcUiClaim InClaim)
{
	Ask(InQuestion, InConfirmLabel, InConfirmRole, InPayload, InClaim);
	if (QuantityStepper == nullptr)
	{
		return;
	}
	bAskingQuantity = true;
	QuantityStepper->SetValueName(ValueName);
	QuantityStepper->SetRange(Minimum, Maximum);
	QuantityStepper->SetValue(Value);
	ApplyContent();
}

int32 UAcUiConfirmation::GetQuantity() const
{
	return bAskingQuantity && QuantityStepper != nullptr ? QuantityStepper->GetValue() : 0;
}

void UAcUiConfirmation::AskText(const FText& InQuestion, const FText& InConfirmLabel, const FString& InitialText,
	EAcUiButtonRole InConfirmRole, const FAcUiPayload& InPayload)
{
	// No claim: the area takes Enter as a new line, and its own focus is the player's typing.
	Ask(InQuestion, InConfirmLabel, InConfirmRole, InPayload, EAcUiClaim::None);
	if (TextArea == nullptr)
	{
		return;
	}
	bAskingText = true;
	TextArea->SetUseChainScrollBar(false);
	TextArea->SetText(FText::FromString(InitialText));
	ApplyContent();
	RemeasurePrompt();
	TextArea->SetKeyboardFocus();
}

FString UAcUiConfirmation::GetText() const
{
	return bAskingText && TextArea != nullptr ? TextArea->GetText().ToString() : FString();
}

bool UAcUiConfirmation::Confirm()
{
	return Answer(true);
}

bool UAcUiConfirmation::Dismiss()
{
	return Answer(false);
}

bool UAcUiConfirmation::Reword(const FText& InQuestion)
{
	if (!bPending)
	{
		return false;
	}
	Question = InQuestion;
	if (QuestionText)
	{
		QuestionText->SetText(Question);
	}
	RequestOwnerLayoutSettle();
	return true;
}

void UAcUiConfirmation::RequestOwnerLayoutSettle() const
{
	if (UAcHudPanel* Panel = GetTypedOuter<UAcHudPanel>())
	{
		Panel->RequestLayoutSettle();
	}
}

void UAcUiConfirmation::SetCancelLabel(const FText& InLabel)
{
	CancelLabel = InLabel;
	// #2313: only the label, at any time (before or after Ask); Ask writes the question, roles and visibility.
	if (CancelButton != nullptr)
	{
		CancelButton->SetLabel(CancelLabel.IsEmpty() ? LOCTEXT("ConfirmationCancel", "Cancel") : CancelLabel);
		if (bPending)
		{
			RemeasurePrompt();
			RequestOwnerLayoutSettle();
		}
	}
}

void UAcUiConfirmation::RemeasurePrompt()
{
	if (FocusScope == nullptr || !FocusScope->GetCachedWidget().IsValid())
	{
		return;
	}
	// #2313: a prompt that was painted before is measured again in the frame it is shown, so it paints the
	// words just put on it (its question and both labels) and not what it measured while it was collapsed.
	FocusScope->InvalidateLayoutAndVolatility();
	FocusScope->ForceLayoutPrepass();
}

bool UAcUiConfirmation::Answer(bool bConfirmed)
{
	if (!bPending)
	{
		return false;
	}
	bPending = false;
	GPendingConfirmations.Remove(this);
	// The keyboard goes back before the handlers run: one may ask again, and claim again. An AskText area that
	// still holds it hands it back to the game, as the area's own Escape does (it is about to collapse).
	ReleaseClaim();
	if (bAskingText && TextArea != nullptr && TextArea->HasKeyboardFocus() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
	}
	ApplyContent();
	RequestOwnerLayoutSettle();
	const FAcUiPayload Answered = Payload;
	if (bConfirmed)
	{
		OnConfirmed.Broadcast(this, Answered);
		Confirmed.Broadcast(*this, Answered);
	}
	else
	{
		OnDismissed.Broadcast(this, Answered);
		Dismissed.Broadcast(*this, Answered);
	}
	return true;
}

/** The panel a confirmation is in, and the window manager that presented it (or the world's). */
static UAcUiWindowManager* FindConfirmationWindowManager(const UAcUiConfirmation& Confirmation, UAcHudPanel*& OutPanel)
{
	OutPanel = Confirmation.GetTypedOuter<UAcHudPanel>();
	if (OutPanel == nullptr)
	{
		return nullptr;
	}
	UAcUiWindowManager* WindowManager = OutPanel->GetPresentingWindowManager();
	return WindowManager != nullptr ? WindowManager : UAcUiWindowManager::Get(OutPanel->GetWorld());
}

void UAcUiConfirmation::RequestClaim()
{
	UAcHudPanel* Panel = nullptr;
	UAcUiWindowManager* WindowManager = FindConfirmationWindowManager(*this, Panel);
	if (WindowManager != nullptr && FocusScope != nullptr)
	{
		// Granted, kept pending until a passing reason clears (the player is typing), or refused
		// (the window manager logs why); a refused prompt is still answered by a click or Escape.
		WindowManager->ClaimKeyboard(Panel, FocusScope);
	}
}

void UAcUiConfirmation::ReleaseClaim()
{
	UAcHudPanel* Panel = nullptr;
	UAcUiWindowManager* WindowManager = FindConfirmationWindowManager(*this, Panel);
	if (WindowManager != nullptr && FocusScope != nullptr)
	{
		// Only this prompt's own claim or request: another prompt in the same window keeps its.
		WindowManager->ReleaseKeyboardScope(Panel, FocusScope);
	}
}

void UAcUiConfirmation::EnsurePrompt()
{
	if (FocusScope != nullptr || IsTemplate())
	{
		return;
	}
	// The prompt is the confirmation's own: tooling finds its parts as <Confirmation>/<Name>.
	QuestionText = NewObject<UTextBlock>(this, TEXT("Question"), RF_Transient);
	QuestionText->SetAutoWrapText(true);
	QuestionText->SetWrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
	QuestionText->SetVisibility(ESlateVisibility::HitTestInvisible);
	ConfirmButton = NewObject<UAcUiButton>(this, TEXT("Confirm"), RF_Transient);
	ConfirmButton->OnPayloadClicked().AddUObject(this, &UAcUiConfirmation::HandleConfirmClicked);
	CancelButton = NewObject<UAcUiButton>(this, TEXT("Cancel"), RF_Transient);
	CancelButton->SetRole(EAcUiButtonRole::Secondary);
	CancelButton->OnPayloadClicked().AddUObject(this, &UAcUiConfirmation::HandleCancelClicked);
	QuantityStepper = NewObject<UAcUiStepper>(this, TEXT("Quantity"), RF_Transient);
	QuantityStepper->SetVisibility(ESlateVisibility::Collapsed);
	TextArea = NewObject<UAcUiTextArea>(this, TEXT("Text"), RF_Transient);
	TextArea->SetVisibility(ESlateVisibility::Collapsed);

	FocusScope = NewObject<UAcConfirmationFocusScope>(this, TEXT("Prompt"), RF_Transient);
	const TWeakObjectPtr<UAcUiConfirmation> WeakThis(this);
	FocusScope->SetActions(
		[WeakThis]() { if (UAcUiConfirmation* Self = WeakThis.Get()) { Self->Confirm(); } },
		[WeakThis]() { if (UAcUiConfirmation* Self = WeakThis.Get()) { Self->Dismiss(); } });
	ApplyTheme();
}

TSharedRef<SWidget> UAcUiConfirmation::RebuildWidget()
{
	EnsurePrompt();
	const UPanelSlot* ContentSlot = GetContentSlot();
	TSharedRef<SAcUiKitRoot> Root = SNew(SAcUiKitRoot).Owner(this);
	Root->AddSlot()
		.AutoHeight()
		[
			SAssignNew(ContentBox, SBox)
			[
				ContentSlot != nullptr && ContentSlot->Content != nullptr
					? ContentSlot->Content->TakeWidget() : SNullWidget::NullWidget
			]
		];
	if (FocusScope != nullptr && QuestionText != nullptr && QuantityStepper != nullptr &&
		ConfirmButton != nullptr && CancelButton != nullptr && TextArea != nullptr)
	{
		const TWeakObjectPtr<UAcUiConfirmation> WeakThis(this);
		TSharedRef<SHorizontalBox> ActionsRow = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				QuantityStepper->TakeWidget()
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(MakeAttributeLambda([WeakThis]()
			{
				const UAcUiConfirmation* Self = WeakThis.Get();
				const float Lead = Self != nullptr && Self->bAskingQuantity ? AcUiKitStyle::ButtonGap() : 0.0f;
				return FMargin(Lead, 0.0f, 0.0f, 0.0f);
			}))
			[
				ConfirmButton->TakeWidget()
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(MakeAttributeLambda([]()
			{
				return FMargin(AcUiKitStyle::ButtonGap(), 0.0f, 0.0f, 0.0f);
			}))
			[
				CancelButton->TakeWidget()
			];
		SAssignNew(PromptRow, SAcUiResponsiveRow)
			.HorizontalGap(MakeAttributeLambda([]() { return AcUiKitStyle::ButtonTextGap(); }))
			.VerticalGap(MakeAttributeLambda([]() { return AcUiKitStyle::ButtonTextGap(); }))
			.MinLeadingWidth(MakeAttributeLambda([]()
			{
				return GAcUiConfirmationMinInlineQuestionWidth * AcUiPresentation::GetTextScale();
			}))
			.Leading()
			[
				QuestionText->TakeWidget()
			]
			.Trailing()
			[
				ActionsRow
			];
		SAssignNew(PromptPlate, SBorder)
			.BorderImage(&PromptPlateBrush)
			.BorderBackgroundColor(FLinearColor::White)
			.Padding(FMargin(AcUiKitMetrics::ConfirmationPaddingX, AcUiKitMetrics::ConfirmationPaddingY))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					PromptRow.ToSharedRef()
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(FMargin(0.0f, AcUiKitMetrics::ConfirmationPaddingY, 0.0f, 0.0f))
				[
					TextArea->TakeWidget()
				]
			];
		FocusScope->SetSlateContent(PromptPlate.ToSharedRef());
		Root->AddSlot()
			.AutoHeight()
			[
				FocusScope->TakeWidget()
			];
	}
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the prompt (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyContent();
	ApplyTheme();
	return Root;
}

void UAcUiConfirmation::ApplyContent()
{
	if (ContentBox.IsValid())
	{
		ContentBox->SetVisibility(bPending ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible);
	}
	if (FocusScope == nullptr)
	{
		return;
	}
	// Collapsed while nothing is asked, so tooling finds its buttons hidden too.
	FocusScope->SetVisibility(bPending ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	QuantityStepper->SetVisibility(bAskingQuantity ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	TextArea->SetVisibility(bAskingText ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	QuestionText->SetText(Question);
	ConfirmButton->SetRole(ConfirmRole);
	ConfirmButton->SetLabel(ConfirmLabel.IsEmpty() ? LOCTEXT("ConfirmationConfirm", "Confirm") : ConfirmLabel);
	ConfirmButton->SetPayload(Payload);
	CancelButton->SetLabel(CancelLabel.IsEmpty() ? LOCTEXT("ConfirmationCancel", "Cancel") : CancelLabel);
	CancelButton->SetPayload(Payload);
	if (PromptRow.IsValid())
	{
		PromptRow->Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void UAcUiConfirmation::ApplyTheme()
{
	if (QuestionText == nullptr)
	{
		return;
	}
	const AcUiKitStyle::FConfirmationPaint Paint = AcUiKitStyle::ResolveConfirmation(AcUiPresentation::IsHighContrast());
	PromptPlateBrush = AcUiKitStyle::MakeConfirmationPlate(Paint);
	QuestionText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud));
	QuestionText->SetColorAndOpacity(FSlateColor(Paint.Question));
	if (PromptPlate.IsValid())
	{
		PromptPlate->Invalidate(EInvalidateWidgetReason::LayoutAndVolatility);
	}
}

void UAcUiConfirmation::HandleConfirmClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload)
{
	(void)Button;
	(void)ButtonPayload;
	Confirm();
}

void UAcUiConfirmation::HandleCancelClicked(UAcUiButton& Button, const FAcUiPayload& ButtonPayload)
{
	(void)Button;
	(void)ButtonPayload;
	Dismiss();
}

TArray<UAcUiConfirmation*> UAcUiConfirmation::FindPending()
{
	TArray<UAcUiConfirmation*> Pending;
	for (const TWeakObjectPtr<UAcUiConfirmation>& Each : GPendingConfirmations)
	{
		if (Each.IsValid())
		{
			Pending.Add(Each.Get());
		}
	}
	return Pending;
}

bool UAcUiConfirmation::IsAnyPendingIn(const UWidgetTree& Tree)
{
	bool bAny = false;
	Tree.ForEachWidget([&bAny](UWidget* Widget)
	{
		const UAcUiConfirmation* Confirmation = Cast<UAcUiConfirmation>(Widget);
		bAny |= Confirmation != nullptr && Confirmation->IsPending();
	});
	return bAny;
}

int32 UAcUiConfirmation::DismissAllIn(const UWidgetTree& Tree)
{
	// Gathered first: a handler may rebuild part of the tree.
	TArray<UAcUiConfirmation*> Pending;
	Tree.ForEachWidget([&Pending](UWidget* Widget)
	{
		UAcUiConfirmation* Confirmation = Cast<UAcUiConfirmation>(Widget);
		if (Confirmation != nullptr && Confirmation->IsPending())
		{
			Pending.Add(Confirmation);
		}
	});
	int32 Dismissed = 0;
	for (UAcUiConfirmation* Confirmation : Pending)
	{
		Dismissed += Confirmation->Dismiss() ? 1 : 0;
	}
	return Dismissed;
}

void UAcUiConfirmation::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	for (UWidget* Widget : {static_cast<UWidget*>(QuestionText.Get()), static_cast<UWidget*>(QuantityStepper.Get()),
		static_cast<UWidget*>(TextArea.Get()),
		static_cast<UWidget*>(ConfirmButton.Get()), static_cast<UWidget*>(CancelButton.Get())})
	{
		if (Widget != nullptr)
		{
			Visitor(*Widget);
		}
	}
}

void UAcUiConfirmation::OnSlotAdded(UPanelSlot* InSlot)
{
	if (ContentBox.IsValid() && InSlot != nullptr && InSlot->Content != nullptr)
	{
		ContentBox->SetContent(InSlot->Content->TakeWidget());
	}
}

void UAcUiConfirmation::OnSlotRemoved(UPanelSlot* InSlot)
{
	(void)InSlot;
	if (ContentBox.IsValid())
	{
		ContentBox->SetContent(SNullWidget::NullWidget);
	}
}

void UAcUiConfirmation::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	ApplyContent();
	ApplyTheme();
}

void UAcUiConfirmation::ReleaseSlateResources(bool bReleaseChildren)
{
	if (GetCachedWidget().IsValid())
	{
		// Our Slate tree outlives this release (a window rebuilding its content from inside a click
		// took us out of our panel while the click's widget path holds the tree, and TakeWidget will
		// reuse it): keep the handles into it, as UAcUiSection does, until SAcUiKitRoot releases us.
		return;
	}
	Super::ReleaseSlateResources(bReleaseChildren);
	if (FocusScope != nullptr)
	{
		FocusScope->ReleaseSlateResources(bReleaseChildren);
	}
	for (UWidget* Control : {static_cast<UWidget*>(QuestionText.Get()), static_cast<UWidget*>(QuantityStepper.Get()),
		static_cast<UWidget*>(TextArea.Get()), static_cast<UWidget*>(ConfirmButton.Get()),
		static_cast<UWidget*>(CancelButton.Get())})
	{
		if (Control != nullptr)
		{
			Control->ReleaseSlateResources(bReleaseChildren);
		}
	}
	PromptPlate.Reset();
	PromptRow.Reset();
	ContentBox.Reset();
}

#if WITH_EDITOR
const FText UAcUiConfirmation::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
