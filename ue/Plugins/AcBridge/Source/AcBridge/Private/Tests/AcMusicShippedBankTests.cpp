#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicSampleBank.h"
#include "AcMusicTestBank.h"
#include "AcMusicRenderer.h"
#include "AcMusicWorldState.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicShippedCoverageTest,
	"Mattekar.Audio.Music.Samples.ShippedCompositionsAndLayersHaveCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicShippedCoverageTest::RunTest(const FString&)
{
	const TSharedPtr<const FAcMusicSampleBank, ESPMode::ThreadSafe> Bank = LoadAcMusicTestBank(*this);
	if (!Bank)
	{
		return !HasAnyErrors();
	}
	// One calm and one threatened cycle per composition. Rotate the independent
	// creature/player figures during playback to expose uncovered note ranges.
	constexpr int32 Biomes = static_cast<int32>(EAcMusicBiome::Coast) + 1;
	constexpr int32 Regions = static_cast<int32>(EAcMusicRegion::Gharundim);
	constexpr int32 Creatures = AcMusicCreatureCount;
	// The interior biome plays the generic dungeon; the hive and friendly scores follow.
	static constexpr EAcMusicInterior InteriorScores[] = {EAcMusicInterior::Hive, EAcMusicInterior::Friendly};
	constexpr int32 Interiors = UE_ARRAY_COUNT(InteriorScores);
	// The named regions' scores, each in its own key (the Halaetan Isles in E), so every creature
	// cue and danger layer is also checked a tone up.
	static constexpr EAcMusicNamedRegion RegionScores[] = {EAcMusicNamedRegion::ObsidianPlains, EAcMusicNamedRegion::HalaetanIsles,
		EAcMusicNamedRegion::Aerlinthe, EAcMusicNamedRegion::SingularityCaul, EAcMusicNamedRegion::VesayenIsles,
		EAcMusicNamedRegion::MaraeLassel,
		EAcMusicNamedRegion::AsheronsIsle,
		EAcMusicNamedRegion::DarkIsle,
		EAcMusicNamedRegion::AphusLassel,
		EAcMusicNamedRegion::Vissidal,
		EAcMusicNamedRegion::NorthernDirelands};
	constexpr int32 NamedRegions = UE_ARRAY_COUNT(RegionScores);
	// Every family's cue gets a short calm pass and a short threatened pass (two 6/8 bars each).
	// Only families that serve a leader have an accent, so only they are then held for four
	// bars, calm and threatened, so each reaches its accent bar.
	TArray<EAcMusicCreature> ServantFamilies;
	for (int32 Family = 1; Family < Creatures; ++Family)
	{
		if (CanAcMusicCreatureServe(static_cast<EAcMusicCreature>(Family)))
		{
			ServantFamilies.Add(static_cast<EAcMusicCreature>(Family));
		}
	}
	constexpr int32 PassSteps = 12;
	constexpr int32 HoldSteps = 24;
	constexpr int32 CueSteps = 2 * PassSteps * Creatures;
	const int32 Steps = CueSteps + 2 * HoldSteps * ServantFamilies.Num();
	for (int32 Arrangement = 0; Arrangement < Biomes + Regions + Interiors + NamedRegions; ++Arrangement)
	{
		FAcMusicParameters Parameters{};
		Parameters.bActive = true;
		Parameters.bSamplesOnly = true;
		Parameters.TownActivity = 1.0f;
		const bool bRegion = Arrangement >= Biomes && Arrangement < Biomes + Regions;
		Parameters.Region = bRegion ? static_cast<EAcMusicRegion>(Arrangement - Biomes + 1) : EAcMusicRegion::Biome;
		const bool bNamedRegion = Arrangement >= Biomes + Regions + Interiors;
		Parameters.Biome = Arrangement < Biomes ? static_cast<EAcMusicBiome>(Arrangement)
			: bRegion || bNamedRegion ? EAcMusicBiome::Grassland : EAcMusicBiome::Interior;
		if (bNamedRegion)
		{
			Parameters.NamedRegion = RegionScores[Arrangement - Biomes - Regions - Interiors];
		}
		else if (Arrangement >= Biomes + Regions)
		{
			Parameters.Interior = InteriorScores[Arrangement - Biomes - Regions];
		}
		FAcMusicRenderer Renderer(8000, Bank);
		float Buffer[4000]{};
		double Energy = 0.0;
		bool bOnlySamples = true;
		bool bFinite = true;
		bool bHeardCreature = false;
		bool bHeardPlayer = false;
		bool bHeardDanger = false;
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			if (Step < CueSteps)
			{
				const int32 Pass = Step / PassSteps;
				Parameters.Creature = static_cast<EAcMusicCreature>(Pass / 2);
				Parameters.Danger = Pass % 2 == 0 ? 0.0f : 0.8f;
				Parameters.Servant = EAcMusicCreature::None;
			}
			else
			{
				const int32 Hold = (Step - CueSteps) / HoldSteps;
				Parameters.Creature = static_cast<EAcMusicCreature>((Step / 6) % Creatures);
				Parameters.Danger = Hold % 2 == 0 ? 0.0f : 0.8f;
				Parameters.Servant = ServantFamilies[Hold / 2];
			}
			Parameters.Melody = (Step / 6) % 10;
			Parameters.Instrument = static_cast<EAcMusicInstrument>((Step / 6) % 4);
			Renderer.SetParameters(Parameters);
			Renderer.Render(Buffer, 2000);
			const FAcMusicDiagnostics State = Renderer.GetDiagnostics();
			bOnlySamples &= State.ActiveVoices == State.SampleVoices;
			bHeardCreature |= State.CreatureVoices > 0;
			bHeardPlayer |= State.InstrumentVoices > 0;
			bHeardDanger |= State.DangerVoices > 0;
			for (const float Sample : Buffer)
			{
				Energy += Sample * Sample;
				bFinite &= FMath::IsFinite(Sample) && FMath::Abs(Sample) < 1.0f;
			}
		}
		const FString Context = FString::Printf(TEXT("Arrangement %d"), Arrangement);
		TestEqual(Context + TEXT(" has no uncovered sample requests"), Renderer.GetDiagnostics().MissingSamples, uint64(0));
		TestTrue(Context + TEXT(" uses only recordings"), bOnlySamples);
		TestTrue(Context + TEXT(" produces audible finite music"), bFinite && Energy > 1.0);
		TestTrue(Context + TEXT(" includes creature, player and danger voices"), bHeardCreature && bHeardPlayer && bHeardDanger);
	}
	return true;
}
#endif
