#include "AcTargetHud.h"

#include "AcBridgeSubsystem.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsDomain.h"
#include "AcUiHudZones.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiRichTooltip.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/SizeBox.h"
#include "Engine/World.h"

// The room the target frame's Details take: how far down they run, and what they stop above.

/** The gap the Details keep above the world tooltip's zone and another panel, and above the viewport's bottom edge. */
static constexpr float GAcTargetDetailsClearance = 8.0f;

static bool SpansColumns(const FBox2D& Rect, double Left, double Right)
{
	return Rect.bIsValid && Left < Rect.Max.X && Right > Rect.Min.X;
}

AcTargetHud::FDetailsRoom AcTargetHud::ComputeDetailsRoom(const FDetailsPlace& Place, double ViewportHeight,
	const FBox2D& TooltipZone, TConstArrayView<FBox2D> Panels)
{
	double Bottom = ViewportHeight - GAcTargetDetailsClearance;
	// Only Details that would run into the tooltip's zone stop above it: they span its columns and start above
	// its top. Beside it, or already below its top, they take the room to the bottom edge.
	if (SpansColumns(TooltipZone, Place.Left, Place.Right) && Place.Top < TooltipZone.Min.Y)
	{
		Bottom = FMath::Min(Bottom, TooltipZone.Min.Y - GAcTargetDetailsClearance);
	}
	// Short of a few lines they overlap what is below (the world tooltip draws over the frame).
	double Height = FMath::Max(Bottom - Place.Top, static_cast<double>(MinimumDetailsHeight));
	for (const FBox2D& Panel : Panels)
	{
		if (SpansColumns(Panel, Place.Left, Place.Right) && Place.HangsFrom < Panel.Min.Y)
		{
			Height = FMath::Min(Height, FMath::Max(Panel.Min.Y - GAcTargetDetailsClearance - Place.FrameBelow - Place.Top,
				static_cast<double>(UsefulDetailsHeight)));
		}
	}
	FDetailsRoom Room;
	Room.Height = static_cast<float>(Height);
	for (const FBox2D& Panel : Panels)
	{
		Room.bOverPanel |= SpansColumns(Panel, Place.Left, Place.Right) &&
			Place.Top < Panel.Max.Y && Place.Top + Height + Place.FrameBelow > Panel.Min.Y;
	}
	return Room;
}

bool UAcTargetHudWidget::IsWorldTooltipInCorner() const
{
	if (UMattekarPlayerSettings::Get()->GetWorldTooltipAnchor() != EAcWorldTooltipAnchor::BottomRight)
	{
		return false;
	}
	// The world tooltip domain hides the tooltip with the player option off (AcWorldTooltipDomain's tick).
	bool bDisplayWorldTooltips = true;
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (const UAcSettingsDomain* Settings = Subsystem ? Subsystem->GetDomain<UAcSettingsDomain>() : nullptr)
	{
		Settings->ReadPlayerOption(AcPlayerOptionCatalog::DisplayWorldTooltipsOptionId, bDisplayWorldTooltips);
	}
	return bDisplayWorldTooltips;
}

void UAcTargetHudWidget::GatherPanelsInColumns(TArray<FBox2D>& OutPanels) const
{
	OutPanels.Reset();
	if (const UAcUiWindowManager* WindowManager = GetPresentingWindowManager())
	{
		WindowManager->GatherOtherHudFrames(*this, OutPanels);
	}
	OutPanels.RemoveAll([this](const FBox2D& Panel) { return !SpansColumns(Panel, ColumnsLeft, ColumnsRight); });
}

void UAcTargetHudWidget::CheckDetailsRoom(const FGeometry& Geometry)
{
	if (!DetailsBox || !AreDetailsShown())
	{
		return;
	}
	// The frame moved with no change of size (an Edit HUD drag): the details' room changes with its place.
	const FGeometry& Painted = DetailsBox->GetCachedGeometry();
	const FVector2D PaintedAt = Geometry.AbsoluteToLocal(Painted.GetAbsolutePosition());
	bool bMoved = !Painted.GetLocalSize().IsNearlyZero() &&
		(!FMath::IsNearlyEqual(PaintedAt.Y, DetailsTop, 0.5) || !FMath::IsNearlyEqual(PaintedAt.X, DetailsLeft, 0.5));
	// Or the world tooltip moved into or out of its corner (its anchor or Display World Tooltips changed).
	bMoved = bMoved || IsWorldTooltipInCorner() != bSettledClearOfTooltip;
	if (!bMoved)
	{
		// #10037: or another panel in their columns was moved, resized, shown or hidden.
		TArray<FBox2D> Panels;
		GatherPanelsInColumns(Panels);
		bMoved = Panels.Num() != SettledPanels.Num();
		for (int32 Index = 0; !bMoved && Index < Panels.Num(); ++Index)
		{
			bMoved = !Panels[Index].Min.Equals(SettledPanels[Index].Min, 0.5) ||
				!Panels[Index].Max.Equals(SettledPanels[Index].Max, 0.5);
		}
	}
	if (bMoved)
	{
		RequestLayoutSettle();
	}
}

void UAcTargetHudWidget::SyncDrawOrder()
{
	const bool bWanted = bDetailsOverPanel && AreDetailsShown();
	if (bWanted != bRaisedOverPanels)
	{
		bRaisedOverPanels = bWanted;
		UAcUiWindowManager::RaiseHudPanel(*this, bWanted);
	}
}

bool UAcTargetHudWidget::NativeSettleMeasure()
{
	FGeometry Root;
	FGeometry Box;
	if (!DetailsBox || !AreDetailsShown() ||
		!WidgetTree || !WidgetTree->RootWidget || !FindSettleGeometry(*WidgetTree->RootWidget, Root) ||
		!FindSettleGeometry(*DetailsBox, Box))
	{
		return false;
	}
	const FVector2D Viewport(Root.GetLocalSize());
	if (Viewport.X <= 1.0 || Viewport.Y <= 1.0)
	{
		return false;
	}
	// #7487: the world tooltip's corner is avoided only while it shows there (Bottom Right, world tooltips on); At
	// Cursor, Off and the option off leave the whole height to the Details.
	bSettledClearOfTooltip = IsWorldTooltipInCorner();
	FBox2D TooltipZone(ForceInit);
	if (!bSettledClearOfTooltip || !AcUiHudZones::FindReservedRect(TEXT("WorldTooltip"), Viewport, TooltipZone))
	{
		TooltipZone = FBox2D(ForceInit);
	}
	// The lines wrap at the body's width in this paint, not their last paint's (a frame late).
	FGeometry BodyGeometry;
	bool bChanged = DetailsBody && FindSettleGeometry(*DetailsBody, BodyGeometry) &&
		DetailsBody->SetFillWidth(static_cast<float>(BodyGeometry.GetLocalSize().X));
	const FVector2D TopLeft = Root.AbsoluteToLocal(Box.GetAbsolutePosition());
	DetailsTop = TopLeft.Y;
	DetailsLeft = TopLeft.X;
	// The columns are the whole plate's, so the tooltip never covers its edge.
	FGeometry Plate;
	const FGeometry& Columns = AppraisalDetailsPanel && FindSettleGeometry(*AppraisalDetailsPanel, Plate) ? Plate : Box;
	ColumnsLeft = Root.AbsoluteToLocal(Columns.GetAbsolutePosition()).X;
	ColumnsRight = Root.AbsoluteToLocal(Columns.GetAbsolutePosition() + Columns.GetAbsoluteSize()).X;
	GatherPanelsInColumns(SettledPanels);
	AcTargetHud::FDetailsPlace Place;
	Place.Top = DetailsTop;
	Place.Left = ColumnsLeft;
	Place.Right = ColumnsRight;
	FVector2D Centre(FVector2D::ZeroVector);
	Place.HangsFrom = GetSavedLayoutAnchor(Centre) ? Centre.Y * Viewport.Y : DetailsTop;
	FGeometry Frame;
	if (FindSettleFrameGeometry(Frame))
	{
		Place.FrameBelow = Root.AbsoluteToLocal(Frame.GetAbsolutePosition() + Frame.GetAbsoluteSize()).Y -
			Root.AbsoluteToLocal(Box.GetAbsolutePosition() + Box.GetAbsoluteSize()).Y;
	}
	const AcTargetHud::FDetailsRoom Room = AcTargetHud::ComputeDetailsRoom(Place, Viewport.Y, TooltipZone, SettledPanels);
	bDetailsOverPanel = Room.bOverPanel;
	// The room is on the screen; a frame drawn at another Size (Edit HUD) scales the Details' own height to it.
	const float Height = Room.Height / static_cast<float>(FMath::Max(GetElementScale(), 0.01));
	if (!FMath::IsNearlyEqual(DetailsBox->GetMaxDesiredHeight(), Height, 0.5f))
	{
		DetailsBox->SetMaxDesiredHeight(Height);
		bChanged = true;
	}
	// #8701: the preview behind the lines shares their room; on a cramped screen it shrinks rather than push the
	// plate past it (into the world tooltip's corner or off the screen).
	const float PreviewEdge = FMath::Min(ExaminePreviewEdge, Height);
	if (ExaminePreviewBox && !FMath::IsNearlyEqual(ExaminePreviewBox->GetHeightOverride(), PreviewEdge, 0.5f))
	{
		ExaminePreviewBox->SetWidthOverride(PreviewEdge);
		ExaminePreviewBox->SetHeightOverride(PreviewEdge);
		bChanged = true;
	}
	return bChanged;
}
