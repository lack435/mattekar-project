#include "AcOlthoiWideRoomGeneratorGeneralGallery.h"

#include "AcOlthoiWideRoomGeneratorMath.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::RoundTo;
using AcOlthoiGeneratorMath::Sum;

static const ERole GalleryRoles[3] = {ERole::Floor, ERole::Wall, ERole::Crown};
static const TCHAR* GalleryRoleNames[3] = {TEXT("floor"), TEXT("wall"), TEXT("crown")};

static uint8 RoleBit(ERole Role)
{
	return Role == ERole::Floor ? 1 : Role == ERole::Wall ? 2 : Role == ERole::Crown ? 4 : 0;
}

// drawn_finishes when every one is a hive finish: a bit per role, 0 when the cell is not eligible.
static uint8 EligibleFinishes(const FAcEnvCell& Cell)
{
	uint8 Bits = 0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot)) { return 0; }
		const uint8 Bit = RoleBit(FinishRole(Cell.Surfaces[Patch.Slot]));
		if (!Bit) { return 0; }
		Bits |= Bit;
	}
	return Bits;
}

// spans_floor: three non-collinear floor bays distinguish a chamber from a passage.
static bool SpansFloor(TArray<TPair<double, double>> Positions)
{
	if (Positions.Num() < 3) { return false; }
	Positions.Sort([](const TPair<double, double>& A, const TPair<double, double>& B)
	{
		return A.Key < B.Key || (A.Key == B.Key && A.Value < B.Value);
	});
	const TPair<double, double>& Origin = Positions[0];
	const double Dx = Positions[1].Key - Origin.Key;
	const double Dy = Positions[1].Value - Origin.Value;
	for (int32 Index = 2; Index < Positions.Num(); ++Index)
	{
		if (std::fabs(Dx * (Positions[Index].Value - Origin.Value) - Dy * (Positions[Index].Key - Origin.Key)) > 1.) { return true; }
	}
	return false;
}

TArray<TArray<uint32>> GeneralGalleryChambers(const FBlockSnapshot& Block)
{
	TArray<TArray<uint32>> Result;
	TMap<uint32, uint8> Eligible;
	for (const TPair<uint32, FAcEnvCell>& Cell : Block.Cells)
	{
		if (const uint8 Bits = EligibleFinishes(Cell.Value)) { Eligible.Add(Cell.Key, Bits); }
	}
	// A wide reciprocal opening also joins an upper vault to its floor bay.
	TMap<uint32, TArray<uint32>> Links;
	for (const TPair<uint32, uint8>& Cell : Eligible)
	{
		TArray<uint32>& Linked = Links.Add(Cell.Key);
		for (const FAcEnvCellPortal& Portal : Block.Find(Cell.Key)->Portals)
		{
			const uint32 Other = PortalCell(Block.Word, Portal);
			if (Eligible.Contains(Other) && Portal.bHasBounds && Max(Portal.Max.X - Portal.Min.X, Portal.Max.Y - Portal.Min.Y) >= 9.5)
			{
				Linked.AddUnique(Other);
			}
		}
		Linked.Sort();
	}
	TArray<uint32> Remaining;
	Eligible.GetKeys(Remaining);
	Remaining.Sort();
	TSet<uint32> Left(Remaining);
	for (const uint32 Seed : Remaining)
	{
		// The lowest cell seeds each room, so rooms come out in a fixed order.
		if (!Left.Contains(Seed)) { continue; }
		Left.Remove(Seed);
		TArray<uint32> Room{Seed};
		for (int32 Next = 0; Next < Room.Num(); ++Next)
		{
			const uint32 CellId = Room[Next];
			for (const uint32 Other : Links[CellId])
			{
				if (Left.Contains(Other) && Links[Other].Contains(CellId))
				{
					Room.Add(Other);
					Left.Remove(Other);
				}
			}
		}
		TArray<TPair<double, double>> Floors;
		uint8 Union = 0;
		for (const uint32 CellId : Room)
		{
			const uint8 Bits = Eligible[CellId];
			Union |= Bits;
			if (Bits & RoleBit(ERole::Floor))
			{
				const FVector& Position = Block.Find(CellId)->AcPos;
				Floors.AddUnique(TPair<double, double>(RoundTo(Position.X, 2) + 0.0, RoundTo(Position.Y, 2) + 0.0));
			}
		}
		if (SpansFloor(MoveTemp(Floors)) && Union == 7)
		{
			Room.Sort();
			Result.Add(MoveTemp(Room));
		}
	}
	return Result;
}

namespace
{
	/** add_rooms' shared key as a hash: a byte stream of the tuple's content. */
	struct FGalleryKeyWriter
	{
		FSHA1 Hash;
		void Bytes(const void* Data, int32 Size) { Hash.Update(static_cast<const uint8*>(Data), Size); }
		void Word(uint32 Value) { Bytes(&Value, sizeof(Value)); }
		void Number(double Value) { Value += 0.0; Bytes(&Value, sizeof(Value)); }
	};
}

bool DescribeChamber(const FBlockSnapshot& Block, TConstArrayView<uint32> Chamber, TArray<FGalleryCell>& OutCells, FString& OutError)
{
	OutCells.Reset();
	for (const uint32 CellId : Chamber)
	{
		const FAcEnvCell& Native = *Block.Find(CellId);
		FRow Row;
		Row.Cell = CellId;
		Row.Shape = Native.ShapeKey;
		Row.Position = Native.AcPos;
		Row.Rotation = {Native.AcRot.W, Native.AcRot.X, Native.AcRot.Y, Native.AcRot.Z};
		Row.Surfaces = Native.Surfaces;
		Row.Patches = Native.Patches;
		FGalleryCell& Cell = OutCells.AddDefaulted_GetRef();
		Cell.Cell = CellId;
		if (!Describe(MakeArrayView(&Row, 1), {}, Cell.Patches, OutError)) { return false; }
	}
	for (FGalleryCell& Cell : OutCells)
	{
		const FAcEnvCell& Native = *Block.Find(Cell.Cell);
		TArray<const FPatch*> Near;
		for (const FPatch& Patch : Cell.Patches) { Near.Add(&Patch); }
		TArray<uint32> Others;
		for (const FAcEnvCellPortal& Portal : Native.Portals)
		{
			const uint32 Other = PortalCell(Block.Word, Portal);
			if (Other != Cell.Cell) { Others.AddUnique(Other); }
		}
		Others.Sort();
		for (const uint32 Other : Others)
		{
			if (const FGalleryCell* Neighbor = OutCells.FindByPredicate([Other](const FGalleryCell& Candidate) { return Candidate.Cell == Other; }))
			{
				for (const FPatch& Patch : Neighbor->Patches) { Near.Add(&Patch); }
			}
		}
		FGalleryKeyWriter Writer;
		Writer.Word(Native.ShapeKey);
		Writer.Word(Native.Patches.Num());
		for (const FAcEnvCellPatch& Patch : Native.Patches) { Writer.Word(Native.Surfaces[Patch.Slot]); }
		Writer.Number(Native.AcPos.X); Writer.Number(Native.AcPos.Y); Writer.Number(Native.AcPos.Z);
		Writer.Number(Native.AcRot.W); Writer.Number(Native.AcRot.X); Writer.Number(Native.AcRot.Y); Writer.Number(Native.AcRot.Z);
		Writer.Word(Cell.Patches.Num());
		for (const FPatch& Patch : Cell.Patches)
		{
			const TArray<bool> Edges = ExposedEdges(Patch, Near);
			Writer.Word(Edges.Num());
			for (const bool bExposed : Edges) { Writer.Word(bExposed ? 1 : 0); }
			Cell.Borders.Add(Edges);
		}
		Writer.Hash.Final();
		Writer.Hash.GetHash(Cell.Key.Hash);
	}
	return true;
}

void FitGeneralGalleryOwner(const FGalleryCell& Cell, const FFitInputs& Inputs, FOwner& OutOwner)
{
	OutOwner = FOwner();
	OutOwner.Cell = Cell.Cell;
	OutOwner.bGalleryFallback = true;
	const auto Sample = [&Inputs](ERole Role, double U, double V) { return Inputs.Relief(Role, U, V); };
	for (int32 Role = 0; Role < 3; ++Role)
	{
		TArray<int32> Faces;
		for (int32 Index = 0; Index < Cell.Patches.Num(); ++Index)
		{
			if (Cell.Patches[Index].Role == GalleryRoles[Role]) { Faces.Add(Index); }
		}
		if (Faces.IsEmpty()) { continue; }
		FLevels Levels;
		for (const double Step : {50., 80., 125., 200.})
		{
			TArray<FMesh> Parts;
			for (const int32 Index : Faces) { Parts.Add(Build(Cell.Patches[Index], Step, Sample, Cell.Borders[Index])); }
			Levels.Add(Combine(Parts));
		}
		OutOwner.Groups.Set(GalleryRoleNames[Role], MoveTemp(Levels));
	}
	// Use the broadest upright plate as a seat for an existing lilac organ.
	// All coordinates belong to this shell, so walls can face any direction.
	const FPatch* Wall = nullptr;
	double Broadest = 0.0;
	for (const FPatch& Patch : Cell.Patches)
	{
		if (Patch.Role != ERole::Wall || !(std::fabs(Patch.WorldNormal.Z) < .25)) { continue; }
		const double Area = AcOlthoiWideRoomGenerator::Area(Patch.Outline);
		if (Area >= 40000. && (!Wall || Area > Broadest))
		{
			Wall = &Patch;
			Broadest = Area;
		}
	}
	if (!Wall) { return; }
	TArray<double> Us, Vs;
	for (const FVector2D& Point : Wall->Outline)
	{
		Us.Add(Point.X);
		Vs.Add(Point.Y);
	}
	const double A = Sum(Us) / Wall->Outline.Num();
	const double B = Sum(Vs) / Wall->Outline.Num();
	const FVector& Normal = Wall->Normal;
	const double Lift = 100 * Wall->Distance + 6.;
	const FVector Point(Normal.X * Lift + A * Wall->U.X + B * Wall->V.X, Normal.Y * Lift + A * Wall->U.Y + B * Wall->V.Y,
		Normal.Z * Lift + A * Wall->U.Z + B * Wall->V.Z);
	FSpineLight& Light = OutOwner.SpineLights.AddDefaulted_GetRef();
	Light.Point = FVector(Point.X, -Point.Y, Point.Z);
	Light.Normal = FVector(Normal.X, -Normal.Y, Normal.Z);
	Light.Colour = FVector(.56, .37, .67);
	Light.Scale = .88;
	Light.Power = 130.;
	Light.Reach = 805.;
	Light.Falloff = 1.45;
	Light.EmitterOffset = 104.;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
