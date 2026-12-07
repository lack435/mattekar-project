#include "Util/AcWindWake.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWindWakeTest, "AcBridge.Weather.WindWake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A bolt flying +X at 14 m/s, 1 m above flat ground at z 0, launched at x 0 FlownSeconds ago (still flying), so the
// one wake runs from its launch to where it is now.
static AcWindWake::FState AcWakeFlight(float FlownSeconds, float HeightCm, float Spread)
{
	AcWindWake::FState State;
	AcWindWake::FSlot& Slot = State.Slots.AddDefaulted_GetRef();
	Slot.Start = FVector(0.0, 0.0, HeightCm);
	Slot.End = FVector(1400.0 * FlownSeconds, 0.0, HeightCm);
	Slot.StartAge = FlownSeconds;
	Slot.EndAge = 0.0f;
	Slot.Strength = 1.0f;
	Slot.ReachCm = 400.0f;
	Slot.Spread = Spread;
	AcWindWake::UpdateBounds(State);
	return State;
}

bool FAcWindWakeTest::RunTest(const FString& Parameters)
{
	constexpr float GrassHz = 1.55f;
	constexpr float FernHz = 0.8f;
	// Grass 50 cm to the side of the path at x 1400, which the bolt passes one second after launch.
	const FVector Grass(1400.0, 50.0, 0.0);
	TestTrue(TEXT("Grass ahead of the bolt is still"),
		AcWindWake::Push(AcWakeFlight(0.9f, 100.0f, 0.0f), Grass, GrassHz).IsNearlyZero());
	const FVector2D Bent = AcWindWake::Push(AcWakeFlight(1.35f, 100.0f, 0.0f), Grass, GrassHz);
	TestTrue(TEXT("Grass bends the way the bolt went once it has passed"), Bent.X > 0.3);
	TestTrue(TEXT("Grass has settled a few seconds later"),
		AcWindWake::Push(AcWakeFlight(4.0f, 100.0f, 0.0f), Grass, GrassHz).Size() < 0.05);

	// The front passes in sequence: a spot further along bends later.
	const FVector Further(2800.0, 50.0, 0.0);
	TestTrue(TEXT("Further grass is still while the nearer bends"),
		AcWindWake::Push(AcWakeFlight(1.35f, 100.0f, 0.0f), Further, GrassHz).IsNearlyZero());
	TestTrue(TEXT("Further grass bends as long after its own pass"),
		FMath::IsNearlyEqual(AcWindWake::Push(AcWakeFlight(2.35f, 100.0f, 0.0f), Further, GrassHz).X, Bent.X, 0.01));

	// A fern springs slower: it swings past rest, back up the path, then settles.
	float Least = 0.0f;
	for (int32 Step = 0; Step < 60; ++Step)
	{
		Least = FMath::Min(Least, static_cast<float>(AcWindWake::Push(AcWakeFlight(1.0f + Step * 0.05f, 100.0f, 0.0f),
			Grass, FernHz).X));
	}
	TestTrue(TEXT("A fern sways back past rest"), Least < -0.1f);

	// A bolt at chest height, or a little above it over a dip, stirs the grass below as fully as one skimming it.
	TestTrue(TEXT("A bolt 1.8 m up bends the grass as one at 1 m"), FMath::IsNearlyEqual(
		AcWindWake::Push(AcWakeFlight(1.35f, 180.0f, 0.0f), Grass, GrassHz).X, Bent.X, 0.05));
	// High over the same patch the grass keeps the weather's wind alone.
	TestTrue(TEXT("A bolt 7 m up leaves the grass alone"),
		AcWindWake::Push(AcWakeFlight(1.35f, 700.0f, 0.0f), Grass, GrassHz).IsNearlyZero());

	// A pressure ring pushes out from the path on both sides.
	const FVector2D Left = AcWindWake::Push(AcWakeFlight(1.35f, 100.0f, 1.0f), Grass, GrassHz);
	const FVector2D Right = AcWindWake::Push(AcWakeFlight(1.35f, 100.0f, 1.0f), FVector(1400.0, -50.0, 0.0), GrassHz);
	TestTrue(TEXT("A ring pushes out from the path"), Left.Y > 0.3 && Right.Y < -0.3);

	// The air's own force (fire, water, smoke) rises and falls with the pass and never pushes back up the path.
	const FVector2D Air = AcWindWake::Push(AcWakeFlight(1.2f, 100.0f, 0.0f), Grass, 0.0f);
	TestTrue(TEXT("The air pushes along the flight"), Air.X > 0.3 && Air.X <= 1.0);
	TestTrue(TEXT("Air velocity follows the force"),
		AcWindWake::AirVelocity(AcWakeFlight(1.2f, 100.0f, 0.0f), Grass).Equals(
			FVector(Air.X, Air.Y, 0.0) * AcWindWake::AirCmPerSecond, 0.01));
	TestTrue(TEXT("No wakes push nothing"), AcWindWake::Push(AcWindWake::FState{}, Grass, GrassHz).IsZero());
	return true;
}

#endif
