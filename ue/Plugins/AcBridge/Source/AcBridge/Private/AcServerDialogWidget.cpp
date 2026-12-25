#include "AcServerDialogWidget.h"

#include "AcCore/AcUiDialog.h"
#include "AcGamepadWindow.h"
#include "AcRetailDialogSurface.h"
#include "AcServerDialogDomain.h"
#include "AcSocialWidgetParts.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinPanel.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarServerDialog"

/** The plate's width: the welcome line on four lines, never wider than the centre-screen lines. */
static constexpr float GAcServerDialogMinWidth = 320.0f;
static constexpr float GAcServerDialogMaxWidth = 460.0f;
/** Minimum inset kept between the dialog plate and the viewport edges, in layout units. */
static constexpr float GAcServerDialogScreenMargin = 16.0f;
static constexpr float GAcServerDialogMinTextHeight = 40.0f;

UAcServerDialogWidget::UAcServerDialogWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("ServerDialog");
	SetIsFocusable(false);
}

TSharedRef<SWidget> UAcServerDialogWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		using namespace AcSocialWidgetParts;
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		Plate = AcTextStyle::MakePanel(WidgetTree, TEXT("ServerDialogPlate"), AcTextStyle::Panel(), FMargin(16.0f, 12.0f),
			UAcUiSkinPanel::StaticClass());
		Plate->SetVisibility(ESlateVisibility::Visible);
		if (UCanvasPanelSlot* PlateSlot = Canvas->AddChildToCanvas(Plate))
		{
			PlateSlot->SetAnchors(FAnchors(0.5f, VerticalAnchor));
			PlateSlot->SetAlignment(FVector2D(0.5, 0.5));
			PlateSlot->SetPosition(FVector2D::ZeroVector);
			PlateSlot->SetAutoSize(true);
		}
		SetHudReportFrame(Plate);

		WidthBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ServerDialogWidth"));
		WidthBox->SetMinDesiredWidth(GAcServerDialogMinWidth);
		WidthBox->SetMaxDesiredWidth(GAcServerDialogMaxWidth);
		WidthBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Plate->SetContent(WidthBox);

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ServerDialogStack"));
		Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidthBox->AddChild(Stack);

		// Long notices scroll inside a height-bounded box so the plate stays inside the viewport and buttons stay visible.
		TextBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ServerDialogTextBox"));
		TextBox->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* TextSlot = Stack->AddChildToVerticalBox(TextBox))
		{
			TextSlot->SetHorizontalAlignment(HAlign_Fill);
			TextSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
		}

		DialogScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("ServerDialogScroll"));
		DialogScroll->SetOrientation(Orient_Vertical);
		DialogScroll->SetAlwaysShowScrollbar(false);
		DialogScroll->SetScrollBarVisibility(ESlateVisibility::Collapsed);
		DialogScroll->SetScrollbarPadding(FMargin(0.0f));
		DialogScroll->SetAnimateWheelScrolling(false);
		DialogScroll->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);

		DialogText = MakeText(WidgetTree, TEXT("ServerDialogText"), FText::GetEmpty());
		DialogText->SetJustification(ETextJustify::Center);
		DialogText->SetVisibility(ESlateVisibility::HitTestInvisible);
		// Short dialogs hold DialogText directly in TextBox (zero extra ScrollBox height/padding); UpdateViewportBounds
		// wraps it in DialogScroll only when the wrapped text exceeds the viewport budget.
		TextBox->SetContent(DialogText);

		ButtonsRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			TEXT("ServerDialogButtons"));
		ButtonsRow->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* ButtonsSlot = Stack->AddChildToVerticalBox(ButtonsRow))
		{
			ButtonsSlot->SetHorizontalAlignment(HAlign_Center);
		}
		AcceptButton = MakeButton(WidgetTree, TEXT("ServerDialogAccept"), LOCTEXT("Ok", "OK"), EAcUiButtonRole::Primary);
		DeclineButton = MakeButton(WidgetTree, TEXT("ServerDialogDecline"), LOCTEXT("No", "No"));
		AddButton(ButtonsRow, AcceptButton);
		AddButton(ButtonsRow, DeclineButton);
		AcceptButton->OnClicked.AddUniqueDynamic(this, &UAcServerDialogWidget::HandleAccept);
		DeclineButton->OnClicked.AddUniqueDynamic(this, &UAcServerDialogWidget::HandleDecline);
		bApplied = false;
	}
	ApplyThemeSpacing();
	ApplyDialog();
	SetVisibility(bShowing ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	return Super::RebuildWidget();
}

void UAcServerDialogWidget::ApplyThemeSpacing()
{
	if (DialogText && DeclineButton)
	{
		AcSocialWidgetParts::ApplyQuestionStyle(*DialogText, *DeclineButton);
	}
	const FAcUiThemeSizes& Sizes = AcUiTheme::Get().Refs.Size;
	if (Plate)
	{
		const float PadX = Sizes.QuestionPaddingX > 0.0f ? Sizes.QuestionPaddingX : 16.0f;
		const float PadY = Sizes.QuestionPaddingY > 0.0f ? Sizes.QuestionPaddingY : 12.0f;
		Plate->SetPadding(FMargin(PadX, PadY));
	}
	if (TextBox)
	{
		if (UVerticalBoxSlot* TextSlot = Cast<UVerticalBoxSlot>(TextBox->Slot))
		{
			const float Gap = Sizes.ButtonTextGap > 0.0f ? Sizes.ButtonTextGap : 8.0f;
			TextSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, Gap));
		}
	}
	if (DialogScroll)
	{
		AcUiKitStyle::ApplyScrollBar(*DialogScroll, AcUiPresentation::IsHighContrast(), EAcUiSurface::Panel);
	}
	const FMargin ButtonPadding = Sizes.ButtonGap > 0.0f
		? FMargin(Sizes.ButtonGap * 0.5f, 0.0f)
		: FMargin(AcSocialWidgetParts::ButtonGap);
	for (UAcUiButton* Button : {AcceptButton.Get(), DeclineButton.Get()})
	{
		if (Button)
		{
			if (UHorizontalBoxSlot* ButtonSlot = Cast<UHorizontalBoxSlot>(Button->Slot))
			{
				ButtonSlot->SetPadding(ButtonPadding);
			}
		}
	}
}

void UAcServerDialogWidget::ShowDialog(bool bShow, const FString& InText, bool bInQuestion)
{
	if (bShow)
	{
		ShownSerial += !bShowing || Text != InText || bQuestion != bInQuestion ? 1 : 0;
		Text = InText;
		bQuestion = bInQuestion;
		ApplyDialog();
	}
	if (bShow != bShowing)
	{
		bShowing = bShow;
		SetVisibility(bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		if (bShow)
		{
			// DPI may have changed while hidden, independently of the theme.
			ApplyThemeSpacing();
			RequestLayoutSettle();
		}
	}
	SyncPointerBlocker();
}

bool UAcServerDialogWidget::DescribeGamepadQuestion(FAcGamepadQuestion& Out) const
{
	const UAcUiButton* Safe = bQuestion ? DeclineButton : AcceptButton;
	if (!bShowing || !Plate || !Safe || !Domain)
	{
		return false;
	}
	Out.Serial = ShownSerial;
	Out.Root = Plate->GetCachedWidget();
	Out.Safe = Safe->GetCachedWidget();
	Out.DeclineLabel = bQuestion ? LOCTEXT("No", "No") : LOCTEXT("Ok", "OK");
	Out.Decline = [Weak = TWeakObjectPtr<UAcServerDialogDomain>(Domain)]()
	{
		if (UAcServerDialogDomain* Asking = Weak.Get())
		{
			Asking->Answer(false);
		}
	};
	Out.bNotice = !bQuestion;
	Out.bCancelDeclines = true;
	return true;
}

void UAcServerDialogWidget::NativeConstruct()
{
	Super::NativeConstruct();
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { ApplyThemeSpacing(); });
	ApplyThemeSpacing();
	SyncPointerBlocker();
}

void UAcServerDialogWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (Plate && bBlockerRegistered)
	{
		UnregisterHudPointerBlocker(Plate);
	}
	bBlockerRegistered = false;
	Super::NativeDestruct();
}

void UAcServerDialogWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (bShowing)
	{
		UpdateViewportBounds(MyGeometry.GetLocalSize());
	}
	SyncPointerBlocker();
}

void UAcServerDialogWidget::UpdateViewportBounds(const FVector2D& ViewportSize)
{
	if (!Plate || !WidthBox || !TextBox || !DialogScroll || !DialogText ||
		ViewportSize.X <= 1.0 || ViewportSize.Y <= 1.0)
	{
		return;
	}
	const float AvailableWidth = FMath::Max(120.0f, static_cast<float>(ViewportSize.X) - 2.0f * GAcServerDialogScreenMargin);
	const float AvailableHeight = FMath::Max(120.0f, static_cast<float>(ViewportSize.Y) - 2.0f * GAcServerDialogScreenMargin);
	const FMargin PlatePad = Plate->GetPadding();
	const float PadX = PlatePad.Left + PlatePad.Right;
	const float PadY = PlatePad.Top + PlatePad.Bottom;

	const float MaxContentWidth = FMath::Max(80.0f, FMath::Min(GAcServerDialogMaxWidth, AvailableWidth - PadX));
	const float MinContentWidth = FMath::Min(GAcServerDialogMinWidth, MaxContentWidth);
	bool bLayoutChanged = false;
	if (!FMath::IsNearlyEqual(WidthBox->GetMaxDesiredWidth(), MaxContentWidth, 0.5f))
	{
		WidthBox->SetMaxDesiredWidth(MaxContentWidth);
		bLayoutChanged = true;
	}
	if (!FMath::IsNearlyEqual(WidthBox->GetMinDesiredWidth(), MinContentWidth, 0.5f))
	{
		WidthBox->SetMinDesiredWidth(MinContentWidth);
		bLayoutChanged = true;
	}

	float TextGap = 8.0f;
	if (const UVerticalBoxSlot* TextSlot = Cast<UVerticalBoxSlot>(TextBox->Slot))
	{
		TextGap = TextSlot->GetPadding().Bottom;
	}
	float ButtonsHeight = ButtonsRow ? static_cast<float>(ButtonsRow->GetDesiredSize().Y) : 0.0f;
	if (ButtonsHeight <= 0.5f)
	{
		ForceLayoutPrepass();
		ButtonsHeight = ButtonsRow ? static_cast<float>(ButtonsRow->GetDesiredSize().Y) : 36.0f;
	}
	const float MaxTextHeight = FMath::Max(GAcServerDialogMinTextHeight,
		AvailableHeight - PadY - TextGap - ButtonsHeight);
	if (!FMath::IsNearlyEqual(TextBox->GetMaxDesiredHeight(), MaxTextHeight, 0.5f))
	{
		TextBox->SetMaxDesiredHeight(MaxTextHeight);
		bLayoutChanged = true;
	}

	const float TextHeight = static_cast<float>(DialogText->GetDesiredSize().Y);
	const bool bNeedsScroll = TextHeight > MaxTextHeight + 0.5f;
	const bool bIsScrolling = DialogScroll->GetParent() == TextBox;
	if (bNeedsScroll != bIsScrolling)
	{
		TextBox->ClearChildren();
		DialogScroll->ClearChildren();
		if (bNeedsScroll)
		{
			DialogScroll->SetScrollBarVisibility(ESlateVisibility::Visible);
			AcUiKitStyle::ApplyScrollBar(*DialogScroll, AcUiPresentation::IsHighContrast(), EAcUiSurface::Panel);
			if (UScrollBoxSlot* ScrollTextSlot = Cast<UScrollBoxSlot>(DialogScroll->AddChild(DialogText)))
			{
				ScrollTextSlot->SetHorizontalAlignment(HAlign_Fill);
			}
			TextBox->SetContent(DialogScroll);
			DialogScroll->ScrollToStart();
		}
		else
		{
			DialogScroll->SetScrollBarVisibility(ESlateVisibility::Collapsed);
			TextBox->SetContent(DialogText);
		}
		bLayoutChanged = true;
	}
	if (bLayoutChanged)
	{
		ForceLayoutPrepass();
	}

	if (UCanvasPanelSlot* PlateSlot = Cast<UCanvasPanelSlot>(Plate->Slot))
	{
		const float PlateHeight = FMath::Min(AvailableHeight, static_cast<float>(Plate->GetDesiredSize().Y));
		const double HalfHeight = static_cast<double>(PlateHeight) * 0.5;
		const double NaturalCenterY = ViewportSize.Y * static_cast<double>(VerticalAnchor);
		const double MinCenterY = static_cast<double>(GAcServerDialogScreenMargin) + HalfHeight;
		const double MaxCenterY = ViewportSize.Y - static_cast<double>(GAcServerDialogScreenMargin) - HalfHeight;
		const double ClampedCenterY = MinCenterY <= MaxCenterY
			? FMath::Clamp(NaturalCenterY, MinCenterY, MaxCenterY)
			: ViewportSize.Y * 0.5;
		const double OffsetY = ClampedCenterY - NaturalCenterY;
		if (!FMath::IsNearlyEqual(PlateSlot->GetPosition().Y, OffsetY, 0.5))
		{
			PlateSlot->SetPosition(FVector2D(0.0, OffsetY));
		}
	}
}

void UAcServerDialogWidget::SyncPointerBlocker()
{
	if (!Plate)
	{
		return;
	}
	// ShowHUD's hide and a collapsed prompt both drop it.
	const bool bShown = bShowing && IsEffectivelyShown();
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

bool UAcServerDialogWidget::IsPointerBlockerRegisteredForTesting() const
{
	return Plate && IsHudPointerBlockerRegistered(Plate);
}

void UAcServerDialogWidget::ApplyDialog()
{
	if (!DialogText || !AcceptButton || !DeclineButton ||
		(bApplied && Text == ShownText && bQuestion == bShownQuestion))
	{
		return;
	}
	const bool bWordsChanged = !bApplied || Text != ShownText;
	DialogText->SetText(FText::FromString(Text));
	if (bWordsChanged && DialogScroll)
	{
		DialogScroll->ScrollToStart();
	}
	AcceptButton->SetLabel(bQuestion ? LOCTEXT("Yes", "Yes") : LOCTEXT("Ok", "OK"));
	DeclineButton->SetVisibility(bQuestion ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	ShownText = Text;
	bShownQuestion = bQuestion;
	bApplied = true;
	if (bWordsChanged && bShowing)
	{
		RequestLayoutSettle();
	}
}

void UAcServerDialogWidget::SyncRetailDialog(UAcRetailUiDomain* Host, const IAcOriginalViewUiAppearance* Appearance)
{
	if (!RetailDialog && Host && bShowing)
	{
		RetailDialog = CreateWidget<UAcRetailDialogSurface>(this, UAcRetailDialogSurface::StaticClass());
		const TWeakObjectPtr<UAcServerDialogWidget> Weak(this);
		RetailDialog->OnClicked = [Weak](uint32 Button)
		{
			// Yes and OK answer as the plate's Primary does; No as its decline.
			if (UAcServerDialogWidget* Widget = Weak.Get())
			{
				if (Button == AcCore::UiDialogNo)
				{
					Widget->HandleDecline();
				}
				else if (Button == AcCore::UiDialogYes || Button == AcCore::UiDialogOk)
				{
					Widget->HandleAccept();
				}
			}
		};
	}
	if (RetailDialog)
	{
		RetailDialog->Sync(Host, Appearance, bShowing,
			bQuestion ? AcCore::UiConfirmationDialogRoot : AcCore::UiMessageDialogRoot, Text);
	}
}

void UAcServerDialogWidget::HandleAccept()
{
	if (Domain)
	{
		Domain->Answer(true);
	}
}

void UAcServerDialogWidget::HandleDecline()
{
	if (Domain)
	{
		Domain->Answer(false);
	}
}

#undef LOCTEXT_NAMESPACE
