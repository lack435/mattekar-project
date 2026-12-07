#include "AcSpellWakeFlights.h"
#include "AcSpellWakeTable.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellWakeTableTest, "AcBridge.SpellEffects.WakeTable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellWakeTableTest::RunTest(const FString& Parameters)
{
	FAcSpellWakeTable Table;
	FString Error;
	TestTrue(TEXT("A table loads"), Table.LoadFromString(TEXT(R"({"schema": "mattekar.spell-wakes.v1",
		"elements": {"blunt": {"strength": 1.0, "reach_cm": 400, "spread": 0.7},
			"fire": {"strength": 0.35, "reach_cm": 220, "spread": 0.4}},
		"projectiles": {"1634": "blunt", "1499": "fire"}})"), Error));
	const FAcSpellWake* Shock = Table.Find(1634);
	TestTrue(TEXT("A projectile takes its element's wake"),
		Shock && Shock->Strength == 1.0f && Shock->ReachCm == 400.0f && Shock->Spread == 0.7f);
	TestNull(TEXT("Anything else leaves none"), Table.Find(1));
	TestFalse(TEXT("A projectile of an untuned element is refused"), Table.LoadFromString(TEXT(R"({
		"schema": "mattekar.spell-wakes.v1", "elements": {}, "projectiles": {"1634": "blunt"}})"), Error));
	TestEqual(TEXT("A refused table is empty"), Table.Num(), 0);
	TestFalse(TEXT("A wake out of range is refused"), Table.LoadFromString(TEXT(R"({
		"schema": "mattekar.spell-wakes.v1", "elements": {"blunt": {"strength": 1, "reach_cm": 400, "spread": 2}},
		"projectiles": {}})"), Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellWakeFlightsTest, "AcBridge.SpellEffects.WakeFlights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellWakeFlightsTest::RunTest(const FString& Parameters)
{
	const FAcSpellWake Wake{1.0f, 400.0f, 0.5f};
	const FVector Origin(100000.0, 0.0, 0.0);
	FAcSpellWakeFlights Flights;
	AcWindWake::FState State;

	// A bolt flies +X at 14 m/s for a second, sampled at 60 Hz.
	double Now = 10.0;
	for (int32 Frame = 0; Frame <= 60; ++Frame, Now += 1.0 / 60.0)
	{
		Flights.Observe(7, Origin + FVector(1400.0 * Frame / 60.0, 0.0, 100.0), Now, Wake);
		Flights.Build(Now, Origin, 1.0f, State);
	}
	Now -= 1.0 / 60.0;
	TestEqual(TEXT("A straight flight is one wake"), State.Slots.Num(), 1);
	if (State.Slots.Num() == 1)
	{
		const AcWindWake::FSlot& Slot = State.Slots[0];
		TestTrue(TEXT("It runs from the launch to the bolt, in world cm"),
			Slot.Start.Equals(FVector(0.0, 0.0, 100.0), 0.1) && Slot.End.Equals(FVector(1400.0, 0.0, 100.0), 0.1));
		TestTrue(TEXT("Its ends carry their ages"),
			FMath::IsNearlyEqual(Slot.StartAge, 1.0f, 0.001f) && FMath::IsNearlyEqual(Slot.EndAge, 0.0f, 0.001f));
		TestTrue(TEXT("It reaches the grass along the path"), State.BoundsRadius > 700.0f);
	}

	// It turns: the flight goes on in a second wake from where it turned.
	for (int32 Frame = 1; Frame <= 30; ++Frame)
	{
		Flights.Observe(7, Origin + FVector(1400.0, 700.0 * Frame / 30.0, 100.0), Now + Frame / 60.0, Wake);
		Flights.Build(Now + Frame / 60.0, Origin, 1.0f, State);
	}
	Now += 0.5;
	TestEqual(TEXT("A turn starts another wake"), State.Slots.Num(), 2);

	// It is gone (it missed and flew out of sight, or struck): its wake stays until the slowest plant has settled.
	Flights.Build(Now + 1.0, Origin, 1.0f, State);
	TestEqual(TEXT("A gone bolt's path keeps its wake"), State.Slots.Num(), 2);
	Flights.Build(Now + FAcSpellWakeFlights::LifetimeSeconds + 0.01, Origin, 1.0f, State);
	TestEqual(TEXT("Then it has rung down"), State.Slots.Num(), 0);
	TestTrue(TEXT("Nothing is left"), Flights.IsEmpty() && State.BoundsRadius == 0.0f);

	// A spent bolt that never moved leaves no wake; ac.SpellWakeScale 0 none at all.
	Flights.Observe(8, Origin, Now, Wake);
	Flights.Observe(8, Origin, Now + 0.5, Wake);
	Flights.Build(Now + 0.5, Origin, 1.0f, State);
	TestEqual(TEXT("A still missile stirs nothing"), State.Slots.Num(), 0);
	for (int32 Frame = 1; Frame <= 60; ++Frame)
	{
		Flights.Observe(9, Origin + FVector(2.0 * Frame, 0.0, 0.0), Now + Frame / 60.0, Wake);
	}
	Flights.Build(Now + 1.0, Origin, 1.0f, State);
	TestEqual(TEXT("Nor does one drifting slower than anything flies"), State.Slots.Num(), 0);
	Flights.Observe(8, Origin + FVector(500.0, 0.0, 0.0), Now + 0.6, Wake);
	Flights.Build(Now + 0.6, Origin, 0.0f, State);
	TestEqual(TEXT("Scaled to nothing, no wake"), State.Slots.Num(), 0);

	// A crowd of volleys keeps the newest wakes.
	Flights.Reset();
	for (uint32 Bolt = 0; Bolt < AcWindWake::MaxSlots + 4; ++Bolt)
	{
		const double Launched = 20.0 + Bolt * 0.1;
		Flights.Observe(100 + Bolt, Origin + FVector(0.0, 300.0 * Bolt, 100.0), Launched, Wake);
		Flights.Observe(100 + Bolt, Origin + FVector(500.0, 300.0 * Bolt, 100.0), Launched + 0.05, Wake);
	}
	Flights.Build(21.5, Origin, 1.0f, State);
	TestEqual(TEXT("At most the slots MPC_AcWeather carries"), State.Slots.Num(), AcWindWake::MaxSlots);
	TestTrue(TEXT("The newest first"), State.Slots.Num() > 0 && State.Slots[0].Start.Y > 300.0 * AcWindWake::MaxSlots);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellWindupBurstTest, "AcBridge.SpellEffects.WindupBursts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A casting windup blows outward from its orb: one burst a stage, however its emitters arrive, and afresh next windup.
bool FAcSpellWindupBurstTest::RunTest(const FString& Parameters)
{
	using FStage = FAcSpellWindupBursts::FStageEmitter;
	FAcSpellWindupBursts Bursts;
	const uint64 Caster = FAcSpellWindupBursts::CasterKey(5, 1);
	float Stage = -1.0f;
	double Now = 1.0;
	TArray<FStage> Seen{{10, 0.0f}};
	TestTrue(TEXT("The first stage bursts"), Bursts.Observe(Caster, Seen, true, Now, Stage) && Stage == 0.0f);
	TestFalse(TEXT("The same emitters again do not"), Bursts.Observe(Caster, Seen, true, Now += 0.1, Stage));
	Seen.Add({11, 0.0f});
	TestFalse(TEXT("Nor does a late emitter of the same stage"), Bursts.Observe(Caster, Seen, true, Now += 0.1, Stage));
	Seen.Add({12, 0.3f});
	TestTrue(TEXT("A higher stage bursts"), Bursts.Observe(Caster, Seen, true, Now += 0.1, Stage) && FMath::IsNearlyEqual(Stage, 0.3f));
	// Missing from the census a moment (it is not observed), then back with the same emitters.
	Now += 0.5;
	Bursts.Forget(Now);
	TestFalse(TEXT("A census gap does not send its stage again"), Bursts.Observe(Caster, Seen, true, Now, Stage));
	TestTrue(TEXT("Another caster bursts on its own"),
		Bursts.Observe(FAcSpellWindupBursts::CasterKey(6, 1), TArray<FStage>{{12, 0.3f}}, true, Now, Stage));
	TestTrue(TEXT("So does a new incarnation of the same object"),
		Bursts.Observe(FAcSpellWindupBursts::CasterKey(5, 2), TArray<FStage>{{3, 0.3f}}, true, Now, Stage));
	// The windup ends (its emitters gone), and the next begins at the stage the last one reached.
	TestFalse(TEXT("A caster with no windup sends nothing"), Bursts.Observe(Caster, {}, true, Now += 0.1, Stage));
	TestTrue(TEXT("The next windup bursts afresh"), Bursts.Observe(Caster, TArray<FStage>{{20, 0.3f}}, true, Now += 0.1, Stage));
	// Or begins lower while the last one's emitters still linger.
	TestTrue(TEXT("A windup starting lower bursts too"),
		Bursts.Observe(Caster, TArray<FStage>{{20, 0.3f}, {21, 0.0f}}, true, Now += 0.1, Stage) && Stage == 0.0f);
	// Or at the same stage the last one reached, its emitter still lingering: the cast gesture in between ended it.
	const TArray<FStage> Lingering{{21, 0.0f}};
	TestFalse(TEXT("Its cast gesture sends nothing"), Bursts.Observe(Caster, Lingering, false, Now += 0.1, Stage));
	TestTrue(TEXT("A recast at the same stage bursts"),
		Bursts.Observe(Caster, TArray<FStage>{{21, 0.0f}, {22, 0.0f}}, true, Now += 0.1, Stage) && Stage == 0.0f);
	TestFalse(TEXT("but a late emitter of one windup, as its gesture begins, does not burst again"),
		Bursts.Observe(Caster, TArray<FStage>{{21, 0.0f}, {22, 0.0f}, {23, 0.0f}}, false, Now += 0.1, Stage));
	Now += FAcSpellWindupBursts::ForgetSeconds + 0.01;
	Bursts.Forget(Now);
	TestTrue(TEXT("A caster long unseen is forgotten, and bursts afresh"),
		Bursts.Observe(Caster, TArray<FStage>{{23, 0.0f}}, true, Now, Stage));

	// The burst pushes straight out from the orb on every side, once its front has spread there.
	const FVector Origin(50000.0, 0.0, 0.0);
	const FVector Orb(300.0, 200.0, 120.0);
	FAcSpellWakeFlights Flights;
	Flights.Burst(Origin + Orb, 10.0, FAcSpellWake{1.0f, 400.0f, 1.0f});
	AcWindWake::FState State;
	Flights.Build(10.3, Origin, 1.0f, State);
	TestEqual(TEXT("A burst is one wake"), State.Slots.Num(), 1);
	const FVector2D East = AcWindWake::Push(State, Orb + FVector(150.0, 0.0, -120.0), 0.0f);
	const FVector2D North = AcWindWake::Push(State, Orb + FVector(0.0, 150.0, -120.0), 0.0f);
	const FVector2D West = AcWindWake::Push(State, Orb + FVector(-150.0, 0.0, -120.0), 0.0f);
	TestTrue(TEXT("Grass east of the orb leans east"), East.X > 0.05 && FMath::Abs(East.Y) < 0.01);
	TestTrue(TEXT("north leans north"), North.Y > 0.05 && FMath::Abs(North.X) < 0.01);
	TestTrue(TEXT("west leans west"), West.X < -0.05);
	TestTrue(TEXT("Out of reach, nothing"), AcWindWake::Push(State, Orb + FVector(600.0, 0.0, -120.0), 0.0f).IsNearlyZero());
	Flights.Build(10.0 + FAcSpellWakeFlights::LifetimeSeconds + 0.01, Origin, 1.0f, State);
	TestEqual(TEXT("It rings down as a flight's wake does"), State.Slots.Num(), 0);
	return true;
}

#endif
