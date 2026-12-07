#include "AcFeedbackWidget.h"

#include "AcFeedback.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "MattekarFeedbackSubsystem.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"

#define LOCTEXT_NAMESPACE "MattekarFeedback"

static const FName GAcFeedbackPanelId(TEXT("Feedback"));
/** The registry's sizes when its row is missing (never in practice). */
static const FVector2D GAcFeedbackFallbackSize(520.0, 690.0);
static const FVector2D GAcFeedbackFallbackMinimum(440.0, 500.0);
/** The text area's height: room for a short paragraph before it scrolls. */
static constexpr float GAcFeedbackMessageHeight = 150.0f;
/** The screenshot preview's height; its width follows the picture. */
static constexpr float GAcFeedbackPreviewHeight = 132.0f;
static constexpr float GAcFeedbackRowGap = 8.0f;

// The note the window shows (docs/packaging.md "Player feedback" keeps the same words).
static FText PrivacyNote()
{
	return LOCTEXT("Privacy",
		"Your report goes to the Mattekar developers through Sentry, the service that also receives crash reports. "
		"It includes your message, your game version and basic settings (graphics card, resolution, quality), and "
		"where you were in the game world. If you tick the boxes, it also includes a screenshot of the game as it was "
		"when you opened this window and a short excerpt of the game's log. Before anything is sent, the excerpt has "
		"your account name, character names, password, IP addresses, server addresses, your Windows user name and "
		"chat removed. Reports are kept for up to 90 days. Nothing is sent unless you press Send.");
}

static UTextBlock* MakeWindowText(UWidgetTree& Tree, const TCHAR* Name, const FText& Text, AcTextStyle::EAcTextRole Role,
	bool bMuted)
{
	UTextBlock* Block = AcTextStyle::MakeText(&Tree, FName(Name), Text, Role, AcTextStyle::EAcTextSurface::Hud);
	Block->SetAutoWrapText(true);
	if (bMuted)
	{
		AcTextStyle::RegisterTextColor(Block, AcTextStyle::EAcPaletteRole::TextMuted);
	}
	return Block;
}

static void AddRow(UVerticalBox& Stack, UWidget* Widget, float Above = GAcFeedbackRowGap)
{
	if (UVerticalBoxSlot* Slot = Stack.AddChildToVerticalBox(Widget))
	{
		Slot->SetPadding(FMargin(0.0f, Above, 0.0f, 0.0f));
		Slot->SetHorizontalAlignment(HAlign_Fill);
	}
}

UAcFeedbackWidget::UAcFeedbackWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = GAcFeedbackPanelId;
	Kind = EAcFeedbackKind::Feedback;
}

TSharedRef<SWidget> UAcFeedbackWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("FeedbackCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcFeedbackPanelId);
		const FVector2D DefaultSize = Descriptor && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcFeedbackFallbackSize;
		const FVector2D MinSize = Descriptor && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : GAcFeedbackFallbackMinimum;
		Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("FeedbackFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			FrameSlot->SetAnchors(FAnchors(0.5f, 0.5f));
			FrameSlot->SetAlignment(FVector2D(0.5, 0.5));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("FeedbackWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Send Feedback"));
		Frame->AddChild(WindowChrome);

		UScrollBox* Scroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("FeedbackScroll"));
		Scroll->SetScrollbarThickness(FVector2D(AcUiKitMetrics::ListScrollBarThickness));
		WindowChrome->AddChild(Scroll);
		UVerticalBox* Stack = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FeedbackStack"));
		Scroll->AddChild(Stack);

		KindStrip = Tree.ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("FeedbackKind"));
		KindStrip->SetStyle(EAcUiTabStripStyle::Segmented);
		KindStrip->SetLabels({LOCTEXT("KindFeedback", "Feedback"), LOCTEXT("KindBug", "Bug report")});
		KindStrip->OnTabSelected.AddUniqueDynamic(this, &UAcFeedbackWidget::HandleKindSelected);
		AddRow(*Stack, KindStrip, 0.0f);

		PromptText = MakeWindowText(Tree, TEXT("FeedbackPrompt"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Body, false);
		AddRow(*Stack, PromptText, 10.0f);
		USizeBox* MessageBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("FeedbackMessageBox"));
		MessageBox->SetHeightOverride(GAcFeedbackMessageHeight);
		MessageArea = Tree.ConstructWidget<UAcUiTextArea>(UAcUiTextArea::StaticClass(), TEXT("FeedbackMessage"));
		MessageArea->OnTextChanged.AddUniqueDynamic(this, &UAcFeedbackWidget::HandleMessageChanged);
		MessageBox->AddChild(MessageArea);
		AddRow(*Stack, MessageBox, 4.0f);
		CountText = MakeWindowText(Tree, TEXT("FeedbackCount"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Caption, true);
		CountText->SetJustification(ETextJustify::Right);
		AddRow(*Stack, CountText, 2.0f);

		ScreenshotCheck = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("FeedbackAttachScreenshot"));
		ScreenshotCheck->SetLabel(LOCTEXT("AttachScreenshot", "Attach a screenshot"));
		ScreenshotCheck->OnPayloadCheckChanged().AddUObject(this, &UAcFeedbackWidget::HandleScreenshotChanged);
		AddRow(*Stack, ScreenshotCheck);
		PreviewBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("FeedbackScreenshotPreviewBox"));
		PreviewBox->SetHeightOverride(GAcFeedbackPreviewHeight);
		PreviewImage = Tree.ConstructWidget<UImage>(UImage::StaticClass(), TEXT("FeedbackScreenshotPreview"));
		PreviewImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		PreviewBox->AddChild(PreviewImage);
		if (UVerticalBoxSlot* PreviewSlot = Stack->AddChildToVerticalBox(PreviewBox))
		{
			PreviewSlot->SetPadding(FMargin(24.0f, 4.0f, 0.0f, 0.0f));
			PreviewSlot->SetHorizontalAlignment(HAlign_Left);
		}

		LogCheck = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("FeedbackAttachLog"));
		LogCheck->SetLabel(LOCTEXT("AttachLog", "Attach part of the game's log"));
		LogCheck->SetToolTipText(LOCTEXT("AttachLogTooltip",
			"The last few hundred lines, with names, addresses and chat removed. It helps us find what went wrong."));
		AddRow(*Stack, LogCheck);

		PrivacyText = MakeWindowText(Tree, TEXT("FeedbackPrivacy"), PrivacyNote(), AcTextStyle::EAcTextRole::Caption, true);
		AddRow(*Stack, PrivacyText, 14.0f);

		UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("FeedbackFooterActions"));
		CancelButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("FeedbackCancel"));
		CancelButton->SetRole(EAcUiButtonRole::Secondary);
		CancelButton->SetLabel(LOCTEXT("Cancel", "Cancel"));
		CancelButton->OnPayloadClicked().AddUObject(this, &UAcFeedbackWidget::HandleCancelClicked);
		if (UHorizontalBoxSlot* CancelSlot = Actions->AddChildToHorizontalBox(CancelButton))
		{
			CancelSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitMetrics::ConfirmationButtonGap, 0.0f));
			CancelSlot->SetVerticalAlignment(VAlign_Center);
		}
		SendButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("FeedbackSend"));
		SendButton->SetRole(EAcUiButtonRole::Primary);
		SendButton->SetLabel(LOCTEXT("Send", "Send"));
		SendButton->OnPayloadClicked().AddUObject(this, &UAcFeedbackWidget::HandleSendClicked);
		if (UHorizontalBoxSlot* SendSlot = Actions->AddChildToHorizontalBox(SendButton))
		{
			SendSlot->SetVerticalAlignment(VAlign_Center);
		}
		WindowChrome->SetFooterActions(Actions);
		ApplyKind();
	}
	return Super::RebuildWidget();
}

void UAcFeedbackWidget::NativeConstruct()
{
	Super::NativeConstruct();
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Refresh(); });
	Refresh();
	RequestLayoutSettle();
}

void UAcFeedbackWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	Super::NativeDestruct();
}

void UAcFeedbackWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// The wait between reports counts down: Send comes back on by itself.
	if (Feedback)
	{
		bool bDailyLimit = false;
		if (Feedback->GetSecondsUntilAllowed(bDailyLimit) != ShownWaitSeconds || Feedback->IsSending() != bShownSending)
		{
			ApplySendState();
		}
	}
}

void UAcFeedbackWidget::Begin(const EAcFeedbackKind InKind, const FString& Message)
{
	Kind = InKind;
	if (KindStrip)
	{
		KindStrip->SetSelectedIndex(Kind == EAcFeedbackKind::Bug ? 1 : 0);
	}
	if (MessageArea && !Message.IsEmpty())
	{
		MessageArea->SetText(FText::FromString(Message.Left(AcFeedback::MaximumMessageLength)));
	}
	Status = FText::GetEmpty();
	ApplyKind();
	Refresh();
}

void UAcFeedbackWidget::Refresh()
{
	if (!WindowChrome)
	{
		return;
	}
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	ApplyPreview();
	ApplySendState();
}

void UAcFeedbackWidget::ApplyKind()
{
	if (!PromptText || !LogCheck)
	{
		return;
	}
	const bool bBug = Kind == EAcFeedbackKind::Bug;
	PromptText->SetText(bBug
		? LOCTEXT("PromptBug", "What happened, and what did you expect to happen?")
		: LOCTEXT("PromptFeedback", "What would you like to tell us?"));
	// A bug report needs the log far more often than an idea does.
	LogCheck->SetIsChecked(bBug);
	RequestLayoutSettle();
}

void UAcFeedbackWidget::ApplyPreview()
{
	if (!ScreenshotCheck || !PreviewBox || !PreviewImage)
	{
		return;
	}
	const AcFeedback::FScreenshot* Shot = Feedback ? Feedback->GetScreenshot() : nullptr;
	ScreenshotCheck->SetIsEnabled(Shot != nullptr);
	ScreenshotCheck->SetToolTipText(Shot ? LOCTEXT("ScreenshotTooltip", "The game as it was when you opened this window.")
		: LOCTEXT("NoScreenshot", "A screenshot couldn't be taken."));
	if (!Shot)
	{
		ScreenshotCheck->SetIsChecked(false);
	}
	if (Shot && !PreviewTexture)
	{
		// A fresh window starts with the player's last screenshot choice; later passes keep what they ticked.
		ScreenshotCheck->SetIsChecked(Feedback->WantsScreenshot());
		PreviewTexture = FImageUtils::CreateTexture2DFromImage(FImageView(Shot->Pixels.GetData(), Shot->Size.X, Shot->Size.Y));
		if (PreviewTexture)
		{
			PreviewImage->SetBrushFromTexture(PreviewTexture);
			const float Width = GAcFeedbackPreviewHeight * Shot->Size.X / FMath::Max(1, Shot->Size.Y);
			PreviewImage->SetDesiredSizeOverride(FVector2D(Width, GAcFeedbackPreviewHeight));
			PreviewBox->SetWidthOverride(Width);
		}
	}
	const bool bShow = Shot && PreviewTexture && ScreenshotCheck->IsChecked();
	const ESlateVisibility PreviewVisibility = bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
	if (PreviewBox->GetVisibility() != PreviewVisibility)
	{
		PreviewBox->SetVisibility(PreviewVisibility);
		RequestLayoutSettle();
	}
}

void UAcFeedbackWidget::ApplySendState()
{
	if (!SendButton || !CountText || !MessageArea)
	{
		return;
	}
	const FString Message = GetMessage();
	const int32 Length = Message.TrimStartAndEnd().Len();
	CountText->SetText(FText::Format(LOCTEXT("Count", "{0} of {1} characters"), FText::AsNumber(Length),
		FText::AsNumber(AcFeedback::MaximumMessageLength)));
	bool bDailyLimit = false;
	ShownWaitSeconds = Feedback ? Feedback->GetSecondsUntilAllowed(bDailyLimit) : 0;
	bShownSending = Feedback && Feedback->IsSending();
	const FText Invalid = AcFeedback::ValidateMessage(Message);
	FText Reason;
	if (!Feedback)
	{
		Reason = LOCTEXT("Unavailable", "Feedback can't be sent from this version of the game.");
	}
	else if (bShownSending)
	{
		Reason = LOCTEXT("Sending", "Sending your report...");
	}
	else if (bDailyLimit)
	{
		Reason = FText::Format(LOCTEXT("DailyLimit", "You've reached today's limit of {0} reports. You can send more tomorrow."),
			FText::AsNumber(AcFeedback::MaximumSendsPerDay));
	}
	else if (ShownWaitSeconds > 0)
	{
		Reason = FText::Format(LOCTEXT("Wait", "You can send another report in {0} {0}|plural(one=second,other=seconds)."),
			FText::AsNumber(ShownWaitSeconds));
	}
	else if (!Invalid.IsEmpty())
	{
		Reason = Invalid;
	}
	SendButton->SetIsEnabled(Reason.IsEmpty());
	SendButton->SetTooltip(Reason.IsEmpty() ? LOCTEXT("SendTooltip", "Send this report to the Mattekar developers.") : Reason, true);
	MessageArea->SetIsReadOnly(bShownSending);
	if (bShownSending)
	{
		WindowChrome->SetStatus(LOCTEXT("Sending", "Sending your report..."), EAcUiTone::Muted);
	}
	else
	{
		WindowChrome->SetStatus(Status, EAcUiTone::Warning);
	}
}

void UAcFeedbackWidget::SetStatus(const FText& Text, const EAcUiTone Tone)
{
	Status = Text;
	if (WindowChrome)
	{
		WindowChrome->SetStatus(Text, Tone);
	}
}

void UAcFeedbackWidget::ShowSendResult(const EAcFeedbackSendResult Result)
{
	FText Text;
	switch (Result)
	{
	case EAcFeedbackSendResult::Sent:
		break;
	case EAcFeedbackSendResult::Unavailable:
		Text = LOCTEXT("Unavailable", "Feedback can't be sent from this version of the game.");
		break;
	case EAcFeedbackSendResult::InvalidMessage:
		Text = AcFeedback::ValidateMessage(GetMessage());
		break;
	case EAcFeedbackSendResult::TooSoon:
		Text = LOCTEXT("TooSoon", "Please wait a little before sending another report.");
		break;
	case EAcFeedbackSendResult::TooLarge:
		Text = LOCTEXT("TooLarge", "The report is too large to send. Try it without the screenshot.");
		break;
	case EAcFeedbackSendResult::Busy:
		Text = LOCTEXT("Busy", "A report is already on its way.");
		break;
	case EAcFeedbackSendResult::Refused:
		Text = LOCTEXT("Refused", "The report service didn't take your report. Try again later.");
		break;
	case EAcFeedbackSendResult::NetworkError:
		Text = LOCTEXT("NetworkError", "Couldn't reach the report service. Check your connection and try again.");
		break;
	}
	Status = Text;
	ApplySendState();
}

FString UAcFeedbackWidget::GetMessage() const
{
	return MessageArea ? MessageArea->GetText().ToString() : FString();
}

bool UAcFeedbackWidget::IsScreenshotAttached() const
{
	return ScreenshotCheck && ScreenshotCheck->GetIsEnabled() && ScreenshotCheck->IsChecked();
}

bool UAcFeedbackWidget::IsLogAttached() const
{
	return LogCheck && LogCheck->IsChecked();
}

FText UAcFeedbackWidget::GetStatusText() const
{
	return WindowChrome ? WindowChrome->GetStatus() : FText::GetEmpty();
}

void UAcFeedbackWidget::HandleKindSelected(const int32 Index)
{
	Kind = Index == 1 ? EAcFeedbackKind::Bug : EAcFeedbackKind::Feedback;
	ApplyKind();
}

void UAcFeedbackWidget::HandleMessageChanged(const FText& Text)
{
	// The area keeps no more than a report carries.
	const FString Value = Text.ToString();
	if (Value.Len() > AcFeedback::MaximumMessageLength)
	{
		MessageArea->SetText(FText::FromString(Value.Left(AcFeedback::MaximumMessageLength)));
	}
	ApplySendState();
}

void UAcFeedbackWidget::HandleScreenshotChanged(UAcUiCheckBox& CheckBox, const bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	if (Feedback)
	{
		Feedback->RememberScreenshotChoice(bChecked);
	}
	ApplyPreview();
}

void UAcFeedbackWidget::HandleSendClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (!Feedback)
	{
		return;
	}
	Status = FText::GetEmpty();
	Feedback->SendFromWindow(Kind, GetMessage(), IsScreenshotAttached(), IsLogAttached());
	ApplySendState();
}

void UAcFeedbackWidget::HandleCancelClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Feedback)
	{
		Feedback->CloseWindow();
	}
}

#undef LOCTEXT_NAMESPACE
