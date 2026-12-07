#include "AcFaithfulMix.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFaithfulMixTest,
	"Mattekar.Audio.Faithful.ClientGainAndBuiltInStereoPanner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFaithfulMixTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestTrue(TEXT("zero dB is unity"),
		FMath::IsNearlyEqual(AcFaithfulMix::GainToLinear(0), 1.0f));
	TestTrue(TEXT("minus six dB follows amplitude conversion"),
		FMath::IsNearlyEqual(AcFaithfulMix::GainToLinear(-600), 0.5011872f, KINDA_SMALL_NUMBER));
	TestTrue(TEXT("gain clamps at minus fifty dB"),
		FMath::IsNearlyEqual(
			AcFaithfulMix::GainToLinear(-6000),
			AcFaithfulMix::GainToLinear(-5000),
			KINDA_SMALL_NUMBER));

	const FVector2f Left = AcFaithfulMix::BuiltInStereoPannerGains(-1500, false);
	const FVector2f Center = AcFaithfulMix::BuiltInStereoPannerGains(0, false);
	const FVector2f Right = AcFaithfulMix::BuiltInStereoPannerGains(1500, false);
	TestTrue(TEXT("full left endpoint"),
		FMath::IsNearlyEqual(Left.X, 1.0f, KINDA_SMALL_NUMBER)
		&& FMath::IsNearlyZero(Left.Y, KINDA_SMALL_NUMBER));
	TestTrue(TEXT("center is equal power"),
		FMath::IsNearlyEqual(Center.X, UE_INV_SQRT_2, KINDA_SMALL_NUMBER)
		&& FMath::IsNearlyEqual(Center.Y, UE_INV_SQRT_2, KINDA_SMALL_NUMBER));
	TestTrue(TEXT("full right endpoint"),
		FMath::IsNearlyZero(Right.X, KINDA_SMALL_NUMBER)
		&& FMath::IsNearlyEqual(Right.Y, 1.0f, KINDA_SMALL_NUMBER));
	TestEqual(TEXT("out-of-range client pan clamps"),
		AcFaithfulMix::BuiltInStereoPannerGains(3000, false), Right);
	TestEqual(TEXT("3D buffers ignore client pan"),
		AcFaithfulMix::BuiltInStereoPannerGains(1500, true), Center);

	const FAcBuiltInStereoSourceGains StereoCenter =
		AcFaithfulMix::BuiltInStereoSourcePannerGains(0, false);
	constexpr float NearSpeakerGain = 0.9238795f;
	constexpr float FarSpeakerGain = 0.3826834f;
	TestTrue(TEXT("centered stereo left emitter keeps the shipped spread"),
		FMath::IsNearlyEqual(StereoCenter.LeftInput.X, NearSpeakerGain, KINDA_SMALL_NUMBER)
		&& FMath::IsNearlyEqual(StereoCenter.LeftInput.Y, FarSpeakerGain, KINDA_SMALL_NUMBER));
	TestTrue(TEXT("centered stereo right emitter keeps the shipped spread"),
		FMath::IsNearlyEqual(StereoCenter.RightInput.X, FarSpeakerGain, KINDA_SMALL_NUMBER)
		&& FMath::IsNearlyEqual(StereoCenter.RightInput.Y, NearSpeakerGain, KINDA_SMALL_NUMBER));
	const FAcBuiltInStereoSourceGains StereoLeft =
		AcFaithfulMix::BuiltInStereoSourcePannerGains(-1500, false);
	const FAcBuiltInStereoSourceGains StereoRight =
		AcFaithfulMix::BuiltInStereoSourcePannerGains(1500, false);
	TestTrue(TEXT("full-left stereo emitters traverse the rear wrap identically"),
		FMath::IsNearlyEqual(StereoLeft.LeftInput.X, NearSpeakerGain, KINDA_SMALL_NUMBER)
		&& FMath::IsNearlyEqual(StereoLeft.LeftInput.Y, FarSpeakerGain, KINDA_SMALL_NUMBER)
		&& StereoLeft.LeftInput.Equals(StereoLeft.RightInput, KINDA_SMALL_NUMBER));
	TestTrue(TEXT("full-right stereo emitters traverse the rear wrap identically"),
		FMath::IsNearlyEqual(StereoRight.LeftInput.X, FarSpeakerGain, KINDA_SMALL_NUMBER)
		&& FMath::IsNearlyEqual(StereoRight.LeftInput.Y, NearSpeakerGain, KINDA_SMALL_NUMBER)
		&& StereoRight.LeftInput.Equals(StereoRight.RightInput, KINDA_SMALL_NUMBER));
	return true;
}

#endif
