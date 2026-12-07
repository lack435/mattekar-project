#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicReverb.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicReverbTailTest,
	"Mattekar.Audio.Music.ReverbRingsDecaysAndSpreads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicReverbTailTest::RunTest(const FString&)
{
	constexpr int32 Rate = 16000;
	FAcMusicReverb Hall(Rate);
	double Early = 0.0;
	double Late = 0.0;
	double Difference = 0.0;
	bool bFinite = true;
	for (int32 Frame = 0; Frame < Rate * 4; ++Frame)
	{
		float Left = 0.0f;
		float Right = 0.0f;
		Hall.Process(Frame == 0 ? 1.0f : 0.0f, Left, Right);
		bFinite &= FMath::IsFinite(Left) && FMath::IsFinite(Right) && FMath::Abs(Left) < 1.0f;
		const double Energy = Left * Left + Right * Right;
		if (Frame < Rate / 2)
		{
			Early += Energy;
		}
		else if (Frame >= Rate * 3)
		{
			Late += Energy;
		}
		Difference += FMath::Square(Left - Right);
	}
	TestTrue(TEXT("an impulse rings"), Early > 1e-4);
	TestTrue(TEXT("the tail decays (about 60 dB in two seconds)"), Late < Early * 1e-3);
	TestTrue(TEXT("the two sides differ"), Difference > Early * 0.1);
	TestTrue(TEXT("output stays finite and bounded"), bFinite);
	return true;
}
#endif
