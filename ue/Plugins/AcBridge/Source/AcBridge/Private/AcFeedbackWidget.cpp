#include "AcFeedbackWidget.h"

#include "AcFeedback.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiPanelRegistry.h"
#include "MattekarFeedbackSubsystem.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "Kit/AcUiKitStyle.h"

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
		"It includes your message, your game version and basic settings (graphics card, resolution, quality), whether "
		"you load Decal and which Decal plugins failed to load, and where you were in the game world. With the "
		"boxes ticked (they start ticked, the screenshot's only when one could be taken, and you can untick either), it also "
		"includes a screenshot of the game as it was when you opened this window and a short excerpt of the game's log. Before anything is sent, the excerpt has your "
		"account name, character names, password, IP "
		"addresses, server addresses, your Windows user name and chat removed. If Mattekar's Decal plugin host crashed "
		"in the last day, the log comes with a crash dump of that program: a copy of part of its memory, which "
		"is not filtered and may hold names or chat it was handling. If you say how to reach you, that is "
		"sent too, and kept on this computer for your next report. Reports are kept for up to 90 days. Nothing is sent "
		"unless you press Send.");
}

// A bug report without what we need to find it: the screenshot (when one could be taken) or the log.
static FText AttachWarning(const bool bScreenshotMissing, const bool bLogMissing)
{
	if (bScreenshotMissing && bLogMissing)
	{
		return LOCTEXT("AttachWarningBoth",
			"Without the screenshot and the log, we may not be able to find and fix this problem.");
	}
	if (bLogMissing)
	{
		return LOCTEXT("AttachWarningLog", "Without the log, we may not be able to find and fix this problem.");
	}
	return LOCTEXT("AttachWarningScreenshot", "Without a screenshot, we may not be able to find and fix this problem.");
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

		Scroll = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("FeedbackScroll"));
		Scroll->SetScrollbarThickness(FVector2D(AcUiKitStyle::ScrollBarThickness()));
		WindowChrome->AddChild(Scroll);
		UVerticalBox* Stack = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FeedbackStack"));
		Scroll->AddChild(Stack);

		KindStrip = Tree.ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("FeedbackKind"));
		KindStrip->SetStyle(EAcUiTabStripStyle::Segmented);
		KindStrip->SetLabels({LOCTEXT("KindFeedback", "Feedback"), LOCTEXT("KindBug", "Bug Report")});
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
		ScreenshotCheck->SetLabel(LOCTEXT("AttachScreenshot", "Attach a Screenshot"));
		// #10299: both start ticked, whatever the kind; after that they are the player's, and a switch of kind leaves them.
		ScreenshotCheck->SetIsChecked(true);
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
		LogCheck->SetLabel(LOCTEXT("AttachLog", "Attach Part of the Game's Log"));
		LogCheck->SetToolTipText(LOCTEXT("AttachLogTooltip",
			"The last few hundred lines, with names, addresses and chat removed, and a crash dump of the Decal plugin "
			"host if it crashed in the last day. It helps us find what went wrong."));
		LogCheck->SetIsChecked(true);
		LogCheck->OnPayloadCheckChanged().AddUObject(this, &UAcFeedbackWidget::HandleLogChanged);
		AddRow(*Stack, LogCheck);
		AttachWarningText = MakeWindowText(Tree, TEXT("FeedbackAttachWarning"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Caption, false);
		AcTextStyle::RegisterTextColor(AttachWarningText, AcTextStyle::EAcPaletteRole::Warning);
		AttachWarningText->SetVisibility(ESlateVisibility::Collapsed);
		AddRow(*Stack, AttachWarningText, 4.0f);

		ContactLabel = MakeWindowText(Tree, TEXT("FeedbackContactLabel"),
			LOCTEXT("ContactLabel", "May we contact you about this? (optional)"), AcTextStyle::EAcTextRole::Body, false);
		AddRow(*Stack, ContactLabel, 14.0f);
		ContactField = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("FeedbackContact"));
		ContactField->SetPlaceholder(LOCTEXT("ContactPlaceholder", "Email, Discord or Reddit Name"));
		ContactField->SetToolTipText(LOCTEXT("ContactTooltip",
			"Only if you'd like us to ask you more or tell you when it's fixed. Leave it empty to stay anonymous."));
		if (Feedback)
		{
			ContactField->SetText(FText::FromString(Feedback->GetRememberedContact()));
		}
		AddRow(*Stack, ContactField, 4.0f);

		PrivacyText =MakeWindowText(Tree, TEXT("FeedbackPrivacy"), PrivacyNote(), AcTextStyle::EAcTextRole::Caption, true);
		AddRow(*Stack, PrivacyText, 14.0f);

		// #7489: shown only after a send failed, at the foot of the window where the scroll brings it.
		UVerticalBox* Fallback = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("FeedbackFallback"));
		FallbackText = MakeWindowText(Tree, TEXT("FeedbackFallbackText"), FText::GetEmpty(), AcTextStyle::EAcTextRole::Body, false);
		AddRow(*Fallback, FallbackText, 0.0f);
		UHorizontalBox* FallbackActions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			TEXT("FeedbackFallbackActions"));
		SaveReportButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("FeedbackSaveReport"));
		SaveReportButton->SetRole(EAcUiButtonRole::Secondary);
		SaveReportButton->SetLabel(LOCTEXT("SaveReport", "Save Report"));
		SaveReportButton->SetTooltip(LOCTEXT("SaveReportTooltip",
			"Saves your report, with its screenshot and log, in a folder on this computer and opens it. The report's text "
			"is copied too, so you can paste it anywhere, such as Discord."), true);
		SaveReportButton->OnPayloadClicked().AddUObject(this, &UAcFeedbackWidget::HandleSaveReportClicked);
		if (UHorizontalBoxSlot* SaveSlot = FallbackActions->AddChildToHorizontalBox(SaveReportButton))
		{
			SaveSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), 0.0f));
			SaveSlot->SetVerticalAlignment(VAlign_Center);
		}
		PostIssueButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("FeedbackPostIssue"));
		PostIssueButton->SetRole(EAcUiButtonRole::Secondary);
		PostIssueButton->SetLabel(LOCTEXT("PostIssue", "Post on GitHub"));
		PostIssueButton->SetTooltip(LOCTEXT("PostIssueTooltip",
			"Opens a new issue on Mattekar's public GitHub page in your browser, with your message filled in. Anyone can "
			"read it. Your screenshot and log are saved on this computer too, for you to add if you choose."), true);
		PostIssueButton->OnPayloadClicked().AddUObject(this, &UAcFeedbackWidget::HandlePostIssueClicked);
		if (UHorizontalBoxSlot* PostSlot = FallbackActions->AddChildToHorizontalBox(PostIssueButton))
		{
			PostSlot->SetVerticalAlignment(VAlign_Center);
		}
		AddRow(*Fallback, FallbackActions, 8.0f);
		Fallback->SetVisibility(ESlateVisibility::Collapsed);
		FallbackBox = Fallback;
		AddRow(*Stack, Fallback, 14.0f);

		UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("FeedbackFooterActions"));
		CancelButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("FeedbackCancel"));
		CancelButton->SetRole(EAcUiButtonRole::Secondary);
		CancelButton->SetLabel(LOCTEXT("Cancel", "Cancel"));
		CancelButton->OnPayloadClicked().AddUObject(this, &UAcFeedbackWidget::HandleCancelClicked);
		const float BottomPad = AcUiKitStyle::FooterBottomExtra();
		if (UHorizontalBoxSlot* CancelSlot = Actions->AddChildToHorizontalBox(CancelButton))
		{
			CancelSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitStyle::ButtonGap(), BottomPad));
			CancelSlot->SetVerticalAlignment(VAlign_Center);
		}
		SendButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("FeedbackSend"));
		SendButton->SetRole(EAcUiButtonRole::Primary);
		SendButton->SetLabel(LOCTEXT("Send", "Send"));
		SendButton->OnPayloadClicked().AddUObject(this, &UAcFeedbackWidget::HandleSendClicked);
		if (UHorizontalBoxSlot* SendSlot = Actions->AddChildToHorizontalBox(SendButton))
		{
			SendSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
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
	StatusTone = EAcUiTone::Warning;
	bFallbackOffered = false;
	ApplyKind();
	Refresh();
}

void UAcFeedbackWidget::Refresh()
{
	if (!WindowChrome)
	{
		return;
	}
	if (Scroll)
	{
		// The theme's scroll bar, its width included (#7636): a presentation refresh lands here.
		AcUiKitStyle::ApplyScrollBar(*Scroll, AcUiPresentation::IsHighContrast());
	}
	const float Gap = AcUiKitStyle::ButtonGap();
	const float BottomPad = AcUiKitStyle::FooterBottomExtra();
	if (SaveReportButton)
	{
		if (UHorizontalBoxSlot* SaveSlot = Cast<UHorizontalBoxSlot>(SaveReportButton->Slot))
		{
			SaveSlot->SetPadding(FMargin(0.0f, 0.0f, Gap, 0.0f));
		}
	}
	if (CancelButton)
	{
		if (UHorizontalBoxSlot* CancelSlot = Cast<UHorizontalBoxSlot>(CancelButton->Slot))
		{
			CancelSlot->SetPadding(FMargin(0.0f, 0.0f, Gap, BottomPad));
		}
	}
	if (SendButton)
	{
		if (UHorizontalBoxSlot* SendSlot = Cast<UHorizontalBoxSlot>(SendButton->Slot))
		{
			SendSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
		}
	}
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	ApplyPreview();
	ApplySendState();
}

void UAcFeedbackWidget::ApplyKind()
{
	if (!PromptText)
	{
		return;
	}
	const bool bBug = Kind == EAcFeedbackKind::Bug;
	PromptText->SetText(bBug
		? LOCTEXT("PromptBug", "What happened, and what did you expect to happen?")
		: LOCTEXT("PromptFeedback", "What would you like to tell us?"));
	ApplyPreview();
	RequestLayoutSettle();
}

void UAcFeedbackWidget::ApplyAttachWarning()
{
	if (!AttachWarningText)
	{
		return;
	}
	// Only a bug report, and only for what the player could have attached: no warning for a screenshot that
	// couldn't be taken.
	const bool bBug = Kind == EAcFeedbackKind::Bug;
	const bool bScreenshotMissing = bBug && ScreenshotCheck && ScreenshotCheck->GetIsEnabled() && !ScreenshotCheck->IsChecked();
	const bool bLogMissing = bBug && !IsLogAttached();
	const bool bShow = bScreenshotMissing || bLogMissing;
	if (bShow)
	{
		AttachWarningText->SetText(AttachWarning(bScreenshotMissing, bLogMissing));
	}
	const ESlateVisibility WarningVisibility = bShow ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
	if (AttachWarningText->GetVisibility() != WarningVisibility)
	{
		AttachWarningText->SetVisibility(WarningVisibility);
		RequestLayoutSettle();
	}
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
	ApplyAttachWarning();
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
		WindowChrome->SetStatus(Status, StatusTone);
	}
	ApplyFallback();
}

void UAcFeedbackWidget::ApplyFallback()
{
	if (!FallbackBox || !PostIssueButton)
	{
		return;
	}
	const bool bShow = bFallbackOffered && Feedback && Feedback->HasUnsentReport();
	const ESlateVisibility BoxVisibility = bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
	// The issue page is offered only where one is configured.
	const ESlateVisibility PostVisibility = bShow && Feedback->CanOpenIssue() ? ESlateVisibility::Visible
		: ESlateVisibility::Collapsed;
	if (PostIssueButton->GetVisibility() != PostVisibility)
	{
		PostIssueButton->SetVisibility(PostVisibility);
	}
	if (FallbackBox->GetVisibility() != BoxVisibility)
	{
		FallbackBox->SetVisibility(BoxVisibility);
		RequestLayoutSettle();
		if (bShow && Scroll)
		{
			Scroll->ScrollToEnd();
		}
	}
}

void UAcFeedbackWidget::SetStatus(const FText& Text, const EAcUiTone Tone)
{
	Status = Text;
	StatusTone = Tone;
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
		Text = LOCTEXT("NetworkError", "Couldn't reach the report service.");
		break;
	}
	Status = Text;
	StatusTone = EAcUiTone::Warning;
	// #7489: a report built but not taken is the player's to keep or post another way.
	bFallbackOffered = Result == EAcFeedbackSendResult::NetworkError || Result == EAcFeedbackSendResult::Refused ||
		Result == EAcFeedbackSendResult::TooLarge;
	if (FallbackText)
	{
		FallbackText->SetText(Result == EAcFeedbackSendResult::NetworkError
			? LOCTEXT("FallbackBlocked",
				"Something on this computer or network may be blocking it: an ad blocker, a filter on your network such as "
				"Pi-hole, a firewall, or your antivirus's web protection. You can try again, or keep your report and send "
				"it another way.")
			: LOCTEXT("FallbackOther", "You can keep your report and send it another way."));
	}
	ApplySendState();
}

bool UAcFeedbackWidget::IsFallbackShown() const
{
	return FallbackBox && FallbackBox->GetVisibility() != ESlateVisibility::Collapsed;
}

FText UAcFeedbackWidget::GetFallbackText() const
{
	return IsFallbackShown() && FallbackText ? FallbackText->GetText() : FText::GetEmpty();
}

void UAcFeedbackWidget::HandleSaveReportClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	FString Folder;
	if (Feedback && Feedback->SaveUnsentReport(Folder))
	{
		SetStatus(LOCTEXT("Saved", "Your report is saved in the folder that opened, and its text is copied."), EAcUiTone::Muted);
	}
	else
	{
		SetStatus(LOCTEXT("NotSaved", "Your report couldn't be saved."), EAcUiTone::Warning);
	}
}

void UAcFeedbackWidget::HandlePostIssueClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	bool bSaved = false;
	if (Feedback && Feedback->OpenIssueForUnsentReport(bSaved))
	{
		if (bSaved)
		{
			SetStatus(LOCTEXT("IssueOpened",
				"GitHub opened in your browser. Your screenshot and log are in the folder that opened, to add if you choose."),
				EAcUiTone::Muted);
		}
		else
		{
			SetStatus(LOCTEXT("IssueOpenedNotSaved",
				"GitHub opened in your browser, but your screenshot and log couldn't be saved."), EAcUiTone::Warning);
		}
	}
	else
	{
		SetStatus(LOCTEXT("IssueNotOpened", "Your browser couldn't be opened. Try Save Report instead."), EAcUiTone::Warning);
	}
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

FString UAcFeedbackWidget::GetContact() const
{
	return ContactField ? ContactField->GetText().ToString() : FString();
}

bool UAcFeedbackWidget::IsAttachWarningShown() const
{
	return AttachWarningText && AttachWarningText->GetVisibility() != ESlateVisibility::Collapsed;
}

FText UAcFeedbackWidget::GetAttachWarningText() const
{
	return IsAttachWarningShown() ? AttachWarningText->GetText() : FText::GetEmpty();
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
	(void)bChecked;
	ApplyPreview();
}

void UAcFeedbackWidget::HandleLogChanged(UAcUiCheckBox& CheckBox, const bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)bChecked;
	(void)Payload;
	ApplyAttachWarning();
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
	StatusTone = EAcUiTone::Warning;
	bFallbackOffered = false;
	Feedback->SendFromWindow(Kind, GetMessage(), GetContact(), IsScreenshotAttached(), IsLogAttached());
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
