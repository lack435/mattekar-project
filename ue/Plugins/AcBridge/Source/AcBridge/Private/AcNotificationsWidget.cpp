#include "AcNotificationsWidget.h"

#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "AcUiPresentation.h"

/** Retail's spew box is 450 wide on a 800-wide view; ours reads at arm's length on wider screens. */
static constexpr float NotificationsMaxWidth = 600.0f;
static constexpr int32 NotificationsTextSize = 15;

UAcNotificationsWidget::UAcNotificationsWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Notifications");
	SetIsFocusable(false);
}

TSharedRef<SWidget> UAcNotificationsWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		WidgetTree->RootWidget = Canvas;

		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("NotificationsFrame"));
		Frame->SetMaxDesiredWidth(NotificationsMaxWidth);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Top centre, at its zone (ADR 0046 P4). It takes no HUD layout, so nothing re-places it; its
			// slot is the same on every viewport (Mattekar.UI.HudZones.NotificationsFixed).
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}

		Plate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("NotificationsPlate"));
		Plate->SetPadding(FMargin(10.0f, 4.0f));
		Frame->AddChild(Plate);

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("NotificationsLines"));
		Plate->SetContent(Stack);

		LineBlocks.Reset();
		for (int32 Index = 0; Index < FAcNotificationStack::MaxLines; ++Index)
		{
			UTextBlock* Block = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(),
				FName(*FString::Printf(TEXT("NotificationLine%d"), Index)));
			AcTextStyle::RegisterText(Block, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud,
				NotificationsTextSize);
			// One colour for every line (F6b Q3): the horn gold nearest retail's yellow.
			AcTextStyle::RegisterTextColor(Block, AcTextStyle::EAcPaletteRole::Accent);
			Block->SetJustification(ETextJustify::Center);
			// A fixed wrap width: auto-wrap follows the block's last allotted width, which in an
			// auto-sized, centred stack is the widest line so far (a short first line wraps later ones).
			Block->SetWrapTextAt(NotificationsMaxWidth - 20.0f);
			Block->SetShadowOffset(FVector2D(1.0f, 1.0f));
			Block->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
			Block->SetVisibility(ESlateVisibility::Collapsed);
			if (UVerticalBoxSlot* LineSlot = Stack->AddChildToVerticalBox(Block))
			{
				LineSlot->SetHorizontalAlignment(HAlign_Center);
			}
			LineBlocks.Add(Block);
		}
		PaintPlate();
	}
	return Super::RebuildWidget();
}

void UAcNotificationsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// The plate follows a live High Contrast toggle.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { PaintPlate(); });
	PaintPlate();
}

void UAcNotificationsWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	Super::NativeDestruct();
}

void UAcNotificationsWidget::PaintPlate()
{
	if (Plate == nullptr)
	{
		return;
	}
	// Normal contrast: the text's shadow carries it against the world. High Contrast: a plate.
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	AcTextStyle::RegisterBrushColor(Plate, AcTextStyle::EAcPaletteRole::PanelInset, bHighContrast ? 0.88f : 0.0f);
}

void UAcNotificationsWidget::ShowLines(const TArray<FAcNotificationLine>& Lines)
{
	for (int32 Index = 0; Index < LineBlocks.Num(); ++Index)
	{
		UTextBlock* Block = LineBlocks[Index];
		if (Block == nullptr)
		{
			continue;
		}
		if (Lines.IsValidIndex(Index))
		{
			Block->SetText(Lines[Index].Text);
			Block->SetRenderOpacity(FAcNotificationStack::Opacity(Lines[Index]));
			Block->SetVisibility(ESlateVisibility::HitTestInvisible);
		}
		else
		{
			Block->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	SetVisibility(Lines.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}
