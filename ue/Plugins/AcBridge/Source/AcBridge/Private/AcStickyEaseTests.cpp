#include "AcStickyEase.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/Rotator.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcStickyEaseTest,
	"Mattekar.Mirror.StickyEase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The first swing after the 014132 approach (#7283): the player stands 1.36 m from the drudge; the swing's sticky
// target turns it 38 deg and pulls it 20 cm out to range in one sim step. Smooth Own Movement draws 45 ms behind the
// sim, at 60 Hz here; the sim sticks at 1.0 s, so the drawn path holds the snap at 1.0 s + the delay.
static constexpr double FrameSeconds = 1.0 / 60.0;
static constexpr double DelaySeconds = 0.045;
static constexpr double StickSimSeconds = 1.0;

struct FSwingPath
{
	FVector Location{FVector::ZeroVector};
	double Yaw = 0.0;
};

static FSwingPath SwingPath(double DisplaySeconds)
{
	const bool bSnapped = DisplaySeconds >= StickSimSeconds + DelaySeconds - 0.5 * FrameSeconds;
	return bSnapped ? FSwingPath{FVector(-20.0, 0.0, 50.0), 38.0} : FSwingPath{FVector(0.0, 0.0, 50.0), 0.0};
}

bool FAcStickyEaseTest::RunTest(const FString&)
{
	const FAcStickyEaseTuning Tuning;
	constexpr uint32 Drudge = 0x80001234;

	// The snap: the drawn body turns and steps there over ~0.15 s, never past it, and height follows the path.
	{
		FAcStickyEase Ease;
		double PreviousYaw = 0.0;
		double LargestTurn = 0.0;
		double LargestStep = 0.0;
		FVector Previous{FVector::ZeroVector};
		bool bOvershot = false;
		FAcStickyEasePose AtSettle;
		for (int32 Frame = 0; Frame <= 90; ++Frame)
		{
			const double Now = Frame * FrameSeconds;
			const double SimNow = Now + DelaySeconds;
			const uint32 Sticky = SimNow >= StickSimSeconds ? Drudge : 0;
			const FSwingPath Path = SwingPath(Now);
			const FAcStickyEasePose Pose = Ease.Apply(Path.Location, Path.Yaw, Sticky, SimNow, Now, Tuning);
			TestEqual(TEXT("Height follows the path"), Pose.Location.Z, Path.Location.Z);
			if (Now < StickSimSeconds + DelaySeconds - FrameSeconds)
			{
				TestTrue(TEXT("Before the snap the path is drawn exactly"),
					Pose.Location.Equals(Path.Location) && FMath::IsNearlyEqual(Pose.Yaw, Path.Yaw));
			}
			if (Frame > 0)
			{
				LargestTurn = FMath::Max(LargestTurn, FMath::Abs(Pose.Yaw - PreviousYaw));
				LargestStep = FMath::Max(LargestStep, FVector::Dist(Pose.Location, Previous));
			}
			bOvershot |= Pose.Yaw > 38.01 || Pose.Location.X < -20.01;
			PreviousYaw = Pose.Yaw;
			Previous = Pose.Location;
			if (FMath::IsNearlyEqual(Now, StickSimSeconds + DelaySeconds + 0.15, 0.5 * FrameSeconds))
			{
				AtSettle = Pose;
			}
		}
		TestTrue(FString::Printf(TEXT("No frame turns more than 12 deg (largest %.1f)"), LargestTurn), LargestTurn < 12.0);
		TestTrue(FString::Printf(TEXT("No frame steps more than 7 cm (largest %.1f)"), LargestStep), LargestStep < 7.0);
		TestFalse(TEXT("The spring never carries past the path"), bOvershot);
		TestTrue(FString::Printf(TEXT("0.15 s on, it is within 2 deg (%.1f)"), AtSettle.Yaw), AtSettle.Yaw > 36.0);
		TestTrue(TEXT("0.15 s on, it is within 1 cm"), AtSettle.Location.X < -19.0);
	}

	// Not stuck: a turn as fast as the snap passes straight through.
	{
		FAcStickyEase Ease;
		for (int32 Frame = 0; Frame < 10; ++Frame)
		{
			const double Now = Frame * FrameSeconds;
			const double Yaw = Frame * 38.0;
			const FVector Path(Frame * 20.0, 0.0, 0.0);
			const FAcStickyEasePose Pose = Ease.Apply(Path, Yaw, 0, Now + DelaySeconds, Now, Tuning);
			TestTrue(TEXT("Unstuck motion is drawn exactly"), Pose.Location.Equals(Path) &&
				FMath::IsNearlyZero(FRotator::NormalizeAxis(Pose.Yaw - FRotator::NormalizeAxis(Yaw)), 1e-6));
		}
	}

	// Released: once the sticky step has been drawn past and the spring settles, the path is drawn exactly again, so a
	// turn the player makes after the swing is not softened.
	{
		FAcStickyEase Ease;
		Ease.Apply(FVector::ZeroVector, 0.0, 0, 1.0, 1.0 - DelaySeconds, Tuning);
		Ease.Apply(FVector::ZeroVector, 30.0, Drudge, 1.03, 1.03 - DelaySeconds + FrameSeconds, Tuning);
		double Now = 1.03;
		for (int32 Frame = 0; Frame < 30; ++Frame, Now += FrameSeconds)
		{
			Ease.Apply(FVector::ZeroVector, 30.0, 0, Now + DelaySeconds, Now, Tuning);
		}
		TestTrue(TEXT("The ease settles after release"), Ease.IsSettled());
		const FAcStickyEasePose Turned = Ease.Apply(FVector::ZeroVector, 90.0, 0, Now + DelaySeconds, Now, Tuning);
		TestTrue(TEXT("A turn after release is drawn exactly"), FMath::IsNearlyEqual(Turned.Yaw, 90.0));
	}

	// The camera's use: on the undelayed sim yaw, with the sim clock as the display clock, the frame that sticks is
	// already armed, so the snap that comes with it is eased.
	{
		FAcStickyEase Ease;
		Ease.Apply(FVector::ZeroVector, 0.0, 0, 1.0, 1.0, Tuning);
		const FAcStickyEasePose Pose = Ease.Apply(FVector::ZeroVector, 38.0, Drudge, 1.0 + FrameSeconds, 1.0 + FrameSeconds, Tuning);
		TestTrue(FString::Printf(TEXT("The sticking frame is eased at once (%.1f)"), Pose.Yaw), Pose.Yaw < 12.0);
	}

	// The turn wraps the short way across +-180 deg.
	{
		FAcStickyEase Ease;
		Ease.Apply(FVector::ZeroVector, 170.0, Drudge, 1.0, 1.0, Tuning);
		const FAcStickyEasePose Pose = Ease.Apply(FVector::ZeroVector, -170.0, Drudge, 1.0, 1.0 + FrameSeconds, Tuning);
		TestTrue(FString::Printf(TEXT("Easing from 170 to -170 turns through 180 (%.1f)"), Pose.Yaw),
			Pose.Yaw > 170.0 || Pose.Yaw < -170.0);
	}

	// A jump in the clock, a cut and a zero time constant all draw the path.
	{
		FAcStickyEase Ease;
		Ease.Apply(FVector::ZeroVector, 0.0, Drudge, 1.0, 1.0, Tuning);
		const FVector Far(1000.0, 0.0, 0.0);
		TestTrue(TEXT("A cut is drawn at once"), Ease.Apply(Far, 40.0, Drudge, 1.0, 1.0 + FrameSeconds, Tuning).Location.Equals(Far));
		const FAcStickyEasePose Paused = Ease.Apply(FVector::ZeroVector, 80.0, Drudge, 3.0, 3.0, Tuning);
		TestTrue(TEXT("A jump in the clock restarts on the path"), FMath::IsNearlyEqual(Paused.Yaw, 80.0));
		FAcStickyEaseTuning Off;
		Off.SettleSeconds = 0.0;
		const FAcStickyEasePose Exact = Ease.Apply(FVector::ZeroVector, 120.0, Drudge, 3.0, 3.0 + FrameSeconds, Off);
		TestTrue(TEXT("A zero time constant draws the path"), FMath::IsNearlyEqual(Exact.Yaw, 120.0));
	}
	return true;
}
#endif
