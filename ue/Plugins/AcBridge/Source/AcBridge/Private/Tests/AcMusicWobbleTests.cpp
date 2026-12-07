#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicPitchWobbleTest,
	"Mattekar.Audio.Music.PitchWobbleOscillatesThenSettles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicPitchWobbleTest::RunTest(const FString&)
{
	TestEqual(TEXT("No wobble leaves the playback rate exactly alone"), GetAcMusicPitchWobble(FAcMusicPitchWobble{}, 0.37), 1.0);
	FAcMusicPitchWobble Wobble{};
	Wobble.DepthCents = 50.0f;
	Wobble.RateHz = 5.0f;
	Wobble.DecaySeconds = 0.8f;
	// Through the first two cycles the rate swings both ways around the note.
	double Highest = 1.0;
	double Lowest = 1.0;
	for (double Seconds = 0.0; Seconds < 0.4; Seconds += 0.005)
	{
		const double Ratio = GetAcMusicPitchWobble(Wobble, Seconds);
		Highest = FMath::Max(Highest, Ratio);
		Lowest = FMath::Min(Lowest, Ratio);
	}
	TestTrue(TEXT("The boing rises above the note"), Highest > FMath::Pow(2.0, 30.0 / 1200.0));
	TestTrue(TEXT("and falls below it"), Lowest < FMath::Pow(2.0, -30.0 / 1200.0));
	TestTrue(TEXT("never past its depth"), Highest <= FMath::Pow(2.0, 50.0 / 1200.0) + 1e-9);
	// After about six decay times it is within half a cent of the note.
	double Settled = 0.0;
	for (double Seconds = 5.0; Seconds < 5.5; Seconds += 0.005)
	{
		Settled = FMath::Max(Settled, FMath::Abs(GetAcMusicPitchWobble(Wobble, Seconds) - 1.0));
	}
	TestTrue(TEXT("Then it settles on the note"), Settled < FMath::Pow(2.0, 0.5 / 1200.0) - 1.0);
	FAcMusicPitchWobble Bend{};
	Bend.BendCents = -300.0f;
	TestEqual(TEXT("A bend alone holds the note three semitones down"), GetAcMusicPitchWobble(Bend, 1.0),
		FMath::Pow(2.0, -0.25), 1e-12);
	FAcMusicPitchWobble Scoop{};
	Scoop.ScoopCents = -200.0f;
	Scoop.ScoopSeconds = 0.4f;
	TestEqual(TEXT("A scoop starts a whole tone below"), GetAcMusicPitchWobble(Scoop, 0.0), FMath::Pow(2.0, -200.0 / 1200.0), 1e-12);
	TestEqual(TEXT("halfway up at half its time"), GetAcMusicPitchWobble(Scoop, 0.2), FMath::Pow(2.0, -100.0 / 1200.0), 1e-9);
	TestEqual(TEXT("and lands on the note, never past it"), GetAcMusicPitchWobble(Scoop, 0.5), 1.0);
	return true;
}

#endif
