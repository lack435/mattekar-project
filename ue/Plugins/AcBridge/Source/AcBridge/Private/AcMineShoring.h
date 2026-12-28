#pragma once

#include "AcDarkChamber.h"
#include "AcDungeonGeneration.h"
#include "AcMineRock.h"
#include "AcPrefabLightSlots.h"
#include "AcWorldStreamerTypes.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Math/RandomStream.h"
#include "Math/RotationMatrix.h"

namespace AcMineShoring
{
// In the collapsed bay, the sheared header still carries a hook above
// the walkable slope. Coordinates are depth, span and rise from the shoulder.
inline const FVector BrokenHeaderStart(-33., -201., 303.);
inline const FVector BrokenHeaderEnd(31., 76., 257.);

struct FRoofBay
{
	FVector Foot = FVector::ZeroVector;
	FVector Inward = FVector::ZeroVector;
};

struct FCleat
{
	FVector Seat = FVector::ZeroVector;
	FVector Tip = FVector::ZeroVector;
	FVector Normal = FVector::UpVector;
};

// The rim of an internal ramp belongs to the upper walk, but the
// triangles that describe its sloping cheeks belong to the cut below.
struct FCutSide
{
	FVector Start = FVector::ZeroVector;
	FVector End = FVector::ZeroVector;
	FVector Foot = FVector::ZeroVector;

	FTransform FallenLantern() const
	{
		const FVector Axis = (End - Start).GetSafeNormal2D();
		const FQuat Pose = FRotationMatrix::MakeFromZX(Axis, FVector::UpVector).ToQuat();
		const FVector Wick = FMath::Lerp(Start, End, .63) + FVector::UpVector * 10.;
		return FTransform(Pose, Wick - Pose.RotateVector(AcMineWickOffset * .72), FVector(.72));
	}
};

// The upper lamp lies above the rim. Hang a second cage on the narrow
// return below it, opposite the bend into the lower passage. Keep the
// hook level and sink its plate into the overhanging clay.
inline TOptional<FTransform> DescentLantern(const FAcEnvCell& Cut)
{
	if (Cut.ShapeKey != 0x01E70001) { return {}; }
	for (const FAcEnvCellPatch& Face : Cut.Patches)
	{
		if (Face.Outline.Num() != 3 || Face.Normal.X < .85 || Face.Normal.Z > -.2) { continue; }
		const TArray<FVector> Points = AcDarkChamber::BankOutline(Face);
		const FVector Seat = (Points[0] + Points[1] + Points[2]) / 3.;
		const FVector Inward = (Face.Normal * FVector(1., -1., 0.)).GetSafeNormal();
		const FQuat Pose = FRotationMatrix::MakeFromYZ(Inward, FVector::UpVector).ToQuat();
		return FTransform(Pose, Seat + Inward * 44., FVector(.86));
	}
	return {};
}

inline TArray<FCutSide> CutSides(const FAcEnvCell& Walk, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	TArray<FCutSide> Sides;
	if (Walk.ShapeKey != 0x01E70002) { return Sides; }
	for (const FAcEnvCellPortal& Link : Walk.Portals)
	{
		const FAcEnvCell* Cut = FindCell(Link.OtherCell);
		if (!Cut || Cut->ShapeKey != 0x01E70001 || !Cut->AcPos.Equals(Walk.AcPos, .002) ||
			!Cut->AcRot.Equals(Walk.AcRot, .001) || AcMineRock::ClassifyFaces(*Cut) != AcMineRock::EPart::Descent) { continue; }
		for (const FAcEnvCellPatch& Face : Cut->Patches)
		{
			if (Face.Outline.Num() != 3 || Face.Normal.Z >= .5) { continue; }
			const TArray<FVector> Points = AcDarkChamber::BankOutline(Face);
			for (int32 Index = 0; Index < 3; ++Index)
			{
				FCutSide Side{Points[Index], Points[(Index + 1) % 3], Points[(Index + 2) % 3]};
				if (FMath::Abs(Side.Start.Z) > .1 || FMath::Abs(Side.End.Z) > .1 ||
					Side.Foot.Z > -200. || FVector::Dist(Side.Start, Side.End) < 330.) { continue; }
				if (Side.Start.Y > Side.End.Y) { Swap(Side.Start, Side.End); }
				const auto Occupied = [&](const FAcScenePlacement& Item)
				{
					const FVector Point = Walk.AcRot.UnrotateVector(Item.AcPos - Walk.AcPos) * FVector(100., -100., 100.);
					return FMath::PointDistToSegment(Point, Side.Start, Side.End) < 128. ||
						FMath::PointDistToSegment(Point, Side.Start, Side.Foot) < 128. ||
						FMath::PointDistToSegment(Point, Side.End, Side.Foot) < 128.;
				};
				if (!Walk.Statics.ContainsByPredicate(Occupied) && !Cut->Statics.ContainsByPredicate(Occupied))
				{
					Sides.Add(Side);
				}
			}
		}
	}
	return Sides;
}

// One surviving bay, with optional returns where the wall turns or
// a broken post can follow the slope above the lantern.
struct FRun
{
	FVector Toe = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
	FVector Wall = FVector::ZeroVector;
	FVector Inward = FVector::ZeroVector;
	FVector Opening = FVector::ZeroVector;
	FVector Corner = FVector::ZeroVector;
	FVector FallenTip = FVector::ZeroVector;
	FVector LiningInward = FVector::ZeroVector;
	TArray<FRoofBay> Roof;
	TArray<FCutSide> Cut;
	TArray<FCleat> Cleats;
	uint8 RailSides = 0;
	uint32 Variant = 0;
	bool bTaper = false;

	FTransform DoorFrame() const
	{
		const FVector IntoRoom = -Opening.GetSafeNormal2D();
		return FTransform(FRotationMatrix::MakeFromYZ(IntoRoom, FVector::UpVector).ToQuat(), Opening);
	}

	FTransform DoorLantern() const
	{
		// Plate sits on the front of the timber, with the cage clear of
		// both the metal header and the 3.1 m swing of the native leaves.
		const FTransform Frame = DoorFrame();
		return FTransform(Frame.GetRotation(),
			Frame.TransformPosition(FVector(Variant & 1u ? -103. : 103., 84., 395.)), FVector(.9));
	}

	bool CanHangCornerLantern() const
	{
		return Variant == 2 && !Corner.IsZero() && Opening.IsZero();
	}

	FTransform CornerLantern() const
	{
		// Keep the plate on solid wood, short of the splintered end.
		const FVector Seat = FMath::Lerp(BrokenHeaderStart, BrokenHeaderEnd, .73);
		const FQuat Facing = FRotationMatrix::MakeFromYZ(Inward, FVector::UpVector).ToQuat();
		const FVector Ring = Wall + Inward * (Seat.X + 58.) + FVector::UpVector.Cross(Inward) * Seat.Y +
			FVector::UpVector * Seat.Z;
		return FTransform(Facing, Ring, FVector(.85));
	}

	FQuat BankFrame() const
	{
		return FRotationMatrix::MakeFromXZ(Normal, FVector::UpVector).ToQuat();
	}

	// Bank coordinates: X out of the dirt, Y along the contour, Z uphill.
	FVector LampSeat() const
	{
		if (bTaper) { return FVector(0., 0., 100. / Normal.Z); }
		return FVector(0., Variant == 3 ? 151. : -151., 161.);
	}

	FTransform Lantern() const
	{
		// The ring is the mesh origin. Bed the cage on its side with
		// its foot caught in the dirt, a little lower than the handle.
		const FQuat Bank = BankFrame();
		const double Hand = Variant & 1u ? 1. : -1.;
		const FQuat Pose = Bank * FRotator(-9., 0., Hand * 19.).Quaternion();
		const FVector Center = Toe + Bank.RotateVector(LampSeat()) + Normal * 5.;
		constexpr double Scale = .66;
		return FTransform(Pose, Center - Pose.RotateVector(AcMineWickOffset * Scale), FVector(Scale));
	}
};

// Both the light survey and the shell builder have the cell frame,
// even when the adjoining cells stream in a different order.
inline FRun FindRun(const FAcEnvCell& Cell)
{
	const FVector Mirror(1., -1., 1.);
	FRun Run;
	const uint32 Variant = (FMath::RoundToInt(Cell.AcPos.X * .1) + FMath::RoundToInt(Cell.AcPos.Y * .1) + 1) & 3;
	Run.Variant = Variant;
	double Best = 0.;
	double Longest = 0.;
	TArray<TPair<FVector, FVector>, TInlineAllocator<6>> Shoulders;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const bool bWall = FMath::Abs(Patch.Normal.Z) < .02;
		const bool bTaper = Patch.Outline.Num() == 3;
		const bool bBank = Patch.Normal.Z >= .7 && Patch.Normal.Z <= .92 &&
			(bTaper || (Patch.Outline.Num() == 4 && (Variant == 0 || Variant == 3)));
		if (!bWall && !bBank) { continue; }
		const FVector Normal = Patch.Normal * Mirror;
		const FVector Along = FVector::UpVector.Cross(Normal).GetSafeNormal();
		const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			const FVector& Start = Points[Index];
			const FVector& End = Points[(Index + 1) % Points.Num()];
			if (bWall)
			{
				// Only the high bank carries the flat crown of the splayed
				// opening. Its separate lower lining must never double it.
				const double Span = FVector::Dist(Start, End);
				if (FMath::Abs(Start.Z - 375.) < 1. && FMath::Abs(End.Z - 375.) < 1. &&
					FMath::Abs(Span - 290.) < 2.)
				{
					const FVector Mouth = (Start + End) * FVector(.5, .5, 0.);
					if ((Mouth + Normal * 500.).Size() < 2. &&
						!Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
						{
							const FVector Offset = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) * Mirror * 100. - Mouth;
							return Offset.Z > 165. && Offset.Z < 465. && FMath::Abs(Offset.Dot(Along)) < 390. &&
								FMath::Abs(Offset.Dot(Normal)) < 175.;
						}))
					{
						Run.Opening = Mouth;
					}
				}
				// The shoulder of a full storey, above the spoil. Ignore
				// slivers around an opening and walls with a fixture.
				if (FMath::Abs(Start.Z - 300.) > .1 || FMath::Abs(End.Z - 300.) > .1 || Span < 245. ||
					!Points.ContainsByPredicate([](const FVector& Point) { return FMath::Abs(Point.Z - 600.) < .1; })) { continue; }
				Shoulders.Emplace(Start, End);
				if (Span < 460. || Span <= Longest) { continue; }
				const FVector Center = (Start + End) * .5;
				if (Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
				{
					const FVector Offset = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) * Mirror * 100. - Center;
					return Offset.Z > -90. && FMath::Abs(Offset.Dot(Along)) < 285. && FMath::Abs(Offset.Dot(Normal)) < 175.;
				})) { continue; }
				Longest = Span;
				Run.Wall = Center;
				Run.Inward = Normal;
				continue;
			}
			if (FMath::Abs(Start.Z) > .1 || FMath::Abs(End.Z) > .1) { continue; }
			const double Width = FVector::Dist(Start, End);
			if (Width < 490. || Width <= Best) { continue; }
			FVector Center = (Start + End) * .5;
			const FVector& A = Points[(Index + 2) % Points.Num()];
			if (bTaper)
			{
				// At a flared entrance the two banks taper toward the
				// opening. Keep the foot on a deep return.
				if (FMath::Abs(A.Z - 300.) > .1) { continue; }
				const FVector Into = -Normal.GetSafeNormal2D();
				const double Depth = (A - Center).Dot(Into);
				if (Depth < 300.) { continue; }
				// Center the lamp on the triangle's section at 1 m depth.
				Center += Along * (A - Center).Dot(Along) * (100. / Depth);
			}
			else
			{
				Center += Along * (Variant & 1u ? -49. : 49.);
				const FVector& B = Points[(Index + 3) % 4];
				if (FMath::Min(A.Z, B.Z) < 180. || FMath::Min((A - Center).Dot(Along), (B - Center).Dot(Along)) > -190. ||
					FMath::Max((A - Center).Dot(Along), (B - Center).Dot(Along)) < 190.) { continue; }
			}

			const FVector Inward = Normal.GetSafeNormal2D();
			const bool bOccupied = Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
			{
				const FVector Delta = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) * Mirror * 100. - Center;
				return FMath::Abs(Delta.Dot(Along)) < 236. && Delta.Dot(Inward) < 48. &&
					Delta.Dot(Inward) > -265. && FMath::Abs(Delta.Z) < 240.;
			});
			if (bOccupied) { continue; }
			Best = Width;
			Run.Toe = Center;
			Run.Normal = Normal;
			Run.bTaper = bTaper;
			// The far end tracks the narrowing bank rather than running
			// straight up into the passage. Keep it buried at both ends.
			const FVector Tip = bTaper ? FMath::Lerp((Start + End) * .5, A, .78) :
				FMath::Lerp(Center, (A + Points[(Index + 3) % 4]) * .5, .82);
			const FVector Target = Tip + Along * (Variant & 1u ? -29. : 29.) - Normal * 13.;
			Run.FallenTip = Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
			{
				const FVector Point = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) * Mirror * 100.;
				return FMath::PointDistToSegment(Point, Center, Target) < 175.;
			}) ? FVector::ZeroVector : Target;
		}
	}
	// A corner needs two actual wall runs in this cell. The short
	// return beside a door leaves room for the separate lintel.
	for (const auto& [Start, End] : Shoulders)
	{
		if (!Run.Corner.IsZero() || Longest < 840. || !((Start + End) * .5).Equals(Run.Wall, .1)) { continue; }
		for (const FVector& Corner : {Start, End})
		{
			const bool bReturn = Shoulders.ContainsByPredicate([&](const TPair<FVector, FVector>& Edge)
			{
				const FVector Other = Edge.Key.Equals(Corner, .1) ? Edge.Value : Edge.Key;
				return (Edge.Key.Equals(Corner, .1) || Edge.Value.Equals(Corner, .1)) &&
					(Other - Corner).GetSafeNormal().Dot(Run.Inward) > .999;
			});
			if (!bReturn || Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
			{
				const FVector Delta = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) * Mirror * 100. - Corner;
				return Delta.Z > -105. && Delta.Size2D() < 340.;
			})) { continue; }
			Run.Corner = Corner;
			break;
		}
	}
	return Run;
}

// The lower cell owns both sloping cheeks. Check fixtures on the bank
// and through the opening too, all in the lining's local coordinates.
inline void FitRails(const AcDungeonGeneration::FBlockSnapshot& Block, const FAcEnvCell& Cell, uint32 Id, FRun& OutRun)
{
	const FVector Inward = AcMineRock::DoorInward(Cell);
	if (Inward.IsZero()) { return; }
	OutRun.LiningInward = Inward;
	const FVector Across = FVector::UpVector.Cross(Inward);
	OutRun.RailSides = 3;
	const auto Reserve = [&](const FAcEnvCell& Part)
	{
		for (const FAcScenePlacement& Item : Part.Statics)
		{
			const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) * FVector(100., -100., 100.);
			const double Side = Local.Dot(Across);
			const double Depth = 500. + Local.Dot(Inward);
			if (Depth > -30. && Depth < 510. && Local.Z > -80. && Local.Z < 345. - .5 * Depth &&
				FMath::Abs(FMath::Abs(Side) - 245.) < 119.)
			{
				OutRun.RailSides &= Side > 0. ? 2u : 1u;
			}
		}
	};
	Reserve(Cell);
	for (const FAcEnvCellPortal& Link : Cell.Portals)
	{
		if (const FAcEnvCell* Other = Block.Find((Id & 0xFFFF0000u) | Link.OtherCell)) { Reserve(*Other); }
	}
}

// The cap is a separate cell six metres above the walk. Follow only a
// complete pitched bay, never the triangular hip or a level ceiling.
inline TArray<FVector> LocalFixtures(const AcDungeonGeneration::FBlockSnapshot& Block, const FAcEnvCell& Cell, uint32 Id)
{
	const FVector Mirror(1., -1., 1.);
	TArray<FVector> Fixtures;
	const auto Reserve = [&](const FAcEnvCell& Part)
	{
		for (const FAcScenePlacement& Item : Part.Statics)
		{
			Fixtures.Add(Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos) * Mirror * 100.);
		}
	};
	Reserve(Cell);
	for (const FAcEnvCellPortal& Link : Cell.Portals)
	{
		if (const FAcEnvCell* Other = Block.Find((Id & 0xFFFF0000u) | Link.OtherCell)) { Reserve(*Other); }
	}
	return Fixtures;
}

// Unlike a straight mine passage the two halves twist relative to one
// another. Seat a separate length on each face, snapping off in the dirt
// before the diagonal. The iron heel stays towards the outside wall.
inline void FitCleats(const FAcEnvCell& Cell, TConstArrayView<FVector> Fixtures, FRun& OutRun)
{
	FRandomStream Pattern(3727 + OutRun.Variant);
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Normal.Z <= .5 || Patch.Outline.Num() != 3) { continue; }
		const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
		const FVector Normal = Patch.Normal * FVector(1., -1., 1.);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FVector Outer = Points[Index];
			FVector Inner = Points[(Index + 1) % 3];
			const FVector Apex = Points[(Index + 2) % 3];
			if (FMath::Abs(Outer.Z - Inner.Z) > .1 || FMath::Abs(Outer.Z - Apex.Z) < 500.) { continue; }
			if (FVector::DistSquared(Inner, Apex) < FVector::DistSquared(Outer, Apex)) { Swap(Inner, Outer); }
			const FVector Axis = (Inner - Outer).GetSafeNormal();
			for (double Station : {.044, .157, .318, .494, .667, .839, .964})
			{
				const double Part = Outer.Z > Apex.Z ? Station : 1. - Station;
				const double Inset = Pattern.FRandRange(27.f, 67.f);
				const double Wear = Pattern.FRandRange(8.f, 46.f);
				const double Skew = Pattern.FRandRange(-.013f, .013f);
				// Bury all but the upper two centimetres of the hewn face.
				const FVector Seat = FMath::Lerp(Outer, Apex, Part) + Axis * Inset - Normal * 8.1;
				const FVector Tip = FMath::Lerp(Inner, Apex, Part + Skew) - Axis * Wear - Normal * 9.3;
				if ((Tip - Seat).Dot(Axis) < 88.) { continue; }
				if (Fixtures.ContainsByPredicate([&](const FVector& Point)
				{
					return FMath::PointDistToSegment(Point, Seat, Tip) < 110.;
				})) { continue; }
				OutRun.Cleats.Add({Seat, Tip, Normal});
			}
			break;
		}
	}
}

inline void FitRoof(const AcDungeonGeneration::FBlockSnapshot& Block, const FAcEnvCell& Cell, uint32 Id, FRun& OutRun)
{
	const FVector Mirror(1., -1., 1.);
	const TArray<FVector> Fixtures = LocalFixtures(Block, Cell, Id);
	TArray<FVector> Tops;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		for (const FVector& Point : AcDarkChamber::BankOutline(Patch))
		{
			if (FMath::Abs(Point.Z - 300.) < 1.) { Tops.Add(Point); }
		}
	}
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const FVector Inward = (Patch.Normal * Mirror).GetSafeNormal2D();
		const FVector Rise = Inward * 500. + FVector::UpVector * 300.;
		if (Inward.IsZero() || FMath::Abs((Patch.Normal * Mirror).Dot(Rise)) > 1.) { continue; }
		const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			const FVector A = Points[Index];
			const FVector B = Points[(Index + 1) % Points.Num()];
			const FVector Foot = (A + B) * .5;
			if (FMath::Abs(A.Z) > 1. || FMath::Abs(B.Z) > 1. || FMath::Abs(FVector::Dist(A, B) - 500.) > 1. ||
				FMath::Abs(Foot.Dot(Inward) + 500.) > 1.) { continue; }
			const auto HasTop = [&](const FVector& Base)
			{
				return Tops.ContainsByPredicate([&](const FVector& Point) { return Point.Equals(Base + Rise, 1.); });
			};
			if (!HasTop(A) || !HasTop(B)) { continue; }
			const FVector Along = FVector::UpVector.Cross(Inward);
			if (Fixtures.ContainsByPredicate([&](const FVector& Point)
			{
				const FVector Delta = Point - Foot;
				const double Depth = Delta.Dot(Inward);
				return Depth > -160. && Depth < 875. && FMath::Abs(Delta.Dot(Along)) < 355. &&
					FMath::Abs(Delta.Z - FMath::Clamp(.6 * Depth, 0., 300.) + 63.) < 156.;
			})) { continue; }
			OutRun.Roof.Add({Foot, Inward});
		}
	}
}

inline void Fit(const AcDungeonGeneration::FBlockSnapshot& Block, const FAcEnvCell& Cell, uint32 Id, const AcDarkChamber::FTile* Tile,
	AcDungeonGeneration::FKeyWriter& Writer, TMap<uint32, FRun>& OutRuns)
{
	if (!Tile || Tile->Gallery != AcDarkChamber::EGallery::MineRock) { return; }
	FRun Run = FindRun(Cell);
	const AcMineRock::EPart Part = AcMineRock::ClassifyFaces(Cell);
	if (Part == AcMineRock::EPart::Lining) { FitRails(Block, Cell, Id, Run); }
	if (Part == AcMineRock::EPart::Cap) { FitRoof(Block, Cell, Id, Run); }
	if (Cell.ShapeKey == 0x01E70001 && Part == AcMineRock::EPart::Descent) { FitCleats(Cell, LocalFixtures(Block, Cell, Id), Run); }
	Run.Cut = CutSides(Cell, [&](uint16 Index) { return Block.Find((Id & 0xffff0000u) | Index); });
	const bool bFound = !Run.Cleats.IsEmpty() || !Run.Cut.IsEmpty() || !Run.Roof.IsEmpty() || Run.RailSides ||
		!Run.Normal.IsZero() || !Run.Inward.IsZero() || !Run.Opening.IsZero();
	Writer.Word(bFound ? 1u : 0u);
	if (bFound)
	{
		Writer.Vector(Run.Wall);
		Writer.Vector(Run.Opening);
		Writer.Vector(Run.Corner);
		Writer.Vector(Run.FallenTip);
		Writer.Word(Run.RailSides);
		if (Run.RailSides) { Writer.Vector(Run.LiningInward); }
		Writer.Vector(Run.Inward);
		Writer.Vector(Run.Toe);
		Writer.Vector(Run.Normal);
		Writer.Word(Run.Variant);
		Writer.Word(Run.bTaper ? 1u : 0u);
		Writer.Word(Run.Cut.Num());
		for (const FCutSide& Side : Run.Cut)
		{
			Writer.Vector(Side.Start);
			Writer.Vector(Side.End);
			Writer.Vector(Side.Foot);
		}
		Writer.Word(Run.Cleats.Num());
		for (const FCleat& Board : Run.Cleats)
		{
			Writer.Vector(Board.Seat);
			Writer.Vector(Board.Tip);
			Writer.Vector(Board.Normal);
		}
		Writer.Word(Run.Roof.Num());
		for (const FRoofBay& Bay : Run.Roof)
		{
			Writer.Vector(Bay.Foot);
			Writer.Vector(Bay.Inward);
		}
		OutRuns.Add(Id, Run);
	}
}

inline void Append(const FRun* Run, TArray<TSharedPtr<FJsonValue>>& Pieces)
{
	if (!Run) { return; }
	const auto Add = [&Pieces](const TCHAR* Mesh, const FVector& Point, const FQuat& Rotation, double Scale, double Length = 0.)
	{
		const TSharedRef<FJsonObject> Piece = MakeShared<FJsonObject>();
		Piece->SetStringField(TEXT("name"), TEXT("mine_shoring"));
		Piece->SetStringField(TEXT("asset"), FString(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/")) + Mesh);
		Piece->SetArrayField(TEXT("translation"), {MakeShared<FJsonValueNumber>(Point.X),
			MakeShared<FJsonValueNumber>(Point.Y), MakeShared<FJsonValueNumber>(Point.Z)});
		Piece->SetArrayField(TEXT("rotation"), {MakeShared<FJsonValueNumber>(Rotation.X),
			MakeShared<FJsonValueNumber>(Rotation.Y), MakeShared<FJsonValueNumber>(Rotation.Z), MakeShared<FJsonValueNumber>(Rotation.W)});
		Piece->SetNumberField(TEXT("scale"), Scale);
		if (Length > 0.) { Piece->SetNumberField(TEXT("scale_z"), Length / 176.); }
		Pieces.Add(MakeShared<FJsonValueObject>(Piece));
	};

	for (const FCleat& Board : Run->Cleats)
	{
		const FVector Span = Board.Tip - Board.Seat;
		const FQuat Pose = FRotationMatrix::MakeFromZX(Span, Board.Normal).ToQuat();
		Add(TEXT("SM_BrokenTimber"), Board.Seat, Pose, .72, Span.Size());
	}

	// Keep the top of the rim just proud of the walk. The two broken
	// stays run down the cheek, leaving the sloping tread unobstructed.
	for (const FCutSide& Side : Run->Cut)
	{
		const auto Brace = [&](const FVector& A, const FVector& B, double Gauge)
		{
			const FQuat Pose = FRotationMatrix::MakeFromZX(B - A, FVector::UpVector).ToQuat();
			Add(TEXT("SM_BrokenTimber"), A, Pose, Gauge, FVector::Dist(A, B));
		};
		const FVector Lip = FMath::Lerp(Side.Start, Side.End, .37);
		Brace(Side.Start - FVector::UpVector * 6., Side.End - FVector::UpVector * 5., .88);
		Brace(Side.Foot, FMath::Lerp(Side.Foot, Side.End, 1.03), .92);
		Brace(Lip, FMath::Lerp(Lip, Side.Foot, Side.Start.X < 0. ? .83 : .56), .69);
	}

	// Stagger the failure around the room. Keep the long rafters close
	// to the pitch, with their cross pieces trapped underneath the clay.
	for (const FRoofBay& Bay : Run->Roof)
	{
		const FVector Across = FVector::UpVector.Cross(Bay.Inward);
		const double Hand = Bay.Foot.Dot(Across) > 0. ? 1. : -1.;
		const bool bLong = (Hand > 0.) != ((Run->Variant & 1u) != 0);
		FRandomStream Pattern(Run->Variant * 37 + (Hand > 0. ? 79 : 113));
		const double Shift = Pattern.FRandRange(-61.f, 61.f);
		const auto Seat = [&](double Depth, double Side, double Height)
		{
			return Bay.Foot + Bay.Inward * Depth + Across * Side + FVector::UpVector * Height;
		};
		const auto Rafter = [&](const FVector& Start, const FVector& End, double Gauge)
		{
			const FQuat Rotation = FRotationMatrix::MakeFromZX(End - Start, -FVector::UpVector).ToQuat();
			Add(TEXT("SM_BrokenTimber"), Start, Rotation, Gauge, FVector::Dist(Start, End));
		};
		const double Reach = bLong ? 551. : Pattern.FRandRange(228.f, 394.f);
		const FVector Heel = Seat(-49., Shift, -56.);
		const FVector Tip = Seat(Reach, Shift + Hand * 23., bLong ? 263. : .6 * Reach - Pattern.FRandRange(93.f, 159.f));
		Rafter(Heel, Tip, 1.32);
		Rafter(Seat(-36., Shift - Hand * 119., -79.), FMath::Lerp(Heel, Tip, .42), 1.01);
		if (!bLong) { continue; }
		// One end of the bearer is embedded in the slope. The opposite
		// end has pulled free and hangs below the break.
		const FVector Joint = FMath::Lerp(Heel, Tip, .72);
		Rafter(Joint - Across * Hand * 206. + FVector::UpVector * 43.,
			Joint + Across * Hand * 181. - FVector::UpVector * 73., 1.08);
		Rafter(Seat(473., Shift + Hand * 13., 271.),
			Seat(Pattern.FRandRange(673.f, 812.f), Shift + Hand * 42., Pattern.FRandRange(178.f, 249.f)), 1.13);
	}

	// Seat each rail just below the rolled crest. The timbers lie in
	// the splayed face, with their feet buried outside the clear walk.
	for (const double Side : {-1., 1.})
	{
		if (!(Run->RailSides & (Side > 0. ? 1u : 2u))) { continue; }
		const FVector Outward = FVector::UpVector.Cross(Run->LiningInward) * Side;
		const auto Seat = [&](double Depth, double Height, double Embed)
		{
			return Run->LiningInward * (Depth - 500.) + FVector::UpVector * Height +
				Outward * (AcMineRock::DoorHalfWidth(Height) + Embed);
		};
		const auto Rail = [&](const FVector& A, const FVector& B, double Gauge)
		{
			const FQuat Pose = FRotationMatrix::MakeFromZX(B - A, -Outward).ToQuat();
			Add(TEXT("SM_BrokenTimber"), A, Pose, Gauge, FVector::Dist(A, B));
		};
		if (Side == (Run->Variant & 1u ? -1. : 1.))
		{
			Rail(Seat(96., -12., 4.), Seat(115., 224., -4.), .91);
			Rail(Seat(77., 207., -6.), Seat(397., 22., 2.), .86);
			Rail(Seat(103., 63., -1.), Seat(194., 148., -3.), .64);
		}
		else
		{
			Rail(Seat(118., -9., 2.), Seat(97., 139., -4.), .86);
			Rail(Seat(299., 76., 4.), Seat(89., 185., -7.), .8);
		}
	}
	if (!Run->Opening.IsZero())
	{
		// Across, into the room, up. Keep the splintered ends outside
		// the passage and bury the feet where the bank climbs the jambs.
		const FTransform Frame = Run->DoorFrame();
		const double Hand = Run->Variant & 1u ? -1. : 1.;
		const auto Timber = [&](FVector A, FVector B, double Gauge)
		{
			A.X *= Hand;
			B.X *= Hand;
			const FVector Axis = Frame.TransformVector(B - A);
			const FQuat Rotation = FRotationMatrix::MakeFromZX(Axis, Frame.GetUnitAxis(EAxis::Y)).ToQuat();
			Add(TEXT("SM_BrokenTimber"), Frame.TransformPosition(A), Rotation, Gauge, Axis.Size());
		};
		Timber(FVector(-360., 13., 403.), FVector(382., 23., 390.), 1.18);
		Timber(FVector(-293., 19., 236.), FVector(-282., 13., 441.), 1.03);
		Timber(FVector(303., 28., 227.), FVector(281., 19., 423.), 1.12);
		Timber(FVector(298., 33., 307.), FVector(207., 35., 395.), .71);
	}

	// Leave the heel buried at the change of grade. The remaining
	// header dives back into the roof, or snaps short of the next bay.
	if (!Run->Inward.IsZero())
	{
		const double Hand = Run->Variant & 1u ? -1. : 1.;
		const FVector X = Run->Inward;
		const FVector Y = FVector::UpVector.Cross(X) * Hand;
		const auto Planks = [&](double Depth, double Across, double Height, double Cant, double Scale)
		{
			const FVector Foot = Run->Wall + Depth * X + Across * Y + Height * FVector::UpVector;
			const FQuat Facing = FRotationMatrix::MakeFromXZ(X, FVector::UpVector).ToQuat();
			Add(TEXT("SM_RetainingBoards"), Foot, Facing * FRotator(3., -Hand * 3., Hand * Cant).Quaternion(), Scale);
		};
		const auto Beam = [&](const FVector& A, const FVector& B, double Gauge)
		{
			const FVector Start = Run->Wall + X * A.X + Y * A.Y + FVector::UpVector * A.Z;
			const FVector End = Run->Wall + X * B.X + Y * B.Y + FVector::UpVector * B.Z;
			const FQuat Rotation = FRotationMatrix::MakeFromZX(End - Start, X).ToQuat();
			Add(TEXT("SM_BrokenTimber"), Start, Rotation, Gauge, FVector::Dist(Start, End));
		};
		if (Run->Variant == 2)
		{
			// The upright has fallen across the bank. Its top broke
			// away, leaving the far end of the header in the roof.
			Beam(FVector(-21., -218., 14.), FVector(27., 145., -6.), .96);
			Beam(FVector(10., 45., -42.), FVector(37., -49., 138.), 1.);
			Beam(BrokenHeaderStart, BrokenHeaderEnd, .96);
			Planks(4., -54., 18., 13., .83);
			Beam(FVector(-11., -202., 3.), FVector(15., -118., 96.), .74);
		}
		else
		{
			Beam(FVector(-14., -207., 25.), FVector(21., 162., 1.), .92);
			Beam(FVector(20., -64., -37.), FVector(26., -48., 320.), 1.);
			Beam(FVector(-16., -202., 302.), FVector(42., 212., 281.), 1.08);
			if (Run->Variant != 1)
			{
				// Keep the second post in front of every course. Slump one
				// end of the boards behind the broken rail into the bank.
				if (Run->Variant == 3) { Planks(2., 42., -4., 11., .94); }
				else { Planks(6., 48., 17., -5., 1.06); }
				Beam(FVector(18., 171., -26.), FVector(26., 135., 196.), .84);
				Beam(FVector(25., -55., 179.), FVector(39., 73., 294.), .73);
			}
		}
		if (!Run->Corner.IsZero())
		{
			const double Edge = (Run->Corner - Run->Wall).Dot(Y);
			const double Toward = -FMath::Sign(Edge);
			const auto Return = [&](double Depth, double Along, double Rise)
			{
				return FVector(Depth, Edge + Toward * Along, Rise);
			};
			// Sink the foot into the shoulder. Leave a short broken rail
			// on the second wall, clear of the jamb even on a cut bay.
			if (Run->Variant == 2)
			{
				Beam(Return(12., 42., -35.), Return(32., 109., 225.), 1.13);
				Beam(Return(11., 6., 68.), Return(19., 286., 32.), .89);
				Beam(Return(-18., 19., 82.), Return(122., 9., 91.), .88);
			}
			else
			{
				Beam(Return(11., 43., -32.), Return(32., 21., 322.), 1.16);
				Beam(Return(2., 14., 261.), Return(18., 347., 285.), 1.03);
				Beam(Return(23., 28., 155.), Return(28., 147., 276.), .78);
				Beam(Return(-11., 21., 262.), Return(112., 13., 248.), .91);
			}
		}
	}
	if (Run->Normal.IsZero()) { return; }
	// The entire slope is walkable. Keep the broken post and the
	// retaining boards in the plane of the bank, even on the steep cuts.
	const FQuat Bank = Run->BankFrame();
	const double Sign = (Run->Variant & 1u) ? 1. : -1.;
	const FVector Seat = Run->LampSeat();
	const FVector Root = Run->Toe + Bank.RotateVector(Seat + FVector(-9., -Sign * 55., -76.));
	const FVector Axis = Run->bTaper && !Run->FallenTip.IsZero() ? Run->FallenTip - Root :
		Bank.RotateVector(FVector(5., Sign * 31., Run->bTaper ? 134. : 181.));
	Add(TEXT("SM_BrokenTimber"), Root, FRotationMatrix::MakeFromZX(Axis, Run->Normal).ToQuat(), .78, Axis.Size());
	if (Run->bTaper) { return; }

	const double Scale = (Run->Variant & 2u) ? .86 : .79;
	const FVector Foot = Run->Toe + Bank.RotateVector(FVector(-5., 0., 70.));
	const FQuat Facing = Bank * FRotator(-1., -Sign * 2., -Sign * 4.).Quaternion();
	Add(TEXT("SM_RetainingBoards"), Foot, Facing, Scale);
	for (const double Side : {-1., 1.})
	{
		const FVector Stake = Foot + Facing.RotateVector(FVector(3., Side * 76., 36.) * Scale);
		if (Side == -Sign && !Run->FallenTip.IsZero())
		{
			const FVector Span = Run->FallenTip - Stake;
			Add(TEXT("SM_BrokenTimber"), Stake, FRotationMatrix::MakeFromZX(Span, Run->Normal).ToQuat(), .89, Span.Size());
			continue;
		}
		const FQuat Lean = Facing * FRotator(1., 0., Side * 3. - Sign).Quaternion();
		Add(TEXT("SM_BrokenTimber"), Stake, Lean, (.8 + Side * .045) * Scale);
	}
}
}
