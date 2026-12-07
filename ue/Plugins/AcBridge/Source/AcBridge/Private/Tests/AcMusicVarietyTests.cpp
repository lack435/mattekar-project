#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicRenderer.h"
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicDangerArcTest,
	"Mattekar.Audio.Music.DangerDriveRisesAndBreathesOnlyInLandscapes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicDangerArcTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// A held threat for about a minute: the landscape's tempo climbs to each climax and
	// relaxes in the breath; a town keeps its walking tempo under the same threat.
	for (const EAcMusicRegion Region : {EAcMusicRegion::Biome, EAcMusicRegion::Aluvian})
	{
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.bSamplesOnly = true;
		Parameters.Region = Region;
		Parameters.Danger = 0.8f;
		FAcMusicRenderer Renderer(8000, Bank);
		Renderer.SetParameters(Parameters);
		float Buffer[4000]{};
		int32 Base = 0;
		int32 Fastest = 0;
		int32 SlowestAfterFastest = TNumericLimits<int32>::Max();
		for (int32 Chunk = 0; Chunk < 240; ++Chunk)
		{
			Renderer.Render(Buffer, 2000);
			const int32 Tempo = Renderer.GetDiagnostics().BeatsPerMinute;
			Base = Chunk == 0 ? Tempo : Base;
			if (Tempo > Fastest)
			{
				Fastest = Tempo;
				SlowestAfterFastest = Tempo;
			}
			SlowestAfterFastest = FMath::Min(SlowestAfterFastest, Tempo);
		}
		if (Region == EAcMusicRegion::Biome)
		{
			TestTrue(TEXT("A landscape under threat pushes toward its climax"), Fastest >= Base * 110 / 100);
			TestTrue(TEXT("and eases again in the drive's breath"), SlowestAfterFastest < Fastest);
		}
		else
		{
			TestEqual(TEXT("A town keeps its tempo under threat"), Fastest, Base);
		}
	}
	// Walking from a pushed landscape into a town: the town starts at its own tempo.
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.bSamplesOnly = true;
	Parameters.Danger = 0.8f;
	FAcMusicRenderer Renderer(8000, Bank);
	Renderer.SetParameters(Parameters);
	float Buffer[4000]{};
	int32 Pushed = 0;
	for (int32 Chunk = 0; Chunk < 40; ++Chunk)
	{
		Renderer.Render(Buffer, 2000);
		Pushed = FMath::Max(Pushed, Renderer.GetDiagnostics().BeatsPerMinute);
	}
	Parameters.Region = EAcMusicRegion::Aluvian;
	Renderer.SetParameters(Parameters);
	for (int32 Chunk = 0; Chunk < 8; ++Chunk)
	{
		Renderer.Render(Buffer, 2000);
	}
	TestTrue(TEXT("The landscape was pushed before the town"), Pushed > 80);
	TestEqual(TEXT("The town starts at its own tempo"), Renderer.GetDiagnostics().BeatsPerMinute, 96);
	return true;
}

#endif
