#include "AcServerDialogWidget.h"

#include "AcCore/AcUiDialog.h"
#include "AcRetailDialogSurface.h"
#include "AcServerDialogDomain.h"
#include "AcSocialWidgetParts.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarServerDialog"

/** The plate's width: the welcome line on four lines, never wider than the centre-screen lines. */
static constexpr float GAcServerDialogMinWidth = 320.0f;
static constexpr float GAcServerDialogMaxWidth = 460.0f;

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

		Plate = AcTextStyle::MakePanel(WidgetTree, TEXT("ServerDialogPlate"), AcTextStyle::Panel(), FMargin(16.0f, 12.0f));
		Plate->SetVisibility(ESlateVisibility::Visible);
		if (UCanvasPanelSlot* PlateSlot = Canvas->AddChildToCanvas(Plate))
		{
			PlateSlot->SetAnchors(FAnchors(0.5f, VerticalAnchor));
			PlateSlot->SetAlignment(FVector2D(0.5, 0.5));
			PlateSlot->SetPosition(FVector2D::ZeroVector);
			PlateSlot->SetAutoSize(true);
		}
		SetHudReportFrame(Plate);

		USizeBox* Width = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ServerDialogWidth"));
		Width->SetMinDesiredWidth(GAcServerDialogMinWidth);
		Width->SetMaxDesiredWidth(GAcServerDialogMaxWidth);
		Width->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Plate->SetContent(Width);

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ServerDialogStack"));
		Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Width->AddChild(Stack);

		DialogText = MakeText(WidgetTree, TEXT("ServerDialogText"), FText::GetEmpty());
		DialogText->SetJustification(ETextJustify::Center);
		DialogText->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UVerticalBoxSlot* TextSlot = Stack->AddChildToVerticalBox(DialogText))
		{
			TextSlot->SetHorizontalAlignment(HAlign_Fill);
			TextSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
		}

		UHorizontalBox* Buttons = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			TEXT("ServerDialogButtons"));
		Buttons->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UVerticalBoxSlot* ButtonsSlot = Stack->AddChildToVerticalBox(Buttons))
		{
			ButtonsSlot->SetHorizontalAlignment(HAlign_Center);
		}
		AcceptButton = MakeButton(WidgetTree, TEXT("ServerDialogAccept"), LOCTEXT("Ok", "OK"), EAcUiButtonRole::Primary);
		DeclineButton = MakeButton(WidgetTree, TEXT("ServerDialogDecline"), LOCTEXT("No", "No"));
		AddButton(Buttons, AcceptButton);
		AddButton(Buttons, DeclineButton);
		AcceptButton->OnClicked.AddUniqueDynamic(this, &UAcServerDialogWidget::HandleAccept);
		DeclineButton->OnClicked.AddUniqueDynamic(this, &UAcServerDialogWidget::HandleDecline);
		bApplied = false;
	}
	ApplyDialog();
	SetVisibility(bShowing ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	return Super::RebuildWidget();
}

void UAcServerDialogWidget::ShowDialog(bool bShow, const FString& InText, bool bInQuestion)
{
	if (bShow)
	{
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
			// The text may wrap differently from the last dialog's: lay it out on the paint that shows it.
			RequestLayoutSettle();
		}
	}
	SyncPointerBlocker();
}

void UAcServerDialogWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SyncPointerBlocker();
}

void UAcServerDialogWidget::NativeDestruct()
{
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
	SyncPointerBlocker();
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
