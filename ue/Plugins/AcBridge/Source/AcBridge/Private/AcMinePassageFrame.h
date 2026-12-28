#pragma once

#include "AcDungeonFeatures.h"
#include "AcDungeonRecipe.h"
#include "AcEnvCellPatch.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcMineRock.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Math/RandomStream.h"
#include "Math/RotationMatrix.h"
#include "Templates/Function.h"
#include "Util/AcMeshCollision.h"

namespace AcMinePassageFrame
{
inline double PassageHeight(const FAcEnvCellPatch& Plane, double Y)
{
	return (Plane.Distance - Plane.Normal.Y * Y) / Plane.Normal.Z;
}

// Key a repair to its seat, so streaming order and a blocked neighbouring
// support cannot change the cut of the surviving members.
inline FRandomStream TimberPattern(const FAcEnvCell& Cell, const FVector& Seat)
{
	const FVector World = (Cell.AcPos + Cell.AcRot.RotateVector(Seat)) * 100.;
	return FRandomStream(GetTypeHash(FIntVector(FMath::RoundToInt(World.X),
		FMath::RoundToInt(World.Y), FMath::RoundToInt(World.Z))));
}

inline void PlaceEarthThreshold(UStaticMeshComponent& Shell, UStaticMesh& Threshold, const FVector& Foot,
	const FVector& Out, double Width)
{
	const FVector Mirror(1., -1., 1.);
	const FQuat Facing = FRotationMatrix::MakeFromXZ(Out * Mirror, FVector::UpVector).ToQuat();
	const FTransform Frame(Facing, Foot * Mirror * 100., FVector(1., Width * .3, 1.));
	if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell,
		&Threshold, EAcPresentationLighting::SourceProxy, NAME_None, Frame))
	{
		AcUtil::OptOutOfCameraCollision(*Addition);
	}
}

inline constexpr double ArmSetback = .37;

struct FRoomSpills
{
	const AcDungeonFeatures::FWallRun* Collapse = nullptr;
	const AcDungeonFeatures::FWallRun* Gravel = nullptr;
};

// A timbered room has one source of broken boards. Favour long
// walls and pick a second, smaller scatter before checking clutter.
inline FRoomSpills SelectRoomSpills(const FAcEnvCell& Cell, const AcDungeonFeatures::FShapeFeatures& Shape, uint32 RoomId)
{
	FRoomSpills Spills;
	if (!RoomId) { return Spills; }
	double Best = 0.;
	double Next = 0.;
	for (const AcDungeonFeatures::FWallRun& Run : Shape.Bases)
	{
		if (Run.Length() < 1.8) { continue; }
		const FVector Center = (Run.A + Run.B) * .5;
		const uint32 Seed = TimberPattern(Cell, Center).GetInitialSeed();
		const double Score = Run.Length() * FRandomStream(HashCombineFast(RoomId, Seed)).FRandRange(.65f, 1.f);
		if (Score > Best)
		{
			Spills.Gravel = Spills.Collapse;
			Next = Best;
			Spills.Collapse = &Run;
			Best = Score;
		}
		else if (Score > Next)
		{
			Spills.Gravel = &Run;
			Next = Score;
		}
	}
	return Spills;
}

// A short spill collects against the splayed wall. Keep the flakes on
// the tread plane and bury the intact end of the snapped plank in the bank.
template<typename PlaceTimberType>
inline void FitFall(UStaticMeshComponent& Shell, UStaticMesh& Spoil, UStaticMesh* Broken,
	const FVector& Foot, const FVector& Along, const FVector& Inward, const FVector& Up,
	double Reach, bool bAtPost, bool bGravel, FRandomStream& Pattern, const PlaceTimberType& Place)
{
	const FVector Mirror(1., -1., 1.);
	const FVector Direction = Pattern.RandRange(0, 1) ? Along : -Along;
	const double Spread = FMath::Min(Reach * .91, double(Pattern.FRandRange(.87f, 1.34f)));
	// Smaller fragments collect towards one end of the bay. Keep the
	// entire patch inside the same clearance check as a full spill.
	const FVector Center = bGravel ? Foot + Direction * (Reach * .38) + Inward * .39 :
		Foot + Inward * Pattern.FRandRange(.46f, .55f);
	const FQuat Facing = FRotationMatrix::MakeFromXZ(Direction * Mirror, Up * Mirror).ToQuat();
	const FVector Scale = bGravel ? FVector(Spread * .53, .72, .81) :
		FVector(Spread, Pattern.FRandRange(.86f, 1.08f), Pattern.FRandRange(1.35f, 1.8f));
	const FTransform Frame(Facing, Center * Mirror * 100., Scale);
	if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell,
		&Spoil, EAcPresentationLighting::SourceProxy, NAME_None, Frame))
	{
		AcUtil::OptOutOfCameraCollision(*Addition);
		// Fresh fractures are lighter than the fines embedded in the wall.
		Addition->SetScalarParameterValueOnMaterials(TEXT("SoilValue"), 1.55f);
	}
	if (bGravel || !Broken || Pattern.FRand() < .28f) { return; }
	const FVector Root = Foot - Direction * (.54 * Spread);
	if (!bAtPost && Up.Z > .99)
	{
		// Lagging caught behind the stump of a shore. Follow the wall
		// batter so the torn ends tuck back into the clay as they rise.
		const FVector Bank = Up - Inward * .17;
		const FVector Stump = Root + Direction * (.24 * Spread);
		const double Rise = Pattern.FRandRange(.69f, 1.08f);
		Place(Stump + Inward * .17 - Up * .08,
			Stump + Bank * Rise + Inward * .06 + Direction * .09, Inward, .19, .15, Broken);
		Place(Root + Bank * (.53 * Rise) - Inward * .03,
			Foot + Direction * (.71 * Spread) + Bank * .12 + Inward * .09, Inward, .21, .105, Broken);
		if (Rise > .83)
		{
			Place(Root + Bank * (.79 * Rise) - Inward * .025,
				Foot + Direction * (.39 * Spread) + Bank * (.71 * Rise), Inward, .16, .095, Broken);
		}
	}
	else
	{
		Place(Root + Inward * .16 + Up * .096,
			Foot + Direction * (.61 * Spread) + Inward * Pattern.FRandRange(.46f, .61f) - Up * .013,
			Up, .18, .089, Broken);
	}
}

inline bool HasThroughPlates(const FAcEnvCell& Cell)
{
	return Cell.ShapeKey == 0x01290000 || Cell.ShapeKey == 0x012A0000;
}

inline bool IsSplayedPassage(const FAcDungeonRecipeKit& Kit, const FAcEnvCell& Cell)
{
	return Kit.FrameBays.ContainsByPredicate([&Cell](const FAcDungeonFrameBay& Entry)
	{
		return Entry.bSplayed && Entry.Matches(Cell);
	});
}

// Paired arms share the positive-facing frame, regardless of load order.
inline bool UsesNeighbourFrame(const FAcEnvCell& Cell, const FVector& In)
{
	const FVector WorldIn = Cell.AcRot.RotateVector(In);
	return WorldIn.X + WorldIn.Y < 0.;
}

// The center and short arms share coordinates. Follow the arm to the
// outer portal and land the plate on the same tie that frames the exit.
inline double RoofReach(const FAcDungeonRecipeKit& Kit, const FAcEnvCell& Cell,
	const FVector& Out, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	constexpr double Mouth = 5.;
	for (const FAcEnvCellPortal& Link : Cell.Portals)
	{
		if (Link.OtherCell == 0xffff) { continue; }
		const FAcEnvCell* Arm = FindCell(Link.OtherCell);
		if (!Arm) { continue; }
		for (const FAcEnvCellPortal& Exit : Arm->Portals)
		{
			if (!Exit.bHasBounds || Exit.OtherCell == 0xffff ||
				!FMath::IsNearlyEqual(((Exit.Min + Exit.Max) * .5).Dot(Out), Mouth, .02)) { continue; }
			const FAcEnvCell* Other = FindCell(Exit.OtherCell);
			if (!Other || !IsSplayedPassage(Kit, *Other)) { continue; }
			// Straight and sloped passage plates run to the portal itself.
			if (HasThroughPlates(*Other)) { return Mouth; }
			if (!UsesNeighbourFrame(*Arm, -Out)) { return Mouth - ArmSetback; }
			// Respect the same fixture exclusion as the neighbour's tie.
			const FVector Crown = Out * (Mouth + ArmSetback) + FVector::UpVector * 3.71;
			const FVector End = FVector::UpVector.Cross(Out) * 1.65;
			for (const FAcScenePlacement& Item : Other->Statics)
			{
				const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
				if (FMath::PointDistToSegment(Local, Crown - End, Crown + End) < .8) { return Mouth - ArmSetback; }
			}
			return Mouth + ArmSetback;
		}
	}
	return Mouth - ArmSetback;
}

// The 0x0125 crown pinches at the inside of the bend. Carry the plates
// from both exit frames onto one diagonal tie seated in the banks.
template<typename PlaceTimberType>
inline void FitElbowRoof(const FAcEnvCell& Cell, double WestReach, double SouthReach, UStaticMesh* Broken,
	TFunctionRef<bool(const FVector&, const FVector&)> Blocked, const PlaceTimberType& Place)
{
	const FVector Down = -FVector::UpVector;
	const FVector Inside(.32, .32, 3.59);
	const FVector Outside(-2.50, -2.50, 3.55);
	if (Blocked(Inside, Outside)) { return; }
	Place(Inside, Outside, Down, .26, .22);

	FRandomStream Wear = TimberPattern(Cell, FVector(0., 0., 3.74));
	const bool bWest = Wear.RandRange(0, 1) != 0;
	const double LongSide = Wear.RandRange(0, 1) ? 1. : -1.;
	for (const double Side : {-1., 1.})
	{
		const double Joint = (Side < 0. ? -1.32 : .10) + Wear.FRandRange(-.04, .04);
		const FVector Seat(Joint, Joint, 3.71);
		const FVector West(-WestReach, Side * 1.35, 3.74);
		const FVector South(Side * 1.35, -SouthReach, 3.74);
		if (!Blocked(West, Seat)) { Place(West, Seat, Down, .22, .19); }
		if (!Blocked(South, Seat)) { Place(South, Seat, Down, .22, .19); }

		// A snapped crossbar on just one arm leaves the turn open.
		if (Broken)
		{
			const FVector Along = bWest ? FVector::ForwardVector : FVector::RightVector;
			const FVector Across = bWest ? FVector::RightVector : FVector::ForwardVector;
			const FVector Bank = Along * -3.25 + Across * (Side * 1.76) - Down * 3.62;
			const double Length = Side == LongSide ? 1.69 : 1.04;
			const FVector Tip = Bank - Across * (Side * Length) + Down * Wear.FRandRange(.14, .28);
			if (!Blocked(Bank, Tip)) { Place(Bank, Tip, Down, .19, .17, Broken); }
		}
	}
}

// 017F narrows from a vaulted 3.75 m passage to a square 3 m one.
// The low mouth already owns its rails. The center carries them over
// the pitch change and out to the shared frame at the high mouth.
template<typename PlaceTimberType>
inline void FitReducerRoof(const FAcEnvCell& Cell, double Reach,
	TFunctionRef<bool(const FVector&, const FVector&)> Blocked, const PlaceTimberType& Place)
{
	constexpr double Joint = 5. / 3.;
	const FVector Down = -FVector::UpVector;
	const auto Span = [&](const FVector& Start, const FVector& End, double Width, double Depth)
	{
		if (!Blocked(Start, End)) { Place(Start, End, Down, Width, Depth); }
	};
	for (const double Side : {-1., 1.})
	{
		const FVector Low(Side * 1.56, -Joint, 2.99);
		const FVector High(Side * 1.35, Joint, 3.74);
		Span(Low, High, .22, .19);
		Span(High, FVector(Side * 1.37, Reach, 3.74), .22, .19);
	}
	// Let the low tie bear in the square walls. At the wide end the
	// wall splays out under the crown, so seat the tie on two knees.
	FRandomStream Wear = TimberPattern(Cell, FVector(0., Joint, 3.75));
	const double Skew = Wear.FRandRange(-.055, .055);
	Span(FVector(-1.74, -Joint, 2.87), FVector(1.74, -Joint + Skew, 2.84), .21, .17);
	const FVector Left(-1.63, Joint - Skew, 3.59);
	const FVector Right(1.63, Joint + Skew, 3.56);
	if (Blocked(Left, Right)) { return; }
	Place(Left, Right, Down, .25, .22);
	for (const double Side : {-1., 1.})
	{
		const FVector Foot(Side * 2.48, Joint + .08, 2.65);
		const FVector Seat = (Side < 0. ? Left : Right) + FVector(-Side * .20, 0., -.12);
		if (!Blocked(Foot, Seat)) { Place(Foot, Seat, FVector(-Side, 0., 0.), .21, .17); }
	}
}

// Both junctions carry the passage plates across the flat crown.
template<typename PlaceTimberType>
inline void FitCrossingRoof(const FAcDungeonRecipeKit& Kit, const FAcEnvCell& Cell, UStaticMesh& Broken,
	bool bFork, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TFunctionRef<bool(const FVector&, const FVector&)> Blocked, const PlaceTimberType& Place)
{
	const FVector Down = -FVector::UpVector;
	const double WestX = -RoofReach(Kit, Cell, -FVector::ForwardVector, FindCell);
	const double EastX = RoofReach(Kit, Cell, FVector::ForwardVector, FindCell);
	const double SouthY = -RoofReach(Kit, Cell, -FVector::RightVector, FindCell);
	FRandomStream Wear = TimberPattern(Cell, FVector(0., 0., 3.74));
	const double LongSide = Wear.RandRange(0, 1) ? 1. : -1.;
	bool bBranchPlate = false;
	for (const double Side : {-1., 1.})
	{
		const FVector West(WestX, Side * 1.35, 3.74);
		const FVector East(EastX, Side * 1.35, 3.74);
		const FVector Splice(0., Side * Wear.FRandRange(1.22, 1.36), 3.73);
		const double Reach = Side == LongSide ? Wear.FRandRange(1.55, 2.14) : Wear.FRandRange(.65, .96);
		const double Drop = Wear.FRandRange(.18, .34);
		if (Blocked(West, Splice) || Blocked(Splice, East)) { continue; }
		Place(West, Splice, Down, .25, .22);
		Place(Splice, East, Down, .25, .22);

		if (bFork)
		{
			bBranchPlate |= Side < 0.;
			// The lamp bank closes +Y. Keep one tie across the through
			// passage and break its mate short of the opposite plate.
			const FVector Back(Side * 2.32, 1.74, 3.62);
			const FVector End(Side * 2.27, -1.51, 3.56);
			const FVector Tip(Side * 2.40, 1.32 - Reach, 3.55 - Drop);
			const bool bSplit = Side == LongSide || !bBranchPlate;
			const FVector& Stop = bSplit ? Tip : End;
			if (!Blocked(Back, Stop))
			{
				Place(Back, Stop, Down, .23, .20, bSplit ? &Broken : nullptr);
			}
			continue;
		}

		// Seat these in the two banks clear of the fallen diagonal.
		const FVector Bank(Side * 2.26, Side * 3.96, 3.68);
		const FVector Joint(Side * 2.32, Side * 1.32, 3.59);
		const FVector Tip = Joint + FVector(.07 * Side, -Side * Reach, -Drop);
		if (!Blocked(Bank, Joint))
		{
			Place(Bank, Joint, Down, .21, .19);
			if (!Blocked(Joint, Tip)) { Place(Joint, Tip, Down, .21, .19, &Broken); }
		}
	}
	if (bFork)
	{
		if (!bBranchPlate) { return; }
		// Join the branch under the near plate. The roof narrows to
		// 2.9 m at the mouth in both the compact and the wide fork.
		for (const double Side : {-1., 1.})
		{
			const FVector Mouth(Side * 1.35, SouthY, 3.74);
			const FVector Seat(Side * 1.26, -1.24, 3.58);
			if (!Blocked(Mouth, Seat)) { Place(Mouth, Seat, Down, .22, .19); }
		}
		return;
	}
	const FVector South(.05, SouthY, 3.65);
	const FVector North(-.05, RoofReach(Kit, Cell, FVector::RightVector, FindCell), 3.65);
	const FVector Middle(0., 0., 3.53);
	if (!Blocked(South, Middle) && !Blocked(Middle, North))
	{
		Place(South, Middle, Down, .27, .23);
		Place(Middle, North, Down, .27, .23);
	}
}

// In the octagonal crossing the two lamp seats occupy the other diagonal.
// The bank recedes from 4.69 m at the foot to 4.95 m at the shoulder.
// Bury both ends of the old tie in the roof and leave the middle open.
template<typename PlaceTimberType>
inline void FitBrokenCrossing(const FAcEnvCell& Cell, UStaticMesh& Broken,
	TFunctionRef<bool(const FVector&, const FVector&)> Blocked, const PlaceTimberType& Place)
{
	const FVector Up = FVector::UpVector;
	FRandomStream Wear = TimberPattern(Cell, Up * 3.75);
	const double Supported = Wear.RandRange(0, 1) ? 1. : -1.;
	for (const double Side : {-1., 1.})
	{
		const bool bSupported = Side == Supported;
		const FVector Out = FVector(Side, -Side, 0.).GetSafeNormal();
		const FVector Across = Up.Cross(Out);
		const FVector Seat = Out * 4.52 + Up * 3.71;
		const double Reach = bSupported ? Wear.FRandRange(3.10, 3.88) : Wear.FRandRange(1.60, 2.24);
		const double Sag = bSupported ? Wear.FRandRange(.26, .44) : Wear.FRandRange(.49, .68);
		const FVector Tip = Seat - Out * Reach - Up * Sag + Across * Wear.FRandRange(-.13, .13);
		if (Blocked(Seat, Tip)) { continue; }
		Place(Seat, Tip, -Up, .32, .27, &Broken);

		const FVector Foot = Out * 4.73 - Up * .09 + Across * Wear.FRandRange(-.12, .12);
		const FVector Shoulder = Out * 4.93 + Up * 2.14;
		if (bSupported)
		{
			const FVector Joint = FMath::Lerp(Seat, Tip, 1.25 / Reach) - Up * .16;
			if (Blocked(Foot, Shoulder) || Blocked(Shoulder, Joint)) { continue; }
			Place(Foot, Shoulder, -Out, .27, .19);
			Place(Shoulder - Up * .13, Joint, -Out, .26, .22);
		}
		else
		{
			// The sheared post has slipped sideways along the bank.
			const FVector Stump = FMath::Lerp(Foot, Shoulder, .67) + Across * Wear.FRandRange(.32, .64);
			if (!Blocked(Foot, Stump)) { Place(Foot, Stump, -Out, .27, .19, &Broken); }
		}
	}
}

inline bool Obstructed(const FAcEnvCell& Cell, const FAcEnvCell& Part, const FVector& Foot, const FVector& Top)
{
	return Part.Statics.ContainsByPredicate([&](const FAcScenePlacement& Item)
	{
		const FVector Local = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
		return FMath::PointDistToSegment(Local, Foot, Top) < .8;
	});
}

// 00FF has two mouths and a keystone. Each piece carries its plates,
// but only the keystone frames the two shared, oblique seams.
template<typename PlaceTimberType>
inline void FitCurve(const FAcEnvCell& Cell, const AcDungeonFeatures::FShapeFeatures& Shape,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, bool bPlacedBeams, const PlaceTimberType& Place)
{
	const FVector Up = FVector::UpVector;
	const bool bMiddle = Cell.ShapeKey == 0x00FF0002;
	const auto Blocked = [&](const FVector& Start, const FVector& End)
	{
		if (Obstructed(Cell, Cell, Start, End)) { return true; }
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (Portal.OtherCell == 0xffff) { continue; }
			const FAcEnvCell* Other = FindCell(Portal.OtherCell);
			if (Other && Obstructed(Cell, *Other, Start, End)) { return true; }
		}
		return false;
	};
	const AcDungeonFeatures::FWallRun* First = nullptr;
	for (const AcDungeonFeatures::FWallRun& Run : Shape.Tops)
	{
		if (Run.A.Z < Shape.Bounds.Max.Z - .01) { continue; }
		const FVector Offset = FVector(Run.Inward, 0.) * .105;
		const FVector Lap = (Run.B - Run.A).GetSafeNormal() * (bMiddle ? .09 : 0.);
		Place(Run.A + Offset - Lap, Run.B + Offset + Lap, -Up, .23, .21);
		if (!bMiddle || bPlacedBeams) { continue; }
		if (!First)
		{
			First = &Run;
			continue;
		}
		// Both banks advance in X through the turn, but their winding
		// is opposite. Pair the ends on the same side of the bend.
		for (const bool bLow : {true, false})
		{
			const FVector A = (First->A.X < First->B.X) == bLow ? First->A : First->B;
			const FVector B = (Run.A.X < Run.B.X) == bLow ? Run.A : Run.B;
			if (Blocked(A, B)) { continue; }
			Place(A - Up * .05, B - Up * .08, -Up, .23, .22);
			for (const FVector& Seat : {A, B})
			{
				const FVector In = (Seat == A ? B - A : A - B).GetSafeNormal2D();
				FRandomStream Pattern = TimberPattern(Cell, Seat);
				const FVector Foot = Seat - Up * (Seat.Z + .04) + FVector::CrossProduct(Up, In) * Pattern.FRandRange(-.07f, .07f);
				if (Blocked(Foot, Seat)) { continue; }
				Place(Foot, Seat - Up * .17, In, .21, .17);
				if (Pattern.FRand() < .7f)
				{
					const FVector Start = Seat - Up * .83 + In * .08;
					const FVector End = Seat - Up * .19 + In * .66;
					if (!Blocked(Start, End)) { Place(Start, End, In, .14, .13); }
				}
			}
		}
	}
}

// The wide cut is 4.6 m at the tread and 2.9 m at the crown. A tie
// follows each entrance, including short arms of a multi-cell junction.
// Keep an intact bent uphill and fail the one nearest a slumped bank.
template<typename PlaceTimberType>
inline void FitSplayedPassage(UStaticMeshComponent& Shell, const FAcDungeonRecipeKit& Kit,
	const FAcEnvCell& Cell, const AcDungeonFeatures::FShapeFeatures& Shape,
	const FAcEnvCellPatch* Slope, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	bool bPlacedBeams, UStaticMesh* Broken, const PlaceTimberType& Place)
{
	const FVector Up = FVector::UpVector;
	const bool bFork = Cell.ShapeKey == 0x01810000 || Cell.ShapeKey == 0x01830000;
	const bool bElbow = Cell.ShapeKey == 0x01250000;
	const bool bReducer = Cell.ShapeKey == 0x017F0000;
	const auto Blocked = [&](const FVector& Foot, const FVector& Top)
	{
		if (Obstructed(Cell, Cell, Foot, Top)) { return true; }
		// Each arm owns its own retail placements. The roof spans
		// the internal portals, so check those seats in the center frame.
		if (bFork || bElbow || bReducer)
		{
			for (const FAcEnvCellPortal& Portal : Cell.Portals)
			{
				if (Portal.OtherCell == 0xffff) { continue; }
				const FAcEnvCell* Arm = FindCell(Portal.OtherCell);
				if (Arm && Obstructed(Cell, *Arm, Foot, Top)) { return true; }
			}
		}
		return false;
	};
	if (bReducer)
	{
		if (!bPlacedBeams)
		{
			FitReducerRoof(Cell, RoofReach(Kit, Cell, FVector::RightVector, FindCell), Blocked, Place);
		}
		return;
	}
	if (bElbow)
	{
		if (!bPlacedBeams)
		{
			const double West = RoofReach(Kit, Cell, -FVector::ForwardVector, FindCell);
			const double South = RoofReach(Kit, Cell, -FVector::RightVector, FindCell);
			FitElbowRoof(Cell, West, South, Broken, Blocked, Place);
		}
		return;
	}
	if (bFork || Cell.ShapeKey == 0x01260000)
	{
		// Only the center owns the roof. Each short arm frames its own exit.
		if (Broken && !bPlacedBeams)
		{
			FitCrossingRoof(Kit, Cell, *Broken, bFork, FindCell, Blocked, Place);
			if (!bFork) { FitBrokenCrossing(Cell, *Broken, Blocked, Place); }
		}
		return;
	}
	const auto Bent = [&](const FVector& Center, const FVector& Right, bool bFailed)
	{
		const FVector Along = Up.Cross(Right);
		const FVector Crown = Center + Up * 3.71;
		const FVector End = Right * 1.65;
		if (bPlacedBeams || Blocked(Crown - End, Crown + End)) { return; }
		FRandomStream Pattern = TimberPattern(Cell, Crown);
		const double Hand = Pattern.RandRange(0, 1) ? 1. : -1.;
		const double Drop = Pattern.FRandRange(.04, .13);
		const bool bSplit = bFailed && Broken;
		if (!bSplit)
		{
			Place(Crown - End * Hand, Crown + End * Hand - Up * Drop, -Up, .27, .24);
		}
		for (const double Side : {-1., 1.})
		{
			const FVector Out = Right * Side;
			const FVector Head = Crown + Out * 1.61 - Up * (Side == Hand ? Drop : 0.);
			if (bSplit)
			{
				const double Length = Side == Hand ? .59 : 1.49;
				Place(Head, Head - Out * Length - Up * (.28 * Length), -Up, .27, .24, Broken);
			}
			const double Lean = Pattern.FRandRange(-.12, .12);
			const FVector Foot = Center + Out * 2.34 + Along * Lean - Up * .12;
			const FVector Shoulder = Center + Out * 2.61 + Up * 2.19;
			if (Blocked(Foot, Shoulder) || Blocked(Shoulder, Head)) { continue; }
			// Broken uprights leave their toes buried against the dirt.
			// Keep the other post and shoulder under the longer roof fragment.
			if (bSplit && Side == Hand)
			{
				Place(Foot, Center + Out * 2.53 + Along * (Lean + .24) + Up * 1.28,
					-Out, .25, .19, Broken);
				Place(Head, Head + Out * .60 - Up * .51, -Out, .22, .19, Broken);
				continue;
			}
			Place(Foot, Shoulder, -Out, .25, .20);
			// The sloped shoulder already braces the tie. Seat its end
			// inside the tie so the iron cap stays below the roof line.
			Place(Shoulder - Up * .13, Head - Up * .10, -Out, .25, .21);
		}
	};

	const bool bFlight = Cell.ShapeKey == 0x012A0000;
	const bool bThrough = HasThroughPlates(Cell);
	if (bThrough)
	{
		const auto Tread = [Slope](double Y)
		{
			return FVector(0., Y, Slope ? PassageHeight(*Slope, Y) : 0.);
		};
		for (const double Side : {-1., 1.})
		{
			const FVector Plate = FVector(Side * 1.37, 0., 3.74);
			Place(Tread(-5.) + Plate, Tread(5.) + Plate, -Up, .22, .19);
		}
	}

	for (const AcDungeonFeatures::FOpening& Door : Shape.Openings)
	{
		if (!Door.bResolved || !FMath::IsNearlyEqual(Door.Width(), 16. / 3., .02) ||
			!FMath::IsNearlyEqual(Door.Head() - Door.Sill(), 3.75, .02)) { continue; }
		const FVector Mouth = (Door.JambA + Door.JambB) * .5;
		const FVector In(Door.Inward, 0.);
		// Only the outer end of a junction arm owns a frame. Skip its
		// shared portal to the centre, and the reducer's cheek portals.
		if (!FMath::IsNearlyEqual(FMath::Abs(Mouth.Dot(In)), 5., .02)) { continue; }
		bool bBank = false;
		bool bPaired = false;
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (Portal.PolygonId != Door.PolygonId || Portal.OtherCell == 0xffff) { continue; }
			const FAcEnvCell* Other = FindCell(Portal.OtherCell);
			if (!Other) { continue; }
			const AcMineRock::EPart Part = AcMineRock::ClassifyFaces(*Other);
			bBank |= Part == AcMineRock::EPart::Bank || Part == AcMineRock::EPart::Lining;
			bPaired |= !HasThroughPlates(*Other) && IsSplayedPassage(Kit, *Other);
		}
		if (!bThrough && bPaired && UsesNeighbourFrame(Cell, In)) { continue; }
		if (bBank && !Slope)
		{
			if (UStaticMesh* Threshold = Cast<UStaticMesh>(Kit.EarthThreshold.ResolveObject()))
			{
				PlaceEarthThreshold(Shell, *Threshold, Mouth, -In, 4.6);
			}
		}
		const double Setback = bThrough ? 2.18 : ArmSetback;
		FVector Center = Mouth + In * Setback;
		if (Slope) { Center.Z = PassageHeight(*Slope, Center.Y); }
		Bent(Center, Up.Cross(In), bBank || (bFlight && Door.Sill() < -1.));
	}
}
}
