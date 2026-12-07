#include "AcWeaponElement.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Box.h"
#include "Math/Box2D.h"
#include "Math/IntVector.h"

// How far before the nearest hook the blade begins, as a fraction of the weapon's length: retail's first hook sits a
// little up the blade from the guard.
static constexpr double AcBladeLeadFraction = 0.12;
// Hooks whose centre lies within this fraction of the weapon's length of the grip (the actor origin) sit on it.
static constexpr double AcGripHookFraction = 0.1;
// A weapon with more than this fraction of its length behind the hand is held partway along it (a bow at its middle);
// a hilt and pommel stay well short of it.
static constexpr double AcHeldWithinFraction = 0.4;
// Without a mesh, the blade runs this far past the outermost hooks.
static constexpr double AcHookPaddingCm = 8.0;
static constexpr double AcMinBladeLengthCm = 6.0;
static constexpr double AcMinHalfWidthCm = 0.75;
static constexpr double AcMinHalfThicknessCm = 0.5;
static constexpr double AcMaxHalfExtentCm = 20.0;
// Fewer vertices than this is not a mesh worth an axis (a missing corpus entry decodes to nothing).
static constexpr int32 AcMinMeshVertices = 8;
// The blade's width and thickness ignore the outermost fifth of its vertices: a guard or quillon reaching into the
// stretch would otherwise set the width of the whole effect.
static constexpr double AcExtentPercentile = 0.8;
// A side of the mesh reaching this many times farther from the grip (the actor origin) than the other is the blade.
static constexpr double AcStrikingEndRatio = 1.5;
// A profile station at the hilt end this many times wider than the weapon's median station is its guard.
static constexpr float AcGuardWidthRatio = 1.75f;
// How far along the blade, in station spacings, the mesh each profile station spans reaches: the profile a little over
// half a spacing, so the stations cover the blade between them; the core profile a tenth, the metal at the station
// itself, so a curved limb's run and a spike beside it do not widen it (FBlade::CoreProfile).
static constexpr double AcProfileReach = 0.6;
static constexpr double AcCoreProfileReach = 0.1;
// Hooks closer than this are one point (a glow card and its motes share their hooks).
static constexpr double AcSameHookCm = 2.0;
// A hook within this share of the weapon's length of either end sits at the base of an end piece (a bow's tip
// crystal, a staff's crown), and the effect's source moves onto the mesh beyond it, within this reach of its line.
static constexpr double AcEndStretchFraction = 0.15;
static constexpr double AcEndPieceReachCm = 8.0;
static constexpr double AcMinEndPieceRadiusCm = 2.5;
static constexpr double AcMaxEndPieceRadiusCm = 9.0;
// A source outside the mesh by more than this is in the air beside it (AcInOpenAir).
static constexpr double AcOffMetalCm = 2.0;
// A wand's or sceptre's head (EBladeExtent::Head) starts this far before its nearest hook along the weapon.
static constexpr double AcHeadLeadCm = 3.0;
// A weapon's tip (EBladeExtent::Tip) is this share of its length at the striking end.
static constexpr double AcTipFraction = 0.35;

/** The value Fraction of the way up Values once sorted (nearest rank); 0 for none. */
static double AcPercentile(TArray<double>& Values, double Fraction)
{
	if (Values.IsEmpty())
	{
		return 0.0;
	}
	Values.Sort();
	const int32 Index = FMath::Clamp(FMath::CeilToInt32(Fraction * Values.Num()) - 1, 0, Values.Num() - 1);
	return Values[Index];
}

static FVector AcMean(TConstArrayView<FVector> Points)
{
	FVector Sum = FVector::ZeroVector;
	for (const FVector& Point : Points)
	{
		Sum += Point;
	}
	return Points.IsEmpty() ? Sum : Sum / static_cast<double>(Points.Num());
}

/** The dominant direction of Points about Mean (power iteration on their covariance), starting from Seed; Seed when
 *  the points have no spread along anything it reaches. */
static FVector AcPrincipalAxis(TConstArrayView<FVector> Points, const FVector& Mean, const FVector& Seed)
{
	double Xx = 0.0, Xy = 0.0, Xz = 0.0, Yy = 0.0, Yz = 0.0, Zz = 0.0;
	for (const FVector& Point : Points)
	{
		const FVector D = Point - Mean;
		Xx += D.X * D.X; Xy += D.X * D.Y; Xz += D.X * D.Z;
		Yy += D.Y * D.Y; Yz += D.Y * D.Z; Zz += D.Z * D.Z;
	}
	FVector Axis = Seed.GetSafeNormal();
	if (Axis.IsZero())
	{
		Axis = FVector::ForwardVector;
	}
	for (int32 Iteration = 0; Iteration < 48; ++Iteration)
	{
		const FVector Next(
			Xx * Axis.X + Xy * Axis.Y + Xz * Axis.Z,
			Xy * Axis.X + Yy * Axis.Y + Yz * Axis.Z,
			Xz * Axis.X + Yz * Axis.Y + Zz * Axis.Z);
		const FVector Normal = Next.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER);
		if (Normal.IsZero())
		{
			break;
		}
		Axis = Normal;
	}
	return Axis;
}

static FVector AcLongestExtent(TConstArrayView<FVector> Points)
{
	FBox Bounds(ForceInit);
	for (const FVector& Point : Points)
	{
		Bounds += Point;
	}
	const FVector Size = Bounds.GetSize();
	if (Size.X >= Size.Y && Size.X >= Size.Z)
	{
		return FVector::ForwardVector;
	}
	return Size.Y >= Size.Z ? FVector::RightVector : FVector::UpVector;
}

/** Where Points between From and To sit across the blade: their centre line, and the half-width and half-thickness
 *  about it that all but the outermost fifth stay within. */
static void AcStretchExtents(TConstArrayView<FVector> Points, const FVector& Axis, const FVector& Width, double From,
	double To, FVector& OutCentre, double& OutHalfWidth, double& OutHalfThickness)
{
	TArray<FVector> Across;
	for (const FVector& Point : Points)
	{
		const double Along = Point | Axis;
		if (Along >= From && Along <= To)
		{
			Across.Add(Point - Along * Axis);
		}
	}
	OutCentre = AcMean(Across);
	const FVector Thickness = Axis ^ Width;
	TArray<double> Widths;
	TArray<double> Thicknesses;
	for (const FVector& Point : Across)
	{
		const FVector Offset = Point - OutCentre;
		Widths.Add(FMath::Abs(Offset | Width));
		Thicknesses.Add(FMath::Abs(Offset | Thickness));
	}
	OutHalfWidth = AcPercentile(Widths, AcExtentPercentile);
	OutHalfThickness = AcPercentile(Thicknesses, AcExtentPercentile);
}

/** Sparse retail hooks can sit anywhere up the blade. A flat, slender blade with opposing quillons near the grip
 * starts just beyond its guard, whether the hooks begin above it or below it. The guard is sought in the first
 * stretch from the hilt end (the grip, or the mesh's near end when that lies past it). The blade's own width comes
 * from the stretch's outer half, which no guard reaches. Heads and round shafts keep the hook-based start. */
static double AcGuardedBladeBegin(TConstArrayView<FVector> Points, const FVector& Axis, const FVector& Width,
	double Low, double Begin, double End)
{
	FVector Centre = FVector::ZeroVector;
	double HalfWidth = 0.0;
	double HalfThickness = 0.0;
	AcStretchExtents(Points, Axis, Width, Begin + 0.5 * (End - Begin), End, Centre, HalfWidth, HalfThickness);
	if (HalfWidth <= 0.0 || HalfThickness > HalfWidth * 0.6 || End - Begin < HalfWidth * 8.0)
	{
		return Begin;
	}
	double LeftEnd = -1.0;
	double RightEnd = -1.0;
	for (const FVector& Point : Points)
	{
		const double Along = Point | Axis;
		const double HiltEnd = FMath::Max(Low, 0.0);
		if (Along < HiltEnd || Along > HiltEnd + (End - HiltEnd) * 0.35)
		{
			continue;
		}
		const double Across = (Point - Centre) | Width;
		if (Across < -HalfWidth * 1.75)
		{
			LeftEnd = FMath::Max(LeftEnd, Along);
		}
		if (Across > HalfWidth * 1.75)
		{
			RightEnd = FMath::Max(RightEnd, Along);
		}
	}
	if (LeftEnd >= 0.0 && RightEnd >= 0.0 && FMath::Abs(LeftEnd - RightEnd) < FMath::Max(2.0, End * 0.06))
	{
		return FMath::Max(LeftEnd, RightEnd) + 0.5;
	}
	return Begin;
}

/** Whether the ray from Origin along Direction crosses triangle A, B, C (Moller-Trumbore) ahead of Origin, at OutDistance
 *  along it. */
static bool AcRayCrosses(const FVector& Origin, const FVector& Direction, const FVector& A, const FVector& B,
	const FVector& C, double& OutDistance)
{
	const FVector EdgeAB = B - A;
	const FVector EdgeAC = C - A;
	const FVector Across = Direction ^ EdgeAC;
	const double Determinant = EdgeAB | Across;
	if (FMath::Abs(Determinant) < UE_DOUBLE_SMALL_NUMBER)
	{
		return false;
	}
	const FVector FromA = Origin - A;
	const double U = (FromA | Across) / Determinant;
	if (U < 0.0 || U > 1.0)
	{
		return false;
	}
	const FVector Up = FromA ^ EdgeAB;
	const double V = (Direction | Up) / Determinant;
	OutDistance = (EdgeAC | Up) / Determinant;
	return V >= 0.0 && U + V <= 1.0 && OutDistance > 0.0;
}

// The rays an inside test casts, off every axis and each other so one seldom runs along a box's edge or face.
static constexpr int32 AcInsideRayCount = 3;
static const FVector AcInsideRays[AcInsideRayCount] = {FVector(0.57, 0.58, 0.581).GetSafeNormal(),
	FVector(-0.61, 0.52, -0.6).GetSafeNormal(), FVector(0.49, -0.66, -0.57).GetSafeNormal()};
// Crossings nearer each other than this along a ray are one, where it passes a shared edge or corner.
static constexpr double AcSameCrossingCm = 0.001;

/** True when Point lies in the air beside the mesh (Triangles indexing Points in threes), with the surface point
 *  nearest it in OutSurface: outside it (most of three rays from it cross the mesh an even number of times, a crossing
 *  through a shared edge counted once; a mesh with holes can miscount one ray) by more than AcOffMetalCm, or farther
 *  than AcMaxEndPieceRadiusCm from its surface whatever the crossings: no piece of a weapon is wider, so no point inside
 *  one is that far from its surface (#3276). Retail hooks sit on the Classic mesh, and a Remastered replacement keeps
 *  its length and grip but not its shape (ADR 0045): the Good Flaming Isparian Crossbow's hooks hung 13-15 cm off its
 *  Remastered arms and the Acid Crossbow's about 6 cm off its arms' thin tips, and their flames and drops formed there
 *  (user: "its flames are spawning midair", "acid is still forming in the air"). A source inside the metal, a tip
 *  crystal's centre, is not. The middle of a curled end piece is open air the same way. The surface, not the nearest
 *  vertex: a hook on a long low-poly face can lie far from every vertex. False without triangles. */
static bool AcInOpenAir(const FVector& Point, TConstArrayView<FVector> Points, TConstArrayView<uint32> Triangles,
	FVector& OutSurface)
{
	TArray<double, TInlineAllocator<16>> Crossings[AcInsideRayCount];
	double Nearest = TNumericLimits<double>::Max();
	for (int32 Corner = 0; Corner + 2 < Triangles.Num(); Corner += 3)
	{
		const uint32 A = Triangles[Corner];
		const uint32 B = Triangles[Corner + 1];
		const uint32 C = Triangles[Corner + 2];
		if (A >= static_cast<uint32>(Points.Num()) || B >= static_cast<uint32>(Points.Num()) ||
			C >= static_cast<uint32>(Points.Num()))
		{
			continue;
		}
		const FVector Surface = FMath::ClosestPointOnTriangleToPoint(Point, Points[A], Points[B], Points[C]);
		const double Distance = FVector::DistSquared(Surface, Point);
		if (Distance < Nearest)
		{
			Nearest = Distance;
			OutSurface = Surface;
		}
		for (int32 Ray = 0; Ray < AcInsideRayCount; ++Ray)
		{
			double Along = 0.0;
			if (AcRayCrosses(Point, AcInsideRays[Ray], Points[A], Points[B], Points[C], Along))
			{
				Crossings[Ray].Add(Along);
			}
		}
	}
	if (Nearest == TNumericLimits<double>::Max())
	{
		return false;
	}
	int32 OutsideRays = 0;
	for (TArray<double, TInlineAllocator<16>>& Ray : Crossings)
	{
		Ray.Sort();
		int32 Distinct = 0;
		for (int32 Index = 0; Index < Ray.Num(); ++Index)
		{
			Distinct += Index == 0 || Ray[Index] - Ray[Index - 1] > AcSameCrossingCm ? 1 : 0;
		}
		OutsideRays += Distinct % 2 == 0 ? 1 : 0;
	}
	const bool bOutside = OutsideRays * 2 > AcInsideRayCount;
	return Nearest > AcMaxEndPieceRadiusCm * AcMaxEndPieceRadiusCm ||
		(bOutside && Nearest > AcOffMetalCm * AcOffMetalCm);
}

/** The effect's source for a hook in the weapon's outer stretch (AcEndStretchFraction of Low..High from either end):
 *  the centre of the mesh beyond it toward that end, within AcEndPieceReachCm of its line, with that piece's radius in
 *  W, or when that centre is open air (AcInOpenAir) the piece's vertex nearest it. Elsewhere, or with nothing beyond,
 *  the hook itself with W 0, or the surface nearest it when it is open air. */
static FVector4 AcEndSource(const FVector& Hook, TConstArrayView<FVector> Points, TConstArrayView<uint32> Triangles,
	const FVector& Axis, double Low, double High)
{
	const double Along = Hook | Axis;
	const double Stretch = AcEndStretchFraction * (High - Low);
	const double Outward = Along > High - Stretch ? 1.0 : Along < Low + Stretch ? -1.0 : 0.0;
	FVector Surface = Hook;
	const FVector Source = AcInOpenAir(Hook, Points, Triangles, Surface) ? Surface : Hook;
	if (Outward == 0.0 || Points.IsEmpty())
	{
		return FVector4(Source, 0.0);
	}
	TArray<FVector> Beyond;
	for (const FVector& Point : Points)
	{
		const FVector Offset = Point - Hook;
		const double Out = (Offset | Axis) * Outward;
		if (Out > 0.5 && (Offset - (Offset | Axis) * Axis).Size() < AcEndPieceReachCm)
		{
			Beyond.Add(Point);
		}
	}
	if (Beyond.IsEmpty())
	{
		return FVector4(Source, 0.0);
	}
	FVector Centre = AcMean(Beyond);
	if (AcInOpenAir(Centre, Points, Triangles, Surface))
	{
		const FVector* Nearest = &Beyond[0];
		for (const FVector& Point : Beyond)
		{
			if (FVector::DistSquared(Point, Centre) < FVector::DistSquared(*Nearest, Centre))
			{
				Nearest = &Point;
			}
		}
		Centre = *Nearest;
	}
	double Radius = 0.0;
	for (const FVector& Point : Beyond)
	{
		Radius = FMath::Max(Radius, FVector::Dist(Point, Centre));
	}
	return FVector4(Centre, FMath::Clamp(Radius, AcMinEndPieceRadiusCm, AcMaxEndPieceRadiusCm));
}

/** HooksCm as the effect's sources in the blade's frame (along Axis from Start, across Width, through their cross
 *  product): nearly coincident ones merged, a hook in the weapon's outer stretch moved onto the end piece beyond it
 *  (AcEndSource, Points the mesh spanning Low..High along Axis), and when more remain than fit, MaxBladeHooks of them
 *  spread evenly from the nearest to the farthest. */
static void AcPlaceHooks(TConstArrayView<FVector> HooksCm, TConstArrayView<FVector> Points,
	TConstArrayView<uint32> Triangles, double Low, double High,
	const FVector& Start, const FVector& Axis, const FVector& Width, AcWeaponElement::FBlade& OutBlade)
{
	const FVector Thickness = Axis ^ Width;
	TArray<FVector4> Distinct;
	for (const FVector& Hook : HooksCm)
	{
		const FVector4 Source = AcEndSource(Hook, Points, Triangles, Axis, Low, High);
		if (!Distinct.ContainsByPredicate([&Source](const FVector4& Known)
			{
				return FVector::Dist(FVector(Known), FVector(Source)) < AcSameHookCm;
			}))
		{
			Distinct.Add(Source);
		}
	}
	Distinct.Sort([&Axis](const FVector4& A, const FVector4& B) { return (FVector(A) | Axis) < (FVector(B) | Axis); });
	OutBlade.HookCount = FMath::Min(Distinct.Num(), AcWeaponElement::MaxBladeHooks);
	for (int32 Slot = 0; Slot < OutBlade.HookCount; ++Slot)
	{
		const int32 Index = OutBlade.HookCount < 2 ? 0
			: FMath::RoundToInt32(static_cast<double>(Slot) * (Distinct.Num() - 1) / (OutBlade.HookCount - 1));
		const FVector Offset = FVector(Distinct[Index]) - Start;
		OutBlade.Hooks[Slot] = FVector4f(static_cast<float>(Offset | Axis), static_cast<float>(Offset | Width),
			static_cast<float>(Offset | Thickness), static_cast<float>(Distinct[Index].W));
	}
}

/** The metal around each profile station: the bounds of the mesh within Reach station spacings of it, about Centre.
 *  A station with no vertex nearby (a long, low-poly face) takes the line between its sampled neighbours. False when
 *  no station had one (OutProfile is then straight, of the fallback extent). */
static bool AcSampleProfile(TConstArrayView<FVector> Points, const FVector& Axis, const FVector& Width,
	const FVector& Centre, double Begin, double End, double Reach, double FallbackHalfWidth,
	double FallbackHalfThickness, TStaticArray<FVector4f, AcWeaponElement::BladeProfileStations>& OutProfile)
{
	constexpr int32 Stations = AcWeaponElement::BladeProfileStations;
	const FVector Thickness = Axis ^ Width;
	const double Spacing = (End - Begin) / (Stations - 1);
	TStaticArray<bool, Stations> bSampled{InPlace, false};
	for (int32 Station = 0; Station < Stations; ++Station)
	{
		const double At = Begin + Spacing * Station;
		const double From = FMath::Max(Begin, At - Spacing * Reach);
		const double To = FMath::Min(End, At + Spacing * Reach);
		FBox2D Bounds(ForceInit);
		for (const FVector& Point : Points)
		{
			const double Along = Point | Axis;
			if (Along >= From && Along <= To)
			{
				const FVector Offset = Point - Centre;
				Bounds += FVector2D(Offset | Width, Offset | Thickness);
			}
		}
		if (Bounds.bIsValid)
		{
			const FVector2D Middle = Bounds.GetCenter();
			const FVector2D Half = Bounds.GetExtent();
			OutProfile[Station] = FVector4f(static_cast<float>(Middle.X), static_cast<float>(Middle.Y),
				static_cast<float>(FMath::Clamp(Half.X, AcMinHalfWidthCm, AcMaxHalfExtentCm)),
				static_cast<float>(FMath::Clamp(Half.Y, AcMinHalfThicknessCm, AcMaxHalfExtentCm)));
			bSampled[Station] = true;
		}
	}
	// A blade solved from hooks down at the hilt can start on its guard. Stations at the hilt end far wider than the
	// weapon's own run are that guard: keep their centre (it sits on the tang) with the metal's width beyond it. A
	// wide head at the far end (an axe, a mace, a staff's crown) is the weapon and keeps its width.
	TArray<float> SampledWidths;
	for (int32 Station = 0; Station < Stations; ++Station)
	{
		if (bSampled[Station])
		{
			SampledWidths.Add(OutProfile[Station].Z);
		}
	}
	const bool bAnySampled = !SampledWidths.IsEmpty();
	if (bAnySampled)
	{
		SampledWidths.Sort();
		const float GuardWidth = SampledWidths[SampledWidths.Num() / 2] * AcGuardWidthRatio;
		int32 FirstMetal = 0;
		while (FirstMetal < Stations && (!bSampled[FirstMetal] || OutProfile[FirstMetal].Z > GuardWidth))
		{
			++FirstMetal;
		}
		for (int32 Station = 0; Station < FirstMetal && FirstMetal < Stations; ++Station)
		{
			if (bSampled[Station])
			{
				OutProfile[Station].Z = OutProfile[FirstMetal].Z;
				OutProfile[Station].W = OutProfile[FirstMetal].W;
			}
		}
	}
	for (int32 Station = 0; Station < Stations; ++Station)
	{
		if (bSampled[Station])
		{
			continue;
		}
		int32 Before = Station - 1;
		while (Before >= 0 && !bSampled[Before])
		{
			--Before;
		}
		int32 After = Station + 1;
		while (After < Stations && !bSampled[After])
		{
			++After;
		}
		if (Before >= 0 && After < Stations)
		{
			const float Blend = static_cast<float>(Station - Before) / static_cast<float>(After - Before);
			OutProfile[Station] = FMath::Lerp(OutProfile[Before], OutProfile[After], Blend);
		}
		else if (Before >= 0 || After < Stations)
		{
			OutProfile[Station] = OutProfile[Before >= 0 ? Before : After];
		}
		else
		{
			OutProfile[Station] = FVector4f(0.0f, 0.0f, static_cast<float>(FallbackHalfWidth),
				static_cast<float>(FallbackHalfThickness));
		}
	}
	return bAnySampled;
}

/** OutBlade's profile and its core profile from the mesh (AcSampleProfile). Where no vertex lies near enough to any
 *  station for the core, it is the profile. */
static void AcSampleProfiles(TConstArrayView<FVector> Points, const FVector& Axis, const FVector& Width,
	const FVector& Centre, double Begin, double End, AcWeaponElement::FBlade& OutBlade)
{
	AcSampleProfile(Points, Axis, Width, Centre, Begin, End, AcProfileReach, OutBlade.HalfWidthCm,
		OutBlade.HalfThicknessCm, OutBlade.Profile);
	if (!AcSampleProfile(Points, Axis, Width, Centre, Begin, End, AcCoreProfileReach, OutBlade.HalfWidthCm,
		OutBlade.HalfThicknessCm, OutBlade.CoreProfile))
	{
		OutBlade.CoreProfile = OutBlade.Profile;
	}
}

// A station with no crystal keeps the metal's centre and this extent: set (a profile of zeros is an older runtime's
// "unset"), and nothing to draw.
static constexpr float AcNoCrystalHalfCm = 0.001f;

bool AcWeaponElement::FollowCrystal(TConstArrayView<FVector3f> CrystalPointsCm, FBlade& InOutBlade)
{
	constexpr int32 Stations = BladeProfileStations;
	const FVector Thickness = InOutBlade.Axis ^ InOutBlade.WidthAxis;
	const double Spacing = InOutBlade.LengthCm / (Stations - 1);
	TStaticArray<FVector4f, Stations> Crystal{InPlace, 0.0f, 0.0f, 0.0f, 0.0f};
	bool bAny = false;
	for (int32 Station = 0; Station < Stations; ++Station)
	{
		const double At = Spacing * Station;
		FBox2D Bounds(ForceInit);
		for (const FVector3f& Point : CrystalPointsCm)
		{
			const FVector Offset = FVector(Point) - InOutBlade.Start;
			const double Along = Offset | InOutBlade.Axis;
			if (Along >= At - Spacing * 0.6 && Along <= At + Spacing * 0.6)
			{
				Bounds += FVector2D(Offset | InOutBlade.WidthAxis, Offset | Thickness);
			}
		}
		if (Bounds.bIsValid)
		{
			const FVector2D Middle = Bounds.GetCenter();
			const FVector2D Half = Bounds.GetExtent();
			Crystal[Station] = FVector4f(static_cast<float>(Middle.X), static_cast<float>(Middle.Y),
				static_cast<float>(FMath::Clamp(Half.X, AcMinHalfWidthCm, AcMaxHalfExtentCm)),
				static_cast<float>(FMath::Clamp(Half.Y, AcMinHalfThicknessCm, AcMaxHalfExtentCm)));
			bAny = true;
		}
		else
		{
			Crystal[Station].Z = -1.0f;
		}
	}
	if (bAny)
	{
		// A station with no crystal takes the nearest crystal station's centre, so the fade into the crystal between
		// stations narrows the effect rather than sliding it across from the haft.
		for (int32 Station = 0; Station < Stations; ++Station)
		{
			if (Crystal[Station].Z >= 0.0f)
			{
				continue;
			}
			int32 Nearest = INDEX_NONE;
			for (int32 Other = 0; Other < Stations; ++Other)
			{
				if (Crystal[Other].Z > AcNoCrystalHalfCm &&
					(Nearest == INDEX_NONE || FMath::Abs(Other - Station) < FMath::Abs(Nearest - Station)))
				{
					Nearest = Other;
				}
			}
			Crystal[Station] = FVector4f(Crystal[Nearest].X, Crystal[Nearest].Y, AcNoCrystalHalfCm, AcNoCrystalHalfCm);
		}
		InOutBlade.Profile = Crystal;
		InOutBlade.CoreProfile = Crystal;
		InOutBlade.bCrystalProfile = true;
	}
	return bAny;
}

/** A held orb's blade (EBladeExtent::Orb): the ball round the mesh's bounds' middle, the blade through it out from the
 *  hand (the actor origin; the mesh's long axis when the ball sits on the hand), as long as the ball is across, with
 *  the ball's own profile. Its one source is the ball's centre, its radius in W, so a look drawn at the sources sits
 *  in the middle of the orb instead of on retail's hooks round its rim. */
static void AcSolveOrb(TConstArrayView<FVector> Points, AcWeaponElement::FBlade& OutBlade)
{
	FBox Bounds(ForceInit);
	for (const FVector& Point : Points)
	{
		Bounds += Point;
	}
	const FVector Ball = Bounds.GetCenter();
	const double Radius = FMath::Clamp(Bounds.GetExtent().GetMax(), 0.5 * AcMinBladeLengthCm, AcMaxHalfExtentCm);
	FVector Axis = Ball.GetSafeNormal();
	if (Ball.Size() < 0.25 * Radius)
	{
		Axis = AcPrincipalAxis(Points, Ball, AcLongestExtent(Points));
	}
	const FVector Reference = FMath::Abs(Axis.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector;
	const FVector Width = (Reference ^ Axis).GetSafeNormal();
	const double Along = Ball | Axis;
	const FVector Centre = Ball - Along * Axis;
	OutBlade.Start = Ball - Radius * Axis;
	OutBlade.Axis = Axis;
	OutBlade.WidthAxis = Width;
	OutBlade.LengthCm = 2.0 * Radius;
	OutBlade.HalfWidthCm = FMath::Max(Radius, AcMinHalfWidthCm);
	OutBlade.HalfThicknessCm = FMath::Max(Radius, AcMinHalfThicknessCm);
	AcSampleProfiles(Points, Axis, Width, Centre, Along - Radius, Along + Radius, OutBlade);
	const FVector4f& Middle = OutBlade.Profile[AcWeaponElement::BladeProfileStations / 2];
	OutBlade.HookCount = 1;
	OutBlade.Hooks[0] = FVector4f(static_cast<float>(Radius), Middle.X, Middle.Y,
		static_cast<float>(FMath::Clamp(Radius, AcMinEndPieceRadiusCm, AcMaxEndPieceRadiusCm)));
}

bool AcWeaponElement::SolveBlade(TConstArrayView<FVector> HooksCm, TConstArrayView<FVector3f> MeshVerticesCm,
	EBladeExtent Extent, FBlade& OutBlade, TConstArrayView<uint32> MeshTriangles)
{
	if (HooksCm.IsEmpty())
	{
		return false;
	}
	const bool bMesh = MeshVerticesCm.Num() >= AcMinMeshVertices;
	TArray<FVector> Points;
	if (bMesh)
	{
		Points.Reserve(MeshVerticesCm.Num());
		for (const FVector3f& Vertex : MeshVerticesCm)
		{
			Points.Add(FVector(Vertex));
		}
	}
	else
	{
		Points.Append(HooksCm.GetData(), HooksCm.Num());
	}
	if (Extent == EBladeExtent::Orb && bMesh)
	{
		AcSolveOrb(Points, OutBlade);
		return true;
	}
	const FVector HookMean = AcMean(HooksCm);

	// Along the weapon: its long axis, pointed at the striking end below. A lone hook without a mesh points away from
	// the grip (the actor origin), or up when it sits on the grip.
	FVector Axis;
	if (Points.Num() >= 2)
	{
		Axis = AcPrincipalAxis(Points, AcMean(Points), AcLongestExtent(Points));
	}
	else
	{
		Axis = HookMean.GetSafeNormal();
		if (Axis.IsZero())
		{
			Axis = FVector::UpVector;
		}
	}
	double Low = TNumericLimits<double>::Max();
	double High = TNumericLimits<double>::Lowest();
	for (const FVector& Point : Points)
	{
		const double Along = Point | Axis;
		Low = FMath::Min(Low, Along);
		High = FMath::Max(High, Along);
	}
	// Which end strikes. The hand holds a weapon at its origin, so a side that reaches clearly farther from it is the
	// blade: a sword's hooks can sit low on the blade, nearer the hilt than the mesh's middle. A near-symmetric
	// weapon (a quarter staff) goes by its hooks; hooks on the grip itself pick the farther side, and the effect then
	// starts at the hooks rather than leading into the hilt.
	const double HookMid = HookMean | Axis;
	const bool bHooksAtGrip = bMesh && FMath::Abs(HookMid) < AcGripHookFraction * (High - Low);
	bool bFlip = bHooksAtGrip ? -Low > High : HookMid < 0.5 * (Low + High);
	if (bMesh && High > AcStrikingEndRatio * FMath::Max(-Low, 0.0))
	{
		bFlip = false;
	}
	else if (bMesh && -Low > AcStrikingEndRatio * FMath::Max(High, 0.0))
	{
		bFlip = true;
	}
	// Ammo strikes at its hooks, where retail keeps its fire: no hand holds it, and the fire arrows' Setup has its
	// origin at the head, so the side reaching farther from the origin is the shaft and fletching (#4566).
	if (Extent == EBladeExtent::Tip && bMesh)
	{
		bFlip = HookMid < 0.5 * (Low + High);
	}
	if (Points.Num() >= 2 && bFlip)
	{
		Axis = -Axis;
		const double FlippedLow = -High;
		High = -Low;
		Low = FlippedLow;
	}
	double HookLow = TNumericLimits<double>::Max();
	double HookHigh = TNumericLimits<double>::Lowest();
	for (const FVector& Hook : HooksCm)
	{
		const double Along = Hook | Axis;
		HookLow = FMath::Min(HookLow, Along);
		HookHigh = FMath::Max(HookHigh, Along);
	}
	if (Extent == EBladeExtent::Head && bMesh)
	{
		// The head: the mesh from the hooks on toward the striking end, near the line through them (as an end piece's
		// source is found, AcEndSource), drawn as an orb. A head of a few vertices (an arrowhead, #3567) is solved with
		// its hooks, as a small ball on them: the whole weapon centred the look mid-shaft.
		TArray<FVector> HeadPoints;
		for (const FVector& Point : Points)
		{
			const FVector Offset = Point - HookMean;
			if ((Point | Axis) >= HookLow - AcHeadLeadCm && (Offset - (Offset | Axis) * Axis).Size() < AcEndPieceReachCm)
			{
				HeadPoints.Add(Point);
			}
		}
		if (HeadPoints.Num() < AcMinMeshVertices)
		{
			HeadPoints.Append(HooksCm.GetData(), HooksCm.Num());
		}
		AcSolveOrb(HeadPoints, OutBlade);
		return true;
	}
	double Begin = 0.0;
	double End = 0.0;
	// A hook clearly behind the hand (a bow's lower tip, a claw's blades), not one on the grip itself.
	// End to end, a weapon held partway along it, wherever its hooks sit.
	const bool bReachesBack = bMesh && ((Extent == EBladeExtent::WholeWeaponAndHooks &&
		HookLow < -AcGripHookFraction * (High - Low)) ||
		(Extent == EBladeExtent::EndToEnd && Low < -AcHeldWithinFraction * (High - Low)));
	// Held in its middle with hooks out both ways (a bow's or a crossbow's two tips, #3276): the far end runs to the
	// mesh's end, so the near one does too. From the near hook, a crossbow's arm lost its whole tip past it and every
	// element drew on one arm only (user).
	const bool bHooksBothWays = bHooksAtGrip && HookLow < -AcGripHookFraction * (High - Low) &&
		HookHigh > AcGripHookFraction * (High - Low);
	if (bMesh)
	{
		Begin = FMath::Max(Low, bHooksBothWays ? Low : bHooksAtGrip ? HookLow : HookLow - AcBladeLeadFraction * (High - Low));
		if (Extent != EBladeExtent::Hooks)
		{
			// Everything beyond the hand: the grip (the actor origin), or the mesh's near end when it lies past it.
			Begin = FMath::Max(Low, 0.0);
		}
		if (bReachesBack)
		{
			// The same, reaching back behind the hand to the farthest hook there, or to the mesh's near end.
			Begin = Extent == EBladeExtent::EndToEnd ? Low : FMath::Max(Low, HookLow - AcHookPaddingCm);
		}
		if (Extent == EBladeExtent::Tip)
		{
			// The front share of the whole length, wherever the origin lies along it.
			Begin = High - AcTipFraction * (High - Low);
		}
		End = High;
	}
	else
	{
		Begin = HookLow - AcHookPaddingCm;
		End = HookHigh + AcHookPaddingCm;
	}
	if (End - Begin < AcMinBladeLengthCm)
	{
		const double Middle = 0.5 * (Begin + End);
		Begin = Middle - 0.5 * AcMinBladeLengthCm;
		End = Middle + 0.5 * AcMinBladeLengthCm;
	}

	// Across the blade: the stretch's centre line, its flat and its thickness.
	TArray<FVector> Across;
	for (const FVector& Point : (bMesh ? TConstArrayView<FVector>(Points) : HooksCm))
	{
		const double Along = Point | Axis;
		if (!bMesh || (Along >= Begin && Along <= End))
		{
			Across.Add(Point - Along * Axis);
		}
	}
	FVector Centre = AcMean(Across);
	const FVector Reference = FMath::Abs(Axis.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector;
	const FVector AcrossExtent = AcLongestExtent(Across);
	FVector WidthSeed = (AcrossExtent - (AcrossExtent | Axis) * Axis).GetSafeNormal();
	if (WidthSeed.IsZero())
	{
		WidthSeed = (Reference ^ Axis).GetSafeNormal();
	}
	FVector Width = AcPrincipalAxis(Across, Centre, WidthSeed);
	Width = (Width - (Width | Axis) * Axis).GetSafeNormal();
	if (Width.IsZero())
	{
		Width = WidthSeed;
	}
	double HalfWidth = 0.0;
	double HalfThickness = 0.0;
	if (bMesh)
	{
		// Reaching back past the hand keeps everything it reaches: a bow's riser is not a guard to start beyond. A tip
		// starts far past any guard (an arrow's fletching read as one and pulled it back to the nock).
		if (!bReachesBack && Extent != EBladeExtent::Tip && (!bHooksAtGrip || Extent != EBladeExtent::Hooks))
		{
			Begin = AcGuardedBladeBegin(Points, Axis, Width, Low, Begin, End);
		}
		// The blade's own extents, now that the stretch no longer reaches into a guard.
		AcStretchExtents(Points, Axis, Width, Begin, End, Centre, HalfWidth, HalfThickness);
	}
	else
	{
		FVector Unused = FVector::ZeroVector;
		AcStretchExtents(HooksCm, Axis, Width, TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max(), Unused,
			HalfWidth, HalfThickness);
	}
	OutBlade.Start = Centre + Begin * Axis;
	OutBlade.Axis = Axis;
	OutBlade.WidthAxis = Width;
	OutBlade.LengthCm = End - Begin;
	OutBlade.HalfWidthCm = FMath::Clamp(HalfWidth, AcMinHalfWidthCm, AcMaxHalfExtentCm);
	OutBlade.HalfThicknessCm = FMath::Clamp(HalfThickness, AcMinHalfThicknessCm, AcMaxHalfExtentCm);
	AcSampleProfiles(bMesh ? TConstArrayView<FVector>(Points) : TConstArrayView<FVector>(), Axis, Width, Centre,
		Begin, End, OutBlade);
	AcPlaceHooks(HooksCm, bMesh ? TConstArrayView<FVector>(Points) : TConstArrayView<FVector>(),
		bMesh ? MeshTriangles : TConstArrayView<uint32>(), Low, High,
		OutBlade.Start, Axis, Width, OutBlade);
	return true;
}

// Pieces closer than this touch; a gap wider than this is not one an effect bridges (a bow's two ends).
static constexpr double AcMinBridgeGapCm = 0.4;
static constexpr double AcMaxBridgeGapCm = 25.0;
// A gap narrower than this is a seam, not one to string threads across (a pommel gem a centimetre off its hilt).
static constexpr double AcMinThreadGapCm = 2.5;
// A gap passing this close to a third piece runs through it (a dagger's blade to its pommel, along its hilt).
static constexpr double AcThroughPieceCm = 1.0;
// A gap's own piece reaching its landing within this share of its length faces away from it (a pommel gem's far end
// reaching past the gem to the hilt, 0.2); an axe's cap, whose shaft passes a little nearer its crescent (0.9), and
// its crescent's broad lower tip, whose inner edge is nearer the shaft than the tip's outer corner (0.39), face it.
static constexpr double AcFacingShare = 0.3;
// A mesh repeats a vertex per face; positions this close are one vertex.
static constexpr double AcWeldCm = 0.02;
// A pair's second gap lies at least this share of the smaller piece's extent (and this many cm) from the first at
// both of its ends, and is at most this many times (or this many cm) longer.
// (On the Axe of the Quiddity the crescent's lower tip reaches the shaft 19 cm below the cap's thread; the crescent
// is 57 cm across.)
static constexpr double AcSecondBridgeSpread = 0.25;
static constexpr double AcMinSecondBridgeSpreadCm = 6.0;
static constexpr double AcSecondBridgeLengthRatio = 2.5;
static constexpr double AcSecondBridgeSlackCm = 8.0;
// A gap's landing span reaches this share of its length, or of the far piece's size, whichever is more (within these
// bounds), either side of where it lands: a short gap onto a large piece still fans wide (an axe's cap a few cm from
// its crescent).
static constexpr double AcLandingSpread = 0.45;
static constexpr double AcLandingPieceSpread = 0.18;
static constexpr double AcMinLandingSpreadCm = 1.5;
static constexpr double AcMaxLandingSpreadCm = 10.0;
// Only the largest pieces are bridged: a mesh of many loose bits is not a few floating pieces.
static constexpr int32 AcMaxBridgedPieces = 8;
// A piece with more triangles than this is measured at its vertices (a dense payload mesh in the item studio).
static constexpr int32 AcMaxBridgeTriangles = 20000;

namespace
{
	/** One piece of a weapon's mesh: its distinct vertices and its triangles (three corners each). */
	struct FAcPiece
	{
		TArray<FVector> Points;
		TArray<FVector> Corners;
	};

	/** A gap between two pieces of a weapon's mesh: from a free end (the anchor) to the nearest point on the other
	 *  piece (FarPiece), and where it meets each of the pair (OnFirst, OnSecond). */
	struct FAcGap
	{
		double LengthCm = 0.0;
		FVector Anchor{FVector::ZeroVector};
		FVector Landing{FVector::ZeroVector};
		FVector OnFirst{FVector::ZeroVector};
		FVector OnSecond{FVector::ZeroVector};
		int32 FarPiece = INDEX_NONE;
		bool bSecond = false;
	};
}

static int32 AcFindRoot(TArray<int32>& Parents, int32 Index)
{
	while (Parents[Index] != Index)
	{
		Parents[Index] = Parents[Parents[Index]];
		Index = Parents[Index];
	}
	return Index;
}

/** The mesh's pieces: triangles sharing a vertex (by position) are one piece. Largest first. */
static TArray<FAcPiece> AcSplitPieces(TConstArrayView<FVector3f> Vertices, TConstArrayView<uint32> Indices)
{
	TMap<FIntVector, int32> Welded;
	TArray<int32> WeldOf;
	TArray<FVector> Points;
	WeldOf.Reserve(Vertices.Num());
	for (const FVector3f& Vertex : Vertices)
	{
		const FVector Point(Vertex);
		const FIntVector Key(FMath::RoundToInt32(Point.X / AcWeldCm), FMath::RoundToInt32(Point.Y / AcWeldCm),
			FMath::RoundToInt32(Point.Z / AcWeldCm));
		if (const int32* Found = Welded.Find(Key))
		{
			WeldOf.Add(*Found);
		}
		else
		{
			WeldOf.Add(Welded.Add(Key, Points.Add(Point)));
		}
	}
	TArray<int32> Parents;
	Parents.SetNumUninitialized(Points.Num());
	for (int32 Index = 0; Index < Parents.Num(); ++Index)
	{
		Parents[Index] = Index;
	}
	TArray<int32> Triangles;
	const uint32 VertexCount = static_cast<uint32>(Vertices.Num());
	for (int32 First = 0; First + 2 < Indices.Num(); First += 3)
	{
		if (Indices[First] >= VertexCount || Indices[First + 1] >= VertexCount || Indices[First + 2] >= VertexCount)
		{
			continue;
		}
		Triangles.Add(First);
		const int32 Root = AcFindRoot(Parents, WeldOf[Indices[First]]);
		for (int32 Corner = 1; Corner < 3; ++Corner)
		{
			Parents[AcFindRoot(Parents, WeldOf[Indices[First + Corner]])] = Root;
		}
	}
	TMap<int32, int32> PieceOfRoot;
	TArray<FAcPiece> Pieces;
	TArray<bool> bPlaced;
	bPlaced.Init(false, Points.Num());
	for (const int32 First : Triangles)
	{
		const int32 Root = AcFindRoot(Parents, WeldOf[Indices[First]]);
		const int32* Known = PieceOfRoot.Find(Root);
		const int32 PieceIndex = Known ? *Known : PieceOfRoot.Add(Root, Pieces.AddDefaulted());
		FAcPiece& Piece = Pieces[PieceIndex];
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const int32 Point = WeldOf[Indices[First + Corner]];
			Piece.Corners.Add(Points[Point]);
			if (!bPlaced[Point])
			{
				bPlaced[Point] = true;
				Piece.Points.Add(Points[Point]);
			}
		}
	}
	Pieces.Sort([](const FAcPiece& A, const FAcPiece& B) { return A.Points.Num() > B.Points.Num(); });
	if (Pieces.Num() > AcMaxBridgedPieces)
	{
		Pieces.SetNum(AcMaxBridgedPieces);
	}
	return Pieces;
}

/** The nearest point to Point on Piece: on its triangles, or at its vertices when it is too dense to test. */
static FVector AcNearestOn(const FAcPiece& Piece, const FVector& Point)
{
	FVector Nearest = Point;
	double Best = TNumericLimits<double>::Max();
	if (Piece.Corners.Num() / 3 > AcMaxBridgeTriangles)
	{
		for (const FVector& Vertex : Piece.Points)
		{
			if (FVector::DistSquared(Vertex, Point) < Best)
			{
				Best = FVector::DistSquared(Vertex, Point);
				Nearest = Vertex;
			}
		}
		return Nearest;
	}
	for (int32 Corner = 0; Corner + 2 < Piece.Corners.Num(); Corner += 3)
	{
		const FVector OnTriangle = FMath::ClosestPointOnTriangleToPoint(Point, Piece.Corners[Corner],
			Piece.Corners[Corner + 1], Piece.Corners[Corner + 2]);
		if (FVector::DistSquared(OnTriangle, Point) < Best)
		{
			Best = FVector::DistSquared(OnTriangle, Point);
			Nearest = OnTriangle;
		}
	}
	return Nearest;
}

/** Whether pieces A and B touch: a vertex of either lies within AcMinBridgeGapCm of the other. Only the vertices near
 *  the other's bounds are tested. */
static bool AcTouches(const FAcPiece& A, const FAcPiece& B)
{
	auto Reaches = [](const FAcPiece& From, const FAcPiece& Onto)
	{
		const FBox Near = FBox(Onto.Points).ExpandBy(AcMinBridgeGapCm);
		for (const FVector& Point : From.Points)
		{
			if (Near.IsInsideOrOn(Point) && FVector::Dist(Point, AcNearestOn(Onto, Point)) < AcMinBridgeGapCm)
			{
				return true;
			}
		}
		return false;
	};
	return Reaches(A, B) || Reaches(B, A);
}

/** Whether the line from From to To passes through a piece other than First and Second. */
static bool AcCrossesOther(TConstArrayView<FAcPiece> Pieces, int32 First, int32 Second, const FVector& From,
	const FVector& To)
{
	// No farther apart than the threshold, so a thin piece across the gap lies within it of a sample (review).
	const int32 Samples = FMath::Max(8, FMath::CeilToInt32(FVector::Dist(From, To) / AcThroughPieceCm));
	for (int32 Other = 0; Other < Pieces.Num(); ++Other)
	{
		if (Other == First || Other == Second)
		{
			continue;
		}
		const FBox Near = FBox(Pieces[Other].Points).ExpandBy(AcThroughPieceCm);
		for (int32 Sample = 1; Sample < Samples; ++Sample)
		{
			const FVector Point = FMath::Lerp(From, To, static_cast<double>(Sample) / Samples);
			if (Near.IsInsideOrOn(Point) &&
				FVector::Dist(Point, AcNearestOn(Pieces[Other], Point)) < AcThroughPieceCm)
			{
				return true;
			}
		}
	}
	return false;
}

/** A piece's two ends: its farthest vertices either way along its own length (its principal axis), such as a haft's
 *  cap and butt or a crescent's two tips. */
static void AcPieceEnds(const FAcPiece& Piece, FVector& OutLow, FVector& OutHigh)
{
	FVector Mean{FVector::ZeroVector};
	for (const FVector& Point : Piece.Points)
	{
		Mean += Point;
	}
	Mean /= FMath::Max(Piece.Points.Num(), 1);
	// The covariance's dominant direction by power iteration, starting from the bounds' longest side.
	FMatrix Covariance{ForceInitToZero};
	for (const FVector& Point : Piece.Points)
	{
		const FVector Offset = Point - Mean;
		for (int32 Row = 0; Row < 3; ++Row)
		{
			for (int32 Column = 0; Column < 3; ++Column)
			{
				Covariance.M[Row][Column] += Offset[Row] * Offset[Column];
			}
		}
	}
	const FVector Size = FBox(Piece.Points).GetSize();
	FVector Axis = Size.X >= Size.Y && Size.X >= Size.Z ? FVector::ForwardVector
		: (Size.Y >= Size.Z ? FVector::RightVector : FVector::UpVector);
	for (int32 Step = 0; Step < 24; ++Step)
	{
		const FVector Next = Covariance.TransformVector(Axis);
		if (Next.IsNearlyZero())
		{
			break;
		}
		Axis = Next.GetSafeNormal();
	}
	double Low = TNumericLimits<double>::Max();
	double High = TNumericLimits<double>::Lowest();
	for (const FVector& Point : Piece.Points)
	{
		const double Along = Point | Axis;
		if (Along < Low)
		{
			Low = Along;
			OutLow = Point;
		}
		if (Along > High)
		{
			High = Along;
			OutHigh = Point;
		}
	}
}

void AcWeaponElement::FindBridges(TConstArrayView<FVector3f> MeshVerticesCm, TConstArrayView<uint32> MeshIndices,
	FBlade& InOutBlade)
{
	InOutBlade.BridgeCount = 0;
	const TArray<FAcPiece> Pieces = AcSplitPieces(MeshVerticesCm, MeshIndices);
	TArray<FAcGap> Gaps;
	for (int32 First = 0; First < Pieces.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Pieces.Num(); ++Second)
		{
			const FAcPiece& A = Pieces[First];
			const FAcPiece& B = Pieces[Second];
			// Pieces that touch anywhere are one shape to the eye.
			if (AcTouches(A, B))
			{
				continue;
			}
			// A gap runs from a piece's free end to the nearest point on the other (user review: the threads come out
			// of the very top of an axe's shaft, and from the bottom of its crescent toward the shaft).
			TArray<FAcGap> Candidates;
			auto FromEnd = [&Candidates, &Pieces, First, Second](const FVector& End, bool bEndOnFirst)
			{
				const int32 Far = bEndOnFirst ? Second : First;
				const FVector Near = AcNearestOn(Pieces[Far], End);
				FAcGap Gap;
				Gap.LengthCm = FVector::Dist(End, Near);
				// The end must face the other piece: one whose own piece reaches far closer to where it lands would string
				// its threads back through itself (a pommel gem's far end).
				const double Behind = FVector::Dist(Near, AcNearestOn(Pieces[bEndOnFirst ? First : Second], Near));
				if (Behind < Gap.LengthCm * AcFacingShare)
				{
					return;
				}
				Gap.Anchor = End;
				Gap.Landing = Near;
				Gap.OnFirst = bEndOnFirst ? End : Near;
				Gap.OnSecond = bEndOnFirst ? Near : End;
				Gap.FarPiece = Far;
				if (Gap.LengthCm >= AcMinThreadGapCm && Gap.LengthCm <= AcMaxBridgeGapCm &&
					!AcCrossesOther(Pieces, First, Second, End, Near))
				{
					Candidates.Add(Gap);
				}
			};
			FVector Low{FVector::ZeroVector};
			FVector High{FVector::ZeroVector};
			AcPieceEnds(A, Low, High);
			FromEnd(Low, true);
			FromEnd(High, true);
			AcPieceEnds(B, Low, High);
			FromEnd(Low, false);
			FromEnd(High, false);
			if (Candidates.IsEmpty())
			{
				continue;
			}
			Candidates.Sort([](const FAcGap& Left, const FAcGap& Right) { return Left.LengthCm < Right.LengthCm; });
			const FAcGap& Gap = Candidates[0];
			Gaps.Add(Gap);
			const double Extent = FMath::Min(FBox(A.Points).GetSize().Size(), FBox(B.Points).GetSize().Size());
			const double Spread = FMath::Max(AcMinSecondBridgeSpreadCm, AcSecondBridgeSpread * Extent);
			const double Longest = FMath::Min(AcMaxBridgeGapCm,
				FMath::Max(Gap.LengthCm * AcSecondBridgeLengthRatio, Gap.LengthCm + AcSecondBridgeSlackCm));
			for (int32 Index = 1; Index < Candidates.Num(); ++Index)
			{
				FAcGap Again = Candidates[Index];
				if (Again.LengthCm <= Longest && FVector::Dist(Again.OnFirst, Gap.OnFirst) >= Spread &&
					FVector::Dist(Again.OnSecond, Gap.OnSecond) >= Spread)
				{
					Again.bSecond = true;
					Gaps.Add(Again);
					break;
				}
			}
		}
	}
	// Every pair's first gap before any second one, the shortest first.
	Gaps.Sort([](const FAcGap& Left, const FAcGap& Right)
	{
		return Left.bSecond != Right.bSecond ? !Left.bSecond : Left.LengthCm < Right.LengthCm;
	});
	const FVector Thickness = InOutBlade.Axis ^ InOutBlade.WidthAxis;
	auto InFrame = [&InOutBlade, &Thickness](const FVector& Point)
	{
		const FVector Offset = Point - InOutBlade.Start;
		return FVector3f(static_cast<float>(Offset | InOutBlade.Axis), static_cast<float>(Offset | InOutBlade.WidthAxis),
			static_cast<float>(Offset | Thickness));
	};
	InOutBlade.BridgeCount = FMath::Min(Gaps.Num(), MaxBladeBridges);
	for (int32 Bridge = 0; Bridge < InOutBlade.BridgeCount; ++Bridge)
	{
		const FAcGap& Gap = Gaps[Bridge];
		// The landing span: points on the far piece either side of the landing, across the gap in the weapon's flat.
		const FVector Across = ((Gap.Landing - Gap.Anchor) ^ Thickness).GetSafeNormal();
		const FAcPiece& Far = Pieces[Gap.FarPiece];
		const double Reach = FMath::Clamp(FMath::Max(Gap.LengthCm * AcLandingSpread,
			FBox(Far.Points).GetSize().Size() * AcLandingPieceSpread), AcMinLandingSpreadCm, AcMaxLandingSpreadCm);
		InOutBlade.BridgeStarts[Bridge] = InFrame(Gap.Anchor);
		InOutBlade.BridgeEnds[Bridge] = InFrame(Gap.Landing);
		InOutBlade.BridgeLefts[Bridge] = InFrame(Across.IsZero() ? Gap.Landing : AcNearestOn(Far, Gap.Landing + Across * Reach));
		InOutBlade.BridgeRights[Bridge] = InFrame(Across.IsZero() ? Gap.Landing : AcNearestOn(Far, Gap.Landing - Across * Reach));
	}
}
