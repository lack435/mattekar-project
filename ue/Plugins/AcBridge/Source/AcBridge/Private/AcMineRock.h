#pragma once

#include "AcDarkChamber.h"
#include "AcWorldStreamerTypes.h"

// The walk, sloping banks and crown all wear the same earth. Require
// a drawn mineral wall in the room and a separate cap over every walk.
namespace AcMineRock
{
enum class EPart : uint8 { None, Walk, Bank, Cap, Lining, Descent };

inline bool SharesCap(EPart Role)
{
	return Role == EPart::Lining || Role == EPart::Descent;
}

inline EPart ClassifyFaces(const FAcEnvCell& Cell)
{
	if (Cell.Patches.IsEmpty()) { return EPart::None; }
	// The first two pieces of a central ramp are below the walk.
	// Their ceiling finish also wraps down the sides of the cut.
	const bool bDescent = Cell.ShapeKey == 0x01E70000 || Cell.ShapeKey == 0x01E70001;
	bool bWall = false;
	bool bWalk = false;
	bool bCap = false;
	bool bLining = false;
	bool bSill = false;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Patch.Outline.Num() < 3) { return EPart::None; }
		const uint32 Surface = Cell.Surfaces[Patch.Slot];
		const double Up = Patch.Normal.Z;
		if (Cell.ShapeKey == 0x01E70002 && (Surface != 0x0800013Bu || Up < .99)) { return EPart::None; }
		if (bDescent)
		{
			if (Surface == 0x08000137u && Up < .5) { bLining = true; }
			else if (Surface == 0x08000135u && Up > .5) { bSill = true; }
			else { return EPart::None; }
		}
		else if (Surface == 0x0800013Au && FMath::Abs(Up) < .5) { bWall = true; }
		else if (Surface == 0x0800013Bu && Up > .5) { bWalk = true; }
		else if (Surface == 0x0800013Bu && Up < -.5) { bCap = true; }
		else if (Surface == 0x08000135u && Up > .99) { bSill = true; }
		else if ((Surface == 0x08000136u || Surface == 0x08000138u) && FMath::Abs(Up) < .5) { bLining = true; }
		else { return EPart::None; }
	}
	if (bDescent)
	{
		return bLining && bSill == (Cell.ShapeKey == 0x01E70001) ? EPart::Descent : EPart::None;
	}
	if (bSill || bLining)
	{
		// The foot of a splayed door can keep the mineral band of the bank.
		const bool bMineralJamb = !bWall || Cell.ShapeKey == 0x028B0000;
		return bSill && bLining && bMineralJamb && !bCap && !bWalk ? EPart::Lining : EPart::None;
	}
	if (bCap) { return !bWalk && !bWall ? EPart::Cap : EPart::None; }
	if (!bWalk) { return EPart::None; }
	return bWall ? EPart::Bank : EPart::Walk;
}

inline bool ExitsBelow(const FAcEnvCell& Part, const FAcEnvCellPortal& Link, const FAcEnvCell& Other)
{
	return (Part.ShapeKey == 0x01E70000 || Part.ShapeKey == 0x01E70001) &&
		Link.Max.Z < 0. && Other.AcPos.Z < Part.AcPos.Z;
}

// The sloping corners have several shallow turns, often with a triangle
// splitting a flat wall. Only give a recess to a shared, inward fold.
// Collect in room space so the shading continues into the adjoining lid.
inline void FindRecesses(const FAcEnvCell& Cell, const FTransform& Frame, TArray<AcDarkChamber::FWalkFold>& OutFolds)
{
	struct FSide
	{
		FVector Start;
		FVector End;
		FVector Normal;
	};
	TArray<FSide, TInlineAllocator<48>> Sides;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const TArray<FVector> Points = AcDarkChamber::BankOutline(Patch);
		const FVector Normal = Patch.Normal * FVector(1., -1., 1.);
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			const FVector& Start = Points[Index];
			const FVector& End = Points[(Index + 1) % Points.Num()];
			const FVector& Interior = Points[(Index + 2) % Points.Num()];
			for (const FSide& Side : Sides)
			{
				if (!Start.Equals(Side.End, .1) || !End.Equals(Side.Start, .1)) { continue; }
				if (FVector::DotProduct(Side.Normal, Normal) > .989) { continue; }
				const bool bRidge = FVector::DotProduct(Interior - Start, Side.Normal) < .1;
				const bool bSpoil = Normal.Z > .5 && Side.Normal.Z > .5;
				if (bRidge && !bSpoil) { continue; }
				const FVector Bisector = (Normal + Side.Normal).GetSafeNormal();
				OutFolds.Add({Frame.TransformPosition(Start), Frame.TransformPosition(End),
					Frame.TransformVectorNoScale(Bisector), false, bRidge});
			}
			Sides.Add({Start, End, Normal});
		}
	}
}

// The sloping bank and the lining are separate cells, sometimes turned
// relative to each other. Both have the same knee in the splayed opening.
inline FVector DoorInward(const FAcEnvCell& Cell)
{
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		for (const FVector& Point : AcDarkChamber::BankOutline(Patch))
		{
			if (!FMath::IsNearlyEqual(Point.Z, 210., .1)) { continue; }
			if (FMath::IsNearlyEqual(FMath::Abs(Point.X), 350., .1))
			{
				return -FMath::Sign(Point.X) * FVector::XAxisVector;
			}
			if (FMath::IsNearlyEqual(FMath::Abs(Point.Y), 350., .1))
			{
				return -FMath::Sign(Point.Y) * FVector::YAxisVector;
			}
		}
	}
	return FVector::ZeroVector;
}

inline double DoorHalfWidth(double Height)
{
	return Height <= 210. ? FMath::Lerp(230., 800. / 3., Height / 210.) :
		800. / 3. - (Height - 210.) * (4. / 11.);
}

// Work in centimetres from the two retail planes. Both sides of the
// crest must get the same cut, including across the bend at 2.1 m.
inline FVector RollDoorEdge(const FVector& Inward, const FVector& Local, const FVector& RoomPoint, FVector& OutNormal)
{
	const double Depth = 500. + Local.Dot(Inward);
	if (Depth <= 0. || Depth >= 500. || Local.Z <= 0. || Local.Z >= 300.) { return FVector::ZeroVector; }
	const FVector Across = FVector::UpVector.Cross(Inward);
	const double Side = Local.Dot(Across);
	const FVector Outward = FMath::Sign(Side) * Across;
	constexpr double Lower = (800. / 3. - 230.) / 210.;
	constexpr double Upper = -4. / 11.;
	const double Width = DoorHalfWidth(Local.Z);
	const double Below = (300. - .6 * Depth - Local.Z) / FMath::Sqrt(1.36);
	const double FromLining = FMath::Abs(FMath::Abs(Side) - Width);
	if (FromLining >= 95. || Below < -.1) { return FVector::ZeroVector; }
	const double Distance = FMath::Abs(Below) + FromLining;

	const double Grain = FMath::PerlinNoise3D(RoomPoint / 63.);
	const double Radius = 66. + 22. * Grain;
	const double Fade = FMath::SmoothStep(0., 46., Local.Z) * FMath::SmoothStep(0., 42., Depth);
	const double Roll = Fade * (1. - FMath::SmoothStep(0., Radius, Distance));
	const double Slope = FMath::Lerp(Lower, Upper, FMath::SmoothStep(155., 265., Local.Z));
	const FVector Lining = (Slope * FVector::UpVector - Outward).GetSafeNormal();
	const FVector Bank = (.6 * Inward + FVector::UpVector).GetSafeNormal();
	// Ease the change of slope along the whole lining where it shows
	// against the metalwork. Pin the far end to the adjoining passage.
	const double Weight = Fade * (1. - FMath::SmoothStep(0., 93., FromLining));
	const double Bend = FMath::Max(0., 55. - FMath::Abs(Local.Z - 210.));
	const double Round = (Lower - Upper) * FMath::Square(Bend) / (4. * 55.);
	OutNormal = FMath::Lerp(OutNormal, Lining, Weight * FMath::SmoothStep(0., 26., Below)).GetSafeNormal();
	OutNormal = FMath::Lerp(OutNormal, (Bank + Lining).GetSafeNormal(), Roll).GetSafeNormal();

	// Erode mostly sideways, keeping the climbable bank close to collision.
	const double Cut = Fade * FMath::Square(FMath::Max(0., 1. - Distance / Radius));
	return Weight * (5. * Grain - Round) * Outward +
		Cut * (13. * Outward - 6. * Inward - 2. * FVector::UpVector);
}

// A level cut continues the entire profile. A grade or junction can
// turn away immediately, and some openings keep a foreign lower lining.
inline bool HasThroat(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	for (const FAcEnvCellPortal& Link : Cell.Portals)
	{
		const FAcEnvCell* Hall = FindCell(Link.OtherCell);
		if (!Hall || Hall->ShapeKey != 0x01290000 || !Hall->Surfaces.Contains(0x08000138u)) { continue; }
		for (const FAcEnvCellPortal& Join : Cell.Portals)
		{
			const FAcEnvCell* Pair = FindCell(Join.OtherCell);
			if (!Pair || (Pair->ShapeKey ^ Cell.ShapeKey) != 1u || ClassifyFaces(*Pair) == EPart::None) { continue; }
			return Pair->Portals.ContainsByPredicate([&](const FAcEnvCellPortal& Other)
			{
				return Other.OtherCell == Link.OtherCell;
			});
		}
	}
	return false;
}

// The two doorway cells split 10 cm below the upper bend. Measure both
// against the same profile so the roll continues across that partition.
inline double RimDistance(double Span, double Height)
{
	return FMath::Min(FMath::Min(DoorHalfWidth(Height) - Span,
		145. - Span + (375. - Height) * (85. / 65.)), 375. - Height);
}

// Reverse each shared edge for the new panel. Check the midpoint too,
// so the floor chord between the two jambs never becomes a wall.
inline void ExtendRim(TConstArrayView<FVector> Outline, const FVector& Inward,
	TFunctionRef<void(const TArray<FVector>&, const FVector&, double)> Panel)
{
	const FVector Across = FVector::UpVector.Cross(Inward);
	const auto OnRim = [&](const FVector& Point)
	{
		return FMath::Abs(500. + Point.Dot(Inward)) < .1 &&
			FMath::Abs(RimDistance(FMath::Abs(Point.Dot(Across)), Point.Z)) < .5;
	};
	for (int32 Edge = 0; Edge < Outline.Num(); ++Edge)
	{
		const FVector& A = Outline[Edge];
		const FVector& B = Outline[(Edge + 1) % Outline.Num()];
		if (!OnRim(A) || !OnRim(B) || !OnRim((A + B) * .5)) { continue; }
		const FVector Reach = Inward * 111.;
		Panel(TArray<FVector>{B, A, A - Reach, B - Reach}, (A - B).Cross(Reach).GetSafeNormal(), 13.);
	}
}

inline double DressThroat(const FVector& Inward, const FVector& Local, const FVector& Point,
	FVector& OutPosition, FVector& OutNormal)
{
	const double Depth = 500. + Local.Dot(Inward);
	if (Depth > 96. || Local.Z < -.1) { return 0.; }
	const FVector Across = FVector::UpVector.Cross(Inward);
	const double Side = Local.Dot(Across);
	const double Span = FMath::Abs(Side);
	const double Distance = FMath::Abs(RimDistance(Span, Local.Z));
	if (Distance > 62.) { return 0.; }

	// Ease the three hard turns from the jamb up to the flat crown.
	const FVector Toward = -FMath::Sign(Side) * Across;
	const double Bend = FMath::SmoothStep(157., 263., Local.Z);
	const double Rise = FMath::Lerp((800. / 3. - 230.) / 210., -4. / 11., Bend);
	const FVector Slope = (Toward + Rise * FVector::UpVector).GetSafeNormal();
	const FVector Cheek = (.65 * Toward - .85 * FVector::UpVector).GetSafeNormal();
	const double High = FMath::SmoothStep(272., 344., Local.Z);
	const double Roof = FMath::SmoothStep(351., 375., Local.Z) * (1. - FMath::SmoothStep(103., 180., Span));
	const FVector Arch = FMath::Lerp(FMath::Lerp(Slope, Cheek, High), -FVector::UpVector, Roof).GetSafeNormal();
	const double Mask = (1. - FMath::SmoothStep(0., 96., Depth)) * (1. - FMath::SmoothStep(0., 62., Distance));
	const double Brow = FMath::SmoothStep(262., 337., Local.Z);
	const double Turn = Brow * FMath::SmoothStep(-23., 23., Depth + Distance);
	const double Grain = FMath::PerlinNoise3D(Point / 43.);
	const double Clump = FMath::PerlinNoise3D(Point / 89.);
	// Let the loose clay trail into the passage, then sink it back
	// through the undisturbed wall at a different depth on each course.
	const double Reach = FMath::Clamp(91. + 47. * Grain + 59. * Clump, 56., 111.);
	const double Tail = FMath::SmoothStep(8., Reach, -Depth);
	// Round the widest point and the two changes in pitch. Keep the
	// ground-level return thin where a player can hug the tunnel wall.
	const double Knee = 1. - FMath::SmoothStep(0., 48., FMath::Abs(Local.Z - 210.));
	const double Corner = 1. - FMath::SmoothStep(0., 44., FMath::Abs(Local.Z - 310.));
	const double Crest = 1. - FMath::SmoothStep(0., 41., FMath::Abs(Span - 145.));
	const double Pad = FMath::Clamp(5. + 6. * Grain + 5. * Clump + 4. * Knee + 3. * Corner +
		Brow * (3. + 5. * Crest), 2.5, 9. + 6. * Brow);
	const double Tuck = FMath::Lerp(Pad, -12., Tail) * Mask;
	OutPosition += Tuck * (Toward * Arch.Dot(Toward) + FVector::UpVector * FMath::Min(0., Arch.Z) *
		FMath::SmoothStep(0., 42., Local.Z)) + Inward * (9. * Turn * Mask);
	const FVector Facing = FMath::Lerp(Arch, Inward, Turn).GetSafeNormal();
	OutNormal = FMath::Lerp(OutNormal, Facing, Mask * FMath::SmoothStep(0., 17., Local.Z)).GetSafeNormal();
	return Mask * (.22 + .67 * FMath::SmoothStep(0., 68., -Depth));
}

inline double Shelter(TConstArrayView<AcDarkChamber::FWalkFold> Folds, const FVector& Point)
{
	double Shade = 0.;
	for (const AcDarkChamber::FWalkFold& Fold : Folds)
	{
		if (Fold.bShoulder) { continue; } // Exposed spoil ridges catch light.
		const FVector Axis = (Fold.End - Fold.Start).GetSafeNormal();
		const double Turn = FMath::SmoothStep(.08, .55, FMath::Abs(Axis.Z));
		const double Distance = FVector::Dist(Point, FMath::ClosestPointOnSegment(Point, Fold.Start, Fold.End));
		const double Core = 1. - FMath::SmoothStep(0., 52., Distance);
		const double Penumbra = 1. - FMath::SmoothStep(0., 115. + 68. * Turn, Distance);
		Shade = FMath::Max(Shade, (.24 + .76 * Turn) * (.44 * Core + .56 * Penumbra));
	}
	return Shade;
}
}
