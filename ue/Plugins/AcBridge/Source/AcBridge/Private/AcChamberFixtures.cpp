#include "AcDarkChamber.h"

#include "AcAuthoredPropPolicy.h"
#include "AcDungeonGeneration.h"
#include "AcEnvCellPatch.h"
#include "AcWallTorchComponent.h"

void AcDarkChamber::FitWallFixtures(const AcDungeonGeneration::FBlockSnapshot& Block, TMap<uint32, FTile>& Tiles)
{
	const FVector Mirror(1., -1., 1.);
	for (const TPair<uint32, FAcEnvCell>& Pair : Block.Cells)
	{
		const FAcEnvCell& Cell = Pair.Value;
		if (Cell.Statics.IsEmpty() || !Tiles.Contains(Pair.Key)) { continue; }
		for (const FAcScenePlacement& Static : Cell.Statics)
		{
			if (Static.Scale <= 0.f || (!UAcWallTorchComponent::IsWallTorchSetup(Static.ModelId) &&
				AcAuthoredProp::Role(Static.ModelId) != AcAuthoredProp::ERole::WallLantern)) { continue; }
			const FVector Pivot = Cell.AcRot.UnrotateVector(Static.AcPos - Cell.AcPos);
			double Nearest = .4 * Static.Scale;
			const FAcEnvCellPatch* Wall = nullptr;
			for (const FAcEnvCellPatch& Patch : Cell.Patches)
			{
				if (FMath::Abs(Patch.Normal.Z) > .001) { continue; }
				const double Gap = FVector::DotProduct(Pivot, Patch.Normal) - Patch.Distance;
				if (Gap < -.01 || Gap > Nearest || !AcEnvCellPatch::OnMountingFace(Patch, Pivot)) { continue; }
				Nearest = Gap;
				Wall = &Patch;
			}
			if (!Wall) { continue; }
			const FVector Normal = Cell.AcRot.RotateVector(Wall->Normal);
			const FVector Plate = Static.AcPos - Normal * Nearest;
			// Share the falloff across an open cell edge, never through a
			// partition. Each tile can have its own rotated chamber frame.
			TArray<uint32, TInlineAllocator<4>> Pending{Pair.Key};
			for (int32 Index = 0; Index < Pending.Num(); ++Index)
			{
				const uint32 Id = Pending[Index];
				FTile* Tile = Tiles.Find(Id);
				if (!Tile || Tile->IsBankedRoom()) { continue; }
				const FAcEnvCell& Part = *Block.Find(Id);
				const FVector Local = Part.AcRot.UnrotateVector(Plate - Part.AcPos);
				Tile->WallFixtures.Add(FWallFixture{
					Tile->Frame.TransformPosition(Local * Mirror * 100.),
					Tile->Frame.TransformVectorNoScale(Part.AcRot.UnrotateVector(Normal) * Mirror), Static.Scale});
				for (const FAcEnvCellPortal& Link : Part.Portals)
				{
					if (!Link.bHasBounds || Link.OtherCell == 0xffff) { continue; }
					const FBox Bounds(Link.Min, Link.Max);
					if (Bounds.ComputeSquaredDistanceToPoint(Local) <= FMath::Square(1.8 * Static.Scale + .08))
					{
						Pending.AddUnique((Id & 0xffff0000u) | Link.OtherCell);
					}
				}
			}
		}
	}
}

namespace
{
constexpr double ThinWallMaxThicknessM = .50;
constexpr double ThinWallMarginCm = 1.5;
constexpr double ThinWallSoftKCm = 6.;
constexpr double ThinWallFadeCm = 120.;
constexpr double ThinWallDepthStartCm = 80.;
constexpr double ThinWallDepthEndCm = 160.;
constexpr double ThinWallPropagateM = 2.;
constexpr double ThinWallGridBucketM = 16.;

struct FWorldWallPatch
{
	uint32 CellId = 0;
	FVector Normal = FVector::ZeroVector;
	FVector Tangent = FVector::ZeroVector;
	FVector Up = FVector::ZeroVector;
	FVector Center = FVector::ZeroVector;
	double PlaneD = 0.;
	double CenterT = 0.;
	double HalfT = 0.;
	double CenterU = 0.;
	double HalfU = 0.;
	FBox Bounds{ForceInit};
};

static FIntVector ThinWallBucket(const FVector& Position)
{
	return FIntVector(
		FMath::FloorToInt(Position.X / ThinWallGridBucketM),
		FMath::FloorToInt(Position.Y / ThinWallGridBucketM),
		FMath::FloorToInt(Position.Z / ThinWallGridBucketM));
}

static FBox PortalWorldBox(const FAcEnvCell& Cell, const FAcEnvCellPortal& Link)
{
	FBox Box(ForceInit);
	const FVector Min = Link.Min;
	const FVector Max = Link.Max;
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const FVector Local(
			(Corner & 1) ? Max.X : Min.X,
			(Corner & 2) ? Max.Y : Min.Y,
			(Corner & 4) ? Max.Z : Min.Z);
		Box += Cell.AcPos + Cell.AcRot.RotateVector(Local);
	}
	return Box;
}

static double SnapTenths(double Value)
{
	const double Snapped = FMath::RoundToDouble(Value * 10.) * .1;
	return Snapped == 0. ? 0. : Snapped;
}

static FVector NormalizeZero(const FVector& Value)
{
	return FVector(
		Value.X == 0. ? 0. : Value.X,
		Value.Y == 0. ? 0. : Value.Y,
		Value.Z == 0. ? 0. : Value.Z);
}

static void AddThinWallEntry(TArray<AcDarkChamber::FThinWall>& OutWalls, const AcDarkChamber::FThinWall& Candidate)
{
	// Merge only exact snapped geometry so the merged set is order-independent.
	for (AcDarkChamber::FThinWall& Existing : OutWalls)
	{
		if (Existing.Normal == Candidate.Normal &&
			Existing.Tangent == Candidate.Tangent &&
			Existing.Center == Candidate.Center &&
			Existing.HalfWidth == Candidate.HalfWidth &&
			Existing.HalfHeight == Candidate.HalfHeight)
		{
			Existing.Thickness = FMath::Min(Existing.Thickness, Candidate.Thickness);
			return;
		}
	}
	OutWalls.Add(Candidate);
}
} // namespace

void AcDarkChamber::FitThinWalls(const AcDungeonGeneration::FBlockSnapshot& Block, TMap<uint32, FTile>& Tiles)
{
	if (Tiles.IsEmpty()) { return; }

	TArray<FWorldWallPatch> Patches;
	Patches.Reserve(Block.Cells.Num() * 4);
	TMap<uint32, TPair<int32, int32>> TileRanges;
	TileRanges.Reserve(Tiles.Num());
	TMap<FIntVector, TArray<int32, TInlineAllocator<8>>> Grid;

	for (const TPair<uint32, FAcEnvCell>& Pair : Block.Cells)
	{
		const FAcEnvCell& Cell = Pair.Value;
		if (Cell.Patches.IsEmpty()) { continue; }
		const int32 Start = Patches.Num();
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			if (FMath::Abs(Patch.Normal.Z) > .35 || Patch.Outline.Num() < 3) { continue; }
			const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
			const FVector LocalUp = FVector::CrossProduct(Patch.Normal, Along);
			const FVector WorldNormal = Cell.AcRot.RotateVector(Patch.Normal).GetSafeNormal();
			if (WorldNormal.IsNearlyZero()) { continue; }
			FVector WorldTangent = FVector::CrossProduct(FVector::UpVector, WorldNormal).GetSafeNormal2D();
			if (WorldTangent.IsNearlyZero()) { WorldTangent = FVector::XAxisVector; }
			const FVector WorldUp = FVector::CrossProduct(WorldNormal, WorldTangent).GetSafeNormal();
			const double PlaneD = FVector::DotProduct(Cell.AcPos, WorldNormal) + Patch.Distance;

			FBox Bounds(ForceInit);
			double MinT = UE_BIG_NUMBER, MaxT = -UE_BIG_NUMBER;
			double MinU = UE_BIG_NUMBER, MaxU = -UE_BIG_NUMBER;
			for (const FVector2D& UV : Patch.Outline)
			{
				const FVector Local = Patch.Normal * Patch.Distance + Along * UV.X + LocalUp * UV.Y;
				const FVector World = Cell.AcPos + Cell.AcRot.RotateVector(Local);
				Bounds += World;
				const double T = FVector::DotProduct(World, WorldTangent);
				const double U = FVector::DotProduct(World, WorldUp);
				MinT = FMath::Min(MinT, T);
				MaxT = FMath::Max(MaxT, T);
				MinU = FMath::Min(MinU, U);
				MaxU = FMath::Max(MaxU, U);
			}
			const double HalfT = .5 * (MaxT - MinT);
			const double HalfU = .5 * (MaxU - MinU);
			if (HalfT < .05 || HalfU < .05) { continue; }

			const int32 Index = Patches.Num();
			FWorldWallPatch& Info = Patches.AddDefaulted_GetRef();
			Info.CellId = Pair.Key;
			Info.Normal = WorldNormal;
			Info.Tangent = WorldTangent;
			Info.Up = WorldUp;
			Info.PlaneD = PlaneD;
			Info.CenterT = .5 * (MinT + MaxT);
			Info.HalfT = HalfT;
			Info.CenterU = .5 * (MinU + MaxU);
			Info.HalfU = HalfU;
			Info.Center = WorldNormal * PlaneD + WorldTangent * Info.CenterT + WorldUp * Info.CenterU;
			Info.Bounds = Bounds;
			Grid.FindOrAdd(ThinWallBucket(Info.Center)).Add(Index);
		}
		const int32 Count = Patches.Num() - Start;
		if (Count > 0 && Tiles.Contains(Pair.Key))
		{
			TileRanges.Add(Pair.Key, {Start, Count});
		}
	}

	if (TileRanges.IsEmpty()) { return; }

	TArray<uint32> TileIds;
	TileRanges.GetKeys(TileIds);
	TileIds.Sort();

	const FVector Mirror(1., -1., 1.);
	for (const uint32 CellId : TileIds)
	{
		const TPair<int32, int32> Range = TileRanges.FindChecked(CellId);
		for (int32 PatchIndex = Range.Key; PatchIndex < Range.Key + Range.Value; ++PatchIndex)
		{
			const FWorldWallPatch& A = Patches[PatchIndex];
			const FBox QueryBox = A.Bounds.ExpandBy(ThinWallMaxThicknessM + .05);
			const FIntVector Bucket = ThinWallBucket(A.Center);
			for (int32 Dz = -1; Dz <= 1; ++Dz)
			{
				for (int32 Dy = -1; Dy <= 1; ++Dy)
				{
					for (int32 Dx = -1; Dx <= 1; ++Dx)
					{
						const TArray<int32, TInlineAllocator<8>>* Candidates = Grid.Find(Bucket + FIntVector(Dx, Dy, Dz));
						if (!Candidates) { continue; }
						for (const int32 OtherIndex : *Candidates)
						{
							const FWorldWallPatch& B = Patches[OtherIndex];
							if (B.CellId == CellId || !QueryBox.Intersect(B.Bounds)) { continue; }
							if (FVector::DotProduct(A.Normal, B.Normal) > -.95) { continue; }
							const double ThicknessM = A.PlaneD + B.PlaneD;
							if (ThicknessM < -.02 || ThicknessM > ThinWallMaxThicknessM) { continue; }

							const double BCenterT = FVector::DotProduct(B.Center, A.Tangent);
							const double BExtentT = FMath::Abs(FVector::DotProduct(B.Tangent, A.Tangent)) * B.HalfT +
								FMath::Abs(FVector::DotProduct(B.Up, A.Tangent)) * B.HalfU;
							const double T0 = FMath::Max(A.CenterT - A.HalfT, BCenterT - BExtentT);
							const double T1 = FMath::Min(A.CenterT + A.HalfT, BCenterT + BExtentT);
							if (T1 - T0 < .10) { continue; }

							const double BCenterU = FVector::DotProduct(B.Center, A.Up);
							const double BExtentU = FMath::Abs(FVector::DotProduct(B.Tangent, A.Up)) * B.HalfT +
								FMath::Abs(FVector::DotProduct(B.Up, A.Up)) * B.HalfU;
							const double U0 = FMath::Max(A.CenterU - A.HalfU, BCenterU - BExtentU);
							const double U1 = FMath::Min(A.CenterU + A.HalfU, BCenterU + BExtentU);
							if (U1 - U0 < .10) { continue; }

							const double HalfWidthM = .5 * (T1 - T0);
							const double HalfHeightM = .5 * (U1 - U0);
							const FVector Mid = A.Normal * A.PlaneD + A.Tangent * (.5 * (T0 + T1)) + A.Up * (.5 * (U0 + U1));
							const double ThicknessCm = SnapTenths(FMath::Max(0., ThicknessM * 100.));

							FBox ReachBox(ForceInit);
							for (const double SignT : {-1., 1.})
							{
								for (const double SignU : {-1., 1.})
								{
									ReachBox += Mid + A.Tangent * (SignT * HalfWidthM) + A.Up * (SignU * HalfHeightM);
								}
							}
							ReachBox = ReachBox.ExpandBy(ThinWallPropagateM);

							// Carry the thin wall across open room portals so adjoining bays,
							// storeys and corners sample the exact same relief field.
							TArray<uint32, TInlineAllocator<8>> Pending{CellId};
							for (int32 Index = 0; Index < Pending.Num(); ++Index)
							{
								const uint32 Id = Pending[Index];
								FTile* Tile = Tiles.Find(Id);
								if (!Tile) { continue; }
								const FAcEnvCell& Part = *Block.Find(Id);
								const FVector LocalCenter = Part.AcRot.UnrotateVector(Mid - Part.AcPos) * Mirror * 100.;
								const FVector LocalNormal = Part.AcRot.UnrotateVector(A.Normal) * Mirror;
								const FVector LocalTangent = Part.AcRot.UnrotateVector(A.Tangent) * Mirror;

								FThinWall Entry;
								Entry.Center = NormalizeZero(Tile->Frame.TransformPosition(LocalCenter).GridSnap(.1));
								Entry.Normal = NormalizeZero(Tile->Frame.TransformVectorNoScale(LocalNormal).GridSnap(.001).GetSafeNormal());
								Entry.Tangent = NormalizeZero(Tile->Frame.TransformVectorNoScale(LocalTangent).GridSnap(.001).GetSafeNormal());
								Entry.HalfWidth = SnapTenths(HalfWidthM * 100.);
								Entry.HalfHeight = SnapTenths(HalfHeightM * 100.);
								Entry.Thickness = ThicknessCm;
								AddThinWallEntry(Tile->ThinWalls, Entry);

								for (const FAcEnvCellPortal& Link : Part.Portals)
								{
									if (!Link.bHasBounds || Link.OtherCell == 0xffff) { continue; }
									const uint32 NextId = (Id & 0xffff0000u) | Link.OtherCell;
									if (Tiles.Contains(NextId) && !Pending.Contains(NextId) &&
										ReachBox.Intersect(PortalWorldBox(Part, Link)))
									{
										Pending.Add(NextId);
									}
								}
							}
						}
					}
				}
			}
		}
	}

	for (TPair<uint32, FTile>& Pair : Tiles)
	{
		if (Pair.Value.ThinWalls.Num() <= 1) { continue; }
		Pair.Value.ThinWalls.Sort([](const FThinWall& A, const FThinWall& B)
		{
			const auto TupleOf = [](const FThinWall& W)
			{
				return MakeTuple(
					W.Normal.X, W.Normal.Y, W.Normal.Z,
					W.Center.X, W.Center.Y, W.Center.Z,
					W.Tangent.X, W.Tangent.Y, W.Tangent.Z,
					W.HalfWidth, W.HalfHeight, W.Thickness);
			};
			return TupleOf(A) < TupleOf(B);
		});
	}
}

double AcDarkChamber::ThinWallReach(const FVector& Point, const FTile& Tile, double& OutMaxFloor)
{
	if (Tile.ThinWalls.IsEmpty()) { return 0.; }
	double BestReach = 0.;
	OutMaxFloor = -1000.;
	for (const FThinWall& Wall : Tile.ThinWalls)
	{
		const FVector Delta = Point - Wall.Center;
		const double Dist = FVector::DotProduct(Delta, Wall.Normal);
		if (Dist < -60. || Dist > ThinWallDepthEndCm) { continue; }
		const double Along = FMath::Max(0., FMath::Abs(FVector::DotProduct(Delta, Wall.Tangent)) - Wall.HalfWidth);
		const FVector Up = FVector::CrossProduct(Wall.Normal, Wall.Tangent);
		const double Vert = FMath::Max(0., FMath::Abs(FVector::DotProduct(Delta, Up)) - Wall.HalfHeight);
		const double Outside = FMath::Sqrt(Along * Along + Vert * Vert);
		if (Outside >= ThinWallFadeCm) { continue; }
		const double Reach = (1. - FMath::SmoothStep(0., ThinWallFadeCm, Outside)) *
			(1. - FMath::SmoothStep(ThinWallDepthStartCm, ThinWallDepthEndCm, Dist));
		if (Reach > 0.)
		{
			BestReach = FMath::Max(BestReach, Reach);
			OutMaxFloor = FMath::Max(OutMaxFloor, ThinWallMarginCm - Wall.Thickness);
		}
	}
	return BestReach;
}

FVector AcDarkChamber::ApplyThinWalls(const FVector& Point, const FTile& Tile, const FVector& Offset, double Pin)
{
	if (Tile.ThinWalls.IsEmpty() || Pin <= 0.) { return Offset; }
	struct FNormalPush
	{
		FVector Normal;
		double Push;
	};
	TArray<FNormalPush, TInlineAllocator<4>> Pushes;
	for (const FThinWall& Wall : Tile.ThinWalls)
	{
		const FVector Delta = Point - Wall.Center;
		const double Dist = FVector::DotProduct(Delta, Wall.Normal);
		if (Dist < -60. || Dist > ThinWallDepthEndCm) { continue; }
		const double Along = FMath::Max(0., FMath::Abs(FVector::DotProduct(Delta, Wall.Tangent)) - Wall.HalfWidth);
		const FVector Up = FVector::CrossProduct(Wall.Normal, Wall.Tangent);
		const double Vert = FMath::Max(0., FMath::Abs(FVector::DotProduct(Delta, Up)) - Wall.HalfHeight);
		const double Outside = FMath::Sqrt(Along * Along + Vert * Vert);
		if (Outside >= ThinWallFadeCm) { continue; }
		const double Reach = (1. - FMath::SmoothStep(0., ThinWallFadeCm, Outside)) *
			(1. - FMath::SmoothStep(ThinWallDepthStartCm, ThinWallDepthEndCm, Dist));
		const double Floor = ThinWallMarginCm - Wall.Thickness;
		const double Current = Dist + FVector::DotProduct(Offset, Wall.Normal);
		const double Diff = Current - Floor;
		const double Smooth = Floor + .5 * (Diff + FMath::Sqrt(Diff * Diff + ThinWallSoftKCm * ThinWallSoftKCm));
		const double Push = Pin * Reach * FMath::Max(0., Smooth - Current);
		if (Push <= 0.) { continue; }
		FNormalPush* Existing = Pushes.FindByPredicate([&](const FNormalPush& Entry)
		{
			return FVector::DotProduct(Entry.Normal, Wall.Normal) > .99;
		});
		if (Existing) { Existing->Push = FMath::Max(Existing->Push, Push); }
		else { Pushes.Add({Wall.Normal, Push}); }
	}
	FVector Result = Offset;
	for (const FNormalPush& Entry : Pushes)
	{
		Result += Entry.Normal * Entry.Push;
	}
	return Result;
}

void AcDarkChamber::WriteThinWallsKey(AcDungeonGeneration::FKeyWriter& Writer, const FTile& Tile)
{
	Writer.Word(Tile.ThinWalls.Num());
	for (const FThinWall& Wall : Tile.ThinWalls)
	{
		Writer.Vector(Wall.Center);
		Writer.Vector(Wall.Normal);
		Writer.Vector(Wall.Tangent);
		Writer.Number(Wall.HalfWidth);
		Writer.Number(Wall.HalfHeight);
		Writer.Number(Wall.Thickness);
	}
}
