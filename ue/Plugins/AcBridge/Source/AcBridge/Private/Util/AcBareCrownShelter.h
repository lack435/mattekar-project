#pragma once
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"
#include "Util/AcSeasonVegetation.h"

// ACCV v3 records canopy as a roof without model identity. In winter, limit the shelter of a connected
// surface seeded at a placed tree only when all of it fits under the crowns. A joined porch extending
// beyond the trees stays covered. A small roof wholly inside a crown at the same height is ambiguous.
namespace AcBareCrownShelter
{
	/** One placed tree, in the coverage block's AC landblock-local metres (Z absolute). */
	struct FCrown
	{
		float X = 0.0f;
		float Y = 0.0f;
		float BaseZ = 0.0f;
		float Scale = 1.0f;
		float EvergreenRadiusM = 0.0f; // Unscaled. Zero keeps the bare crown's uniform light shelter.
	};

	/** The winter-responsive models that keep their cover in Winter: the conifers' needles and the flowering
	 *  bushes, which only lose their blooms. */
	inline bool KeepsWinterCover(uint32 ModelId)
	{
		if (AcSeasonVegetation::IsDustedConifer(ModelId))
		{
			return true;
		}
		switch (ModelId)
		{
		case 0x020007A2: case 0x020007A3: case 0x020007A4:
			return true;
		default:
			return false;
		}
	}

	/** Whether ModelId's Remastered crown goes bare in Winter: every other winter-responsive model. */
	inline bool HasBareWinterCrown(uint32 ModelId)
	{
		return AcSeasonVegetation::IsWinterResponsiveScenery(ModelId) && !KeepsWinterCover(ModelId) &&
			!AcSeasonVegetation::IsGroundFlower(ModelId);
	}

	/** Approximate skirt radius including the edge of a coverage texel. The permanently snowy models
	 *  share their green counterparts' crowns but do not need the seasonal needle dusting. */
	inline float EvergreenRadius(uint32 ModelId)
	{
		switch (ModelId)
		{
		case 0x02000257: case 0x020003A2:
			return 2.25f;
		case 0x02000256: case 0x020003A3:
			return 4.0f;
		case 0x020002DA: case 0x020003A1:
			return 14.0f;
		case 0x020003A4: case 0x020003A7: case 0x020012FB:
			return 9.0f;
		default:
			return AcSeasonVegetation::IsDustedConifer(ModelId) ? 9.0f : 0.0f;
		}
	}

	/** The SDF byte a released canopy texel keeps: smoothstep(0.35, 0.65, 114 / 255) is 0.25 shelter, a light
	 *  dusting under the branches rather than bare ground or full cover. */
	inline constexpr uint8 ReleasedSdf = 114;
	inline constexpr uint8 EvergreenEdgeSdf = 90;
	inline constexpr uint8 EvergreenTrunkSdf = 134;
	/** Bare-crown height and reach before placement scale. */
	inline constexpr float MaxHeightM = 20.0f;
	inline constexpr float MaxReachM = 9.0f;
	/** Neighbouring canopy texels differ in height by less than this; a larger step is another surface. */
	inline constexpr float ContinuityM = 2.5f;
	/** The soft SDF edge outside a released crown is clamped within this many texels, so no ring of shelter
	 *  stays where the crown used to end (the producer's SDF band is 1.5 texels). */
	inline constexpr int32 EdgeTexels = 2;

	/**
	 * Release the canopy of Crowns in an interleaved RGBA ACCV v3 plane (R/G lower SDF/height, B/A upper) of
	 * Resolution x Resolution texels over one 192 m landblock, heights decoded by RoofBaseM + byte / 255 *
	 * RoofRangeM. Returns whether any texel changed. A malformed plane is left untouched.
	 */
	inline bool Release(TArray<uint8>& Plane, int32 Resolution, float RoofBaseM, float RoofRangeM,
		TConstArrayView<FCrown> Crowns, float LandblockM = 192.0f)
	{
		if (Resolution <= 0 || Crowns.IsEmpty() || LandblockM <= 0.0f ||
			Plane.Num() != Resolution * Resolution * 4)
		{
			return false;
		}
		const float TexelM = LandblockM / static_cast<float>(Resolution);
		const int32 Texels = Resolution * Resolution;
		bool bChanged = false;
		TArray<uint8> Limits[2];
		// 0 unvisited, else the component (index + 1) a texel was labelled into.
		TArray<int32> Component;
		TArray<int32> Stack;
		TArray<int32> Members;
		for (int32 Layer = 0; Layer < 2; ++Layer)
		{
			const int32 SdfChannel = Layer * 2;
			auto Height = [&Plane, SdfChannel, RoofBaseM, RoofRangeM](int32 Texel)
			{
				return RoofBaseM + static_cast<float>(Plane[Texel * 4 + SdfChannel + 1]) / 255.0f * RoofRangeM;
			};
			auto IsCovered = [&Plane, SdfChannel](int32 Texel) { return Plane[Texel * 4 + SdfChannel] >= 128; };
			auto CrownHigh = [](const FCrown& Crown)
			{
				const float HeightM = Crown.EvergreenRadiusM > 0.0f ? 3.5f * Crown.EvergreenRadiusM : MaxHeightM;
				return Crown.BaseZ + HeightM * FMath::Max(Crown.Scale, 0.01f);
			};
			// Zero means no crown can own this texel. Keep the denser shelter where crowns overlap.
			auto ShelterLimit = [&](int32 Texel)
			{
				const float CX = (static_cast<float>(Texel % Resolution) + 0.5f) * TexelM;
				const float CY = (static_cast<float>(Texel / Resolution) + 0.5f) * TexelM;
				const float Z = Height(Texel);
				uint8 Limit = 0;
				for (const FCrown& Crown : Crowns)
				{
					const bool bEvergreen = Crown.EvergreenRadiusM > 0.0f;
					const float Reach = (bEvergreen ? Crown.EvergreenRadiusM : MaxReachM) * FMath::Max(Crown.Scale, 0.01f);
					const float DX = CX - Crown.X;
					const float DY = CY - Crown.Y;
					const float DistanceSquared = DX * DX + DY * DY;
					if (DistanceSquared > Reach * Reach || Z > CrownHigh(Crown))
					{
						continue;
					}
					if (!bEvergreen)
					{
						Limit = FMath::Max(Limit, ReleasedSdf);
						continue;
					}
					// Vary the drip line gently with the placement and the sample, in metres, without
					// moving the trunk. SDF 134 is about 63% shelter, 90 is open sky.
					const float Radius = Reach * (0.90f + 0.10f * FMath::Sin(CX + 1.7f * CY));
					const float Falloff = FMath::SmoothStep(0.0f, Radius, FMath::Sqrt(DistanceSquared));
					const float Target = FMath::Lerp(static_cast<float>(EvergreenTrunkSdf),
						static_cast<float>(EvergreenEdgeSdf), Falloff);
					Limit = FMath::Max(Limit, static_cast<uint8>(FMath::RoundToInt(Target)));
				}
				return Limit;
			};
			TArray<uint8>& Released = Limits[Layer];
			Released.Init(0, Texels);
			Component.Init(0, Texels);
			int32 Components = 0;
			bool bLayerReleased = false;
			for (const FCrown& Crown : Crowns)
			{
				const float High = CrownHigh(Crown);
				const int32 TrunkX = FMath::FloorToInt32(Crown.X / TexelM);
				const int32 TrunkY = FMath::FloorToInt32(Crown.Y / TexelM);
				// Start a solid evergreen skirt at the trunk only, never at an unrelated roof beside it.
				// The upper layer can jump several metres at the leader. Include its neighbours, as
				// for a broadleaf with a gap over its trunk, only where the skirt was identified below.
				const bool bEvergreen = Crown.EvergreenRadiusM > 0.0f;
				const int32 SeedRadius = bEvergreen && Layer == 0 ? 0 : 1;
				for (int32 SeedY = TrunkY - SeedRadius; SeedY <= TrunkY + SeedRadius; ++SeedY)
				{
					for (int32 SeedX = TrunkX - SeedRadius; SeedX <= TrunkX + SeedRadius; ++SeedX)
					{
						if (SeedX < 0 || SeedY < 0 || SeedX >= Resolution || SeedY >= Resolution) { continue; }
						const int32 Seed = SeedY * Resolution + SeedX;
						if (Component[Seed] != 0 || !IsCovered(Seed) || Height(Seed) > High) { continue; }
						if (bEvergreen && Layer == 1 && !Limits[0][Seed]) { continue; }
						// Label the whole surface the seed is on: covered texels joined to it by continuous height.
						// It is a canopy, and released, only if every texel of it is one a crown here can
						// own. Cover that runs on past every crown's reach or above every crown's top is a roof
						// joined to it (eaves over the trunk, a porch at crown height): it keeps its baked shelter.
						const int32 Label = ++Components;
						bool bCanopy = true;
						Members.Reset();
						Stack.Reset();
						Component[Seed] = Label;
						Stack.Add(Seed);
						while (!Stack.IsEmpty())
						{
							const int32 Texel = Stack.Pop(EAllowShrinking::No);
							Members.Add(Texel);
							if (bCanopy)
							{
								Released[Texel] = ShelterLimit(Texel);
								bCanopy = Released[Texel] != 0;
							}
							const int32 TexelX = Texel % Resolution;
							const int32 TexelY = Texel / Resolution;
							const float Z = Height(Texel);
							const int32 Neighbours[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
							for (const int32 (&Step)[2] : Neighbours)
							{
								const int32 NextX = TexelX + Step[0];
								const int32 NextY = TexelY + Step[1];
								if (NextX < 0 || NextY < 0 || NextX >= Resolution || NextY >= Resolution) { continue; }
								const int32 Next = NextY * Resolution + NextX;
								if (Component[Next] != 0 || !IsCovered(Next) || FMath::Abs(Height(Next) - Z) >= ContinuityM)
								{
									continue;
								}
								Component[Next] = Label;
								Stack.Add(Next);
							}
						}
						if (!bCanopy)
						{
							for (const int32 Texel : Members)
							{
								Released[Texel] = 0;
							}
						}
						bLayerReleased = bLayerReleased || bCanopy;
					}
				}
			}
			if (!bLayerReleased) { continue; }
			for (int32 TexelY = 0; TexelY < Resolution; ++TexelY)
			{
				for (int32 TexelX = 0; TexelX < Resolution; ++TexelX)
				{
					const int32 Texel = TexelY * Resolution + TexelX;
					uint8& Sdf = Plane[Texel * 4 + SdfChannel];
					if (Sdf <= EvergreenEdgeSdf) { continue; }
					uint8 Limit = Released[Texel];
					// An uncovered texel near a released one carries the crown's soft edge: clamp it too.
					for (int32 Y = TexelY - EdgeTexels; !Released[Texel] && Sdf < 128 && Y <= TexelY + EdgeTexels; ++Y)
					{
						for (int32 X = TexelX - EdgeTexels; X <= TexelX + EdgeTexels; ++X)
						{
							if (X >= 0 && Y >= 0 && X < Resolution && Y < Resolution && Released[Y * Resolution + X])
							{
								const uint8 Edge = FMath::Min(ReleasedSdf, Released[Y * Resolution + X]);
								Limit = Limit ? FMath::Min(Limit, Edge) : Edge;
							}
						}
					}
					if (Limit && Sdf > Limit)
					{
						Sdf = Limit;
						bChanged = true;
					}
				}
			}
		}
		return bChanged;
	}
}
