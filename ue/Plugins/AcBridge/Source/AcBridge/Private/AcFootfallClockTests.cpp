#include "AcFootfallClock.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// A 20-frame gait: each foot rises 0.4 m and comes back down once a loop, the right half a loop behind the left.
static AcCore::FDatAnimation MakeGaitClip()
{
	AcCore::FDatAnimation Clip;
	constexpr int32 FrameCount = 20;
	for (int32 Frame = 0; Frame < FrameCount; ++Frame)
	{
		AcCore::FDatAnimationFrame& Pose = Clip.Frames.emplace_back();
		Pose.Parts.resize(9);
		const auto Lift = [](int32 Phase)
		{
			// Up over frames 1..9, down on 0 and 10..19.
			const int32 Wrapped = Phase % 20;
			return Wrapped >= 1 && Wrapped <= 9 ? 0.4f * FMath::Sin(PI * (Wrapped / 10.0f)) : 0.0f;
		};
		Pose.Parts[4].Origin.Z = Lift(Frame);
		Pose.Parts[8].Origin.Z = Lift(Frame + 10);
		// A hand that swings far more than the feet must not count.
		Pose.Parts[2].Origin.Z = 1.0f + Lift(Frame + 5) * 2.0f;
	}
	return Clip;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFootfallClockPlantsTest, "Mattekar.Audio.Footfalls.Plants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFootfallClockPlantsTest::RunTest(const FString&)
{
	const TArray<FAcFootPlant> Plants = FAcFootfallClock::FindPlants(MakeGaitClip());
	int32 Forward = 0;
	for (const FAcFootPlant& Plant : Plants)
	{
		if (!Plant.bForward)
		{
			continue;
		}
		++Forward;
		// Each foot lands as its lift ends: the left between frames 9 and 10, the right half a loop later.
		const float Expected = Plant.bRight ? 19.0f : 9.0f;
		TestTrue(FString::Printf(TEXT("%s foot lands where its swing ends (%.2f)"), Plant.bRight ? TEXT("Right") : TEXT("Left"),
			Plant.Frame), Plant.Frame > Expected && Plant.Frame < Expected + 1.0f);
	}
	TestEqual(TEXT("One forward plant per foot per loop"), Forward, 2);
	TestEqual(TEXT("And one for each foot played in reverse"), Plants.Num(), 4);

	// Standing: feet that barely move never plant.
	AcCore::FDatAnimation Idle = MakeGaitClip();
	for (AcCore::FDatAnimationFrame& Pose : Idle.Frames)
	{
		Pose.Parts[4].Origin.Z *= 0.1f;
		Pose.Parts[8].Origin.Z *= 0.1f;
	}
	TestEqual(TEXT("A shuffle is not a step"), FAcFootfallClock::FindPlants(Idle).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFootfallClockCrossingTest, "Mattekar.Audio.Footfalls.Crossings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFootfallClockCrossingTest::RunTest(const FString&)
{
	const TArray<FAcFootPlant> Plants = {{9.0f, false, true}, {19.0f, true, true}, {1.0f, false, false},
		{11.0f, true, false}};
	const auto Count = [&](double From, double To, bool bForward)
	{
		double ShareSince = 0.0;
		return FAcFootfallClock::CountCrossings(Plants, From, To, 0, 19, bForward, ShareSince);
	};
	TestEqual(TEXT("Short of a plant"), Count(7.0, 8.9, true), 0);
	TestEqual(TEXT("Passing one"), Count(8.5, 9.5, true), 1);
	TestEqual(TEXT("Landing exactly on one counts once"), Count(8.0, 9.0, true) + Count(9.0, 10.0, true), 1);
	TestEqual(TEXT("Across the loop's wrap"), Count(18.5, 0.5, true), 1);
	TestEqual(TEXT("A long frame still passes only the plant it covers"), Count(8.0, 17.5, true), 1);
	TestEqual(TEXT("Reverse play meets the reverse plants"), Count(12.0, 10.0, false), 1);
	TestEqual(TEXT("Reverse play across the wrap"), Count(1.5, 19.5, false), 1);
	TestEqual(TEXT("A small step back is not a whole loop"), Count(10.0, 9.8, true), 0);

	// #9825: a plant is timed from where the cursor passed it, so a long frame does not move it towards the next.
	double ShareSince = -1.0;
	FAcFootfallClock::CountCrossings(Plants, 8.0, 17.5, 0, 19, true, ShareSince);
	TestEqual(TEXT("Share of the step since the plant a long frame covered"), ShareSince, 8.5 / 9.5);
	FAcFootfallClock::CountCrossings(Plants, 18.5, 0.5, 0, 19, true, ShareSince);
	TestEqual(TEXT("Share of the step since a plant before the loop's wrap"), ShareSince, 0.75);
	FAcFootfallClock::CountCrossings(Plants, 12.0, 10.0, 0, 19, false, ShareSince);
	TestEqual(TEXT("Share of the step since a plant met in reverse"), ShareSince, 0.5);

	// Frame-rate independence: a loop played in coarse or fine frames lands the same steps.
	for (const double Step : {0.25, 1.0, 3.3})
	{
		int32 Steps = 0;
		double Cursor = 0.0;
		for (double Travelled = 0.0; Travelled < 60.0; Travelled += Step)
		{
			const double Next = FMath::Fmod(Cursor + Step, 20.0);
			Steps += Count(Cursor, Next, true);
			Cursor = Next;
		}
		TestEqual(FString::Printf(TEXT("Three loops at %.2f frames a tick"), Step), Steps, 6);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFootfallClockContinuityTest, "Mattekar.Audio.Footfalls.Continuity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFootfallClockContinuityTest::RunTest(const FString&)
{
	FAcAnimationCursorSampler::FObservation Previous;
	Previous.ObjectEpoch = 3;
	Previous.SourceEpoch.BridgeEpoch = 1;
	Previous.SourceEpoch.WorldEpoch = 2;
	Previous.AnimationId = 0x03000002u;
	Previous.Generation = 7;
	FAcAnimationCursorSampler::FObservation Current = Previous;
	Current.Cursor = 12.0;
	TestTrue(TEXT("The same clip and generation continue"), FAcFootfallClock::ContinuesNode(Previous, Current));

	FAcAnimationCursorSampler::FObservation Respawned = Current;
	Respawned.ObjectEpoch = 4;
	TestFalse(TEXT("A new object epoch starts over"), FAcFootfallClock::ContinuesNode(Previous, Respawned));

	FAcAnimationCursorSampler::FObservation Teleported = Current;
	Teleported.SourceEpoch.LastAcceptedTeleportSequence = 1;
	TestFalse(TEXT("A new source epoch starts over"), FAcFootfallClock::ContinuesNode(Previous, Teleported));

	FAcAnimationCursorSampler::FObservation Replayed = Current;
	Replayed.Generation = 8;
	TestFalse(TEXT("A new generation starts over"), FAcFootfallClock::ContinuesNode(Previous, Replayed));
	return true;
}

#endif
