#pragma once

#include "AcDungeonFeatures.h"
#include "AcDungeonFrame.h"
#include "AcDungeonRecipe.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "Math/RandomStream.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

namespace AcMineShaft
{
enum class EPart : uint8 { None, Foot, Wall, Lip, Cap };

inline bool IsDoor(const FAcEnvCellPortal& Portal)
{
	return Portal.bHasBounds && Portal.Max.Z - Portal.Min.Z > 1.;
}

// Several room layouts put a separate half-metre throat between the room
// and the shaft. It draws a single clay course, unlike a two-course passage.
inline bool IsRoomThreshold(const FAcEnvCell& Cell)
{
	if (Cell.Portals.Num() != 2 || Cell.Patches.Num() != 4) { return false; }
	const FAcEnvCellPortal& A = Cell.Portals[0];
	const FAcEnvCellPortal& B = Cell.Portals[1];
	if (!IsDoor(A) || !IsDoor(B) || !(A.Max - A.Min).Equals(B.Max - B.Min, .01) ||
		!FMath::IsNearlyEqual(A.Min.Z, B.Min.Z, .01) ||
		!FMath::IsNearlyEqual(FVector::Dist2D(A.Min, B.Min), .5, .01)) { return false; }

	int32 Walls = 0;
	bool bFloor = false;
	bool bCeiling = false;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot)) { return false; }
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		if (Finish == 0x08000134 && FMath::Abs(Patch.Normal.Z) < .001) { ++Walls; }
		else if (Finish == 0x08000135 && Patch.Normal.Z > .999) { bFloor = true; }
		else if (Finish == 0x08000135 && Patch.Normal.Z < -.999) { bCeiling = true; }
		else { return false; }
	}
	return Walls == 2 && bFloor && bCeiling;
}

inline EPart Classify(TConstArrayView<FAcDungeonFrameBay> Bays, const FAcEnvCell& Tile)
{
	const FAcDungeonFrameBay* Bay = Bays.FindByPredicate([&Tile](const FAcDungeonFrameBay& Entry)
	{
		return (Entry.bShaft || (Entry.bUpper && Entry.bFlatRoof)) && Entry.Matches(Tile);
	});
	if (!Bay) { return EPart::None; }
	if (Bay->bUpper) { return EPart::Cap; }
	if (Bay->Deck) { return EPart::Foot; }
	return Tile.Portals.ContainsByPredicate(IsDoor) ? EPart::Lip : EPart::Wall;
}

// Each placement can stream in first, including the lid shared by horizontal
// galleries. Require the same uninterrupted stack for the shell and the lights.
inline EPart Measure(TConstArrayView<FAcDungeonFrameBay> Bays, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const EPart Here = Classify(Bays, Cell);
	if (Here == EPart::None) { return Here; }
	const auto Reaches = [&](bool bUp)
	{
		const EPart Target = bUp ? EPart::Cap : EPart::Foot;
		const FAcEnvCell* Current = &Cell;
		bool bSawLift = false;
		for (EPart Level = Here; Level != Target; Level = Classify(Bays, *Current))
		{
			if (Level == EPart::None) { return false; }
			bSawLift |= Level == EPart::Wall || Level == EPart::Lip;
			const FAcEnvCellPortal* Opening = Current->Portals.FindByPredicate([bUp](const FAcEnvCellPortal& Portal)
			{
				return Portal.bHasBounds && Portal.OtherCell != 0xffff && Portal.Max.Z - Portal.Min.Z < .01 &&
					(bUp ? Portal.Min.Z > .01 : FMath::Abs(Portal.Max.Z) < .01);
			});
			const FAcEnvCell* Next = Opening ? FindCell(Opening->OtherCell) : nullptr;
			// A strictly advancing centre also rules out cycles in malformed data.
			if (!Next || FVector::Dist2D(Current->AcPos, Next->AcPos) > .01 ||
				(bUp ? Next->AcPos.Z - Current->AcPos.Z : Current->AcPos.Z - Next->AcPos.Z) < .01)
			{
				return false;
			}
			Current = Next;
		}
		// The same foot and roof also meet directly in ordinary rooms.
		// From either end require at least one intervening lift.
		return Here == Target || bSawLift;
	};
	return Reaches(false) && Reaches(true) ? Here : EPart::None;
}

// Two post seats in local AC metres. The longer end carries the pulley.
// Leave daylight between the splinters even when seen from the landing.
struct FCornerHoist
{
	FVector Heel{ForceInit};
	FVector Opposite{ForceInit};

	FVector BrokenEnd() const
	{
		return FMath::Lerp(Heel, Opposite, .55) - FVector::UpVector * 2.56;
	}

	FVector BlockBottom() const
	{
		return (Heel + BrokenEnd()) * .5 - FVector::UpVector * .47;
	}

	FTransform LanternSeat() const
	{
		// Mount on the level underside of the block so the chain hangs plumb.
		const FVector Mirror(1., -1., 1.);
		return FTransform(((Opposite - Heel) * Mirror).Rotation(), BlockBottom() * Mirror * 100.);
	}

	template<typename PlaceTimberType>
	void Fit(UStaticMesh* Broken, PlaceTimberType Place) const
	{
		const FVector Along = (Opposite - Heel).GetSafeNormal();
		const FVector Side = FVector::CrossProduct(Along, FVector::UpVector);
		const FVector Up = FVector::UpVector;
		// Place offsets the mesh by half its depth less a centimetre.
		const auto Centered = [&](FVector Start, FVector End, double Width, double Depth, UStaticMesh* Mesh = nullptr)
		{
			const FVector Offset = Side * (Depth * .5 - .01);
			Place(Start - Offset, End - Offset, Side, Width, Depth, Mesh);
		};
		Centered(Heel, BrokenEnd(), .38, .36, Broken);
		Centered(BlockBottom(), BlockBottom() + Up * .52, .36, .36);
		Centered(Heel - Up * 2.13, Heel + Along * .8 - Up * 1.09, .23, .24);
		if (Broken)
		{
			Centered(Opposite, Opposite - Along * .66 - Up * 1.44, .38, .36, Broken);
		}
	}
};

// Only on solid lifts directly adjoining a side passage. Below it, catch
// the dark jamb opposite its lamp. Above it, light the far diagonal instead.
inline TOptional<FCornerHoist> CornerHoist(TConstArrayView<FAcDungeonFrameBay> Bays, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bHasBounds || Portal.Max.Z - Portal.Min.Z > .01 || Portal.OtherCell == 0xffff) { continue; }
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		// A passage can also open in the walled cap. Ignore exits on the foot.
		if (!Other) { continue; }
		const EPart Part = Classify(Bays, *Other);
		if (Part != EPart::Lip && Part != EPart::Cap) { continue; }
		const FAcEnvCellPortal* Door = Other->Portals.FindByPredicate(IsDoor);
		if (!Door) { continue; }
		const FVector Local = Cell.AcRot.UnrotateVector(Other->AcRot.RotateVector((Door->Max + Door->Min) * .5));
		const bool bBelow = Other->AcPos.Z > Cell.AcPos.Z;
		const FVector Face = Local.GetSafeNormal2D() * (bBelow ? 1. : -1.);
		if (FMath::Max(FMath::Abs(Face.X), FMath::Abs(Face.Y)) < .999) { continue; }
		const FVector Return = FVector::CrossProduct(FVector::UpVector, Face);
		const FVector Rise = FVector::UpVector * 5.56;
		const FCornerHoist Hoist{Return * 4.94 + Face * 2.02 + Rise, Face * 4.94 + Return * 2.02 + Rise};
		// Leave a stocked corner to retail. The moving cage also goes
		// through the light resolver's mesh clearance and coverage checks.
		for (const FAcScenePlacement& Item : Cell.Statics)
		{
			const FVector Point = Cell.AcRot.UnrotateVector(Item.AcPos - Cell.AcPos);
			if (Point.Dot(Face) > 1.45 && Point.Dot(Return) > 1.45) { return {}; }
		}
		return Hoist;
	}
	return {};
}

// The square lifts turn independently. Keep the same four post lines on
// every face so a quarter turn never walks a guide off its foot below.
template<typename PlaceTimberType>
void Fit(const FAcEnvCell& Cell, const AcDungeonFeatures::FShapeFeatures& Shape, bool bCap,
	UStaticMesh* Broken, PlaceTimberType Place, TFunctionRef<bool(const AcDungeonFeatures::FOpening&)> FitSurround)
{
	const FBox& Bounds = Shape.Bounds;
	if (bCap)
	{
		// Recess the secondary joists into the main bearing for the pulley.
		for (const double Offset : {-2.02, 2.02})
		{
			Place(FVector(Bounds.Min.X, Offset, Bounds.Max.Z), FVector(Bounds.Max.X, Offset, Bounds.Max.Z),
				-FVector::UpVector, .41, .27);
		}
		Place(FVector(0., Bounds.Min.Y, Bounds.Max.Z), FVector(0., Bounds.Max.Y, Bounds.Max.Z),
			-FVector::UpVector, .63, .46);
		if (Bounds.GetSize().Z < .01) { return; }
	}
	const FVector Up = FVector::UpVector;
	const double Height = Bounds.GetSize().Z;
	TArray<const AcDungeonFeatures::FOpening*, TInlineAllocator<2>> Framed;
	for (const AcDungeonFeatures::FOpening& Door : Shape.Openings)
	{
		if (!Door.bResolved || Door.Kind != AcDungeonFeatures::EOpening::Side) { continue; }
		if (FitSurround(Door))
		{
			Framed.Add(&Door);
			continue;
		}
		const double Depth = AcDungeonFrame::LintelDepth(Cell, Door, .19);
		if (Depth <= 0.) { continue; }
		const FVector Rise = Up * (Door.Head() - Door.Sill() + .19);
		const FVector Seat = (Door.JambB - Door.JambA).GetSafeNormal() * .16;
		Place(Door.JambA + Rise - Seat, Door.JambB + Rise + Seat, FVector(Door.Inward, 0.), .36, Depth);
	}
	for (const AcDungeonFeatures::FWallRun& Run : Shape.Tops)
	{
		if (Run.Length() < 9.9 || Run.A.Z < Bounds.Max.Z - .01) { continue; }
		const FVector Along = (Run.B - Run.A).GetSafeNormal();
		const FVector In(Run.Inward, 0.);
		const FVector Base = (Run.A + Run.B) * .5 - Up * Height;
		// The leaning surround replaces the lower posts. Resume the straight
		// guides inside its header so the next lift still seats on them.
		double Bearing = 0.;
		for (const AcDungeonFeatures::FOpening* Door : Framed)
		{
			if (Run.Inward.Equals(Door->Inward, .001))
			{
				Bearing = Door->Head() - Base.Z - .04;
			}
		}
		const double Corner = Run.Length() * .5 - .28;
		// Only the peripheral bays carry diagonals. The middle bay stays
		// clear even where the open adit leads directly into a fall.
		const FVector Plate = Up * .22;
		Place(Run.A - Plate, Run.B - Plate, In, .44, .26);
		for (const double Sign : {-1., 1.})
		{
			const FVector Post = Base + Along * (Sign * 2.02);
			const FVector Edge = Base + Along * (Sign * Corner);
			Place(Post + Up * Bearing, Post + Up * Height, In, .58, .18);
			Place(Edge, Edge + Up * Height, In, .50, .18);
			const FVector Seat = (Cell.AcPos + Cell.AcRot.RotateVector(Edge)) * 100.;
			FRandomStream Wear(GetTypeHash(FIntVector(FMath::RoundToInt(Seat.X),
				FMath::RoundToInt(Seat.Y), FMath::RoundToInt(Seat.Z))));
			if (Wear.FRand() < .31f) { continue; }
			const bool bReverse = Wear.FRand() < .5f;
			const FVector Start = (bReverse ? Edge : Post) + Up * (Height - .36);
			const FVector End = (bReverse ? Post : Edge) + Up * Wear.FRandRange(1.1f, 3.1f) * (Height / 6.);
			if (Broken && Wear.FRand() < .41f)
			{
				Place(Start, FMath::Lerp(Start, End, Wear.FRandRange(.33f, .71f)), In, .23, .14, Broken);
			}
			else { Place(Start, End, In, .23, .14); }
		}
	}
}
}
