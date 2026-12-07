#include "AcUiHudSnap.h"

#include "AcUiHudZones.h"
#include "AcUiWindowManagerPlacementInternal.h"
#include "Math/UnrealMathUtility.h"

/** The nearest pull an axis has found so far: the move it asks for and what it lines up with. */
struct FAcUiHudAxisPull
{
	double Delta = 0.0;
	EAcUiHudSnapTarget Target = EAcUiHudSnapTarget::None;
	bool bFound = false;
};

/** Keep the pull of Delta toward Target when it is in reach and nearer than the best so far (a tie keeps the first). */
static void ConsiderAxisPull(double Delta, EAcUiHudSnapTarget Target, FAcUiHudAxisPull& InOutBest)
{
	if (FMath::Abs(Delta) > AcUiHudSnap::GThreshold)
	{
		return;
	}
	if (!InOutBest.bFound || FMath::Abs(Delta) < FMath::Abs(InOutBest.Delta))
	{
		InOutBest.Delta = Delta;
		InOutBest.Target = Target;
		InOutBest.bFound = true;
	}
}

/** One axis of Snap: the frame's near edge at Min and its Extent, on a canvas CanvasExtent long. */
static double SnapAxis(FName Id, double Min, double Extent, double CanvasExtent, int32 Axis,
	TConstArrayView<FAcUiHudSnapFrame> Neighbours, double Grid, EAcUiHudSnapTarget& OutTarget)
{
	const double Max = Min + Extent;
	const double Centre = Min + Extent * 0.5;
	FAcUiHudAxisPull Best;
	// The margins first, so a neighbour's edge at the same distance does not take the frame off the margin.
	ConsiderAxisPull(GAcUiZoneMargin - Min, EAcUiHudSnapTarget::Margin, Best);
	ConsiderAxisPull(CanvasExtent - GAcUiZoneMargin - Max, EAcUiHudSnapTarget::Margin, Best);
	for (const FAcUiHudSnapFrame& Neighbour : Neighbours)
	{
		if (Neighbour.Id == Id || !Neighbour.Rect.bIsValid)
		{
			continue;
		}
		const double Low = Neighbour.Rect.Min[Axis];
		const double High = Neighbour.Rect.Max[Axis];
		for (const double Line : {Low, High})
		{
			ConsiderAxisPull(Line - Min, EAcUiHudSnapTarget::Neighbour, Best);
			ConsiderAxisPull(Line - Max, EAcUiHudSnapTarget::Neighbour, Best);
		}
		ConsiderAxisPull((Low + High) * 0.5 - Centre, EAcUiHudSnapTarget::Neighbour, Best);
	}
	if (Best.bFound)
	{
		OutTarget = Best.Target;
		return Min + Best.Delta;
	}
	if (Grid <= 0.0)
	{
		// #2316: the grid is off; the axis stays where the pointer put it.
		OutTarget = EAcUiHudSnapTarget::None;
		return Min;
	}
	OutTarget = EAcUiHudSnapTarget::Grid;
	return FMath::RoundToDouble(Min / Grid) * Grid;
}

bool AcUiHudSnap::FindHomeTopLeft(FName Id, const FVector2D& Size, const FVector2D& CanvasSize, FVector2D& OutTopLeft,
	const FAcUiHudZoneOptions& ZoneOptions)
{
	OutTopLeft = FVector2D::ZeroVector;
	FAcUiHudZoneSlot Slot;
	FBox2D Reserved(ForceInit);
	if (!AcUiHudZones::FindSlot(Id, CanvasSize, Slot, ZoneOptions) ||
		!AcUiHudZones::FindReservedRect(Id, CanvasSize, Reserved, ZoneOptions))
	{
		return false;
	}
	// The frame on its zone's slot: aligned in the reserved rect as the slot aligns it (the zone default's place).
	OutTopLeft = Reserved.Min + (Reserved.GetSize() - Size) * Slot.Alignment;
	return true;
}

FAcUiHudSnapResult AcUiHudSnap::Snap(FName Id, const FVector2D& DesiredTopLeft, const FVector2D& Size,
	const FVector2D& CanvasSize, TConstArrayView<FAcUiHudSnapFrame> Neighbours, bool bBypass, double Grid,
	const FAcUiHudZoneOptions& ZoneOptions)
{
	const FVector2D MaxTopLeft(FMath::Max(0.0, CanvasSize.X - Size.X), FMath::Max(0.0, CanvasSize.Y - Size.Y));
	const auto ClampToCanvas = [&MaxTopLeft](const FVector2D& TopLeft)
	{
		return FVector2D(FMath::Clamp(TopLeft.X, 0.0, MaxTopLeft.X), FMath::Clamp(TopLeft.Y, 0.0, MaxTopLeft.Y));
	};
	FAcUiHudSnapResult Result;
	const FVector2D Desired = ClampToCanvas(DesiredTopLeft);
	Result.TopLeft = Desired;
	if (bBypass)
	{
		return Result;
	}
	FVector2D Home = FVector2D::ZeroVector;
	if (FindHomeTopLeft(Id, Size, CanvasSize, Home, ZoneOptions) && FMath::Abs(Home.X - Desired.X) <= GThreshold &&
		FMath::Abs(Home.Y - Desired.Y) <= GThreshold)
	{
		// Exactly where the zone puts it (never clamped: the zone default is not either).
		Result.TopLeft = Home;
		Result.X = EAcUiHudSnapTarget::Home;
		Result.Y = EAcUiHudSnapTarget::Home;
		return Result;
	}
	Result.TopLeft = ClampToCanvas(FVector2D(
		SnapAxis(Id, Desired.X, Size.X, CanvasSize.X, 0, Neighbours, Grid, Result.X),
		SnapAxis(Id, Desired.Y, Size.Y, CanvasSize.Y, 1, Neighbours, Grid, Result.Y)));
	return Result;
}

bool AcUiHudSnap::IsGridSize(int32 Size)
{
	for (const int32 Each : GGridSizes)
	{
		if (Each == Size)
		{
			return true;
		}
	}
	return false;
}

bool AcUiHudSnap::AreOverlapping(const FAcUiHudSnapFrame& First, const FAcUiHudSnapFrame& Second)
{
	if (First.Id == Second.Id || !First.Rect.bIsValid || !Second.Rect.bIsValid)
	{
		return false;
	}
	// The link status dot sits in the radar's corner by design.
	const FName FirstHost = AcUiHudZones::GetHostId(First.Id);
	const FName SecondHost = AcUiHudZones::GetHostId(Second.Id);
	if ((!FirstHost.IsNone() && FirstHost == Second.Id) || (!SecondHost.IsNone() && SecondHost == First.Id))
	{
		return false;
	}
	const double Width = FMath::Min(First.Rect.Max.X, Second.Rect.Max.X) - FMath::Max(First.Rect.Min.X, Second.Rect.Min.X);
	const double Height = FMath::Min(First.Rect.Max.Y, Second.Rect.Max.Y) - FMath::Max(First.Rect.Min.Y, Second.Rect.Min.Y);
	return Width > GOverlapTolerance && Height > GOverlapTolerance;
}

TArray<FName> AcUiHudSnap::FindOverlapping(TConstArrayView<FAcUiHudSnapFrame> Frames)
{
	TArray<FName> Ids;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		for (int32 Other = 0; Other < Frames.Num(); ++Other)
		{
			if (Other != Index && AreOverlapping(Frames[Index], Frames[Other]))
			{
				Ids.AddUnique(Frames[Index].Id);
				break;
			}
		}
	}
	return Ids;
}

const TCHAR* AcUiHudSnap::GetTargetName(EAcUiHudSnapTarget Target)
{
	switch (Target)
	{
	case EAcUiHudSnapTarget::Grid:
		return TEXT("grid");
	case EAcUiHudSnapTarget::Margin:
		return TEXT("margin");
	case EAcUiHudSnapTarget::Neighbour:
		return TEXT("neighbour");
	case EAcUiHudSnapTarget::Home:
		return TEXT("home");
	default:
		return TEXT("none");
	}
}
