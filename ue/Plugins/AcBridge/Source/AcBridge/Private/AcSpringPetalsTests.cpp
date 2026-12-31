#include "AcSpringPetals.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSeasonDomain.h"
#include "AcSpringPetalDomain.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "ProceduralMeshComponent.h"
#include "Containers/Map.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformTime.h"
#include "Util/AcSeasonVegetation.h"

static TArray<AcSpringPetals::FCrown> MakePetalCrowns(int32 Count, float Bloom)
{
	TArray<AcSpringPetals::FCrown> Crowns;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		AcSpringPetals::FCrown& Crown = Crowns.AddDefaulted_GetRef();
		Crown.Id = 100 + Index;
		Crown.Bloom = Bloom;
		for (int32 Shoot = 0; Shoot < 8; ++Shoot)
		{
			Crown.Shoots.Add({FVector(Index * 1000.0, Shoot * 40.0, 600.0), Shoot / 8.0f});
		}
	}
	return Crowns;
}

static bool PetalGroundAtZero(const FVector&, float& OutGroundZ)
{
	OutGroundZ = 0.0f;
	return true;
}

static bool PetalNoGround(const FVector&, float&)
{
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAutumnLeafFallTest, "Mattekar.Seasons.Autumn.LeafFall",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAutumnLeafFallTest::RunTest(const FString&)
{
	using namespace AcSpringPetals;
	FSimulation Simulation;
	TArray<FCrown> Crowns = MakePetalCrowns(MaxCrowns, 1.0f);
	for (FCrown& Crown : Crowns)
	{
		Crown.LeafTurn = 0.7f;
		Crown.Crest = FVector(310.0, 0.0, 0.0);
		Crown.bStrongFront = true;
	}
	constexpr float Dt = 1.0f / 30.0f;
	int32 PeakFalling = 0;
	int32 PeakResting = 0;
	bool bCarried = false;
	bool bShedPastLimit = false;
	for (int32 Tick = 0; Tick < 450; ++Tick)
	{
		Simulation.Tick(Tick * Dt, Dt, Crowns, FVector(60, 0, 0), true, PetalGroundAtZero);
		PeakFalling = FMath::Max(PeakFalling, Simulation.CountFalling());
		PeakResting = FMath::Max(PeakResting, Simulation.CountResting());
		for (const FPetal& Leaf : Simulation.GetPetals())
		{
			bCarried |= Leaf.Drift.X > 0 && Leaf.LeafTurn.Get(0.0f) == 0.7f;
			bShedPastLimit |= Leaf.bResting && Leaf.Age >= FadeSeconds;
		}
	}
	TestTrue(TEXT("Gust carries the crown's pigment"), bCarried);
	TestTrue(TEXT("Airborne leaves fit their part of the mesh"), PeakFalling > 0 && PeakFalling <= MaxFallingLeaves);
	TestTrue(TEXT("Landed leaves fade within their smaller budget"),
		PeakResting > 0 && PeakResting <= MaxRestingLeaves && !bShedPastLimit);
	Simulation.Tick(15.0, Dt, {}, FVector::ZeroVector, true, PetalGroundAtZero);
	TestTrue(TEXT("Leaving the stand clears the batch"), Simulation.GetPetals().IsEmpty());

	// Watch one crown's first release. The air only moves downwind (+X).
	// A swinging leaf should travel briskly both ways across it before it lands.
	Crowns.SetNum(1);
	int32 Burst = 0;
	bool bLeft = false;
	bool bRight = false;
	for (int32 Tick = 0; Tick < 90; ++Tick)
	{
		const TConstArrayView<FPetal> Previous = Simulation.GetPetals();
		const double LastY = Previous.IsEmpty() ? 0.0 : Previous[0].Location.Y;
		const bool bTracking = !Previous.IsEmpty();
		Simulation.Tick(Tick * Dt, Dt, Crowns, FVector(60, 0, 0), true, PetalGroundAtZero);
		Burst = FMath::Max(Burst, Simulation.CountFalling());
		const TConstArrayView<FPetal> Current = Simulation.GetPetals();
		if (bTracking && !Current.IsEmpty())
		{
			const double Speed = (Current[0].Location.Y - LastY) / Dt;
			bLeft |= Speed < -45.0;
			bRight |= Speed > 45.0;
		}
	}
	TestTrue(TEXT("An isolated strong gust releases a cluster"), Burst >= 6 && Burst <= MaxLeavesPerCrown);
	TestTrue(TEXT("The first leaf swings back and forth across the gust"), bLeft && bRight);

	// Spell-impact crown shake: obeys cooldown and per-crown/global caps.
	FSimulation Shaken;
	TArray<FCrown> SpringCrowns = MakePetalCrowns(2, 1.0f);
	const int32 FirstShake = Shaken.ShakeCrown(1.0, SpringCrowns[0], 6, FVector(260.0, 0.0, 0.0), PetalGroundAtZero);
	TestEqual(TEXT("spell impact shakes petals from a blooming crown"), FirstShake, 6);
	TestEqual(TEXT("per-crown cooldown blocks rapid repeat shakes"),
		Shaken.ShakeCrown(1.1, SpringCrowns[0], 6, FVector(260.0, 0.0, 0.0), PetalGroundAtZero), 0);
	TestTrue(TEXT("crown shakes again after cooldown"),
		Shaken.ShakeCrown(1.0 + ShakeCooldownSeconds + 0.05, SpringCrowns[0], 6, FVector(260.0, 0.0, 0.0),
			PetalGroundAtZero) > 0);

	// Spell-impact Autumn ground litter scatter: rises first, settles later, stays within hard caps in a crowd.
	FSimulation Scattered;
	const int32 Launch = Scattered.ScatterGroundLeaves(FVector(0.0, 0.0, 0.0), FVector(1.0, 0.0, 0.0), 160.0f, 12,
		true, 0.72f, PetalGroundAtZero);
	TestEqual(TEXT("force strike kicks up ground leaves"), Launch, 12);
	Scattered.Tick(0.0, Dt, {}, FVector::ZeroVector, true, PetalGroundAtZero);
	TestEqual(TEXT("upward-launched ground leaves stay airborne right after launch"), Scattered.CountFalling(), 12);
	TestEqual(TEXT("and do not clamp to the ground while rising"), Scattered.CountResting(), 0);
	int32 PeakCrowdFalling = 0;
	int32 PeakCrowdResting = 0;
	for (int32 Tick = 1; Tick <= 240; ++Tick)
	{
		if (Tick <= 40)
		{
			Scattered.ScatterGroundLeaves(FVector(Tick * 10.0, 0.0, 0.0), FVector(1.0, 0.0, 0.0), 180.0f, 14,
				true, 0.65f, PetalGroundAtZero);
		}
		Scattered.Tick(Tick * Dt, Dt, {}, FVector(40.0, 0.0, 0.0), true, PetalGroundAtZero);
		PeakCrowdFalling = FMath::Max(PeakCrowdFalling, Scattered.CountFalling());
		PeakCrowdResting = FMath::Max(PeakCrowdResting, Scattered.CountResting());
	}
	TestTrue(TEXT("crowded ground-scatter bursts respect MaxGroundScatterLeaves"),
		PeakCrowdFalling > 0 && PeakCrowdFalling <= MaxGroundScatterLeaves && PeakCrowdFalling <= MaxFallingLeaves);
	TestTrue(TEXT("scattered leaves eventually land within MaxRestingLeaves"),
		PeakCrowdResting > 0 && PeakCrowdResting <= MaxRestingLeaves);
	Scattered.Tick(20.0, Dt, {}, FVector::ZeroVector, false, PetalGroundAtZero);
	TestTrue(TEXT("disabling clears ground-scattered leaves too"), Scattered.GetPetals().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringPetalBudgetTest, "Mattekar.Seasons.SpringPetals.Budgets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringPetalBudgetTest::RunTest(const FString&)
{
	using namespace AcSpringPetals;
	FSimulation Simulation;
	// Far more crowns than ever reach the simulation, all in full bloom, for two minutes.
	TArray<FCrown> Crowns = MakePetalCrowns(30, 1.0f);
	for (FCrown& Crown : Crowns)
	{
		Crown.Crest = FVector(460.0, 0.0, 0.0);
		Crown.bStrongFront = true;
	}
	double SimulationSeconds = 0.0;
	int32 PeakFalling = 0;
	int32 PeakResting = 0;
	int32 WorstFallingHere = 0;
	int32 WorstRestingHere = 0;
	constexpr float Dt = 1.0f / 30.0f;
	for (int32 Tick = 0; Tick < 3600; ++Tick)
	{
		const double Start = FPlatformTime::Seconds();
		Simulation.Tick(Tick * Dt, Dt, Crowns, FVector(120.0, 0.0, 0.0), true, PetalGroundAtZero);
		SimulationSeconds += FPlatformTime::Seconds() - Start;
		PeakFalling = FMath::Max(PeakFalling, Simulation.CountFalling());
		PeakResting = FMath::Max(PeakResting, Simulation.CountResting());
		TMap<uint64, int32> Falling;
		TMap<uint64, int32> Resting;
		for (const FPetal& Petal : Simulation.GetPetals())
		{
			++(Petal.bResting ? Resting : Falling).FindOrAdd(Petal.CrownId);
		}
		for (const TPair<uint64, int32>& Pair : Falling)
		{
			WorstFallingHere = FMath::Max(WorstFallingHere, Pair.Value);
		}
		for (const TPair<uint64, int32>& Pair : Resting)
		{
			WorstRestingHere = FMath::Max(WorstRestingHere, Pair.Value);
		}
	}
	AddInfo(FString::Printf(TEXT("30 crowns, peak %d falling and %d resting, simulation only %.4f ms/tick"),
		PeakFalling, PeakResting, SimulationSeconds * 1000.0 / 3600.0));
	TestTrue(TEXT("petals fell"), PeakFalling > 0);
	TestTrue(TEXT("petals came to rest on verified ground"), PeakResting > 0);
	TestTrue(FString::Printf(TEXT("in the air at once: %d <= %d"), PeakFalling, MaxFalling), PeakFalling <= MaxFalling);
	TestTrue(FString::Printf(TEXT("at rest at once: %d <= %d"), PeakResting, MaxResting), PeakResting <= MaxResting);
	TestTrue(TEXT("one crown's petals in the air stay within its cap"), WorstFallingHere <= MaxFallingPerCrown);
	TestTrue(TEXT("one crown's trace stays within its cap"), WorstRestingHere <= MaxRestingPerCrown);

	// A thin bloom sheds far less than a full one over the same time.
	FSimulation Thin;
	const TArray<FCrown> One = MakePetalCrowns(1, 0.1f);
	const TArray<FCrown> Full = MakePetalCrowns(1, 1.0f);
	FSimulation Rich;
	int32 ThinSeen = 0;
	int32 RichSeen = 0;
	for (int32 Tick = 0; Tick < 3600; ++Tick)
	{
		Thin.Tick(Tick * Dt, Dt, One, FVector::ZeroVector, true, PetalNoGround);
		Rich.Tick(Tick * Dt, Dt, Full, FVector::ZeroVector, true, PetalNoGround);
		ThinSeen += Thin.CountFalling();
		RichSeen += Rich.CountFalling();
	}
	TestTrue(FString::Printf(TEXT("thin bloom sheds less (%d vs %d petal-ticks)"), ThinSeen, RichSeen), ThinSeen < RichSeen);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringPetalLifetimeTest, "Mattekar.Seasons.SpringPetals.Lifetimes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringPetalLifetimeTest::RunTest(const FString&)
{
	using namespace AcSpringPetals;
	constexpr float Dt = 1.0f / 30.0f;
	const TArray<FCrown> Crowns = MakePetalCrowns(2, 1.0f);
	FSimulation Simulation;
	int32 Tick = 0;
	auto RunUntilResting = [&](TConstArrayView<FCrown> Shedding)
	{
		for (const int32 End = Tick + 3600; Tick < End && Simulation.CountResting() == 0; ++Tick)
		{
			Simulation.Tick(Tick * Dt, Dt, Shedding, FVector::ZeroVector, true, PetalGroundAtZero);
		}
	};
	RunUntilResting(Crowns);
	TestTrue(TEXT("a petal rests"), Simulation.CountResting() > 0);
	for (const FPetal& Petal : Simulation.GetPetals())
	{
		if (Petal.bResting)
		{
			TestEqual(TEXT("a resting petal lies on the verified ground"), Petal.Location.Z, 0.0);
		}
	}

	// A crown that unloads or hides takes its petals and its trace with it at once; the other keeps its own.
	const uint64 Gone = Crowns[0].Id;
	TArray<FCrown> Remaining = {Crowns[1]};
	Simulation.Tick(Tick * Dt, Dt, Remaining, FVector::ZeroVector, true, PetalGroundAtZero);
	++Tick;
	bool bLeftBehind = false;
	for (const FPetal& Petal : Simulation.GetPetals())
	{
		bLeftBehind |= Petal.CrownId == Gone;
	}
	TestFalse(TEXT("nothing left behind by an unloaded crown"), bLeftBehind);

	// A crown whose bloom fades to zero is gone too.
	RunUntilResting(Remaining);
	Remaining[0].Bloom = 0.0f;
	Simulation.Tick(Tick * Dt, Dt, Remaining, FVector::ZeroVector, true, PetalGroundAtZero);
	++Tick;
	TestEqual(TEXT("zero bloom leaves nothing"), Simulation.GetPetals().Num(), 0);

	// Disabled (zero weight, indoors, Original View, reduced motion) clears every petal at once.
	RunUntilResting(Crowns);
	TestTrue(TEXT("petals again before the toggle"), Simulation.GetPetals().Num() > 0);
	Simulation.Tick(Tick * Dt, Dt, Crowns, FVector::ZeroVector, false, PetalGroundAtZero);
	TestEqual(TEXT("a toggle off leaves nothing"), Simulation.GetPetals().Num(), 0);

	// A trace fades and goes on its own.
	FSimulation Fading;
	const TArray<FCrown> One = MakePetalCrowns(1, 1.0f);
	int32 Step = 0;
	for (; Step < 3600 && Fading.CountResting() == 0; ++Step)
	{
		Fading.Tick(Step * Dt, Dt, One, FVector::ZeroVector, true, PetalGroundAtZero);
	}
	TestTrue(TEXT("a petal rests to fade"), Fading.CountResting() > 0);
	float LastVisibility = 1.0f;
	bool bFaded = false;
	for (int32 Hold = 0; Hold < static_cast<int32>((RestSeconds + 1.0f) / Dt); ++Hold, ++Step)
	{
		Fading.Tick(Step * Dt, Dt, One, FVector::ZeroVector, true, PetalGroundAtZero);
		for (const FPetal& Petal : Fading.GetPetals())
		{
			if (Petal.bResting && Petal.Age > RestSeconds - FadeSeconds)
			{
				LastVisibility = FMath::Min(LastVisibility, FSimulation::Visibility(Petal));
				bFaded = true;
			}
		}
	}
	TestTrue(TEXT("a resting petal fades before it goes"), bFaded && LastVisibility < 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringPetalGroundTest, "Mattekar.Seasons.SpringPetals.VerifiedGroundOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringPetalGroundTest::RunTest(const FString&)
{
	using namespace AcSpringPetals;
	constexpr float Dt = 1.0f / 30.0f;
	const TArray<FCrown> Crowns = MakePetalCrowns(3, 1.0f);
	FSimulation Simulation;
	int32 PeakFalling = 0;
	for (int32 Tick = 0; Tick < 1800; ++Tick)
	{
		Simulation.Tick(Tick * Dt, Dt, Crowns, FVector::ZeroVector, true, PetalNoGround);
		PeakFalling = FMath::Max(PeakFalling, Simulation.CountFalling());
		if (Simulation.CountResting() > 0)
		{
			AddError(TEXT("a petal rested where the ground was not verified"));
			break;
		}
		for (const FPetal& Petal : Simulation.GetPetals())
		{
			if (Petal.Age > MaxFallSeconds)
			{
				AddError(TEXT("a petal with no ground outlived its fall"));
				return false;
			}
		}
	}
	TestTrue(TEXT("petals still fell and faded"), PeakFalling > 0);

	// A world-origin rebase moves every cached petal with it.
	FSimulation Moved;
	for (int32 Tick = 0; Tick < 600 && Moved.GetPetals().Num() == 0; ++Tick)
	{
		Moved.Tick(Tick * Dt, Dt, Crowns, FVector::ZeroVector, true, PetalGroundAtZero);
	}
	if (TestTrue(TEXT("a petal to rebase"), Moved.GetPetals().Num() > 0))
	{
		const FVector Before = Moved.GetPetals()[0].Location;
		Moved.Shift(FVector(-1000.0, 500.0, 0.0));
		TestEqual(TEXT("rebased with the origin"), Moved.GetPetals()[0].Location, Before + FVector(-1000.0, 500.0, 0.0));
	}
	return true;
}

// The terrain steps up from 0 to 100 cm at x = 0; past x = 200 nothing is verified.
static bool PetalSteppedGround(const FVector& From, float& OutGroundZ)
{
	if (From.X > 200.0)
	{
		return false;
	}
	OutGroundZ = From.X > 0.0 ? 100.0f : 0.0f;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringGustTest, "Mattekar.Seasons.SpringPetals.Gust",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringGustTest::RunTest(const FString&)
{
	using namespace AcSpringPetals;
	TArray<FCrown> Crowns = MakePetalCrowns(1, 1.0f);
	Crowns[0].Crest = FVector(0.0, 400.0, 0.0);
	int32 Released = 0;
	int32 Outer = 0;
	for (int32 Seed = 1; Seed <= 24; ++Seed)
	{
		FSimulation Simulation;
		Simulation.SetSeed(Seed);
		const bool bStrong = Seed % 2 == 0;
		int32 Previous = 0;
		constexpr float Dt = 1.0f / 30.0f;
		for (int32 Tick = 0; Tick < 90; ++Tick)
		{
			Crowns[0].bStrongFront = bStrong && Tick >= 5 && Tick <= 10;
			Simulation.Tick(Tick * Dt, Dt, Crowns, FVector::ZeroVector, true, PetalNoGround);
			const int32 Count = Simulation.CountFalling();
			if (Count > Previous)
			{
				TestEqual(TEXT("one release per beat"), Count, Previous + 1);
				const FPetal& Petal = Simulation.GetPetals().Last();
				TestTrue(TEXT("gust carries downwind"), Petal.Velocity.Y > 0.0);
				Outer += Petal.Location.Y > 140.0 ? 1 : 0;
				++Released;
			}
			Previous = Count;
		}
		TestTrue(TEXT("one staggered drift in a sustained gust"),
			bStrong ? Previous >= 20 && Previous <= MaxFallingPerCrown : Previous >= 6 && Previous <= 10);
	}
	TestTrue(TEXT("most start on the downwind half"), Outer > Released * 0.8f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringPetalLandingTest, "Mattekar.Seasons.SpringPetals.Landing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringPetalLandingTest::RunTest(const FString&)
{
	using namespace AcSpringPetals;
	// Released over the low ground, the wind carries petals onto the step and past it: each settles on the ground
	// checked where it lands, never at the height sampled at its release, and none rests past the verified ground.
	TArray<FCrown> Crowns = MakePetalCrowns(1, 1.0f);
	for (FShoot& Shoot : Crowns[0].Shoots)
	{
		Shoot.Location = FVector(-40.0, Shoot.Location.Y, 300.0);
	}
	constexpr float Dt = 1.0f / 30.0f;
	FSimulation Simulation;
	int32 Settled = 0;
	int32 SettledOnStep = 0;
	for (int32 Tick = 0; Tick < 1800; ++Tick)
	{
		Simulation.Tick(Tick * Dt, Dt, Crowns, FVector(110.0, 0.0, 0.0), true, PetalSteppedGround);
		for (const FPetal& Petal : Simulation.GetPetals())
		{
			if (!Petal.bResting || Petal.Age > Dt * 1.5f)
			{
				continue;
			}
			++Settled;
			SettledOnStep += Petal.Location.X > 0.0 ? 1 : 0;
			float Expected = 0.0f;
			if (!PetalSteppedGround(Petal.Location, Expected))
			{
				AddError(FString::Printf(TEXT("a petal rested on unverified ground at x=%.0f"), Petal.Location.X));
			}
			else if (!FMath::IsNearlyEqual(Petal.Location.Z, static_cast<double>(Expected), 0.01))
			{
				AddError(FString::Printf(TEXT("a petal at x=%.0f rests at z=%.1f, not its ground %.0f"), Petal.Location.X,
					Petal.Location.Z, Expected));
			}
		}
	}
	TestTrue(FString::Printf(TEXT("drifting petals settle on the step (%d of %d)"), SettledOnStep, Settled),
		SettledOnStep > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringPetalShootsTest, "Mattekar.Seasons.SpringPetals.Shoots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringPetalShootsTest::RunTest(const FString&)
{
	// Authored shoots: the crown's Shoot_NN sockets and their phases; other sockets are not shoots.
	UStaticMesh* Crown = NewObject<UStaticMesh>();
	auto AddSocket = [Crown](const TCHAR* Name, const FVector& Location, const TCHAR* Tag)
	{
		UStaticMeshSocket* Socket = NewObject<UStaticMeshSocket>(Crown);
		Socket->SocketName = Name;
		Socket->RelativeLocation = Location;
		Socket->Tag = Tag;
		Crown->Sockets.Add(Socket);
	};
	AddSocket(TEXT("Shoot_00"), FVector(10.0, 20.0, 400.0), TEXT("phase=0.25;weight=0.8;opening=0.625"));
	AddSocket(TEXT("Shoot_01"), FVector(-30.0, 5.0, 450.0), TEXT(""));
	AddSocket(TEXT("Pivot_00"), FVector(0.0, 0.0, 300.0), TEXT(""));
	const TArray<AcSpringPetals::FShoot> Authored = UAcSpringPetalDomain::ReadLocalShoots(*Crown);
	if (TestEqual(TEXT("two shoots from the sockets"), Authored.Num(), 2))
	{
		TestEqual(TEXT("a shoot sits at its socket"), Authored[0].Location, FVector(10.0, 20.0, 400.0));
		TestEqual(TEXT("a shoot's phase from its tag"), Authored[0].Phase, 0.25f);
		TestEqual(TEXT("a shoot's opening from its tag"), Authored[0].Opening, 0.625f);
		TestEqual(TEXT("no tag, phase 0"), Authored[1].Phase, 0.0f);
	}

	// No sockets: points through the upper part of the bounds.
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (!TestNotNull(TEXT("the engine sphere"), Sphere))
	{
		return false;
	}
	const FBox Bounds = Sphere->GetBoundingBox();
	const TArray<AcSpringPetals::FShoot> Spread = UAcSpringPetalDomain::ReadLocalShoots(*Sphere);
	TestEqual(TEXT("a spread of fallback shoots"), Spread.Num(), 16);
	for (const AcSpringPetals::FShoot& Shoot : Spread)
	{
		if (!Bounds.IsInside(Shoot.Location) || Shoot.Location.Z < Bounds.GetCenter().Z)
		{
			AddError(FString::Printf(TEXT("fallback shoot %s outside the crown"), *Shoot.Location.ToString()));
			break;
		}
	}
	TestEqual(TEXT("the same mesh spreads the same shoots"), UAcSpringPetalDomain::ReadLocalShoots(*Sphere)[3].Location,
		Spread[3].Location);

	// Wind clearance dwarfs a sapling. Neither tree should shed from that empty space.
	for (const double Height : {240.0, 1100.0})
	{
		const FVector Centre(12.0, -9.0, Height * 0.5);
		const FVector Extent(Height * 0.28, Height * 0.35, Height * 0.5);
		const FVector Padding(160.0);
		UStaticMesh* Tree = NewObject<UStaticMesh>();
		Tree->SetNegativeBoundsExtension(Padding);
		Tree->SetPositiveBoundsExtension(Padding);
		Tree->SetExtendedBounds(FBoxSphereBounds(Centre, Extent + Padding, (Extent + Padding).Size()));
		const TArray<AcSpringPetals::FShoot> Releases = UAcSpringPetalDomain::ReadLeafShoots(*Tree);
		TestFalse(TEXT("Autumn has release sites"), Releases.IsEmpty());
		for (const AcSpringPetals::FShoot& Shoot : Releases)
		{
			const FVector Relative = (Shoot.Location - Centre) / Extent;
			if (Relative.Z < 0.0 || Relative.Z > 0.5 || Relative.Size2D() < 0.35 || Relative.Size2D() > 0.8)
			{
				AddError(FString::Printf(TEXT("A %.0f cm tree released outside the lower crown at %s"),
					Height, *Shoot.Location.ToString()));
				break;
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMoundLeavesTest, "Mattekar.Seasons.Petals.MoundLeaves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMoundLeavesTest::RunTest(const FString&)
{
	using namespace AcSpringPetals;
	FSimulation Sim;
	Sim.SetSeed(9844);
	auto FlatGround = [](const FVector&, float& OutZ) { OutZ = 0.0f; return true; };
	const int32 First = Sim.ScatterMoundLeaves(FVector(0.0, 0.0, 0.0), FVector(220.0, 0.0, 0.0), 38.0f, 3, 0.75f, 0.0f);
	TestEqual(TEXT("emits requested sparse mound burst"), First, 3);
	for (const FPetal& Leaf : Sim.GetPetals())
	{
		TestEqual(TEXT("uses mound scatter crown id"), Leaf.CrownId, MoundScatterCrownId);
		TestTrue(TEXT("carries mound winter cover"), Leaf.MoundWinterCover.IsSet() && FMath::IsNearlyEqual(*Leaf.MoundWinterCover, 0.75f));
		TestTrue(TEXT("releases above ground at foliage height"), Leaf.Location.Z >= 40.0 && Leaf.Location.Z <= 100.0);
	}
	// Mound leaves survive ticks with no tree crowns and stay bounded by MaxMoundLooseLeaves.
	Sim.Tick(1.0, 0.1f, {}, FVector::ZeroVector, true, FlatGround);
	TestEqual(TEXT("mound leaves survive empty crown list"), Sim.CountFalling(), 3);
	for (int32 Burst = 0; Burst < 20; ++Burst)
	{
		Sim.ScatterMoundLeaves(FVector::ZeroVector, FVector(520.0, 0.0, 0.0), 40.0f, 4, 0.0f, 0.0f);
	}
	TestEqual(TEXT("mound loose leaves are capped"), Sim.CountFalling(), MaxMoundLooseLeaves);
	Sim.Tick(2.0, 0.1f, {}, FVector::ZeroVector, false, FlatGround);
	TestEqual(TEXT("disabled simulation clears mound leaves immediately"), Sim.GetPetals().Num(), 0);

	// Winter mounds stay sparser via MaxActiveCap.
	for (int32 Burst = 0; Burst < 10; ++Burst)
	{
		Sim.ScatterMoundLeaves(FVector::ZeroVector, FVector(520.0, 0.0, 0.0), 40.0f, 2, 1.0f, 0.0f, 8);
	}
	TestEqual(TEXT("winter mound leaves obey sparse cap"), Sim.CountFalling(), 8);

	// Shared leafy mound classification and flowering-mound shed rules (#10300).
	using AcSeasonVegetation::ClassifyLeafyMoundMeshName;
	using AcSeasonVegetation::ELeafyMoundKind;
	using AcSeasonVegetation::IsLeafyMoundMeshName;
	using AcSeasonVegetation::ShouldEmitLooseMoundBits;
	TestEqual(TEXT("classifies darkmoss cushion"), ClassifyLeafyMoundMeshName(TEXT("darkmoss-cushion")), ELeafyMoundKind::DarkMoss);
	TestEqual(TEXT("classifies violet flowering mound"), ClassifyLeafyMoundMeshName(TEXT("temperate-violet-mound")), ELeafyMoundKind::VioletFlowering);
	TestEqual(TEXT("classifies gold flowering mound"), ClassifyLeafyMoundMeshName(TEXT("temperate-gold-mound")), ELeafyMoundKind::GoldFlowering);
	TestFalse(TEXT("rejects unrelated shrub"), IsLeafyMoundMeshName(TEXT("copperthorn")));
	TestTrue(TEXT("darkmoss sheds in winter"), ShouldEmitLooseMoundBits(ELeafyMoundKind::DarkMoss, 0.8f));
	TestTrue(TEXT("violet mound sheds in summer"), ShouldEmitLooseMoundBits(ELeafyMoundKind::VioletFlowering, 0.0f));
	TestFalse(TEXT("violet mound suppresses leaves in winter"), ShouldEmitLooseMoundBits(ELeafyMoundKind::VioletFlowering, 0.25f));
	TestFalse(TEXT("gold mound suppresses leaves in winter"), ShouldEmitLooseMoundBits(ELeafyMoundKind::GoldFlowering, 0.6f));

	Sim.Reset();
	Sim.SetSeed(10300);
	const int32 VioletEmitted = Sim.ScatterMoundLeaves(FVector::ZeroVector, FVector(320.0, 0.0, 0.0), 38.0f, 6, 0.0f, 0.0f,
		MaxMoundLooseLeaves, 1, 22.0f, 48.0f);
	TestEqual(TEXT("emits violet mound burst"), VioletEmitted, 6);
	bool bSawVioletLeaf = false;
	bool bSawVioletPetal = false;
	for (const FPetal& Bit : Sim.GetPetals())
	{
		TestTrue(TEXT("violet bit kind is leaf or petal"), Bit.MoundLeafKind == 1 || Bit.MoundLeafKind == 2);
		TestTrue(TEXT("violet release Z follows mound height"), Bit.Location.Z >= 22.0 && Bit.Location.Z <= 48.0);
		bSawVioletLeaf |= (Bit.MoundLeafKind == 1);
		bSawVioletPetal |= (Bit.MoundLeafKind == 2);
	}
	TestTrue(TEXT("violet burst mixes leaves and petals"), bSawVioletLeaf && bSawVioletPetal);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpringOrchardBlossomDistanceTest,
	"Mattekar.Seasons.SpringPetals.OrchardBlossomDistance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpringOrchardBlossomDistanceTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("transient world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};

	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (!TestNotNull(TEXT("engine sphere"), Sphere))
	{
		return false;
	}

	UAcSpringPetalDomain* Domain = NewObject<UAcSpringPetalDomain>(World);
	Domain->BlossomMesh = Sphere;
	const uint32 FarBlock = 0x7D63u;
	const FTransform FarTreeTransform(FRotator(0.0, 42.0, 0.0), FVector(15000.0, 0.0, 1200.0), FVector(1.25));
	auto GatherFarTree = [&FarTreeTransform](uint32 Word, TArray<UAcSpringPetalDomain::FBlossomPlacement>& Out)
	{
		if (Word == 0x7D63u)
		{
			UAcSpringPetalDomain::FBlossomPlacement& Entry = Out.AddDefaulted_GetRef();
			Entry.Transform = FarTreeTransform;
			Entry.Window = 1.0f;
			Entry.HostHash = 0x10459ull;
		}
	};
	auto NoOpStyle = [](UInstancedStaticMeshComponent&, uint32) {};

	// Spring: a tree 150 m away gets a per-landblock blossom instance at its own transform.
	const TSet<uint32> LoadedBlocks = {FarBlock};
	Domain->SyncBlossomBlocks(*World, /*bSpring=*/true, LoadedBlocks, GatherFarTree, NoOpStyle);
	TestEqual(TEXT("spring allocates one blossom block for the 150 m tree"), Domain->BlockBlossoms.Num(), 1);
	TestEqual(TEXT("spring fits one blossom instance"), Domain->CountFittedBlossoms(), 1);
	if (const UAcSpringPetalDomain::FBlockBlossom* Slot = Domain->BlockBlossoms.Find(FarBlock);
		TestNotNull(TEXT("blossom slot exists"), Slot) &&
		TestNotNull(TEXT("blossom instanced component exists"), Slot->Component.Get()))
	{
		TestEqual(TEXT("component holds one instance"), Slot->Component->GetInstanceCount(), 1);
		FTransform Actual = FTransform::Identity;
		TestTrue(TEXT("instance transform readable"), Slot->Component->GetInstanceTransform(0, Actual, true));
		TestTrue(TEXT("instance sits at the 150 m host location"),
			Actual.GetLocation().Equals(FarTreeTransform.GetLocation(), 0.5));
		TestTrue(TEXT("instance keeps the host scale"),
			Actual.GetScale3D().Equals(FarTreeTransform.GetScale3D(), 0.001));
		TestEqual(TEXT("per-instance bloom window float"), Slot->Component->NumCustomDataFloats, 1);
		if (TestTrue(TEXT("custom data populated"), Slot->Component->PerInstanceSMCustomData.Num() >= 1))
		{
			TestEqual(TEXT("bloom window stored in custom data 0"),
				Slot->Component->PerInstanceSMCustomData[0], 1.0f);
		}
	}

	// Summer: nothing allocated outside Spring.
	Domain->SyncBlossomBlocks(*World, /*bSpring=*/false, LoadedBlocks, GatherFarTree, NoOpStyle);
	TestEqual(TEXT("summer clears all blossom blocks"), Domain->BlockBlossoms.Num(), 0);
	TestEqual(TEXT("summer fits zero blossoms"), Domain->CountFittedBlossoms(), 0);
	TestNull(TEXT("summer destroys blossom rig"), Domain->BlossomRig.Get());

	// Spring again, rebase world origin, then stream a second block post-rebase:
	// both pre-rebase and post-rebase blossom instances must sit at their host world transforms.
	Domain->SyncBlossomBlocks(*World, /*bSpring=*/true, LoadedBlocks, GatherFarTree, NoOpStyle);
	TestEqual(TEXT("returning to spring restores the 150 m blossom"), Domain->CountFittedBlossoms(), 1);
	const FIntVector RebaseDelta(800000, -1500000, 0);
	TestTrue(TEXT("world origin rebases"), World->SetNewWorldOrigin(FIntVector(-RebaseDelta.X, -RebaseDelta.Y, 0)));
	const uint32 SecondBlock = 0x7D64u;
	const FTransform PostRebaseTree(FRotator::ZeroRotator, FVector(-12000.0, 5000.0, 1200.0), FVector(1.0));
	auto GatherBoth = [&FarTreeTransform, &RebaseDelta, &PostRebaseTree](uint32 Word, TArray<UAcSpringPetalDomain::FBlossomPlacement>& Out)
	{
		if (Word == 0x7D63u)
		{
			UAcSpringPetalDomain::FBlossomPlacement& Entry = Out.AddDefaulted_GetRef();
			Entry.Transform = FTransform(FarTreeTransform.GetRotation(),
				FarTreeTransform.GetLocation() + FVector(RebaseDelta), FarTreeTransform.GetScale3D());
			Entry.Window = 1.0f;
			Entry.HostHash = 0x10459ull;
		}
		else if (Word == 0x7D64u)
		{
			UAcSpringPetalDomain::FBlossomPlacement& Entry = Out.AddDefaulted_GetRef();
			Entry.Transform = PostRebaseTree;
			Entry.Window = 1.0f;
			Entry.HostHash = 0x1045Aull;
		}
	};
	const TSet<uint32> TwoBlocks = {FarBlock, SecondBlock};
	Domain->SyncBlossomBlocks(*World, /*bSpring=*/true, TwoBlocks, GatherBoth, NoOpStyle);
	TestEqual(TEXT("post-rebase sync holds both blocks"), Domain->BlockBlossoms.Num(), 2);
	if (const UAcSpringPetalDomain::FBlockBlossom* Slot2 = Domain->BlockBlossoms.Find(SecondBlock);
		TestNotNull(TEXT("post-rebase block exists"), Slot2) &&
		TestNotNull(TEXT("post-rebase component exists"), Slot2->Component.Get()))
	{
		FTransform Actual2 = FTransform::Identity;
		TestTrue(TEXT("post-rebase instance readable"), Slot2->Component->GetInstanceTransform(0, Actual2, true));
		TestTrue(TEXT("post-rebase instance sits at its host location without rebase offset"),
			Actual2.GetLocation().Equals(PostRebaseTree.GetLocation(), 0.5));
	}

	// Unload all blocks: unloading removes every blossom instance and destroys the rig.
	const TSet<uint32> EmptyBlocks;
	Domain->SyncBlossomBlocks(*World, /*bSpring=*/true, EmptyBlocks, GatherBoth, NoOpStyle);
	TestEqual(TEXT("unloading the block removes the blossom block"), Domain->BlockBlossoms.Num(), 0);
	TestEqual(TEXT("unloading the block removes the blossom instance"), Domain->CountFittedBlossoms(), 0);
	TestNull(TEXT("empty blossom rig is destroyed"), Domain->BlossomRig.Get());

	// Autumn -> Spring transition: Clear() leaves LeafMesh intact on the reused rig, so GatherCrowns
	// and FindLocalShoots must still gather Spring blossom crowns and blossom shoots independently of LeafMesh.
	TestTrue(TEXT("restore zero world origin for gather check"), World->SetNewWorldOrigin(FIntVector::ZeroValue));
	UAcSeasonDomain* Season = NewObject<UAcSeasonDomain>(World);
	FAcSeasonInputs SeasonInputs;
	SeasonInputs.bAvailable = true;
	SeasonInputs.bRemasteredWorldArt = true;
	SeasonInputs.Setting = EAcSeason::Autumn;
	Season->PublishInputsForTesting(SeasonInputs);
	Domain->Season = Season;
	TestTrue(TEXT("autumn rig creates LeafMesh"), Domain->EnsureRig(*World));
	TestNotNull(TEXT("autumn rig retains LeafMesh"), Domain->LeafMesh.Get());
	Domain->Clear();
	TestNotNull(TEXT("Clear keeps LeafMesh loaded"), Domain->LeafMesh.Get());

	SeasonInputs.Setting = EAcSeason::Spring;
	Season->PublishInputsForTesting(SeasonInputs);
	TestTrue(TEXT("spring reuses rig alongside retained LeafMesh"), Domain->EnsureRig(*World));
	TestNotNull(TEXT("retained LeafMesh still present in spring"), Domain->LeafMesh.Get());

	UStaticMesh* CrownWithSocket = DuplicateObject<UStaticMesh>(Sphere, World);
	UStaticMeshSocket* ShootSocket = NewObject<UStaticMeshSocket>(CrownWithSocket);
	ShootSocket->SocketName = TEXT("Shoot_00");
	ShootSocket->RelativeLocation = FVector(12.0, -8.0, 40.0);
	ShootSocket->Tag = TEXT("phase=0.25 opening=0.0");
	CrownWithSocket->AddSocket(ShootSocket);
	Domain->BlossomMesh = CrownWithSocket;

	// Seed the leaf shoot cache for the same mesh first to verify blossom shoots stay isolated.
	const TArray<AcSpringPetals::FShoot>& LeafShoots = Domain->FindLocalShoots(*CrownWithSocket, /*bLeafMode=*/true);
	TestTrue(TEXT("leaf shoot mode computes canopy shoots"), !LeafShoots.IsEmpty());

	const uint32 NearBlock = 0x7D64u;
	constexpr double BlockSizeCm = 192.0 * 100.0;
	const FVector NearTreeLoc(0x7D * BlockSizeCm + 5000.0, -(0x64 * BlockSizeCm + 5000.0), 1200.0);
	const FTransform NearTreeTransform(FRotator::ZeroRotator, NearTreeLoc, FVector(1.0));
	auto GatherNearTree = [&NearTreeTransform](uint32 Word, TArray<UAcSpringPetalDomain::FBlossomPlacement>& Out)
	{
		if (Word == 0x7D64u)
		{
			UAcSpringPetalDomain::FBlossomPlacement& Entry = Out.AddDefaulted_GetRef();
			Entry.Transform = NearTreeTransform;
			Entry.Window = 1.0f;
			Entry.HostHash = 0x1045Bull;
		}
	};
	Domain->SyncBlossomBlocks(*World, /*bSpring=*/true, {NearBlock}, GatherNearTree, NoOpStyle);
	TArray<AcSpringPetals::FCrown> Gathered;
	Domain->GatherCrowns(*World, NearTreeLoc - FVector(800.0, 0.0, 0.0), FVector(1.0, 0.0, 0.0), Gathered,
		/*bRequireRecentlyRendered=*/false);
	TestEqual(TEXT("spring gather finds the orchard crown even with LeafMesh retained"), Gathered.Num(), 1);
	if (Gathered.Num() == 1)
	{
		TestFalse(TEXT("gathered spring crown has no autumn LeafTurn"), Gathered[0].LeafTurn.IsSet());
		TestTrue(TEXT("gathered spring crown has positive bloom"), Gathered[0].Bloom > 0.0f);
		TestEqual(TEXT("gathered spring crown uses the authored blossom Shoot_00 socket"), Gathered[0].Shoots.Num(), 1);
		if (Gathered[0].Shoots.Num() == 1)
		{
			TestTrue(TEXT("shoot matches authored socket world location"),
				Gathered[0].Shoots[0].Location.Equals(NearTreeTransform.TransformPosition(ShootSocket->RelativeLocation), 0.1));
		}
	}
	return true;
}

#endif
