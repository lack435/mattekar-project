#include "AcLinkStatusWidget.h"

#include "AcLinkStatusModel.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Border.h"
#include "Components/BorderSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBox.h"
#include "Internationalization/Internationalization.h"

#define LOCTEXT_NAMESPACE "MattekarLinkStatus"

/** The dot's diameter inside its 24x24 frame (#2219). */
static constexpr float GAcLinkStatusDotSize = 12.0f;

UAcLinkStatusWidget::UAcLinkStatusWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("LinkStatus");
	Status = AcLinkStatusText::Describe(nullptr);
}

void UAcLinkStatusWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// The viewport-sized root passes the pointer through; only the frame takes a hover.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	// A contrast toggle or theme reload repaints the dot from its role.
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { ApplyToDot(); });
	ApplyToDot();
}

TSharedRef<SWidget> UAcLinkStatusWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// The awareness column's LinkStatus zone, in the radar's empty top-right corner (ADR 0046 section 4, #2248).
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LinkStatusFrame"));
		FAcUiHudZoneSlot Zone;
		AcUiHudZones::FindSlot(GetHudPanelId(), AcUiHudZones::GReferenceViewport, Zone);
		Frame->SetWidthOverride(static_cast<float>(Zone.Reserved.X));
		Frame->SetHeightOverride(static_cast<float>(Zone.Reserved.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);

		// An inset plate under the dot, so its colour reads against any world behind it; the plate
		// takes the hover that shows the tooltip.
		Plate = AcTextStyle::MakePanel(
			WidgetTree, TEXT("LinkStatusPlate"), AcTextStyle::PanelInset(), FMargin(0.0f));
		Plate->SetVisibility(ESlateVisibility::Visible);
		Frame->AddChild(Plate);

		USizeBox* DotBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LinkStatusDotBox"));
		DotBox->SetWidthOverride(GAcLinkStatusDotSize);
		DotBox->SetHeightOverride(GAcLinkStatusDotSize);
		DotBox->SetVisibility(ESlateVisibility::HitTestInvisible);
		Plate->SetContent(DotBox);
		if (UBorderSlot* DotSlot = Cast<UBorderSlot>(DotBox->Slot))
		{
			DotSlot->SetHorizontalAlignment(HAlign_Center);
			DotSlot->SetVerticalAlignment(VAlign_Center);
			DotSlot->SetPadding(FMargin(0.0f));
		}

		Dot = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("LinkStatusDot"));
		Dot->SetVisibility(ESlateVisibility::HitTestInvisible);
		Dot->SetPadding(FMargin(0.0f));
		DotBox->AddChild(Dot);
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	ApplyToDot();
	return Built;
}

void UAcLinkStatusWidget::ShowStatus(const UAcLinkStatusModel* Model)
{
	Status = AcLinkStatusText::Describe(Model);
	ApplyToDot();
}

FText UAcLinkStatusWidget::GetTooltipText() const
{
	return FText::Format(LOCTEXT("DotTooltip", "{0}\n{1}"), Status.MainLine, Status.Detail);
}

FLinearColor UAcLinkStatusWidget::GetDotColorForDiagnostics() const
{
	return AcTextStyle::Color(AcLinkStatusText::GetBandRole(Status.Band));
}

void UAcLinkStatusWidget::ApplyToDot()
{
	if (!Dot)
	{
		return;
	}
	const FLinearColor Color = AcTextStyle::Color(AcLinkStatusText::GetBandRole(Status.Band));
	Dot->SetBrush(FSlateRoundedBoxBrush(Color, GAcLinkStatusDotSize * 0.5f,
		FVector2f(GAcLinkStatusDotSize, GAcLinkStatusDotSize)));
	if (Plate)
	{
		UAcTooltipWidget::Apply(Plate, GetTooltipText());
#if WITH_ACCESSIBILITY
		if (const TSharedPtr<SWidget> PlateSlate = Plate->GetCachedWidget())
		{
			PlateSlate->SetAccessibleBehavior(EAccessibleBehavior::Custom, TAttribute<FText>(Status.Accessible));
		}
#endif
	}
}

#undef LOCTEXT_NAMESPACE
