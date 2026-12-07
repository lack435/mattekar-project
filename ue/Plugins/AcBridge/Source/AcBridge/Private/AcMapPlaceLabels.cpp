#include "AcMapPlaceLabels.h"

#include "Math/UnrealMathUtility.h"

// The gap between a symbol and its name, and the clear space kept round a name (surface units).
static constexpr double LabelGap = 3.0;
static constexpr double LabelMargin = 2.0;

int32 AcMapPlaceLabels::MaximumLabelLevel(const FString& Category, EAcMapPoiOrigin Origin)
{
	// Towns are named from a region's scale in; what is many to a town (dungeons, settlements, what the character has
	// seen) only close in, where there is room. A region is a name already (the surface paints it).
	if (Category == TEXT("city")) return 6;
	if (Category == TEXT("outpost") || Category == TEXT("landmark")) return 5;
	if (Category == TEXT("portal_hub")) return Origin == EAcMapPoiOrigin::Seen ? 1 : 4;
	if (Category == TEXT("personal_marker")) return 3;
	if (Category == TEXT("dungeon") || Category == TEXT("settlement")) return 2;
	if (Category == TEXT("lifestone")) return 1;
	if (Category == TEXT("vendor")) return 0;
	return INDEX_NONE;
}

float AcMapPlaceLabels::LabelAlpha(int32 MaximumLevel, double ContinuousZoom)
{
	if (MaximumLevel == INDEX_NONE)
	{
		return 0.0f;
	}
	return static_cast<float>(FMath::Clamp(static_cast<double>(MaximumLevel) + 1.0 - ContinuousZoom, 0.0, 1.0));
}

int32 AcMapPlaceLabels::LabelPriority(const FString& Category, EAcMapPoiOrigin Origin)
{
	static const TCHAR* const Order[] = {TEXT("city"), TEXT("outpost"), TEXT("portal_hub"), TEXT("landmark"),
		TEXT("personal_marker"), TEXT("dungeon"), TEXT("settlement"), TEXT("lifestone"), TEXT("vendor")};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Order); ++Index)
	{
		if (Category == Order[Index])
		{
			// A portal the character has seen ranks with what it has seen, after the game's portal hubs.
			return Index == 2 && Origin == EAcMapPoiOrigin::Seen ? 7 : Index;
		}
	}
	return UE_ARRAY_COUNT(Order);
}

static bool Overlaps(const FBox2D& A, const FBox2D& B)
{
	return A.Min.X < B.Max.X && B.Min.X < A.Max.X && A.Min.Y < B.Max.Y && B.Min.Y < A.Max.Y;
}

void AcMapPlaceLabels::Place(TConstArrayView<FCandidate> Candidates, TConstArrayView<FObstacle> Obstacles,
	const FVector2D& SurfaceSize, TArray<FPlacement>& OutPlacements)
{
	OutPlacements.Reset();
	TArray<int32> Order;
	Order.Reserve(Candidates.Num());
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		Order.Add(Index);
	}
	Order.Sort([&Candidates](int32 A, int32 B)
	{
		const FCandidate& Left = Candidates[A];
		const FCandidate& Right = Candidates[B];
		if (Left.bEmphasized != Right.bEmphasized) return Left.bEmphasized;
		if (Left.Priority != Right.Priority) return Left.Priority < Right.Priority;
		return Left.Index < Right.Index;
	});
	const FBox2D Surface(FVector2D::ZeroVector, SurfaceSize);
	TArray<FBox2D> Placed;
	for (const int32 Ordered : Order)
	{
		const FCandidate& Candidate = Candidates[Ordered];
		const double Top = Candidate.Anchor.Y - Candidate.TextSize.Y * 0.5;
		const FVector2D Positions[] = {
			FVector2D(Candidate.Anchor.X + Candidate.IconHalf + LabelGap, Top),
			FVector2D(Candidate.Anchor.X - Candidate.IconHalf - LabelGap - Candidate.TextSize.X, Top)};
		for (const FVector2D& Position : Positions)
		{
			const FBox2D Box(Position, Position + Candidate.TextSize);
			const FBox2D Clear(Box.Min - FVector2D(LabelMargin), Box.Max + FVector2D(LabelMargin));
			const bool bOnSurface = Box.Min.X >= Surface.Min.X && Box.Min.Y >= Surface.Min.Y &&
				Box.Max.X <= Surface.Max.X && Box.Max.Y <= Surface.Max.Y;
			// The name sits beside its own symbol, so a symbol it would cover is always another location's. A hovered
			// name ranks before every symbol.
			const int32 Rank = Candidate.bEmphasized ? FObstacle::AlwaysClear : Candidate.Priority;
			if (!bOnSurface ||
				Placed.ContainsByPredicate([&Clear](const FBox2D& Other) { return Overlaps(Clear, Other); }) ||
				Obstacles.ContainsByPredicate([&Box, Rank](const FObstacle& Other)
				{
					return (Other.Priority == FObstacle::AlwaysClear || Other.Priority <= Rank) && Overlaps(Box, Other.Box);
				}))
			{
				continue;
			}
			Placed.Add(Box);
			OutPlacements.Add({Candidate.Index, Position});
			break;
		}
	}
}
