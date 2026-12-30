#include "AcSpringPetals.h"

#include "Containers/Set.h"
#include "Math/UnrealMathUtility.h"

namespace AcSpringPetals
{
	/** A petal fades in over this long after it leaves its shoot. */
	static constexpr float FadeInSeconds = 0.3f;
	/** A petal with no verified ground fades over the last this-long of its fall. */
	static constexpr float FallFadeSeconds = 1.5f;
	/** How far from its shoot a petal leaves, cm. */
	static constexpr float ReleaseJitterCm = 15.0f;
	/** A petal bound for verified ground still goes if it has not landed by now (a crown far above its ground). */
	static constexpr float GroundedFallSeconds = 3.0f * MaxFallSeconds;
	/** The flutter's lateral reach, cm/s. */
	static constexpr float FlutterCmPerSecond = 28.0f;
	/** Within this height of its ground a falling petal checks the ground again where it is now, every tick. */
	static constexpr float LandingRecheckCm = 60.0f;
}

void AcSpringPetals::FSimulation::Tick(double Now, float Dt, TConstArrayView<FCrown> Crowns, const FVector& Wind,
	bool bEnabled, FGroundQuery Ground)
{
	if (!bEnabled)
	{
		Reset();
		return;
	}
	TSet<uint64> Live;
	Live.Reserve(Crowns.Num());
	for (const FCrown& Crown : Crowns)
	{
		if (Crown.Bloom > 0.0f && Crown.Shoots.Num() > 0)
		{
			Live.Add(Crown.Id);
		}
	}
	// A crown that stopped shedding (unloaded, hidden, out of range, faded) takes its petals and traces with it;
	// ground-scattered Autumn leaves and mound leaves stay alive until they settle and fade or the simulation disables.
	Petals.RemoveAllSwap([&Live](const FPetal& Petal)
	{
		return Petal.CrownId != GroundScatterCrownId && Petal.CrownId != MoundScatterCrownId &&
			!Live.Contains(Petal.CrownId);
	}, EAllowShrinking::No);
	for (auto It = CrownStates.CreateIterator(); It; ++It)
	{
		if (!Live.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
	for (const FCrown& Crown : Crowns)
	{
		if (!Live.Contains(Crown.Id))
		{
			continue;
		}
		if (FCrownState* State = CrownStates.Find(Crown.Id))
		{
			if (Now >= State->NextGust && !Crown.Crest.IsNearlyZero())
			{
				// Wait for the crest. A strong front crosses the ordinary threshold on its way up.
				State->Crest = FVector::ZeroVector;
				State->bSampling = true;
				State->bFlurry = false;
				State->NextGust = Now + (Crown.LeafTurn.IsSet() ? 8.0 : 12.0);
				State->NextPetal = Now + 0.42;
			}
			if (State->bSampling)
			{
				if (Crown.Crest.SizeSquared() > State->Crest.SizeSquared())
				{
					State->Crest = Crown.Crest;
				}
				State->bFlurry |= Crown.bStrongFront;
				if (Now < State->NextPetal)
				{
					continue;
				}
				State->bSampling = false;
				const int32 Count = Crown.LeafTurn.IsSet() ? (State->bFlurry ? Random.RandRange(8, 10) : Random.RandRange(5, 7))
					: State->bFlurry ? Random.RandRange(20, MaxFallingPerCrown) : Random.RandRange(6, 10);
				State->Remaining = FMath::RoundToInt(Count * Crown.Bloom);
			}
			if (Now >= State->NextPetal)
			{
				Emit(Now, Crown, *State, Ground);
			}
		}
		else
		{
			// Newly in view: wait a moment, so crowns coming into range do not all shed together.
			CrownStates.Add(Crown.Id).NextPetal = Now + Random.FRandRange(0.5f, MinQuietGapSeconds);
		}
	}
	Advance(Dt, Wind, Ground);
}

void AcSpringPetals::FSimulation::Emit(double Now, const FCrown& Crown, FCrownState& State, FGroundQuery Ground)
{
	const float Strength = FMath::Clamp(Crown.Bloom, 0.0f, 1.0f);
	const bool bLeaf = Crown.LeafTurn.IsSet();
	const bool bCarried = State.Remaining > 0;
	if (bCarried)
	{
		--State.Remaining;
	}
	State.NextPetal = Now + (State.Remaining > 0 ?
		(State.bFlurry || bLeaf ? Random.FRandRange(0.045f, 0.076f) : Random.FRandRange(0.10f, 0.21f)) :
		Random.FRandRange(MinQuietGapSeconds, MaxQuietGapSeconds) * (bLeaf ? 0.85f : 1.0f) / FMath::Max(Strength, 0.25f));
	int32 Falling = 0;
	int32 FallingHere = 0;
	for (const FPetal& Petal : Petals)
	{
		if (!Petal.bResting)
		{
			++Falling;
			FallingHere += Petal.CrownId == Crown.Id ? 1 : 0;
		}
	}
	if (FallingHere < (bLeaf ? MaxLeavesPerCrown : MaxFallingPerCrown) && Falling < (bLeaf ? MaxFallingLeaves : MaxFalling))
	{
		// Sample a few open sprays and take the one projecting farthest downwind.
		// Vary the contenders each time so one exposed twig never supplies the whole drift.
		int32 Selected = Random.RandHelper(Crown.Shoots.Num());
		if (bCarried)
		{
			for (int32 Trial = 1; Trial < 5; ++Trial)
			{
				const int32 Other = Random.RandHelper(Crown.Shoots.Num());
				if (FVector::DotProduct(Crown.Shoots[Other].Location - Crown.Shoots[Selected].Location, State.Crest) > 0.0)
				{
					Selected = Other;
				}
			}
		}
		const FShoot& Shoot = Crown.Shoots[Selected];
		FPetal& Petal = Petals.AddDefaulted_GetRef();
		Petal.CrownId = Crown.Id;
		Petal.LeafTurn = Crown.LeafTurn;
		Petal.Location = Shoot.Location;
		if (!bLeaf)
		{
			Petal.Location += FVector(Random.FRandRange(-1.0f, 1.0f), Random.FRandRange(-1.0f, 1.0f),
				Random.FRandRange(-1.0f, 1.0f)) * ReleaseJitterCm;
		}
		Petal.Velocity = FVector(0.0, 0.0, -0.5 * SinkCmPerSecond);
		if (bCarried)
		{
			Petal.Drift = State.Crest * (State.bFlurry ? Random.FRandRange(0.58f, 0.95f) : Random.FRandRange(0.40f, 0.69f));
			if (bLeaf)
			{
				Petal.Drift *= 0.77;
			}
			Petal.Velocity = Petal.Drift * 0.55 + FVector(0.0, 0.0, Random.FRandRange(18.0f, 62.0f));
		}
		Petal.Phase = Shoot.Phase * UE_TWO_PI + Random.FRandRange(0.0f, 1.0f);
		Petal.SpinRate = Random.FRandRange(2.0f, 5.0f) * (Random.RandHelper(2) == 0 ? -1.0f : 1.0f);
		if (bLeaf)
		{
			// Mostly across the gust. Each leaf keeps its own swing plane as the gust dies away.
			Petal.SwingHeading = bCarried ? static_cast<float>(FMath::Atan2(Petal.Drift.Y, Petal.Drift.X)) + UE_HALF_PI +
				Random.FRandRange(-1.05f, 1.05f) : Petal.Phase;
		}
		float GroundZ = 0.0f;
		Petal.bHasGround = Ground(Petal.Location, GroundZ) && GroundZ < Petal.Location.Z;
		Petal.GroundZ = GroundZ;
	}
}

int32 AcSpringPetals::FSimulation::ShakeCrown(double Now, const FCrown& Crown, int32 MaxBurst,
	const FVector& PushVelocity, FGroundQuery Ground)
{
	const float Strength = FMath::Clamp(Crown.Bloom, 0.0f, 1.0f);
	if (Strength <= 0.0f || Crown.Shoots.IsEmpty() || MaxBurst <= 0)
	{
		return 0;
	}
	FCrownState& State = CrownStates.FindOrAdd(Crown.Id);
	if (Now < State.NextShake)
	{
		return 0;
	}
	State.NextShake = Now + ShakeCooldownSeconds;
	const bool bLeaf = Crown.LeafTurn.IsSet();
	const int32 CapPerCrown = bLeaf ? MaxLeavesPerCrown : MaxFallingPerCrown;
	const int32 CapTotal = bLeaf ? MaxFallingLeaves : MaxFalling;
	int32 Falling = 0;
	int32 FallingHere = 0;
	for (const FPetal& Petal : Petals)
	{
		if (!Petal.bResting)
		{
			++Falling;
			FallingHere += Petal.CrownId == Crown.Id ? 1 : 0;
		}
	}
	const int32 Target = FMath::Max(1, FMath::RoundToInt(MaxBurst * Strength));
	const int32 Count = FMath::Min3(Target, CapPerCrown - FallingHere, CapTotal - Falling);
	if (Count <= 0)
	{
		return 0;
	}
	const bool bHasPush = !PushVelocity.IsNearlyZero();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		int32 Selected = Random.RandHelper(Crown.Shoots.Num());
		if (bHasPush)
		{
			for (int32 Trial = 1; Trial < 4; ++Trial)
			{
				const int32 Other = Random.RandHelper(Crown.Shoots.Num());
				if (FVector::DotProduct(Crown.Shoots[Other].Location - Crown.Shoots[Selected].Location, PushVelocity) > 0.0)
				{
					Selected = Other;
				}
			}
		}
		const FShoot& Shoot = Crown.Shoots[Selected];
		FPetal& Petal = Petals.AddDefaulted_GetRef();
		Petal.CrownId = Crown.Id;
		Petal.LeafTurn = Crown.LeafTurn;
		Petal.Location = Shoot.Location;
		if (!bLeaf)
		{
			Petal.Location += FVector(Random.FRandRange(-1.0f, 1.0f), Random.FRandRange(-1.0f, 1.0f),
				Random.FRandRange(-1.0f, 1.0f)) * ReleaseJitterCm;
		}
		const float Angle = Random.FRand() * UE_TWO_PI;
		const FVector Jitter(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
		Petal.Drift = (bHasPush ? PushVelocity * Random.FRandRange(0.45f, 0.80f) : FVector::ZeroVector) +
			Jitter * Random.FRandRange(35.0f, 95.0f);
		if (bLeaf)
		{
			Petal.Drift *= 0.80;
		}
		Petal.Velocity = Petal.Drift * 0.60 + FVector(0.0, 0.0, Random.FRandRange(24.0f, 82.0f));
		Petal.Phase = Shoot.Phase * UE_TWO_PI + Random.FRandRange(0.0f, 1.0f);
		Petal.SpinRate = Random.FRandRange(2.4f, 5.4f) * (Random.RandHelper(2) == 0 ? -1.0f : 1.0f);
		if (bLeaf)
		{
			Petal.SwingHeading = static_cast<float>(FMath::Atan2(Petal.Drift.Y, Petal.Drift.X)) + UE_HALF_PI +
				Random.FRandRange(-1.05f, 1.05f);
		}
		float GroundZ = 0.0f;
		Petal.bHasGround = Ground(Petal.Location, GroundZ) && GroundZ < Petal.Location.Z;
		Petal.GroundZ = GroundZ;
	}
	return Count;
}

int32 AcSpringPetals::FSimulation::ScatterGroundLeaves(const FVector& OriginUe, const FVector& Direction,
	float RadiusCm, int32 MaxBurst, bool bForceWind, float Turn, FGroundQuery Ground, bool bTrail)
{
	if (MaxBurst <= 0)
	{
		return 0;
	}
	int32 Falling = 0;
	int32 GroundFalling = 0;
	for (const FPetal& Petal : Petals)
	{
		if (!Petal.bResting)
		{
			++Falling;
			GroundFalling += Petal.CrownId == GroundScatterCrownId ? 1 : 0;
		}
	}
	const int32 Count = FMath::Min3(MaxBurst, MaxGroundScatterLeaves - GroundFalling, MaxFallingLeaves - Falling);
	if (Count <= 0)
	{
		return 0;
	}
	const FVector2D Flight = FVector2D(Direction.X, Direction.Y).GetSafeNormal();
	const FVector2D Right(-Flight.Y, Flight.X);
	const float ScatterRadius = FMath::Clamp(RadiusCm, 40.0f, 260.0f);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float Angle = (UE_TWO_PI * (Index + Random.FRand())) / Count;
		const FVector2D Radial(FMath::Cos(Angle), FMath::Sin(Angle));
		const float Distance = ScatterRadius * FMath::Sqrt(Random.FRandRange(0.08f, 0.78f));
		FVector2D Outward;
		if (bTrail && !Flight.IsNearlyZero())
		{
			// Along a flight path: blow out to the sides and slightly behind the bolt.
			const float SideSign = (Index & 1) == 0 ? 1.0f : -1.0f;
			Outward = (Right * (SideSign * Random.FRandRange(0.75f, 1.15f))
				- Flight * Random.FRandRange(0.20f, 0.60f) + Radial * 0.25f).GetSafeNormal();
		}
		else
		{
			Outward = (Radial + Flight * (bForceWind ? 0.65f : 0.35f)).GetSafeNormal();
		}
		const float Speed = bForceWind ? Random.FRandRange(180.0f, 360.0f) : Random.FRandRange(100.0f, 220.0f);
		const float Lift = bForceWind ? Random.FRandRange(220.0f, 360.0f) : Random.FRandRange(130.0f, 240.0f);

		FPetal& Leaf = Petals.AddDefaulted_GetRef();
		Leaf.CrownId = GroundScatterCrownId;
		Leaf.LeafTurn = FMath::Clamp(Turn + Random.FRandRange(-0.12f, 0.12f), 0.0f, 1.0f);
		Leaf.Location = OriginUe + FVector(Radial.X * Distance, Radial.Y * Distance, Random.FRandRange(8.0f, 22.0f));
		Leaf.Drift = FVector(Outward.X, Outward.Y, 0.0) * Speed;
		Leaf.Velocity = Leaf.Drift * 0.75 + FVector(0.0, 0.0, Lift);
		Leaf.Phase = Random.FRand() * UE_TWO_PI;
		Leaf.SpinRate = Random.FRandRange(2.8f, 5.8f) * (Random.RandHelper(2) == 0 ? -1.0f : 1.0f);
		Leaf.SwingHeading = static_cast<float>(FMath::Atan2(Outward.Y, Outward.X)) + UE_HALF_PI +
			Random.FRandRange(-1.05f, 1.05f);
		float GroundZ = 0.0f;
		const FVector Probe = Leaf.Location + FVector(0.0, 0.0, 80.0);
		Leaf.bHasGround = Ground(Probe, GroundZ) && GroundZ < Probe.Z;
		Leaf.GroundZ = GroundZ;
	}
	return Count;
}

int32 AcSpringPetals::FSimulation::ScatterGroundPetals(const FVector& OriginUe, const FVector& Direction,
	float RadiusCm, int32 MaxBurst, bool bStrong, bool bTrail, FGroundQuery Ground)
{
	if (MaxBurst <= 0)
	{
		return 0;
	}
	int32 Falling = 0;
	int32 GroundFalling = 0;
	for (const FPetal& Petal : Petals)
	{
		if (!Petal.bResting)
		{
			++Falling;
			GroundFalling += Petal.CrownId == GroundScatterCrownId ? 1 : 0;
		}
	}
	const int32 Count = FMath::Min3(MaxBurst, MaxGroundScatterPetals - GroundFalling, MaxFalling - Falling);
	if (Count <= 0)
	{
		return 0;
	}
	const FVector2D Flight = FVector2D(Direction.X, Direction.Y).GetSafeNormal();
	const FVector2D Right(-Flight.Y, Flight.X);
	const float ScatterRadius = FMath::Clamp(RadiusCm, 40.0f, 260.0f);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float Angle = (UE_TWO_PI * (Index + Random.FRand())) / Count;
		const FVector2D Radial(FMath::Cos(Angle), FMath::Sin(Angle));
		const float Distance = ScatterRadius * FMath::Sqrt(Random.FRandRange(0.10f, 0.85f));
		FVector2D Outward;
		if (bTrail && !Flight.IsNearlyZero())
		{
			const float SideSign = (Index & 1) == 0 ? 1.0f : -1.0f;
			Outward = (Right * (SideSign * Random.FRandRange(0.75f, 1.15f))
				- Flight * Random.FRandRange(0.15f, 0.55f) + Radial * 0.25f).GetSafeNormal();
		}
		else
		{
			Outward = (Radial + Flight * (bStrong ? 0.55f : 0.30f)).GetSafeNormal();
		}
		const float Speed = bStrong ? Random.FRandRange(150.0f, 300.0f) : Random.FRandRange(85.0f, 190.0f);
		const float Lift = bStrong ? Random.FRandRange(170.0f, 290.0f) : Random.FRandRange(110.0f, 210.0f);

		FPetal& Petal = Petals.AddDefaulted_GetRef();
		Petal.CrownId = GroundScatterCrownId;
		// Mix golden buttercup and white stitchwort petals from the meadow islands.
		Petal.PetalKind = Random.FRand() < 0.62f ? 1u : 2u;
		Petal.Location = OriginUe + FVector(Radial.X * Distance, Radial.Y * Distance, Random.FRandRange(12.0f, 36.0f));
		Petal.Drift = FVector(Outward.X, Outward.Y, 0.0) * Speed;
		Petal.Velocity = Petal.Drift * 0.72 + FVector(0.0, 0.0, Lift);
		Petal.Phase = Random.FRand() * UE_TWO_PI;
		Petal.SpinRate = Random.FRandRange(2.8f, 5.8f) * (Random.RandHelper(2) == 0 ? -1.0f : 1.0f);
		float GroundZ = 0.0f;
		const FVector Probe = Petal.Location + FVector(0.0, 0.0, 80.0);
		Petal.bHasGround = Ground(Probe, GroundZ) && GroundZ < Probe.Z;
		Petal.GroundZ = GroundZ;
	}
	return Count;
}

int32 AcSpringPetals::FSimulation::ScatterMoundLeaves(const FVector& OriginUe, const FVector& VelocityCmPerSec,
	float BodyRadiusCm, int32 MaxBurst, float WinterCover, float GroundZ, int32 MaxActiveCap,
	uint8 BaseLeafKind, float MinReleaseZCm, float MaxReleaseZCm)
{
	if (MaxBurst <= 0)
	{
		return 0;
	}
	int32 MoundActive = 0;
	for (const FPetal& Petal : Petals)
	{
		if (Petal.MoundWinterCover.IsSet())
		{
			++MoundActive;
		}
	}
	const int32 Cap = FMath::Clamp(MaxActiveCap, 1, MaxMoundLooseLeaves);
	const int32 Count = FMath::Min(MaxBurst, Cap - MoundActive);
	if (Count <= 0)
	{
		return 0;
	}
	const FVector2D Vel2D(VelocityCmPerSec.X, VelocityCmPerSec.Y);
	const float Speed = static_cast<float>(Vel2D.Size());
	const float Speed01 = FMath::Clamp((Speed - 40.0f) / 500.0f, 0.0f, 1.0f);
	const FVector2D Forward = Speed > 1.0f ? Vel2D / Speed : FVector2D(1.0, 0.0);
	const FVector2D Right(-Forward.Y, Forward.X);
	const float Radius = FMath::Clamp(BodyRadiusCm, 22.0f, 95.0f);
	const float ClampedCover = FMath::Clamp(WinterCover, 0.0f, 1.0f);
	const float LowZ = FMath::Max(12.0f, FMath::Min(MinReleaseZCm, MaxReleaseZCm));
	const float HighZ = FMath::Max(LowZ, MaxReleaseZCm);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float SideSign = ((Index & 1) == 0 ? 1.0f : -1.0f);
		const float Angle = Random.FRandRange(0.0f, UE_TWO_PI);
		const FVector2D Radial(FMath::Cos(Angle), FMath::Sin(Angle));
		// Release along the parted flank and leading shoulder of the mound, waist to chest high.
		const FVector2D SpawnDir = (Right * (SideSign * Random.FRandRange(0.55f, 1.0f)) +
			Forward * Random.FRandRange(-0.25f, 0.70f) + Radial * 0.35f).GetSafeNormal();
		const float SpawnDist = Radius * Random.FRandRange(0.55f, 1.35f);
		const FVector2D Outward = (SpawnDir + Forward * (0.25f * Speed01)).GetSafeNormal();
		const float HorizSpeed = FMath::Lerp(60.0f, 145.0f, Speed01) * Random.FRandRange(0.75f, 1.25f);
		const float Lift = FMath::Lerp(115.0f, 185.0f, Speed01) * Random.FRandRange(0.82f, 1.18f);

		FPetal& Leaf = Petals.AddDefaulted_GetRef();
		Leaf.CrownId = MoundScatterCrownId;
		Leaf.MoundWinterCover = ClampedCover;
		Leaf.Location = OriginUe + FVector(SpawnDir.X * SpawnDist, SpawnDir.Y * SpawnDist,
			Random.FRandRange(LowZ, HighZ));
		Leaf.Drift = FVector(Outward.X, Outward.Y, 0.0) * HorizSpeed;
		Leaf.Velocity = Leaf.Drift * 0.85 + FVector(0.0, 0.0, Lift);
		Leaf.Phase = Random.FRand() * UE_TWO_PI;
		Leaf.SpinRate = Random.FRandRange(2.4f, 5.2f) * (Random.RandHelper(2) == 0 ? -1.0f : 1.0f);
		Leaf.SwingHeading = static_cast<float>(FMath::Atan2(Outward.Y, Outward.X)) + UE_HALF_PI +
			Random.FRandRange(-1.05f, 1.05f);
		// Use the mover's known footing height directly instead of a synchronous physics line trace per leaf.
		Leaf.bHasGround = true;
		Leaf.GroundZ = GroundZ + Random.FRandRange(10.0f, 34.0f);
		if (BaseLeafKind != 0)
		{
			// Flowering mounds knock loose a mix of small leaves (BaseLeafKind) and petals (BaseLeafKind + 1).
			Leaf.MoundLeafKind = Random.FRand() < 0.45f ? static_cast<uint8>(BaseLeafKind + 1) : BaseLeafKind;
		}
	}
	return Count;
}

void AcSpringPetals::FSimulation::Advance(float Dt, const FVector& Wind, FGroundQuery Ground)
{
	const float Catch = 1.0f - FMath::Exp(-3.0f * Dt);
	for (int32 Index = Petals.Num() - 1; Index >= 0; --Index)
	{
		FPetal& Petal = Petals[Index];
		Petal.Age += Dt;
		const bool bMoundLeaf = Petal.MoundWinterCover.IsSet();
		const bool bLeaf = Petal.LeafTurn.IsSet() || bMoundLeaf;
		if (Petal.bResting)
		{
			if (Petal.Age >= (bLeaf ? FadeSeconds : RestSeconds))
			{
				Petals.RemoveAtSwap(Index, EAllowShrinking::No);
			}
			continue;
		}
		// A petal sinks unevenly and slips sideways as it turns, carried by a share of the wind.
		const float Flutter = Petal.Phase + Petal.Age;
		const float Lift = Petal.Drift.IsNearlyZero() ? 0.0f : 1.0f - FMath::SmoothStep(0.5f, 5.0f, Petal.Age);
		const float Sink = bMoundLeaf ? 115.0f : (bLeaf ? 142.0f : SinkCmPerSecond);
		const FVector Target = Wind * WindShare + Petal.Drift * Lift +
			FVector(FMath::Cos(Flutter * 2.3f), FMath::Sin(Flutter * 1.9f), 0.0f) * FlutterCmPerSecond +
			FVector(0.0, 0.0, -Sink * (1.0f - 0.67f * Lift + 0.45f * FMath::Sin(Flutter * 3.1f)));
		Petal.Velocity += (Target - Petal.Velocity) * Catch;
		Petal.Location += Petal.Velocity * Dt;
		if (bLeaf)
		{
			// Add the change in the pendulum arc before checking the landing. Each pass dips
			// through the middle and briefly lifts at the turn, independent of frame rate.
			const float Before = Petal.Swing(Petal.Age - Dt);
			const float After = Petal.Swing(Petal.Age);
			const FVector Across(FMath::Cos(Petal.SwingHeading), FMath::Sin(Petal.SwingHeading), 0.0);
			Petal.Location += Across * (39.0f * (After - Before));
			Petal.Location.Z += 11.0f * (After * After - Before * Before);
		}
		Petal.SpinRadians += Petal.SpinRate * Dt;
		if (Petal.bHasGround && Petal.Velocity.Z <= 0.0 && Petal.Location.Z <= Petal.GroundZ + LandingRecheckCm)
		{
			// The wind has carried it since its release: verify the ground where it is about to land, from just above
			// it, so it settles only on ground checked at this spot. Ground it loses fades it out in the air.
			const FVector From = Petal.Location + FVector(0.0, 0.0, LandingRecheckCm);
			float GroundZ = 0.0f;
			Petal.bHasGround = Ground(From, GroundZ) && GroundZ < From.Z;
			if (Petal.bHasGround)
			{
				Petal.GroundZ = GroundZ;
			}
			else
			{
				Petal.Age = FMath::Max(Petal.Age, MaxFallSeconds - FallFadeSeconds);
			}
		}
		if (Petal.bHasGround && Petal.Velocity.Z <= 0.0 && Petal.Location.Z <= Petal.GroundZ)
		{
			int32 Resting = 0;
			int32 RestingHere = 0;
			for (const FPetal& Other : Petals)
			{
				if (Other.bResting)
				{
					++Resting;
					RestingHere += Other.CrownId == Petal.CrownId ? 1 : 0;
				}
			}
			if (Resting >= (bLeaf ? MaxRestingLeaves : MaxResting) || RestingHere >= MaxRestingPerCrown)
			{
				Petals.RemoveAtSwap(Index, EAllowShrinking::No);
				continue;
			}
			Petal.Location.Z = Petal.GroundZ;
			Petal.Velocity = FVector::ZeroVector;
			Petal.Age = 0.0f;
			Petal.bResting = true;
		}
		else if (Petal.Age >= (Petal.bHasGround ? GroundedFallSeconds : MaxFallSeconds))
		{
			Petals.RemoveAtSwap(Index, EAllowShrinking::No);
		}
	}
}

void AcSpringPetals::FSimulation::Shift(const FVector& Offset)
{
	for (FPetal& Petal : Petals)
	{
		Petal.Location += Offset;
		Petal.GroundZ += static_cast<float>(Offset.Z);
	}
}

void AcSpringPetals::FSimulation::Reset()
{
	Petals.Reset();
	CrownStates.Reset();
}

int32 AcSpringPetals::FSimulation::CountFalling() const
{
	int32 Count = 0;
	for (const FPetal& Petal : Petals)
	{
		Count += Petal.bResting ? 0 : 1;
	}
	return Count;
}

int32 AcSpringPetals::FSimulation::CountResting() const
{
	return Petals.Num() - CountFalling();
}

float AcSpringPetals::FSimulation::Visibility(const FPetal& Petal)
{
	if (Petal.bResting)
	{
		const float Lifetime = Petal.LeafTurn.IsSet() ? FadeSeconds : RestSeconds;
		return FMath::Clamp((Lifetime - Petal.Age) / FadeSeconds, 0.0f, 1.0f);
	}
	const float In = FMath::Clamp(Petal.Age / (Petal.LeafTurn.IsSet() ? 0.14f : FadeInSeconds), 0.0f, 1.0f);
	return Petal.bHasGround ? In : In * FMath::Clamp((MaxFallSeconds - Petal.Age) / FallFadeSeconds, 0.0f, 1.0f);
}
