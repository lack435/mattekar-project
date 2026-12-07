#include "AcEnvCellProfile.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"

bool AcEnvCellProfile::Matches(const FAcEnvCell& Cell, TConstArrayView<FFace> Faces, const FBox& Bounds, TConstArrayView<FBox> Openings)
{
	if (Cell.Patches.IsEmpty() || Cell.Portals.IsEmpty())
	{
		return false;
	}
	TArray<double> Areas;
	Areas.Init(0, Faces.Num());
	FBox CellBounds(EForceInit::ForceInit);
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3)
		{
			return false;
		}
		const int32 Face = Faces.IndexOfByPredicate([&Cell, &Patch](const FFace& Candidate)
		{
			return Cell.Surfaces[Patch.Slot] == Candidate.Finish && Patch.Normal.Equals(Candidate.Normal, .0001) &&
				FMath::IsNearlyEqual(Patch.Distance, Candidate.Distance, .001);
		});
		if (Face == INDEX_NONE)
		{
			return false;
		}
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		double Area = 0;
		for (int32 Index = 0; Index < Patch.Outline.Num(); ++Index)
		{
			const FVector2D& Point = Patch.Outline[Index];
			const FVector Position = (Patch.Normal * Patch.Distance + Along * Point.X + Up * Point.Y) * FVector(1, -1, 1);
			if (Position.ContainsNaN())
			{
				return false;
			}
			CellBounds += Position;
			Area += FVector2D::CrossProduct(Point, Patch.Outline[(Index + 1) % Patch.Outline.Num()]) * .5;
		}
		if (!FMath::IsFinite(Area) || Area <= 0)
		{
			return false;
		}
		Areas[Face] += Area;
	}
	if (!CellBounds.Min.Equals(Bounds.Min, .002) || !CellBounds.Max.Equals(Bounds.Max, .002))
	{
		return false;
	}
	for (int32 Index = 0; Index < Areas.Num(); ++Index)
	{
		if (!FMath::IsNearlyEqual(Areas[Index], Faces[Index].Area, .005))
		{
			return false;
		}
	}
	TArray<bool> Found;
	Found.Init(false, Openings.Num());
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bHasBounds)
		{
			return false;
		}
		const int32 Opening = Openings.IndexOfByPredicate([&Portal](const FBox& Candidate)
		{
			return Candidate.Min.Equals(Portal.Min, .002) && Candidate.Max.Equals(Portal.Max, .002);
		});
		if (Opening == INDEX_NONE)
		{
			return false;
		}
		Found[Opening] = true;
	}
	return !Found.Contains(false);
}
