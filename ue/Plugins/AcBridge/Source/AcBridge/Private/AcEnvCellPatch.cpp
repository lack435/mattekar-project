#include "AcEnvCellPatch.h"

#include "Algo/Reverse.h"

FVector AcEnvCellPatch::Along(const FVector& Normal)
{
	return FMath::Abs(Normal.Z) > .999 ? (FVector::ForwardVector - Normal * Normal.X).GetSafeNormal() :
		FVector::CrossProduct(FVector::UpVector, Normal).GetSafeNormal();
}

// The tolerances the install's region pass used, AC metres.
static constexpr double RegionLevelZ = .999;
static constexpr double RegionTolerance = .001;
static constexpr double RegionHalfTile = 5.0;

static double RegionCross(const FVector2D& A, const FVector2D& B)
{
	return A.X * B.Y - A.Y * B.X;
}

// Andrew's monotone chain, counter-clockwise from the lowest-x point, collinear points dropped.
static TArray<FVector2D> RegionHull(TArray<FVector2D> Points)
{
	Points.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X || (A.X == B.X && A.Y < B.Y); });
	TArray<FVector2D> Distinct;
	for (const FVector2D& Point : Points)
	{
		// Patches rebuilt from their plane frames meet within float error, not exactly.
		if (Distinct.IsEmpty() || !Distinct.Last().Equals(Point, 1e-5)) { Distinct.Add(Point); }
	}
	if (Distinct.Num() < 3) { return {}; }
	const auto Chain = [](const TArray<FVector2D>& Ordered)
	{
		TArray<FVector2D> Result;
		for (const FVector2D& Point : Ordered)
		{
			while (Result.Num() >= 2 && RegionCross(Result.Last() - Result[Result.Num() - 2], Point - Result.Last()) <= 1e-6)
			{
				Result.Pop();
			}
			Result.Add(Point);
		}
		Result.Pop();
		return Result;
	};
	TArray<FVector2D> Reversed(Distinct);
	Algo::Reverse(Reversed);
	TArray<FVector2D> Hull = Chain(Distinct);
	Hull.Append(Chain(Reversed));
	return Hull;
}

TArray<FAcEnvCellRegion> AcEnvCellPatch::Regions(const TArray<FAcEnvCellPatch>& Patches)
{
	TArray<uint16> Slots;
	for (const FAcEnvCellPatch& Patch : Patches) { Slots.AddUnique(Patch.Slot); }
	Slots.Sort();
	TArray<FAcEnvCellRegion> Result;
	for (const uint16 Slot : Slots)
	{
		bool bFirst = true;
		bool bSupported = true;
		FAcEnvCellRegion Region;
		Region.Slot = Slot;
		double Area = 0.0;
		TArray<FVector2D> Points;
		for (const FAcEnvCellPatch& Patch : Patches)
		{
			if (Patch.Slot != Slot) { continue; }
			const FVector Normal = Patch.Normal.GetSafeNormal();
			if (bFirst) { Region.Kind = Normal.Z > RegionLevelZ ? 1 : 2; }
			if (Region.Kind == 1 ? Normal.Z < RegionLevelZ : Normal.Z > -RegionLevelZ) { bSupported = false; break; }
			const FVector AlongAxis = Along(Normal);
			const FVector UpAxis = FVector::CrossProduct(Normal, AlongAxis);
			for (int32 Index = 0; Index < Patch.Outline.Num(); ++Index)
			{
				const FVector2D& Local = Patch.Outline[Index];
				const FVector Point = Normal * Patch.Distance + AlongAxis * Local.X + UpAxis * Local.Y;
				if (bFirst) { Region.Height = static_cast<float>(Point.Z); bFirst = false; }
				if (FMath::Abs(Point.Z - Region.Height) > RegionTolerance || FMath::Abs(Point.X) > RegionHalfTile + RegionTolerance ||
					FMath::Abs(Point.Y) > RegionHalfTile + RegionTolerance)
				{
					bSupported = false;
				}
				Points.Emplace(Point.X, Point.Y);
				// The outline is in the plane's own orthonormal frame, so its area is the face's.
				Area += RegionCross(Local, Patch.Outline[(Index + 1) % Patch.Outline.Num()]) * .5;
			}
			if (!bSupported) { break; }
		}
		if (!bSupported || (Region.Kind == 1 && FMath::Abs(Region.Height) > RegionTolerance)) { continue; }
		Region.Outline = RegionHull(MoveTemp(Points));
		if (Region.Outline.Num() < 3 || Region.Outline.Num() > 32) { continue; }
		double HullArea = 0.0;
		for (int32 Index = 0; Index < Region.Outline.Num(); ++Index)
		{
			HullArea += RegionCross(Region.Outline[Index], Region.Outline[(Index + 1) % Region.Outline.Num()]) * .5;
		}
		// Complete and convex: the faces cover their hull exactly (no hole, notch or overlap).
		if (Area < .01 || FMath::Abs(Area - HullArea) > RegionTolerance) { continue; }
		if (Region.Kind == 2 && (Region.Outline.Num() != 4 || FMath::Abs(HullArea - 100.0) > RegionTolerance ||
			Region.Outline.ContainsByPredicate([](const FVector2D& Point)
			{
				return FMath::Abs(FMath::Abs(Point.X) - RegionHalfTile) > RegionTolerance ||
					FMath::Abs(FMath::Abs(Point.Y) - RegionHalfTile) > RegionTolerance;
			})))
		{
			continue; // the saved ceiling kit spans the full square
		}
		Result.Add(MoveTemp(Region));
	}
	return Result;
}

bool AcEnvCellPatch::Read(const uint8* Data, int64 Size, int64& Cursor, TArray<FAcEnvCellPatch>& OutPatches, FString& OutError)
{
	auto ReadShort = [Data](int64 Offset) { return static_cast<uint16>(Data[Offset] | (Data[Offset + 1] << 8)); };
	if (Cursor + 2 > Size) { OutError = TEXT("ACEP patch count is truncated"); return false; }
	const uint16 Count = ReadShort(Cursor); Cursor += 2;
	for (uint16 Index = 0; Index < Count; ++Index)
	{
		if (Cursor + 19 > Size) { OutError = TEXT("ACEP patch header is truncated"); return false; }
		FAcEnvCellPatch Patch;
		Patch.Slot = ReadShort(Cursor);
		float Values[4] = {};
		FMemory::Memcpy(Values, Data + Cursor + 2, sizeof(Values));
		Patch.Normal = FVector(Values[0], Values[1], Values[2]); Patch.Distance = Values[3];
		const uint8 Points = Data[Cursor + 18]; Cursor += 19;
		if (Points < 3 || Points > 32 || Cursor + Points * 8 > Size || Patch.Normal.ContainsNaN() ||
			!FMath::IsNearlyEqual(Patch.Normal.SizeSquared(), 1.0, .001) || !FMath::IsFinite(Patch.Distance) || FMath::Abs(Patch.Distance) > 200)
		{
			OutError = TEXT("ACEP patch frame is invalid or truncated"); return false;
		}
		for (uint8 Point = 0; Point < Points; ++Point)
		{
			float Coordinates[2] = {};
			FMemory::Memcpy(Coordinates, Data + Cursor, 8); Cursor += 8;
			Patch.Outline.Emplace(Coordinates[0], Coordinates[1]);
		}
		for (int32 Point = 0; Point < Points; ++Point)
		{
			const FVector2D& A = Patch.Outline[Point];
			const FVector2D& B = Patch.Outline[(Point + 1) % Points];
			const FVector2D& C = Patch.Outline[(Point + 2) % Points];
			if (A.ContainsNaN() || FMath::Abs(A.X) > 200 || FMath::Abs(A.Y) > 200 || FVector2D::CrossProduct(B - A, C - B) <= 1e-7)
			{
				OutError = TEXT("ACEP patch outline is invalid"); return false;
			}
		}
		OutPatches.Add(MoveTemp(Patch));
	}
	return true;
}
