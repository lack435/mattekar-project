#include "AcOlthoiWideRoomGeneratorSurvey.h"

#include "AcOlthoiWideRoomGeneratorMath.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Power;
using AcOlthoiGeneratorMath::Sum;

// AcEnvCellProfile::Matches takes a patch for a face within these of its normal and plane distance.
static constexpr double NormalTolerance = .0001;
static constexpr double DistanceTolerance = .001;

ERole FinishRole(uint32 Finish)
{
	switch (Finish)
	{
	case GroundFinish: return ERole::Floor;
	case WallFinish: return ERole::Wall;
	case RoofFinish: return ERole::Crown;
	default: return ERole::None;
	}
}

FVector Along(const FVector& Normal)
{
	const FVector Axis = std::fabs(Normal.Z) > .999
		? FVector(1 - Normal.X * Normal.X, -Normal.Y * Normal.X, -Normal.Z * Normal.X) : FVector(-Normal.Y, Normal.X, 0.0);
	const double Squares[3] = {Axis.X * Axis.X, Axis.Y * Axis.Y, Axis.Z * Axis.Z};
	const double Length = Power(Sum(Squares), .5);
	return FVector(Axis.X / Length, Axis.Y / Length, Axis.Z / Length);
}

bool Profile(const TArray<FAcEnvCellPatch>& Patches, TConstArrayView<uint32> Surfaces, FVector& OutLow, FVector& OutHigh,
	TArray<FFace>& OutFaces, FString& OutError)
{
	OutFaces.Reset();
	double Low[3] = {INFINITY, INFINITY, INFINITY};
	double High[3] = {-INFINITY, -INFINITY, -INFINITY};
	for (const FAcEnvCellPatch& Patch : Patches)
	{
		if (!Surfaces.IsValidIndex(Patch.Slot)) { OutError = TEXT("patch slot outside the cell's surfaces"); return false; }
		const FVector& Normal = Patch.Normal;
		const double Distance = Patch.Distance;
		const FVector U = Along(Normal);
		const FVector V(Normal.Y * U.Z - Normal.Z * U.Y, Normal.Z * U.X - Normal.X * U.Z, Normal.X * U.Y - Normal.Y * U.X);
		double Area = 0.0;
		const int32 Points = Patch.Outline.Num();
		for (int32 Index = 0; Index < Points; ++Index)
		{
			const double A = Patch.Outline[Index].X;
			const double B = Patch.Outline[Index].Y;
			const double C = Patch.Outline[(Index + 1) % Points].X;
			const double D = Patch.Outline[(Index + 1) % Points].Y;
			Area += (A * D - B * C) * .5;
			double Point[3] = {Normal.X * Distance + U.X * A + V.X * B, Normal.Y * Distance + U.Y * A + V.Y * B,
				Normal.Z * Distance + U.Z * A + V.Z * B};
			Point[1] = -Point[1];
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Low[Axis] = Min(Low[Axis], Point[Axis]);
				High[Axis] = Max(High[Axis], Point[Axis]);
			}
		}
		const uint32 Finish = Surfaces[Patch.Slot];
		bool bMerged = false;
		for (FFace& Face : OutFaces)
		{
			const double NormalApart = Max(Max(std::fabs(Face.Normal.X - Normal.X), std::fabs(Face.Normal.Y - Normal.Y)),
				std::fabs(Face.Normal.Z - Normal.Z));
			const double Apart = Max(NormalApart / NormalTolerance, std::fabs(Face.Distance - Distance) / DistanceTolerance);
			if (Face.Finish == Finish && Apart < .5)
			{
				Face.Area += Area;
				bMerged = true;
				break;
			}
			if (Face.Finish == Finish && Apart < 1.5)
			{
				OutError = TEXT("two faces of one finish lie too close for the matcher to tell apart");
				return false;
			}
		}
		if (!bMerged) { OutFaces.Add({Finish, Normal, Distance, Area}); }
	}
	OutLow = FVector(Low[0], Low[1], Low[2]);
	OutHigh = FVector(High[0], High[1], High[2]);
	return true;
}

bool IsHive(const FAcEnvCell& Cell)
{
	if (Cell.Patches.IsEmpty()) { return false; }
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || FinishRole(Cell.Surfaces[Patch.Slot]) == ERole::None) { return false; }
	}
	return true;
}

static uint32 FullOther(uint32 Word, const FAcEnvCellPortal& Portal)
{
	return (Word << 16) | Portal.OtherCell;
}

bool MeasuredRows(const FBlockSnapshot& Block, const TSet<uint32>& Room, const TSet<uint32>& Near, TArray<FRow>& OutRows,
	FString& OutError)
{
	OutRows.Reset();
	TArray<uint32> Ordered = Near.Array();
	Ordered.Sort();
	for (const uint32 CellId : Ordered)
	{
		const FAcEnvCell* Cell = Block.Find(CellId);
		if (!Cell) { OutError = FString::Printf(TEXT("cell %08X is not in its block"), CellId); return false; }
		FRow& Row = OutRows.AddDefaulted_GetRef();
		Row.Cell = CellId;
		Row.bRoom = Room.Contains(CellId);
		Row.Shape = Cell->ShapeKey;
		Row.Position = Cell->AcPos;
		Row.Rotation = {Cell->AcRot.W, Cell->AcRot.X, Cell->AcRot.Y, Cell->AcRot.Z};
		Row.bTimberBridge = Cell->Statics.ContainsByPredicate([](const FAcScenePlacement& Static)
		{
			return Static.ModelId == TimberBridgeModel;
		});
		Row.Surfaces = Cell->Surfaces;
		if (!Profile(Cell->Patches, Cell->Surfaces, Row.Low, Row.High, Row.Faces, OutError)) { return false; }
		for (const FAcEnvCellPortal& Portal : Cell->Portals)
		{
			Row.Portals.Add({Portal.PolygonId, FullOther(Block.Word, Portal), Portal.bHasBounds, Portal.Min, Portal.Max});
		}
		Row.Patches = Cell->Patches;
	}
	return true;
}

bool SurveyRoom(const FBlockSnapshot& Block, uint32 Seed, TArray<FRow>& OutRows, FString& OutError)
{
	OutRows.Reset();
	const FAcEnvCell* SeedCell = (Seed >> 16) == Block.Word ? Block.Find(Seed) : nullptr;
	if (!SeedCell || !IsHive(*SeedCell))
	{
		OutError = TEXT("Choose a cell whose actual patches use the hive finishes");
		return false;
	}
	TSet<uint32> Room{Seed};
	TArray<uint32> Queue{Seed};
	for (int32 Next = 0; Next < Queue.Num(); ++Next)
	{
		const FAcEnvCell& Cell = *Block.Find(Queue[Next]);
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			const uint32 Other = FullOther(Block.Word, Portal);
			const FAcEnvCell* Neighbor = Block.Find(Other);
			if (!Portal.bHasBounds || !Neighbor || Room.Contains(Other) || !IsHive(*Neighbor)) { continue; }
			if (Max(Portal.Max.X - Portal.Min.X, Portal.Max.Y - Portal.Min.Y) < 9.5) { continue; }
			Room.Add(Other);
			Queue.Add(Other);
			if (Room.Num() > 100)
			{
				OutError = TEXT("Wide portal discovery crossed too many cells; scope the room manually");
				return false;
			}
		}
	}
	TSet<uint32> Near = Room;
	for (const uint32 CellId : Room)
	{
		for (const FAcEnvCellPortal& Portal : Block.Find(CellId)->Portals)
		{
			if (Block.Find(FullOther(Block.Word, Portal))) { Near.Add(FullOther(Block.Word, Portal)); }
		}
	}
	// A floor aperture's ramp owns neither its rear cap nor the lower outlet.
	// Keep those immediate neighbors for fitting, without exploring the tunnel.
	TArray<uint32> Ramps;
	for (const uint32 CellId : Near)
	{
		const FAcEnvCell& Cell = *Block.Find(CellId);
		if (Room.Contains(CellId)) { continue; }
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			if (!Cell.Surfaces.IsValidIndex(Patch.Slot)) { OutError = TEXT("patch slot outside the cell's surfaces"); return false; }
			if (Cell.Surfaces[Patch.Slot] == CaveRampFinish && .7 < Patch.Normal.Z && Patch.Normal.Z < .95)
			{
				Ramps.Add(CellId);
				break;
			}
		}
	}
	for (const uint32 CellId : Ramps)
	{
		for (const FAcEnvCellPortal& Portal : Block.Find(CellId)->Portals)
		{
			if (Block.Find(FullOther(Block.Word, Portal))) { Near.Add(FullOther(Block.Word, Portal)); }
		}
	}
	return MeasuredRows(Block, Room, Near, OutRows, OutError);
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
