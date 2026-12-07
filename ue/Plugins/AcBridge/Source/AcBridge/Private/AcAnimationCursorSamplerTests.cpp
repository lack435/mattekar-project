#include "AcAnimationCursorSampler.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcPresentationFrameDomain.h"
#include "AcTransformSampleBuffer.h"
#include "Algo/Count.h"
#include "Misc/AutomationTest.h"
#include <limits>

static FAcAnimationCursorSampler::FObservation MakeCursorObservation(uint64 Frame, double Time, double Cursor)
{
	FAcAnimationCursorSampler::FObservation Result;
	Result.SourceFrameIndex = Frame;
	Result.ObservedTime = Time;
	Result.ObjectEpoch = 1;
	Result.SourceEpoch = {1, 1, 0};
	Result.AnimationId = 0x03000001;
	Result.Generation = 1;
	Result.HighFrame = 29;
	Result.SignedFps = 30.0;
	Result.Flags = AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC;
	Result.Cursor = Cursor;
	return Result;
}

static void CheckCursor(FAutomationTestBase& Test, const FAcAnimationCursorSampler::FSample& Sample,
	double Expected, const TCHAR* Message)
{
	Test.TestTrue(Message, Sample.IsValid() && FMath::IsNearlyEqual(Sample.Cursor, Expected, 0.00001));
}

static void CheckReportCadence(FAutomationTestBase& Test)
{
	FAcAnimationCursorSampler Sampler;
	int32 NextSourceFrame = 0;
	int32 FractionalMovingSamples = 0;
	int32 FractionalRestartSamples = 0;
	double PreviousCursor = 17.0;
	// Source reports at 100 Hz, integer simulation steps at 30 Hz, render at 120 Hz.
	// Move for 200 ms, hold for 200 ms with fresh reports, then resume at the same rate.
	for (int32 RenderFrame = 0; RenderFrame <= 72; ++RenderFrame)
	{
		const double Now = RenderFrame / 120.0;
		while (NextSourceFrame / 100.0 <= Now + 0.000000001)
		{
			const double SourceTime = NextSourceFrame / 100.0;
			const double MovingTime = FMath::Min(SourceTime, 0.2) + FMath::Max(SourceTime - 0.4, 0.0);
			const double Cursor = 17.0 + FMath::FloorToDouble(MovingTime * 30.0 + 0.0000001);
			FAcAnimationCursorSampler::FObservation Observation = MakeCursorObservation(
				static_cast<uint64>(NextSourceFrame), 1.0 + SourceTime, Cursor);
			Observation.HighFrame = 99;
			Sampler.Observe(Observation);
			++NextSourceFrame;
		}
		const double DisplayTime = Now - 0.060;
		const FAcAnimationCursorSampler::FSample Sample = Sampler.Sample(1.0 + DisplayTime, 1.0 + Now);
		Test.TestTrue(TEXT("100 Hz repeated reports keep source phase valid"), Sample.IsValid());
		Test.TestTrue(TEXT("Quantized simulation trace never introduces backwards phase"),
			Sample.Cursor >= PreviousCursor - 0.00001);
		PreviousCursor = Sample.Cursor;
		const bool bFractional = FMath::Abs(Sample.Cursor - FMath::RoundToDouble(Sample.Cursor)) > 0.05;
		if (DisplayTime > 0.04 && DisplayTime < 0.19)
		{
			FractionalMovingSamples += bFractional ? 1 : 0;
			Test.TestTrue(TEXT("30 Hz distinct knots preserve fractional phase with bounded report quantization"),
				FMath::Abs(Sample.Cursor - (17.0 + DisplayTime * 30.0)) <= 0.4);
		}
		if (DisplayTime >= 0.22 && DisplayTime <= 0.39)
		{
			CheckCursor(Test, Sample, 23.0, TEXT("Fresh 100 Hz held reports cannot creep through a long stop"));
		}
		if (DisplayTime > 0.41 && DisplayTime < 0.53)
		{
			FractionalRestartSamples += bFractional ? 1 : 0;
		}
	}
	Test.TestTrue(TEXT("120 Hz presentation interpolates many samples between 30 Hz cursor steps"),
		FractionalMovingSamples >= 10);
	Test.TestTrue(TEXT("Resume after fresh long hold interpolates instead of snapping each source step"),
		FractionalRestartSamples >= 8);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAnimationCursorPhaseHistoryTest,
	"Mattekar.RuntimeContent.AnimationCursor.PhaseAndHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAnimationCursorPhaseHistoryTest::RunTest(const FString&)
{
	FAcAnimationCursorSampler Sampler;
	TestTrue(TEXT("First source frame is accepted"), Sampler.Observe(MakeCursorObservation(100, 1, 17.25)));
	CheckCursor(*this, Sampler.Sample(1, 1), 17.25, TEXT("Mid-cycle phase seeds exactly"));
	CheckCursor(*this, Sampler.Sample(1.02, 1.02), 17.85, TEXT("Initial bounded signed prediction"));
	Sampler.Observe(MakeCursorObservation(101, 1.06, 19.05));
	const FAcAnimationCursorSampler::FSample Delayed = Sampler.Sample(1.09 - 0.060, 1.09);
	TestTrue(TEXT("60 ms display time uses its source bracket"),
		Delayed.Mode == FAcAnimationCursorSampler::EMode::Interpolated);
	CheckCursor(*this, Delayed, 18.15, TEXT("Delayed phase retains the source offset"));
	TestEqual(TEXT("Historical source frame accompanies its cursor"), Delayed.Node.SourceFrameIndex, uint64(100));

	for (int32 Change = 0; Change < 5; ++Change)
	{
		Sampler.Reset();
		const FAcAnimationCursorSampler::FObservation Before = MakeCursorObservation(1, 1, 17.25);
		FAcAnimationCursorSampler::FObservation After = MakeCursorObservation(2, 1.06, 5);
		if (Change == 0) { ++After.Generation; }
		if (Change == 1) { ++After.AnimationId; }
		if (Change == 2) { After.LowFrame = 2; }
		if (Change == 3) { After.SignedFps = -30.0; }
		if (Change == 4) { After.Flags = AC_PLAYBACK_VALID; }
		Sampler.Observe(Before);
		Sampler.Observe(After);
		const FAcAnimationCursorSampler::FSample OldNode = Sampler.Sample(1.03, 1.09);
		CheckCursor(*this, OldNode, 17.25, TEXT("Node/range/rate/flags change does not interpolate"));
		TestTrue(TEXT("Earlier cursor belongs to earlier node metadata"),
			OldNode.Node.Generation == Before.Generation && OldNode.Node.AnimationId == Before.AnimationId);
		const FAcAnimationCursorSampler::FSample NewNode = Sampler.Sample(1.06, 1.09);
		CheckCursor(*this, NewNode, 5, TEXT("New node begins at its observed timestamp"));
		TestTrue(TEXT("New cursor belongs to new node metadata"),
			NewNode.Node.Generation == After.Generation && NewNode.Node.AnimationId == After.AnimationId);
	}
	for (int32 EpochField = 0; EpochField < 4; ++EpochField)
	{
		Sampler.Reset();
		Sampler.Observe(MakeCursorObservation(99, 1, 17.25));
		FAcAnimationCursorSampler::FObservation NewEpoch = MakeCursorObservation(1, 1.06, 5);
		if (EpochField == 0) { ++NewEpoch.ObjectEpoch; }
		if (EpochField == 1) { ++NewEpoch.SourceEpoch.BridgeEpoch; }
		if (EpochField == 2) { ++NewEpoch.SourceEpoch.WorldEpoch; }
		if (EpochField == 3) { ++NewEpoch.SourceEpoch.LastAcceptedTeleportSequence; }
		TestTrue(TEXT("Every epoch field resets source-frame ordering"), Sampler.Observe(NewEpoch));
		CheckCursor(*this, Sampler.Sample(1.03, 1.09), 5, TEXT("Epoch boundary discards old object history"));
	}
	Sampler.Reset();
	for (uint64 Index = 0; Index < 40; ++Index)
	{
		Sampler.Observe(MakeCursorObservation(Index, 1 + Index * 0.01, Index * 0.3));
	}
	CheckCursor(*this, Sampler.Sample(1, 1.39), 2.4, TEXT("Fixed 32-entry ring evicts oldest observations"));
	Sampler.Reset();
	TestFalse(TEXT("Reset removes all history"), Sampler.Sample(1, 1).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAnimationCursorPredictionTest,
	"Mattekar.RuntimeContent.AnimationCursor.PredictionAndGaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAnimationCursorPredictionTest::RunTest(const FString&)
{
	CheckReportCadence(*this);
	FAcAnimationCursorSampler Sampler;
	Sampler.Observe(MakeCursorObservation(100, 1, 17.25));
	TestFalse(TEXT("Duplicate source frame cannot refresh time or cursor"),
		Sampler.Observe(MakeCursorObservation(100, 1.09, 25)));
	TestFalse(TEXT("Out-of-order source frame is ignored"), Sampler.Observe(MakeCursorObservation(99, 1.2, 25)));
	TestFalse(TEXT("Out-of-order time is ignored"), Sampler.Observe(MakeCursorObservation(101, 0.9, 25)));
	double Previous = 17.25;
	for (double Now : {1.09, 1.099, 1.101, 1.15, 1.159, 1.161, 1.3})
	{
		const FAcAnimationCursorSampler::FSample Result = Sampler.Sample(Now - 0.060, Now);
		const double Expected = 17.25 + 30 * FMath::Clamp(Now - 0.060 - 1, 0.0, 0.1);
		CheckCursor(*this, Result, Expected, TEXT("100 ms horizon is measured on display time"));
		TestTrue(TEXT("Crossing source-age and display-time horizons cannot rewind"), Result.Cursor >= Previous);
		Previous = Result.Cursor;
	}
	CheckCursor(*this, Sampler.Sample(1.94, 2), 20.25, TEXT("Stale prediction holds its bounded endpoint"));
	Sampler.Observe(MakeCursorObservation(101, 2, 20.25));
	CheckCursor(*this, Sampler.Sample(1.94, 2), 20.25,
		TEXT("Learning a long compatible gap endpoint preserves earlier prediction"));
	CheckCursor(*this, Sampler.Sample(2, 2.06), 20.25, TEXT("Matching resumed sample retains phase"));
	Sampler.Observe(MakeCursorObservation(102, 2.02, 20.85));
	CheckCursor(*this, Sampler.Sample(2.01, 2.07), 20.55, TEXT("Resumed movement interpolates its new bracket"));

	Sampler.Reset();
	Sampler.Observe(MakeCursorObservation(1, 1, 17.25));
	Sampler.Observe(MakeCursorObservation(2, 2, 18));
	CheckCursor(*this, Sampler.Sample(1.94, 2), 20.25, TEXT("Real correction waits for its display timestamp"));
	CheckCursor(*this, Sampler.Sample(2, 2.06), 18, TEXT("Actual source may correct phase backward"));
	TestTrue(TEXT("Gap baseline needs corroboration before predicting again"),
		Sampler.Sample(2.01, 2.07).Mode == FAcAnimationCursorSampler::EMode::Observed);
	Sampler.Reset();
	Sampler.Observe(MakeCursorObservation(1, 1, 17.25));
	Sampler.Observe(MakeCursorObservation(2, 2, 17.25));
	CheckCursor(*this, Sampler.Sample(1.94, 2), 20.25,
		TEXT("Equal cursor after transport gap is a timestamped correction, not a collapsed fresh hold"));
	CheckCursor(*this, Sampler.Sample(2, 2.06), 17.25,
		TEXT("Resumed equal cursor corrects the predicted endpoint at its observed time"));
	Sampler.Reset();
	Sampler.Observe(MakeCursorObservation(1, 1, 17.25));
	FAcAnimationCursorSampler::FObservation DifferentNode = MakeCursorObservation(2, 2, 5);
	++DifferentNode.Generation;
	Sampler.Observe(DifferentNode);
	CheckCursor(*this, Sampler.Sample(1.94, 2), 17.25, TEXT("Different node forbids prediction across a long gap"));

	Sampler.Reset();
	Sampler.Observe(MakeCursorObservation(1, 1, 17.25));
	for (uint64 Index = 2; Index < 20; ++Index)
	{
		const double Time = 1 + Index * 0.02;
		Sampler.Observe(MakeCursorObservation(Index, Time, 17.25));
		CheckCursor(*this, Sampler.Sample(Time + 0.01, Time + 0.01), 17.25,
			TEXT("Fresh held source frames do not perpetually restart prediction"));
	}
	TestFalse(TEXT("Collapsed reports still reject the most recent source-frame duplicate"),
		Sampler.Observe(MakeCursorObservation(19, 1.39, 18)));
	TestFalse(TEXT("Collapsed reports still reject out-of-order source frames"),
		Sampler.Observe(MakeCursorObservation(18, 1.39, 18)));
	Sampler.Observe(MakeCursorObservation(20, 1.4, 17.85));
	CheckCursor(*this, Sampler.Sample(1.41, 1.41), 18.15, TEXT("Actual movement re-enables bounded prediction"));

	FAcAnimationCursorSampler::FObservation Reverse = MakeCursorObservation(1, 1, 17.25);
	Reverse.SignedFps = -30.0;
	Reverse.Flags = AC_PLAYBACK_VALID;
	Sampler.Reset();
	Sampler.Observe(Reverse);
	CheckCursor(*this, Sampler.Sample(1.02, 1.02), 16.65, TEXT("Reverse prediction uses signed rate"));
	Reverse.SourceFrameIndex = 2;
	Reverse.ObservedTime = 1.06;
	Reverse.Cursor = 15.45;
	Sampler.Observe(Reverse);
	CheckCursor(*this, Sampler.Sample(1.03, 1.09), 16.35, TEXT("Reverse brackets interpolate source phase"));
	Reverse = MakeCursorObservation(1, 1, 0.25);
	Reverse.SignedFps = -30.0;
	Reverse.Flags = AC_PLAYBACK_VALID;
	Sampler.Reset();
	Sampler.Observe(Reverse);
	CheckCursor(*this, Sampler.Sample(1.08, 1.08), 0, TEXT("Reverse noncycle endpoint clamps"));
	for (uint32 Flags : {uint32(AC_PLAYBACK_VALID), uint32(AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC)})
	{
		Sampler.Reset();
		FAcAnimationCursorSampler::FObservation Endpoint = MakeCursorObservation(1, 1, 28.5);
		Endpoint.Flags = Flags;
		Sampler.Observe(Endpoint);
		CheckCursor(*this, Sampler.Sample(1.08, 1.08), 29, TEXT("Prediction clamps and cannot infer wrap from CYCLIC"));
	}
	Sampler.Reset();
	Reverse = MakeCursorObservation(1, 1, 17.25);
	Reverse.SignedFps = 0.0;
	Sampler.Observe(Reverse);
	CheckCursor(*this, Sampler.Sample(1.08, 1.08), 17.25, TEXT("Zero-rate node remains held"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAnimationCursorSharedClockTest,
	"Mattekar.RuntimeContent.AnimationCursor.SharedCharacterClock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAnimationCursorSharedClockTest::RunTest(const FString&)
{
	UAcPresentationFrameDomain* Domain = NewObject<UAcPresentationFrameDomain>();
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FMemory::Memzero(*Frame);
	Frame->header.flags = AC_FRAME_IN_WORLD;
	Frame->header.frame_index = 1;
	FAcFrameContextV2 Context;
	Context.Frame = Frame.Get();
	Context.BridgeEpoch = 1;
	Context.PresentationProvider.Provider = Domain;
	Context.CharacterInterpolationDelaySeconds = 0.060;
	FAcAnimationCursorSampler Cursor;
	FAcTransformSampleBufferV1 Motion;
	const auto Observe = [&](uint64 SourceFrame, double Now, double Position, double Phase)
	{
		Frame->header.frame_index = SourceFrame;
		Context.PresentationNowSeconds = Now;
		Domain->TickDomain(Context, 0.016f);
		const double ObservedTime = Context.PresentationFrame().SourceObservationTimeSeconds;
		Motion.Push(FTransform(FQuat::Identity, FVector(Position, 0.0, 0.0)), ObservedTime);
		Cursor.Observe(MakeCursorObservation(SourceFrame, ObservedTime, Phase));
	};
	Observe(1, 1.0, 0.0, 17.25);
	Observe(2, 1.06, 60.0, 19.05);
	Observe(2, 1.09, 60.0, 19.05);
	CheckCursor(*this, Cursor.Sample(Context.CharacterDisplayTimeSeconds(), 1.09), 18.15,
		TEXT("Shared source clock preserves ordinary delayed phase interpolation"));
	TestTrue(TEXT("Root samples the same interpolated source time as phase"),
		FMath::IsNearlyEqual(Motion.Sample(Context.CharacterDisplayTimeSeconds()).GetLocation().X, 30.0, 0.001));
	Observe(3, 1.15, 150.0, 21.75);
	CheckCursor(*this, Cursor.Sample(Context.CharacterDisplayTimeSeconds(), 1.15), 19.95,
		TEXT("A 90 ms source interval keeps existing phase interpolation"));
	TestTrue(TEXT("A 90 ms source interval keeps existing root interpolation"),
		FMath::IsNearlyEqual(Motion.Sample(Context.CharacterDisplayTimeSeconds()).GetLocation().X, 90.0, 0.001));
	for (double Now : {1.22, 1.25, 1.35})
	{
		Observe(3, Now, 150.0, 21.75);
		CheckCursor(*this, Cursor.Sample(Context.CharacterDisplayTimeSeconds(), Now), 21.75,
			TEXT("Duplicate source frames cannot advance phase while the root holds"));
		TestTrue(TEXT("Root and phase hold their newest accepted observation through an underrun"),
			FMath::IsNearlyEqual(Motion.Sample(Context.CharacterDisplayTimeSeconds()).GetLocation().X, 150.0, 0.001));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocalCharacterClockTest,
	"Mattekar.RuntimeContent.AnimationCursor.NativeLocalCharacterClock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocalCharacterClockTest::RunTest(const FString&)
{
	struct FClockFrameProvider final : IAcPresentationFrameProvider
	{
		TSharedPtr<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
			MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();

		TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> GetPresentationFrame() const override
		{
			return Frame;
		}

		TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> GetWorldPresentationContext() const override
		{
			return nullptr;
		}
	};
	constexpr uint32 LocalPlayer = 0x50000001;
	constexpr uint32 RemotePlayer = 0x50000002;
	constexpr double Latest = 1.0 + 1.0 / 30.0;
	FClockFrameProvider Provider;
	Provider.Frame->bNativeSource = true;
	Provider.Frame->PlayerGuid = LocalPlayer;
	Provider.Frame->SourceObservationTimeSeconds = Latest;
	FAcFrameContextV2 Context;
	Context.PresentationProvider.Provider = &Provider;
	Context.CharacterInterpolationDelaySeconds = 0.060;
	Context.PresentationNowSeconds = 1.040;

	FAcTransformSampleBufferV1 Motion;
	Motion.Push(FTransform::Identity, 1.0);
	Motion.Push(FTransform(FQuat::Identity, FVector(30.0, 0.0, 0.0)), Latest);
	FAcAnimationCursorSampler Cursor;
	Cursor.Observe(MakeCursorObservation(1, 1.0, 17.25));
	Cursor.Observe(MakeCursorObservation(2, Latest, 18.25));

	const double LocalTime = Context.CharacterDisplayTimeSeconds(LocalPlayer);
	TestTrue(TEXT("The native local root interpolates close to the newest pose"),
		FMath::IsNearlyEqual(Motion.Sample(LocalTime).GetLocation().X, 21.0, 0.001));
	CheckCursor(*this, Cursor.Sample(LocalTime, Context.PresentationNowSeconds), 17.95,
		TEXT("The local animation advances on the same shorter clock"));
	const double RemoteTime = Context.CharacterDisplayTimeSeconds(RemotePlayer);
	TestTrue(TEXT("Remote players keep the configured delay"), FMath::IsNearlyEqual(RemoteTime, 0.98, 0.001));
	Provider.Frame->bNativeSource = false;
	TestEqual(TEXT("Retail local players use the ordinary delay"), Context.CharacterDisplayTimeSeconds(LocalPlayer), RemoteTime);
	Provider.Frame->bNativeSource = true;
	Context.PresentationNowSeconds = 1.2;
	TestEqual(TEXT("A stalled local source holds at the last coherent observation"),
		Context.CharacterDisplayTimeSeconds(LocalPlayer), Latest);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocalPlayerSmoothingTest,
	"Mattekar.RuntimeContent.AnimationCursor.NativeLocalPlayerSmoothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocalPlayerSmoothingTest::RunTest(const FString&)
{
	struct FSmoothingFrameProvider final : IAcPresentationFrameProvider
	{
		TSharedPtr<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
			MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();

		TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> GetPresentationFrame() const override
		{
			return Frame;
		}

		TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> GetWorldPresentationContext() const override
		{
			return nullptr;
		}
	};
	constexpr uint32 LocalPlayer = 0x50000001;
	constexpr uint32 RemotePlayer = 0x50000002;
	// The native worker steps the player at ~30 Hz on its own clock, a little irregularly; UE draws at 70 Hz and
	// sees a step a few ms after it ran. The player falls at a steady 6 m/s.
	constexpr double SpeedCmPerSecond = 600.0;
	constexpr double StartSeconds = 1.0;
	constexpr double FrameSeconds = 1.0 / 70.0;
	constexpr double PublishLatencySeconds = 0.004;
	const auto SimStepTime = [](int32 Step)
	{
		return StartSeconds + Step / 30.0 + 0.001 * (Step % 4);
	};
	const auto Run = [&](double SmoothingDelaySeconds, TArray<double>& OutFrameSteps)
	{
		FSmoothingFrameProvider Provider;
		Provider.Frame->bNativeSource = true;
		Provider.Frame->PlayerGuid = LocalPlayer;
		FAcFrameContextV2 Context;
		Context.PresentationProvider.Provider = &Provider;
		Context.CharacterInterpolationDelaySeconds = 0.060;
		Context.LocalPlayerSmoothingDelaySeconds = SmoothingDelaySeconds;
		FAcTransformSampleBufferV1 Motion;
		int32 NewestStep = -1;
		TOptional<double> PreviousDrawn;
		for (int32 Frame = 0; Frame < 90; ++Frame)
		{
			const double Now = StartSeconds + Frame * FrameSeconds;
			while (SimStepTime(NewestStep + 1) + PublishLatencySeconds <= Now)
			{
				++NewestStep;
			}
			if (NewestStep < 0)
			{
				continue;
			}
			const double SimTime = SimStepTime(NewestStep);
			Provider.Frame->LocalPlayerSimTimeSeconds = SimTime;
			// The native reader publishes a new source frame every UE frame.
			Provider.Frame->SourceObservationTimeSeconds = Now;
			Context.PresentationNowSeconds = Now;
			const FTransform Pose(FQuat::Identity, FVector(0.0, 0.0, -SpeedCmPerSecond * (SimTime - StartSeconds)));
			Motion.Push(Pose, Context.CharacterSourceTimeSeconds(LocalPlayer));
			const double Drawn = Motion.Sample(Context.CharacterDisplayTimeSeconds(LocalPlayer)).GetLocation().Z;
			// Skip the start-up while the buffer fills.
			if (PreviousDrawn && Now >= StartSeconds + 0.2)
			{
				OutFrameSteps.Add(*PreviousDrawn - Drawn);
			}
			PreviousDrawn = Drawn;
		}
	};

	TArray<double> FaithfulSteps;
	Run(0.0, FaithfulSteps);
	const double Expected = SpeedCmPerSecond * FrameSeconds;
	const int32 UnevenFrames = Algo::CountIf(FaithfulSteps, [Expected](double Step) { return Step < 0.5 * Expected; });
	TestTrue(TEXT("Faithful presentation keeps retail's uneven 30 Hz steps"), UnevenFrames > 0);

	TArray<double> SmoothSteps;
	Run(0.050, SmoothSteps);
	TestTrue(TEXT("Smoothing measured frames"), SmoothSteps.Num() > 40);
	for (const double Step : SmoothSteps)
	{
		if (!TestTrue(FString::Printf(TEXT("Every smoothed frame moves the same distance (%.3f cm, want %.3f)"), Step, Expected),
			FMath::IsNearlyEqual(Step, Expected, 0.05)))
		{
			break;
		}
	}

	FSmoothingFrameProvider Provider;
	Provider.Frame->bNativeSource = true;
	Provider.Frame->PlayerGuid = LocalPlayer;
	Provider.Frame->LocalPlayerSimTimeSeconds = 2.0;
	Provider.Frame->SourceObservationTimeSeconds = 2.010;
	FAcFrameContextV2 Context;
	Context.PresentationProvider.Provider = &Provider;
	Context.CharacterInterpolationDelaySeconds = 0.060;
	Context.LocalPlayerSmoothingDelaySeconds = 0.050;
	Context.PresentationNowSeconds = 2.5;
	TestEqual(TEXT("A stalled sim holds the local player at its newest step"),
		Context.CharacterDisplayTimeSeconds(LocalPlayer), 2.0);
	TestEqual(TEXT("Local samples are stamped with the sim clock"), Context.CharacterSourceTimeSeconds(LocalPlayer), 2.0);
	TestEqual(TEXT("Remote players keep the observation clock"), Context.CharacterSourceTimeSeconds(RemotePlayer), 2.010);
	TestTrue(TEXT("Remote players keep the configured delay"),
		FMath::IsNearlyEqual(Context.CharacterDisplayTimeSeconds(RemotePlayer), 2.010, 0.001));
	Provider.Frame->LocalPlayerSimTimeSeconds = 0.0;
	TestEqual(TEXT("Without a sim clock the local player falls back to the faithful clock"),
		Context.CharacterSourceTimeSeconds(LocalPlayer), 2.010);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAnimationCursorSeamsTest,
	"Mattekar.RuntimeContent.AnimationCursor.SeamsAndInvalidInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAnimationCursorSeamsTest::RunTest(const FString&)
{
	FAcAnimationCursorSampler Sampler;
	for (bool bReverse : {false, true})
	{
		Sampler.Reset();
		FAcAnimationCursorSampler::FObservation Before = MakeCursorObservation(1, 1, bReverse ? 0.4 : 9.6);
		Before.HighFrame = 9;
		Before.SignedFps = bReverse ? -10.0 : 10.0;
		FAcAnimationCursorSampler::FObservation After = Before;
		After.SourceFrameIndex = 2;
		After.ObservedTime = 1.08;
		After.Cursor = bReverse ? 9.6 : 0.4;
		Sampler.Observe(Before);
		Sampler.Observe(After);
		const FAcAnimationCursorSampler::FSample Seam = Sampler.Sample(1.06, 1.08);
		TestTrue(TEXT("Short same-node observed seam can be unwrapped"),
			Seam.Mode == FAcAnimationCursorSampler::EMode::Interpolated);
		CheckCursor(*this, Seam, bReverse ? 9.0 : 0.2, TEXT("Seam pose cursor holds final authored interval"));
		TestTrue(TEXT("Raw source cursor preserves fractional seam phase"),
			FMath::IsNearlyEqual(Seam.RawCursor, bReverse ? 9.8 : 0.2, 0.00001));
		Sampler.Reset();
		After.Cursor = bReverse ? 5.0 : 4.0;
		Sampler.Observe(Before);
		Sampler.Observe(After);
		TestTrue(TEXT("Implausible opposed jump cannot be guessed as a wrap"),
			Sampler.Sample(1.04, 1.08).Mode == FAcAnimationCursorSampler::EMode::Observed);
		TestTrue(TEXT("Ambiguous seam disables prediction"),
			Sampler.Sample(1.09, 1.09).Mode == FAcAnimationCursorSampler::EMode::Observed);
		Sampler.Reset();
		Before.SignedFps = bReverse ? -100.0 : 100.0;
		After.SignedFps = Before.SignedFps;
		Sampler.Observe(Before);
		Sampler.Observe(After);
		TestTrue(TEXT("Half-range possible travel cannot establish a seam"),
			Sampler.Sample(1.04, 1.08).Mode == FAcAnimationCursorSampler::EMode::Observed);
	}
	Sampler.Reset();
	FAcAnimationCursorSampler::FObservation FinalInterval = MakeCursorObservation(1, 1, 29.6);
	Sampler.Observe(FinalInterval);
	TestEqual(TEXT("Observation retains fractional terminal source interval"), Sampler.Sample(1, 1).RawCursor, 29.6);
	TestEqual(TEXT("Prediction does not retract raw terminal interval"), Sampler.Sample(1.05, 1.05).RawCursor, 29.6);
	for (int32 InvalidCase = 0; InvalidCase < 7; ++InvalidCase)
	{
		Sampler.Reset();
		Sampler.Observe(MakeCursorObservation(1, 1, 17.25));
		FAcAnimationCursorSampler::FObservation Invalid = MakeCursorObservation(2, 1.06, 18);
		if (InvalidCase == 0) { Invalid.Cursor = std::numeric_limits<double>::quiet_NaN(); }
		if (InvalidCase == 1) { Invalid.Flags = 0; }
		if (InvalidCase == 2) { Invalid.Flags |= 4; }
		if (InvalidCase == 3) { Invalid.HighFrame = -1; }
		if (InvalidCase == 4) { Invalid.SignedFps = std::numeric_limits<double>::infinity(); }
		if (InvalidCase == 5) { Invalid.AnimationId = 0x02000001; }
		if (InvalidCase == 6) { Invalid.Cursor = 30.0; }
		Sampler.Observe(Invalid);
		TestTrue(TEXT("Invalid future boundary leaves earlier history valid"), Sampler.Sample(1.03, 1.09).IsValid());
		TestFalse(TEXT("Invalid source becomes invalid at its own timestamp"), Sampler.Sample(1.06, 1.09).IsValid());
	}
	TestFalse(TEXT("Future display time is rejected"), Sampler.Sample(2, 1).IsValid());
	TestFalse(TEXT("Non-finite display clock is rejected"),
		Sampler.Sample(1, std::numeric_limits<double>::infinity()).IsValid());
	return true;
}
#endif
