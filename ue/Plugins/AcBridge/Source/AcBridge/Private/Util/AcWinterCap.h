#pragma once

#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Templates/Function.h"
#include "Util/AcSeasonTerrainCover.h"
#include "Util/AcSurfaceMath.h"
#include "Util/AcWinterShelter.h"

// Winter's resting snow caps on roofs and top surfaces (ADR 0062, #7914). A static exterior's placement carries one
// zero-default winter affinity: how much settled snow its ground takes in winter (the season terrain table over the
// placement's two blended terrain types, before roads are cleared -- a roof beside a lane is still a winter roof)
// times its sky exposure at its own top (the ACCV two-layer roof test the weather materials run per pixel, so a well
// under a pavilion stays bare while the pavilion's own roof never shelters itself). The streamer writes it once at
// stream-in into AcPrimitiveDataSlots::WinterAffinity; the presentation owners copy their source's data onto the
// authored pieces, and the cap masters multiply it by MPC_AcWorld.SeasonWinter, so Default draws nothing.
namespace AcWinterCap
{
	/**
	 * Minimum winter cover load that supports a visible resting cap or 3D roof snow slab (#8309).
	 * Below this, AcSeasonCoverFromBreakup leaves the surrounding ground virtually bare (e.g. arid-edge
	 * shelter at Al-Jalima or a faint seam tail), while M_WinterRoofSnow would still draw an opaque white
	 * cap. Mild snowy towns stay above this floor (Shoushi on dirt: 0.5 * 0.52 = 0.26).
	 */
	inline constexpr float MinRoofAffinity = 0.22f;

	/** The season table's winter cover blended over a placement's base and overlay terrain types. */
	inline float TerrainAffinity(uint8 BaseType, uint8 OverlayType, float OverlayWeight)
	{
		const float Weight = AcSurfaceMath::Clamp01(OverlayWeight);
		return AcSeasonTerrainCover::Winter(BaseType) * (1.0f - Weight) + AcSeasonTerrainCover::Winter(OverlayType) * Weight;
	}

	/**
	 * Effective roof-cap affinity from the sampled winter load, sky exposure and climate shelter (#8309).
	 * Climate-sheltered locations (AcWinterShelter::ShelteredAt, where Winter does not snow) and sub-threshold
	 * loads over bare ground keep roofs and tents bare instead of wearing opaque white caps.
	 */
	inline float ResolveAffinity(float Load, float Exposure, float Shelter)
	{
		if (Shelter >= AcWinterShelter::ShelteredAt)
		{
			return 0.0f;
		}
		const float Affinity = AcSurfaceMath::Clamp01(Load) * AcSurfaceMath::Clamp01(Exposure);
		return Affinity >= MinRoofAffinity ? Affinity : 0.0f;
	}

	/**
	 * Smooth a mild-band building's terrain winter cover across its snowy-ground street neighborhood (#9688).
	 * Leaves bare (< MinRoofAffinity) and full-winter (>= 0.60) buildings unchanged, and ignores non-snow
	 * terrain (water, cliff, bare rock < 0.45) so snowy towns beside rivers or cliffs never lose roof snow.
	 */
	inline float ResolveStreetCover(float PointCover, float PointAffinity, TConstArrayView<float> NeighborCovers)
	{
		constexpr float MildBandCeiling = 0.60f;
		constexpr float SnowyGroundFloor = 0.45f;
		if (PointAffinity < MinRoofAffinity || PointAffinity >= MildBandCeiling)
		{
			return PointCover;
		}
		TArray<float, TInlineAllocator<9>> Snowy;
		if (PointCover >= SnowyGroundFloor)
		{
			Snowy.Add(PointCover);
		}
		for (const float Sample : NeighborCovers)
		{
			if (Sample >= SnowyGroundFloor)
			{
				Snowy.Add(Sample);
			}
		}
		if (Snowy.Num() < 3)
		{
			return PointCover;
		}
		Snowy.Sort();
		return FMath::Min(PointCover, Snowy[Snowy.Num() / 4]);
	}

	/**
	 * The winter load of a wall built from sections on the 24 m terrain grid: the most at the four corners of the
	 * section's cell. One point under each section can fall either side of a snow edge, which left bare sections
	 * beside white ones; neighbours share their corners. SampleCover takes a landblock-local AC position.
	 */
	inline float WallLoad(TFunctionRef<float(const FVector&)> SampleCover, const FVector& AcPosition)
	{
		constexpr double HalfSectionM = 12.0;
		float Load = 0.0f;
		for (const double X : {-HalfSectionM, HalfSectionM})
		{
			for (const double Y : {-HalfSectionM, HalfSectionM})
			{
				Load = FMath::Max(Load, SampleCover(AcPosition + FVector(X, Y, 0.0)));
			}
		}
		return Load;
	}

	/**
	 * Sky exposure of a point at SurfaceM metres under one ACCV v3 texel (lower roof SDF, lower height, upper roof SDF,
	 * upper height). As in surface_weather_graph.build_sky_open, a roof covers the point only where it lies
	 * at least 5 cm above it. Without baked heights the texel cannot say which roof is above, so it is open.
	 */
	inline float CoverageExposure(const uint8 (&Texel)[4], float RoofBaseM, float RoofRangeM, bool bHasHeight, float SurfaceM)
	{
		if (!bHasHeight) { return 1.0f; }
		auto Smooth = [](float Value)
		{
			const float T = AcSurfaceMath::Clamp01((Value - 0.35f) / 0.30f);
			return T * T * (3.0f - 2.0f * T);
		};
		const float LowerZ = RoofBaseM + Texel[1] / 255.0f * RoofRangeM;
		const float UpperZ = RoofBaseM + Texel[3] / 255.0f * RoofRangeM;
		const float Footprint = Texel[0] / 255.0f;
		const float LowerCovers = SurfaceM + 0.05f <= LowerZ ? Smooth(Footprint) : 0.0f;
		float UpperCovers = 0.0f;
		if (Texel[3] > Texel[1] && SurfaceM + 0.05f <= UpperZ)
		{
			// At a prop the prop itself can become the lowest surface. The upper SDF then measures
			// only the overlap (as narrow as a barrel lid), even in the middle of a continuous roof.
			// A distinct upper height confirms overlap in this texel. Recover the union's interior,
			// one soft edge width in from the drip line, leaving the exposed margin to the upper SDF.
			UpperCovers = FMath::Max(Smooth(Texel[2] / 255.0f), Smooth(Footprint - 0.30f));
		}
		return 1.0f - AcSurfaceMath::Clamp01(LowerCovers > UpperCovers ? LowerCovers : UpperCovers);
	}
}
