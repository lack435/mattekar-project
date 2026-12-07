#include "AcMessageShadowDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReader.h"
#include "AcLobbyDomain.h"
#include "AcNativeCharacterData.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterRawSkillTest,
	"Mattekar.UI.OriginalView.CharacterSheet.NativeRawSkill",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterRawSkillTest::RunTest(const FString& Parameters)
{
	// A retained native frame with no retail message shadow and no connection.
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	FAcBridgeReader Reader(Lobby);
	Reader.NativeEpoch = 1;
	Reader.NativeFrame = MakeUnique<AcBridgeFrame>();
	Reader.NativeFrame->header.player_object_id = 42;
	Reader.NativeCharacterData = MakeUnique<FAcNativeCharacterData>();
	Reader.NativeCharacterData->PlayerId = 42;
	AcCore::FPlayerDescriptionQualities& Qualities = Reader.NativeCharacterData->Qualities;
	Qualities.Properties.Integers.Entries[326] = 1; // Jack of All Trades is effective-only.
	Qualities.Skills.Entries[31].AdvancementClass = 2;
	Qualities.Skills.Entries[31].WireVersion = 1;
	UAcMessageShadowDomain* Domain = NewObject<UAcMessageShadowDomain>();
	Domain->BridgeReader = &Reader;
	Domain->bTriedCharacterTables = true;
	Domain->CharacterTables.Emplace();
	AcCore::FSkillFormula Formula;
	Formula.MinimumClass = 1;
	Formula.Formula.Constant = 77;
	Formula.Formula.Divisor = 1;
	Domain->CharacterTables->Qualities.Skills[31] = Formula;
	const TOptional<uint32> Raw = Domain->ReadRawCharacterSkill(42, 31);
	TestTrue(TEXT("native skill raw value is available without a retail shadow"), Raw.IsSet());
	if (Raw)
	{
		TestEqual(TEXT("raw excludes the effective Jack of All Trades bonus"), *Raw, 77u);
	}
	TestFalse(TEXT("another player cannot borrow the local formula inputs"), Domain->ReadRawCharacterSkill(43, 31).IsSet());
	Domain->CharacterTables->Qualities.TrainedExperience = {0, 1000, 2000};
	Qualities.Skills.Entries[31].WireExperienceSpent = 1250;
	TestEqual(TEXT("trained skill meter uses XP within its present rank"),
		Domain->ReadSkillRaiseProgress(42, 31).Get(-1.0f), 0.25f);
	Qualities.Skills.Entries[31].WireExperienceSpent = 2000;
	TestEqual(TEXT("capped skill has an empty next-rank meter"), Domain->ReadSkillRaiseProgress(42, 31).Get(-1.0f), 0.0f);
	TestFalse(TEXT("progress is local-player scoped"), Domain->ReadSkillRaiseProgress(43, 31).IsSet());
	Domain->BridgeReader = nullptr;
	return true;
}

#endif
