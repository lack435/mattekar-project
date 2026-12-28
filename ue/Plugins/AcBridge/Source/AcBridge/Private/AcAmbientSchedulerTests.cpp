#include "AcAmbientScheduler.h"
#include "AcAudioEnvironmentPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	const TCHAR* FixtureJson = TEXT(R"JSON({
  "generator": "datpipe",
  "schema_version": 1,
  "source_region_id": "0x13000000",
  "stb_set_count": 1,
  "descriptor_count": 2,
  "terrain_type_count": 4,
  "scene_type_count": 8,
  "terrain_scene_binding_count": 1,
  "terrain_type_shift": 2,
  "terrain_type_mask": 31,
  "scene_slot_shift": 11,
  "scene_slot_mask": 31,
  "stb_sets": [
    {
      "stb_index": 0,
      "descriptor_count": 2,
      "ambient_sounds": [
        {
          "stb_index": 0,
          "descriptor_index": 0,
          "volume": 0.5,
          "base_chance": 0.0,
          "min_rate": 1.0,
          "max_rate": 1.0,
          "continuous": true,
          "candidate_count": 2,
          "candidates": [
            {"candidate_index": 0, "sound_id": "0x0A000003", "priority": 0.4,
             "probability": 0.0, "volume": 0.8},
            {"candidate_index": 1, "sound_id": "0x0A000001", "priority": 0.4,
             "probability": 1.0, "volume": 0.8}
          ]
        },
        {
          "stb_index": 0,
          "descriptor_index": 1,
          "volume": 0.75,
          "base_chance": 1.0,
          "min_rate": 2.0,
          "max_rate": 4.0,
          "continuous": false,
          "candidate_count": 1,
          "candidates": [
            {"candidate_index": 0, "sound_id": "0x0A000002", "priority": 0.7,
             "probability": 1.0, "volume": 0.5}
          ]
        }
      ]
    }
  ],
  "terrain_scene_bindings": [
    {"terrain_type_index": 3, "scene_slot_index": 5, "scene_type_index": 2,
     "has_ambient": true, "stb_index": 0}
  ]
})JSON");
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAudioEnvironmentPolicyTest,
	"Mattekar.Audio.EnvironmentPolicy.EnclosedInterior",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAudioEnvironmentPolicyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	static_assert(FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape(false));
	static_assert(!FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape(true));
	TestTrue(TEXT("overworld and SeenOutside EnvCells retain exterior soundscape"),
		FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape(false));
	TestFalse(TEXT("enclosed EnvCells suppress terrain ambience and local weather"),
		FAcAudioEnvironmentPolicy::AllowsExteriorSoundscape(true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAmbientSchedulerContractTest,
	"Mattekar.Audio.AmbientScheduler.Contract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAmbientSchedulerContractTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcAmbientScheduler Scheduler;
	FString Error;
	TestTrue(TEXT("fixture loads"), Scheduler.LoadDocument(FixtureJson, Error));
	TestEqual(TEXT("one STB"), Scheduler.GetStbSetCount(), 1);
	TestEqual(TEXT("two descriptors"), Scheduler.GetDescriptorCount(), 2);
	TestEqual(TEXT("one binding"), Scheduler.GetTerrainBindingCount(), 1);
	TestEqual(TEXT("three authored candidate waves"), Scheduler.GetUniqueWaveCount(), 3);

	const uint16 TerrainWord = static_cast<uint16>((3u << 2) | (5u << 11));
	TestEqual(TEXT("terrain bits resolve frozen mapping"), Scheduler.ResolveStbIndex(TerrainWord), 0);
	TestEqual(TEXT("other scene slot is unmapped"),
		Scheduler.ResolveStbIndex(static_cast<uint16>((3u << 2) | (4u << 11))), INDEX_NONE);

	Scheduler.Reset(12345u);
	TArray<FAcAmbientPlayDecision> First;
	TestTrue(TEXT("profile ticks"), Scheduler.TickTerrain(TerrainWord, 10.0, First));
	TestEqual(TEXT("both initially due"), First.Num(), 2);
	if (First.Num() == 2)
	{
		TestTrue(TEXT("first descriptor continuous"), First[0].bContinuous);
		TestNotEqual(TEXT("zero-probability candidate is never selected"),
			First[0].SoundDid, 0x0a000003u);
		TestEqual(TEXT("continuous DID"), First[0].SoundDid, 0x0a000001u);
		TestEqual(TEXT("continuous combined volume"), First[0].Volume, 0.4f);
		TestFalse(TEXT("second descriptor intermittent"), First[1].bContinuous);
		TestEqual(TEXT("intermittent DID"), First[1].SoundDid, 0x0a000002u);
		TestEqual(TEXT("intermittent combined volume"), First[1].Volume, 0.375f);
	}

	TArray<FAcAmbientPlayDecision> TooSoon;
	Scheduler.TickTerrain(TerrainWord, 10.01, TooSoon);
	TestEqual(TEXT("authored intervals suppress early replay"), TooSoon.Num(), 0);

	Scheduler.Reset(12345u);
	TArray<FAcAmbientPlayDecision> Repeat;
	Scheduler.TickTerrain(TerrainWord, 10.0, Repeat);
	TestEqual(TEXT("seeded repeat count"), Repeat.Num(), First.Num());
	if (Repeat.Num() == First.Num() && Repeat.Num() == 2)
	{
		TestEqual(TEXT("seeded placement angle"), Repeat[1].PlacementAngleUnit, First[1].PlacementAngleUnit);
		TestEqual(TEXT("seeded placement radius"), Repeat[1].PlacementRadiusUnit, First[1].PlacementRadiusUnit);
	}

	FString ContinuousCadence = FixtureJson;
	ContinuousCadence.ReplaceInline(
		TEXT("\"max_rate\": 1.0"), TEXT("\"max_rate\": 100.0"),
		ESearchCase::CaseSensitive);
	FAcAmbientScheduler ContinuousScheduler;
	TestTrue(TEXT("continuous cadence fixture loads"),
		ContinuousScheduler.LoadDocument(ContinuousCadence, Error));
	ContinuousScheduler.Reset(12345u);
	TArray<FAcAmbientPlayDecision> ContinuousInitial;
	TArray<FAcAmbientPlayDecision> ContinuousNext;
	ContinuousScheduler.TickTerrain(TerrainWord, 10.0, ContinuousInitial);
	ContinuousScheduler.TickTerrain(TerrainWord, 11.01, ContinuousNext);
	TestTrue(TEXT("continuous descriptors repeat at min_rate"),
		ContinuousNext.ContainsByPredicate([](const FAcAmbientPlayDecision& Decision)
		{
			return Decision.DescriptorIndex == 0 && Decision.bContinuous;
		}));

	FString ZeroInterval = FixtureJson;
	ZeroInterval.ReplaceInline(TEXT("\"min_rate\": 2.0"), TEXT("\"min_rate\": 0.0"));
	ZeroInterval.ReplaceInline(TEXT("\"max_rate\": 4.0"), TEXT("\"max_rate\": 0.0"));
	FAcAmbientScheduler ZeroScheduler;
	TestTrue(TEXT("zero interval fixture loads"), ZeroScheduler.LoadDocument(ZeroInterval, Error));
	ZeroScheduler.Reset(12345u);
	TArray<FAcAmbientPlayDecision> ZeroInitial;
	TArray<FAcAmbientPlayDecision> ZeroNext;
	ZeroScheduler.TickTerrain(TerrainWord, 10.0, ZeroInitial);
	ZeroScheduler.TickTerrain(TerrainWord, 10.0, ZeroNext);
	TestTrue(TEXT("zero authored interval is eligible next tick"),
		ZeroNext.ContainsByPredicate([](const FAcAmbientPlayDecision& Decision)
		{
			return Decision.DescriptorIndex == 1 && !Decision.bContinuous;
		}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAmbientSchedulerRejectsMalformedTest,
	"Mattekar.Audio.AmbientScheduler.RejectsMalformed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAmbientSchedulerRejectsMalformedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcAmbientScheduler Scheduler;
	FString Error;
	FString Bad = FixtureJson;
	Bad.ReplaceInline(TEXT("\"base_chance\": 0.0"), TEXT("\"base_chance\": 0.5"));
	TestFalse(TEXT("continuous descriptor cannot carry nonzero chance"), Scheduler.LoadDocument(Bad, Error));
	TestFalse(TEXT("malformed load leaves scheduler unavailable"), Scheduler.IsLoaded());
	TestTrue(TEXT("valid document can load before a frozen-file failure"),
		Scheduler.LoadDocument(FixtureJson, Error));
	TestFalse(TEXT("missing frozen replacement fails"), Scheduler.LoadFrozenFile(
		TEXT("Z:/mattekar-missing-ambient-profile.json"), Error));
	TestFalse(TEXT("failed frozen reload clears prior scheduler state"), Scheduler.IsLoaded());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAmbientSchedulerWinterTest,
	"Mattekar.Audio.AmbientScheduler.WinterKeepsSettlements",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAmbientSchedulerWinterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// A set that mixes a bed of wildlife with a smithy: Winter keeps the smithy alone, at its own pace and level.
	FString Town = FixtureJson;
	Town.ReplaceInline(TEXT("0x0A000002"), TEXT("0x0A00022C"));
	FAcAmbientScheduler Scheduler;
	FString Error;
	TestTrue(TEXT("mixed set loads"), Scheduler.LoadDocument(Town, Error));
	TestTrue(TEXT("mixed set is a settlement's"), Scheduler.HasSettlementSounds(0));

	const auto Run = [&Scheduler](bool bWinter)
	{
		TArray<FAcAmbientPlayDecision> All;
		Scheduler.Reset(12345u);
		for (int32 Second = 0; Second < 60; ++Second)
		{
			TArray<FAcAmbientPlayDecision> Tick;
			Scheduler.TickStb(0, Second, Tick, bWinter);
			All.Append(Tick);
		}
		return All;
	};
	const TArray<FAcAmbientPlayDecision> Usual = Run(false).FilterByPredicate([](const FAcAmbientPlayDecision& Play)
	{
		return Play.SoundDid == 0x0A00022Cu;
	});
	const TArray<FAcAmbientPlayDecision> Winter = Run(true);
	TestTrue(TEXT("the smithy sounds"), Winter.Num() > 0);
	TestEqual(TEXT("as often as outside Winter"), Winter.Num(), Usual.Num());
	for (const FAcAmbientPlayDecision& Play : Winter)
	{
		TestEqual(TEXT("only the smithy"), Play.SoundDid, 0x0A00022Cu);
		TestEqual(TEXT("at its authored level"), Play.Volume, 0.375f);
	}

	TestTrue(TEXT("wild set loads"), Scheduler.LoadDocument(FixtureJson, Error));
	TestFalse(TEXT("a wild set has no settlement sounds"), Scheduler.HasSettlementSounds(0));
	TestEqual(TEXT("a winter wood stays silent"), Run(true).Num(), 0);
	return true;
}

#endif
