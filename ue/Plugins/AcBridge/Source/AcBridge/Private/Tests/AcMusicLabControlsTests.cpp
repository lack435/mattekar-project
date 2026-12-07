#include "AcMusicDomain.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "HAL/IConsoleManager.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLabControlsNormalizationTest,
	"Mattekar.Audio.Music.LabControlsNormalizeAndRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLabControlsNormalizationTest::RunTest(const FString&)
{
	UAcMusicDomain* Domain = NewObject<UAcMusicDomain>();
	const FAcMusicLabControls Original = Domain->GetLabState().Controls;
	IConsoleVariable* Town = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.music.Town"));
	IConsoleVariable* Region = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.music.Region"));
	if (!TestNotNull(TEXT("Town activity can be auditioned"), Town) || !TestNotNull(TEXT("Region can be auditioned"), Region))
	{
		return false;
	}
	const float OriginalTown = Town->GetFloat();
	const int32 OriginalRegion = Region->GetInt();
	Town->Set(1.0f, ECVF_SetByConsole);
	Region->Set(1, ECVF_SetByConsole);
	FAcMusicLabControls Controls{};
	Controls.bEnabled = false;
	Controls.bPreview = true;
	Controls.BiomeOverride = 100;
	Controls.CreatureOverride = -99;
	Controls.DangerOverride = std::numeric_limits<float>::quiet_NaN();
	Controls.Instrument = static_cast<EAcMusicInstrument>(255);
	Controls.Melody = 50;
	Domain->ApplyLabControls(Controls);
	const FAcMusicLabState Changed = Domain->GetLabState();
	TestFalse(TEXT("Playback can be disabled"), Changed.Controls.bEnabled);
	TestTrue(TEXT("Audition can bypass the rendition selection"), Changed.Controls.bPreview);
	TestEqual(TEXT("Biome clamps to the last available treatment"), Changed.Controls.BiomeOverride,
		static_cast<int32>(EAcMusicBiome::Coast));
	TestEqual(TEXT("Negative creature selections normalize to automatic"), Changed.Controls.CreatureOverride, -1);
	TestEqual(TEXT("Nonfinite intensity returns to automatic"), Changed.Controls.DangerOverride, -1.0f);
	TestEqual(TEXT("Instrument stays within the available choices"), Changed.Controls.Instrument, EAcMusicInstrument::Drum);
	TestEqual(TEXT("Figure stays within its range"), Changed.Controls.Melody, 9);
	TestFalse(TEXT("Recording without a live music source is refused"), Domain->SetRecording(true));
	TestFalse(TEXT("A refused recording does not report recording"), Domain->GetLabState().bRecording);
	Domain->ResetLabControls();
	const FAcMusicLabControls Restored = Domain->GetLabState().Controls;
	TestTrue(TEXT("Restore enables playback"), Restored.bEnabled);
	TestFalse(TEXT("Restore respects the player's rendition"), Restored.bPreview);
	TestEqual(TEXT("Restore follows the world biome"), Restored.BiomeOverride, -1);
	TestEqual(TEXT("Restore follows world tension"), Restored.DangerOverride, -1.0f);
	TestEqual(TEXT("Restore follows world creatures"), Restored.CreatureOverride, -1);
	TestEqual(TEXT("Restore stops the local instrument"), Restored.Instrument, EAcMusicInstrument::Off);
	TestEqual(TEXT("Restore also follows automatic town activity"), Town->GetFloat(), -1.0f);
	TestEqual(TEXT("Restore also follows automatic regional identity"), Region->GetInt(), -1);
	Domain->ApplyLabControls(Original);
	Town->Set(OriginalTown, ECVF_SetByConsole);
	Region->Set(OriginalRegion, ECVF_SetByConsole);
	return true;
}
#endif
