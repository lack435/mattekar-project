#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicInteriorTable.h"
#include "AcMusicRenderer.h"
#include "AcMusicResidentTable.h"
#include "Misc/AutomationTest.h"

static const TCHAR* const AcMusicResidentInteriors = TEXT(R"json({
  "schema": "mattekar.music.interior-classes.v1",
  "source": {},
  "classes": {"hive": ["0117"]},
  "cells": {}
})json");

// CreatureTypes: 14 Undead and 30 Skeleton (both Undead), 10 Rat, 1 Olthoi, 31 Human (not scored),
// 12 (no music family of its own), 0 the extract's remainder.
static const TCHAR* const AcMusicResidentFixture = TEXT(R"json({
  "schema": "mattekar.music.dungeon-residents.v1",
  "source": {},
  "landblocks": {
    "0001": [{"creature_type": 14, "slots": 30.0}, {"creature_type": 30, "slots": 5.0}, {"creature_type": 10, "slots": 3.0}],
    "0002": [{"creature_type": 14, "slots": 6.0}, {"creature_type": 10, "slots": 4.0}],
    "0003": [{"creature_type": 31, "slots": 50.0}, {"creature_type": 1, "slots": 5.0}],
    "0004": [{"creature_type": 12, "slots": 20.0}],
    "0005": [{"creature_type": 14, "slots": 2.0}],
    "0006": [{"creature_type": 14, "slots": 8.0}, {"creature_type": 0, "slots": 6.0}],
    "0117": [{"creature_type": 1, "slots": 40.0}]
  }
})json");

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicResidentTableTest,
	"Mattekar.Audio.Music.ResidentTableKeepsOnlyDominantFamilies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicResidentTableTest::RunTest(const FString&)
{
	FAcMusicInteriorTable Interiors;
	FAcMusicResidentTable Residents;
	FString Error;
	if (!TestTrue(TEXT("The interior fixture loads"), Interiors.LoadFromString(AcMusicResidentInteriors, Error))
		|| !TestTrue(TEXT("The resident fixture loads"), Residents.LoadFromString(AcMusicResidentFixture, Interiors, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("Undead and skeletons pool into a dominant Undead family"), Residents.Find(0x0001), EAcMusicCreature::Undead);
	TestEqual(TEXT("A 60 percent family is not dominant"), Residents.Find(0x0002), EAcMusicCreature::None);
	TestEqual(TEXT("Humans are not scored: NPCs and outlaws look alike"), Residents.Find(0x0003), EAcMusicCreature::Olthoi);
	TestEqual(TEXT("Types without a family of their own are never a resident"), Residents.Find(0x0004), EAcMusicCreature::None);
	TestEqual(TEXT("Too few slots have no resident"), Residents.Find(0x0005), EAcMusicCreature::None);
	TestEqual(TEXT("The remainder of a mixed dungeon counts against the leader"), Residents.Find(0x0006), EAcMusicCreature::None);
	TestEqual(TEXT("A hive never has a resident"), Residents.Find(0x0117), EAcMusicCreature::None);
	TestEqual(TEXT("An unlisted landblock has none"), Residents.Find(0x0099), EAcMusicCreature::None);
	TestFalse(TEXT("A malformed entry rejects the table"), Residents.LoadFromString(TEXT(R"json({
		"schema": "mattekar.music.dungeon-residents.v1", "landblocks": {"0001": [{"creature_type": 14, "slots": 0.0}]}})json"),
		Interiors, Error));
	TestEqual(TEXT("A rejected table holds nothing"), Residents.Num(), 0);
	TestFalse(TEXT("Another schema is refused"), Residents.LoadFromString(TEXT(R"json({"schema": "x", "landblocks": {}})json"),
		Interiors, Error));
	TestTrue(TEXT("Dungeon classes can have a resident"), CanAcMusicInteriorHaveResident(EAcMusicInterior::Ancient));
	TestFalse(TEXT("The hive cannot"), CanAcMusicInteriorHaveResident(EAcMusicInterior::Hive));
	TestFalse(TEXT("Friendly interiors cannot"), CanAcMusicInteriorHaveResident(EAcMusicInterior::Tavern));
	return true;
}

// Renders 24 bars of a quiet dungeon and reports whether the resident hint sounded, and
// whether a creature voice ever played.
static void RenderAcMusicResidentDungeon(const FAcMusicParameters& Parameters, bool& bOutHint, bool& bOutCreatureVoices)
{
	constexpr int32 Rate = 16000;
	constexpr int32 Chunk = 1000;
	FAcMusicRenderer Renderer(Rate, nullptr);
	Renderer.SetParameters(Parameters);
	TArray<float> Buffer;
	Buffer.SetNumZeroed(Chunk * 2);
	bOutHint = false;
	bOutCreatureVoices = false;
	while (Renderer.GetDiagnostics().Bar < 24)
	{
		Renderer.Render(Buffer.GetData(), Chunk);
		const FAcMusicDiagnostics Diagnostics = Renderer.GetDiagnostics();
		bOutHint |= Diagnostics.bResidentHint;
		bOutCreatureVoices |= Diagnostics.CreatureVoices > 0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicResidentHintTest,
	"Mattekar.Audio.Music.ResidentHintsOnlyWhileNothingIsNear",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicResidentHintTest::RunTest(const FString&)
{
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Interior;
	Parameters.Interior = EAcMusicInterior::Dungeon;
	Parameters.ResidentCreature = EAcMusicCreature::Undead;
	bool bHint = false;
	bool bCreatureVoices = false;
	RenderAcMusicResidentDungeon(Parameters, bHint, bCreatureVoices);
	TestTrue(TEXT("A quiet dungeon hints at its resident"), bHint);
	TestTrue(TEXT("The hint is the resident's cue"), bCreatureVoices);

	FAcMusicParameters Near = Parameters;
	Near.Creature = EAcMusicCreature::Lugian;
	RenderAcMusicResidentDungeon(Near, bHint, bCreatureVoices);
	TestFalse(TEXT("A creature's own cue takes the resident's place"), bHint);

	FAcMusicParameters Threat = Parameters;
	Threat.Danger = 0.9f;
	RenderAcMusicResidentDungeon(Threat, bHint, bCreatureVoices);
	TestFalse(TEXT("A threat silences the resident"), bHint);
	TestFalse(TEXT("So no danger-only voice of the resident's plays"), bCreatureVoices);

	FAcMusicParameters Silent = Parameters;
	Silent.bHostilePresent = true;
	RenderAcMusicResidentDungeon(Silent, bHint, bCreatureVoices);
	TestFalse(TEXT("A silent hostile (a statue, a merwart) sends the resident away too"), bHint);

	FAcMusicParameters Friendly = Parameters;
	Friendly.Interior = EAcMusicInterior::Tavern;
	RenderAcMusicResidentDungeon(Friendly, bHint, bCreatureVoices);
	TestFalse(TEXT("A friendly interior has no resident"), bHint);

	FAcMusicParameters Nobody = Parameters;
	Nobody.ResidentCreature = EAcMusicCreature::None;
	RenderAcMusicResidentDungeon(Nobody, bHint, bCreatureVoices);
	TestFalse(TEXT("A dungeon without a resident is silent of creatures"), bCreatureVoices);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicResidentStepsAsideTest,
	"Mattekar.Audio.Music.ResidentVoicesFadeWhenACreatureArrives",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicResidentStepsAsideTest::RunTest(const FString&)
{
	constexpr int32 Rate = 16000;
	constexpr int32 Chunk = 200;
	FAcMusicParameters Parameters{};
	Parameters.bActive = true;
	Parameters.Biome = EAcMusicBiome::Interior;
	Parameters.Interior = EAcMusicInterior::Dungeon;
	Parameters.ResidentCreature = EAcMusicCreature::Undead;
	// Twins: one keeps the quiet dungeon, the other meets a creature mid-hint.
	FAcMusicRenderer Quiet(Rate, nullptr);
	FAcMusicRenderer Met(Rate, nullptr);
	Quiet.SetParameters(Parameters);
	Met.SetParameters(Parameters);
	TArray<float> Buffer;
	Buffer.SetNumZeroed(Chunk * 2);
	// The Undead hint's first call: a two-second note from the first downbeat.
	while (Met.GetDiagnostics().ResidentVoices == 0 && Met.GetDiagnostics().Bar < 4)
	{
		Quiet.Render(Buffer.GetData(), Chunk);
		Met.Render(Buffer.GetData(), Chunk);
	}
	if (!TestTrue(TEXT("The resident hint sounds"), Met.GetDiagnostics().ResidentVoices > 0))
	{
		return false;
	}
	FAcMusicParameters Creature = Parameters;
	Creature.Creature = EAcMusicCreature::Lugian;
	Met.SetParameters(Creature);
	// Through the next bar line, where the creature's cue takes over, and past the fade.
	const uint64 Bar = Met.GetDiagnostics().Bar;
	while (Met.GetDiagnostics().Bar == Bar)
	{
		Quiet.Render(Buffer.GetData(), Chunk);
		Met.Render(Buffer.GetData(), Chunk);
	}
	for (int32 Step = 0; Step < Rate / 10 / Chunk; ++Step)
	{
		Quiet.Render(Buffer.GetData(), Chunk);
		Met.Render(Buffer.GetData(), Chunk);
	}
	TestTrue(TEXT("Left alone, the resident's note would still ring"), Quiet.GetDiagnostics().ResidentVoices > 0);
	TestEqual(TEXT("A creature's arrival fades the resident's notes"), Met.GetDiagnostics().ResidentVoices, 0);
	return true;
}

#endif
