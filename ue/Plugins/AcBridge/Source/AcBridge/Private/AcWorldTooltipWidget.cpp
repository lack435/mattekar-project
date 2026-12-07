#include "AcWorldTooltipWidget.h"

#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiLevelFrame.h"
#include "AcUiPresentation.h"
#include "AcWorldTooltipModel.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Framework/Application/SlateApplication.h"

/** The accent down the plate's leading edge, in layout units. */
static constexpr float GAcWorldTooltipAccentWidth = 3.0f;
/** The lines' padding inside the plate, in layout units. */
static const FMargin GAcWorldTooltipBodyPadding(8.0f, 6.0f, 10.0f, 6.0f);
/** The level frame's place at the plate's top-right corner, in layout units. */
static const FMargin GAcWorldTooltipLevelPadding(0.0f, 6.0f, 8.0f, 6.0f);

UAcWorldTooltipWidget::UAcWorldTooltipWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("WorldTooltip");
	SetIsFocusable(false);
}

TSharedRef<SWidget> UAcWorldTooltipWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::HitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("WorldTooltipFrame"));
		Frame->SetMaxDesiredWidth(static_cast<float>(AcWorldTooltipPlacement::GetZoneWidth()));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Placed from its top-left every frame (UpdatePlacement); its size is its lines'.
			FrameSlot->SetAutoSize(true);
			FrameSlot->SetPosition(FVector2D::ZeroVector);
		}

		Plate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("WorldTooltipPlate"));
		Plate->SetPadding(FMargin(0.0f));
		Frame->AddChild(Plate);

		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("WorldTooltipRow"));
		Plate->SetContent(Row);

		AccentBar = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("WorldTooltipAccent"));
		USizeBox* AccentBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("WorldTooltipAccentBox"));
		AccentBox->SetWidthOverride(GAcWorldTooltipAccentWidth);
		AccentBox->AddChild(AccentBar);
		if (UHorizontalBoxSlot* AccentSlot = Row->AddChildToHorizontalBox(AccentBox))
		{
			AccentSlot->SetVerticalAlignment(VAlign_Fill);
		}

		Body = WidgetTree->ConstructWidget<UAcUiRichTooltip>(UAcUiRichTooltip::StaticClass(), TEXT("WorldTooltipBody"));
		if (UHorizontalBoxSlot* BodySlot = Row->AddChildToHorizontalBox(Body))
		{
			BodySlot->SetPadding(GAcWorldTooltipBodyPadding);
			BodySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		// The level in retail's framed box, at the title line's end (collapsed while unknown).
		LevelFrame = WidgetTree->ConstructWidget<UAcUiLevelFrame>(UAcUiLevelFrame::StaticClass(), TEXT("WorldTooltipLevel"));
		LevelFrame->SetFrameSize(EAcUiLevelFrameSize::Compact);
		if (UHorizontalBoxSlot* LevelSlot = Row->AddChildToHorizontalBox(LevelFrame))
		{
			LevelSlot->SetVerticalAlignment(VAlign_Top);
			LevelSlot->SetPadding(GAcWorldTooltipLevelPadding);
		}
		SetHudReportFrame(Frame);
		PaintPlate();
	}
	return Super::RebuildWidget();
}

void UAcWorldTooltipWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(bShowing ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	// The plate follows a live High Contrast toggle.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { PaintPlate(); });
	PaintPlate();
}

void UAcWorldTooltipWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	Super::NativeDestruct();
}

void UAcWorldTooltipWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (bShowing)
	{
		UpdatePlacement(MyGeometry);
	}
}

void UAcWorldTooltipWidget::PaintPlate()
{
	if (Plate != nullptr)
	{
		// The kit tooltip's plate: the panel fill, a touch translucent over the world (opaque in High Contrast).
		AcTextStyle::RegisterBrushColor(Plate, AcTextStyle::EAcPaletteRole::Panel,
			AcUiPresentation::IsHighContrast() ? 1.0f : 0.94f);
	}
	if (AccentBar != nullptr)
	{
		AccentBar->SetBrushColor(AccentColor.Get(FLinearColor::Transparent));
		AccentBar->SetVisibility(AccentColor.IsSet() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
	}
}

void UAcWorldTooltipWidget::Show(const FAcUiRichTooltipContent& InContent, const TOptional<FLinearColor>& Accent,
	EAcWorldTooltipAnchor InAnchor, const TOptional<FVector2D>& CursorUnits, int32 Level, bool bLevelExpected)
{
	if (InContent.IsEmpty() || InAnchor == EAcWorldTooltipAnchor::Off)
	{
		Hide();
		return;
	}
	Anchor = InAnchor;
	PosedCursorUnits = CursorUnits;
	const bool bAccentChanged = AccentColor.IsSet() != Accent.IsSet() ||
		(Accent.IsSet() && !AccentColor.GetValue().Equals(Accent.GetValue()));
	AccentColor = Accent;
	if (bAccentChanged)
	{
		PaintPlate();
	}
	// A creature or player with no level known yet shows "???", so the plate keeps its size when it arrives.
	const bool bUnknown = Level <= 0 && bLevelExpected;
	const bool bLevelChanged = LevelFrame != nullptr &&
		(LevelFrame->GetLevel() != (bUnknown ? 0 : Level) || LevelFrame->IsUnknown() != bUnknown);
	if (bLevelChanged)
	{
		if (bUnknown)
		{
			LevelFrame->SetUnknown();
		}
		else
		{
			LevelFrame->SetLevel(Level);
		}
	}
	if (Content != InContent || !bShowing || bLevelChanged)
	{
		Content = InContent;
		ApplyBodyContent();
		// Measure the new lines now, so this frame's placement uses their size.
		ForceLayoutPrepass();
	}
	if (!bShowing)
	{
		bShowing = true;
		SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	UpdatePlacement(GetCachedGeometry());
	// Until it has a place (its first frame on the viewport), nothing shows at the canvas's corner.
	SetRenderOpacity(bHasPlacedRect ? 1.0f : 0.0f);
}

int32 UAcWorldTooltipWidget::GetShownLevel() const
{
	return bShowing && LevelFrame != nullptr ? FMath::Max(0, LevelFrame->GetLevel()) : 0;
}

bool UAcWorldTooltipWidget::IsShowingUnknownLevel() const
{
	return bShowing && LevelFrame != nullptr && LevelFrame->IsUnknown();
}

void UAcWorldTooltipWidget::Hide()
{
	Content = FAcUiRichTooltipContent();
	if (LevelFrame != nullptr)
	{
		LevelFrame->SetLevel(0);
	}
	PosedCursorUnits.Reset();
	bHasPlacedRect = false;
	if (bShowing)
	{
		bShowing = false;
		SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UAcWorldTooltipWidget::ApplyBodyContent()
{
	if (!Body)
	{
		return;
	}
	FAcUiRichTooltipContent Fitted = Content;
	if (BodyMeasure > 0.0f)
	{
		const float Measure = Content.ColumnMeasure > 0.0f ? Content.ColumnMeasure : AcUiKitMetrics::RichTooltipMaxWidth;
		Fitted.ColumnMeasure = FMath::Min(Measure, BodyMeasure);
	}
	Body->SetContent(Fitted);
}

bool UAcWorldTooltipWidget::GetPlacedRect(FBox2D& OutRect) const
{
	OutRect = PlacedRect;
	return bShowing && bHasPlacedRect;
}

void UAcWorldTooltipWidget::UpdatePlacement(const FGeometry& MyGeometry)
{
	UCanvasPanelSlot* FrameSlot = Frame != nullptr ? Cast<UCanvasPanelSlot>(Frame->Slot) : nullptr;
	const FVector2D Viewport = FVector2D(MyGeometry.GetLocalSize());
	if (FrameSlot == nullptr || Viewport.X <= 0.0 || Viewport.Y <= 0.0)
	{
		return;
	}
	// Never under the rich tooltip's own minimum (it grows with Text Scale): a narrower frame would clip
	// its lines rather than wrap them. At Text Scale 1.5 the tooltip is wider than its zone and grows left.
	const float BodyMinimum = AcUiKitMetrics::RichTooltipMinWidth * FMath::Max(0.1f, AcUiPresentation::GetTextScale()) +
		GAcWorldTooltipAccentWidth + GAcWorldTooltipBodyPadding.Left + GAcWorldTooltipBodyPadding.Right;
	const float MaxWidth = FMath::Max(static_cast<float>(AcWorldTooltipPlacement::GetMaxWidth(Anchor, Viewport)), BodyMinimum);
	// The lines wrap inside the plate: at the kit's own measure they would run past a narrower frame and out of
	// the plate (#2345: an estimated effect's line on the Bottom Right zone).
	// The level's framed box shares the row, so the lines wrap short of it.
	const float LevelRoom = LevelFrame != nullptr && LevelFrame->IsShowingLevel()
		? static_cast<float>(LevelFrame->GetDesiredSize().X) + GAcWorldTooltipLevelPadding.Left + GAcWorldTooltipLevelPadding.Right
		: 0.0f;
	const float FittedMeasure = (MaxWidth - GAcWorldTooltipAccentWidth - GAcWorldTooltipBodyPadding.Left -
		GAcWorldTooltipBodyPadding.Right - LevelRoom) / FMath::Max(0.1f, AcUiPresentation::GetTextScale());
	const bool bMeasureChanged = !FMath::IsNearlyEqual(BodyMeasure, FittedMeasure);
	if (bMeasureChanged)
	{
		BodyMeasure = FittedMeasure;
		ApplyBodyContent();
	}
	if (bMeasureChanged || !FMath::IsNearlyEqual(Frame->GetMaxDesiredWidth(), MaxWidth))
	{
		Frame->SetMaxDesiredWidth(MaxWidth);
		ForceLayoutPrepass();
	}
	FVector2D PointerUnits = FVector2D::ZeroVector;
	if (PosedCursorUnits.IsSet())
	{
		PointerUnits = PosedCursorUnits.GetValue();
	}
	else if (FSlateApplication::IsInitialized())
	{
		PointerUnits = FVector2D(MyGeometry.AbsoluteToLocal(FSlateApplication::Get().GetCursorPos()));
	}
	// Bottom Right keeps clear of a HUD element the player placed over its zone (a bar moved there).
	TArray<FBox2D, TInlineAllocator<16>> Avoid;
	if (Anchor == EAcWorldTooltipAnchor::BottomRight && GetWorld() != nullptr)
	{
		AcUiPanels::ForEachLivePanel(*GetWorld(), [this, &Avoid](UAcHudPanel& Panel)
		{
			const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Panel.GetHudPanelId());
			FBox2D PanelRect(ForceInit);
			if (&Panel != this && Descriptor != nullptr && Descriptor->Tier == EAcUiTier::Hud &&
				Panel.IsEffectivelyShown() && Panel.GetFrameCanvasRect(PanelRect))
			{
				Avoid.Add(PanelRect);
			}
		});
	}
	const FBox2D Rect = AcWorldTooltipPlacement::Place(Anchor, Viewport, FVector2D(Frame->GetDesiredSize()), PointerUnits,
		Avoid);
	if (!Rect.bIsValid)
	{
		return;
	}
	PlacedRect = Rect;
	bHasPlacedRect = true;
	SetRenderOpacity(1.0f);
	if (!FrameSlot->GetPosition().Equals(Rect.Min, 0.01))
	{
		FrameSlot->SetPosition(Rect.Min);
	}
}
