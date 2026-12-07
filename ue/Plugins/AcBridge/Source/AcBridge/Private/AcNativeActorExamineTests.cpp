#include "AcNativeActorExamine.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderUiEvents.h"
#include "AcNativeUiEvent.h"
#include "Misc/AutomationTest.h"

static FString FindActorExamineValue(const FAcUiAppraisalEvent& Event, uint8 Kind, const TCHAR* Label = TEXT(""))
{
	const FAcUiExamineTextEntry* Entry = Event.Examine.FindByPredicate([Kind, Label](const FAcUiExamineTextEntry& Candidate)
	{
		return Candidate.Kind == Kind && Candidate.Label == Label;
	});
	return Entry ? Entry->Value : FString();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeActorExamineTest, "Mattekar.UI.TargetHud.NativeActorExamine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeActorExamineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcNativeAppraisal Actor;
	Actor.Name = TEXT("+Fixture");
	Actor.AllegianceRankTitle = TEXT("Jinin");
	Actor.ItemType = 0x10u;
	Actor.DescriptionFlags = 0x2000000u;
	Actor.Profile.Creature.emplace();
	Actor.Profile.WireSuccess = 1;
	Actor.Profile.WireMask = 0x4000;
	Actor.Profile.Integers.Entries = {{30, 1}, {261, 14}, {307, 5}, {308, 3}, {316, 11}};
	Actor.Profile.Strings.Entries[47].Text = "Cragstone";
	Actor.Profile.BaseArmor = {0, 240, 240, 240, 0, 0, 240, 0, 370};

	FAcUiAppraisalEvent Character;
	AcProjectNativeActorExamine(Actor, Character);
	TestTrue(TEXT("The profession ID selects the character page"), Character.bCharacterTitle);
	TestTrue(TEXT("The native event publishes its examine text"), (Character.Flags & AC_APPRAISAL_HAS_EXAMINE_TEXT) != 0);
	TestEqual(TEXT("An available rank title prefixes the name"), FindActorExamineValue(Character, AC_UI_EXAMINE_TITLE),
		FString(TEXT("Jinin +Fixture")));
	TestEqual(TEXT("The installed catalog names the title ID"), FindActorExamineValue(Character, AC_UI_EXAMINE_PROFESSION),
		FString(TEXT("Wayfarer")));
	TestEqual(TEXT("Player-killer status comes from the public flags"), FindActorExamineValue(Character, AC_UI_EXAMINE_PK_STATUS),
		FString(TEXT("Player Killer Lite")));
	TestEqual(TEXT("A sworn character shows the allegiance name"), FindActorExamineValue(Character, AC_UI_EXAMINE_ALLEGIANCE),
		FString(TEXT("Cragstone")));
	TestEqual(TEXT("The head, chest and groin are grouped in wire order"),
		FindActorExamineValue(Character, AC_UI_EXAMINE_LINE, TEXT("Head/Chest/Groin")), FString(TEXT("AL: 0/240/240")));
	TestEqual(TEXT("The last armor row keeps its real zero"),
		FindActorExamineValue(Character, AC_UI_EXAMINE_LINE, TEXT("Thigh/Shin/Foot")), FString(TEXT("AL: 240/0/370")));
	TestEqual(TEXT("The damage rating has the stock wording"),
		FindActorExamineValue(Character, AC_UI_EXAMINE_LINE, TEXT("Dmg/CritDmg")), FString(TEXT("Rating: 5/0")));
	TestTrue(TEXT("The resistance pair has its own row"), Character.Examine.ContainsByPredicate([](const FAcUiExamineTextEntry& Entry)
	{
		return Entry.Kind == AC_UI_EXAMINE_LINE && Entry.Label == TEXT("Dmg/CritDmg") && Entry.Value == TEXT("Resist: 3/11");
	}));

	Actor.Profile.Integers.Entries.erase(261);
	Actor.Profile.Strings.Entries[5].Text = "Herald";
	Actor.Profile.Strings.Entries[52].Text = "Item Title";
	Actor.Profile.WireMask = 0;
	Actor.AllegianceRankTitle.Reset();
	FAcUiAppraisalEvent Npc;
	AcProjectNativeActorExamine(Actor, Npc);
	TestTrue(TEXT("An NPC's profession also selects the character page"), Npc.bCharacterTitle);
	TestEqual(TEXT("The NPC uses its own profession"), FindActorExamineValue(Npc, AC_UI_EXAMINE_PROFESSION),
		FString(TEXT("Herald")));
	TestTrue(TEXT("Without a rank title the character headline falls back to the name"),
		FindActorExamineValue(Npc, AC_UI_EXAMINE_TITLE).IsEmpty());
	TestTrue(TEXT("No armor block means no armor row"),
		FindActorExamineValue(Npc, AC_UI_EXAMINE_LINE, TEXT("Head/Chest/Groin")).IsEmpty());

	Actor.Profile.Strings.Entries.erase(5);
	Actor.Profile.Integers.Entries[2] = 13;
	Actor.Profile.WireSuccess = 0;
	FAcUiAppraisalEvent FailedCreature;
	AcProjectNativeActorExamine(Actor, FailedCreature);
	TestFalse(TEXT("A Golem uses the creature page"), FailedCreature.bCharacterTitle);
	TestEqual(TEXT("Failure still names the observed species"), FindActorExamineValue(FailedCreature, AC_UI_EXAMINE_SPECIES),
		FString(TEXT("Golem")));
	TestEqual(TEXT("Failure supplies no character or rating entries"), FailedCreature.Examine.Num(), 1);
	return true;
}

#endif
