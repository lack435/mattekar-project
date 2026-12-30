#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Math/RandomStream.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

/**
 * Spring's petal falls (#8031, ADR 0062): a visible blooming crown near the camera now and then sheds a few petals
 * from its own shoots; each turns as it falls and, only where the ground under it was verified, comes to rest as a
 * sparse trace that fades. No ambient field and no wind of its own: the petals drift with the existing wind.
 * The simulation is plain data so the budgets and lifetimes are tested without a world; UAcSpringPetalDomain feeds
 * it the crowns it may emit from and draws what it holds.
 */
namespace AcSpringPetals
{
	/** Crowns farther than this from the camera shed nothing. */
	inline constexpr double NearDistanceCm = 4500.0;
	/** The nearest crowns considered each tick; the rest wait their turn. */
	inline constexpr int32 MaxCrowns = 12;
	/** Petals in the air at once, per crown and in all. */
	inline constexpr int32 MaxFallingPerCrown = 24;
	inline constexpr int32 MaxFalling = 120;
	/** Petals at rest at once, per crown and in all. */
	inline constexpr int32 MaxRestingPerCrown = 16;
	inline constexpr int32 MaxResting = 120;
	// Larger, heavier Autumn leaves share the simulation, with a much smaller draw budget.
	inline constexpr int32 MaxFallingLeaves = 64;
	inline constexpr int32 MaxLeavesPerCrown = 11;
	inline constexpr int32 MaxRestingLeaves = 12;
	/** Cap on airborne leaves kicked up from Autumn ground litter by spell strikes and trails (#8207, #8503). */
	inline constexpr int32 MaxGroundScatterLeaves = 36;
	/** Cap on airborne petals lifted from Spring buttercup/stitchwort meadows by spells (#8503). */
	inline constexpr int32 MaxGroundScatterPetals = 36;
	/** Cap on sparse loose leaves brushed free from leafy mounds (#9844). */
	inline constexpr int32 MaxMoundLooseLeaves = 20;
	/** Sentinel CrownId for ground-scattered Autumn leaves (never collides with a UObject UniqueID). */
	inline constexpr uint64 GroundScatterCrownId = MAX_uint64;
	/** Sentinel CrownId for loose leaves knocked free from DarkMoss leafy mounds (#9844). */
	inline constexpr uint64 MoundScatterCrownId = MAX_uint64 - 1;
	/** Per-crown cooldown between spell-impact shakes, s. */
	inline constexpr double ShakeCooldownSeconds = 0.45;
	/** Gap between single petals at full bloom, in seconds; thinner bloom waits longer. */
	inline constexpr float MinQuietGapSeconds = 3.5f;
	inline constexpr float MaxQuietGapSeconds = 6.0f;
	/** A petal with no verified ground under it fades out after this long in the air. */
	inline constexpr float MaxFallSeconds = 9.0f;
	/** A resting petal's life, the last FadeSeconds of it fading. */
	inline constexpr float RestSeconds = 24.0f;
	inline constexpr float FadeSeconds = 4.0f;
	/** Mean sink rate of a petal, cm/s, and the share of the wind it takes. */
	inline constexpr float SinkCmPerSecond = 91.0f;
	inline constexpr float WindShare = 0.35f;

	/** One shoot a crown can shed from: a world position (cm) and its sway phase, 0..1. */
	struct FShoot
	{
		FVector Location = FVector::ZeroVector;
		float Phase = 0.0f;
		/** The shoot starts opening at this fraction of peak bloom, before easing. */
		float Opening = 0.0f;
	};

	/** A crown that may shed this tick: visible, near, outdoors and blooming. */
	struct FCrown
	{
		uint64 Id = 0;
		/** Shedding strength, 0..1, the season's weight already applied. */
		float Bloom = 0.0f;
		TArray<FShoot> Shoots;
		FVector Crest = FVector::ZeroVector;
		bool bStrongFront = false;
		/** Autumn only. The same stable tone as this tree's fallen leaves. */
		TOptional<float> LeafTurn;
	};

	struct FPetal
	{
		uint64 CrownId = 0;
		FVector Location = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FVector Drift = FVector::ZeroVector;
		float Age = 0.0f;
		float Phase = 0.0f;
		float SpinRadians = 0.0f;
		float SpinRate = 0.0f;
		float SwingHeading = 0.0f;
		/** Signed distance through a leaf's swing. The folded card banks into the same turn. */
		float Swing(float Time) const { return FMath::Sin(Phase + Time * (3.1f + 0.46f * FMath::Abs(SpinRate))); }
		/** The verified ground under the petal (UE z, cm); none means it never rests. */
		float GroundZ = 0.0f;
		bool bHasGround = false;
		bool bResting = false;
		/** 0 = apple blossom blush, 1 = meadow buttercup gold, 2 = meadow stitchwort white. */
		uint8 PetalKind = 0;
		/** 0 = DarkMoss leaf, 1 = violet mound leaf, 2 = violet petal, 3 = gold mound leaf, 4 = gold petal (#10300). */
		uint8 MoundLeafKind = 0;
		TOptional<float> LeafTurn;
		/** Set on loose leaves knocked free from a leafy mound (#9844); carries the mound's winter cover (0..1). */
		TOptional<float> MoundWinterCover;
	};

	/**
	 * Where a petal released at From would come to rest: true with the ground's z only on verified nearby ground (the
	 * terrain, not a roof, a wall top or water).
	 */
	using FGroundQuery = TFunctionRef<bool(const FVector& From, float& OutGroundZ)>;

	class FSimulation
	{
	public:
		/**
		 * Advance by Dt at time Now. Crowns are the ones allowed to shed; a petal whose crown is missing from them (unloaded,
		 * hidden, out of range, no longer blooming) goes at once with every trace it left. Disabled clears everything.
		 */
		void Tick(double Now, float Dt, TConstArrayView<FCrown> Crowns, const FVector& Wind, bool bEnabled, FGroundQuery Ground);
		/** Shake loose a bounded burst of petals or leaves from Crown on a spell impact (#8207). */
		int32 ShakeCrown(double Now, const FCrown& Crown, int32 MaxBurst, const FVector& PushVelocity, FGroundQuery Ground);
		/** Kick up folded Autumn leaves from ground litter at OriginUe (local UE cm) on a spell cast, trail or strike (#8207, #8503). */
		int32 ScatterGroundLeaves(const FVector& OriginUe, const FVector& Direction, float RadiusCm, int32 MaxBurst,
			bool bForceWind, float Turn, FGroundQuery Ground, bool bTrail = false);
		/** Lift petals from Spring buttercup/stitchwort meadow islands at OriginUe (local UE cm) (#8503). */
		int32 ScatterGroundPetals(const FVector& OriginUe, const FVector& Direction, float RadiusCm, int32 MaxBurst,
			bool bStrong, bool bTrail, FGroundQuery Ground);
		/** Knock a few sparse loose leaves/petals from a leafy mound around a moving body at OriginUe (local UE cm) (#9844, #10300). */
		int32 ScatterMoundLeaves(const FVector& OriginUe, const FVector& VelocityCmPerSec, float BodyRadiusCm,
			int32 MaxBurst, float WinterCover, float GroundZ, int32 MaxActiveCap = MaxMoundLooseLeaves,
			uint8 BaseLeafKind = 0, float MinReleaseZCm = 76.0f, float MaxReleaseZCm = 122.0f);
		/** Keep cached positions in step with a world-origin rebase. */
		void Shift(const FVector& Offset);
		void Reset();

		TConstArrayView<FPetal> GetPetals() const { return Petals; }
		int32 CountFalling() const;
		int32 CountResting() const;
		/** 0..1: how much of the petal is drawn (fading in the air or at rest). */
		static float Visibility(const FPetal& Petal);

		void SetSeed(int32 Seed) { Random.Initialize(Seed); }

	private:
		struct FCrownState
		{
			double NextPetal = 0.0;
			double NextGust = 0.0;
			double NextShake = 0.0;
			int32 Remaining = 0;
			bool bSampling = false;
			bool bFlurry = false;
			FVector Crest = FVector::ZeroVector;
		};

		void Emit(double Now, const FCrown& Crown, FCrownState& State, FGroundQuery Ground);
		void Advance(float Dt, const FVector& Wind, FGroundQuery Ground);

		TArray<FPetal> Petals;
		TMap<uint64, FCrownState> CrownStates;
		FRandomStream Random{0x5EED};
	};
}
