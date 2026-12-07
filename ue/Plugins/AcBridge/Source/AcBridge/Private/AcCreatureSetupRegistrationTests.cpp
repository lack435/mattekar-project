#include "AcCreaturePilotRegistration.h"
#include "AcCreaturePilotSetComponent.h"
#include "AcCreatureAppearance.h"
#include "ac_bridge_protocol.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureSetupRegistrationTest,
	"AcBridge.CreaturePilot.SetupRegistration", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreatureSetupRegistrationTest::RunTest(const FString& Parameters)
{
	// The Robber payload covers the Drudge setup; Slinkers get their own payload and
	// Slaves stay Local.
	const FString Catalog = TEXT(R"({"version":5,"replacements":[)"
		R"({"setup_id":"0x020007DD","directory":"drudge"},)"
		R"({"setup_id":"0x020007DD","weenie_class_id":193,"directory":"slinker","corpse_appearance":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","corpse_scale":1.0},)"
		R"({"setup_id":"0x020007DD","weenie_class_id":1632,"directory":null,"corpse_appearance":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"}]})");
	TMap<uint64,FAcCreaturePilotRegistration> Rows;
	FString Error;
	if (!TestTrue(TEXT("setup row and exceptions parse together"),AcReadCreaturePilotRegistrations(Catalog,Rows,Error))) { return false; }
	TestEqual(TEXT("setup row directory"),Rows.FindRef(AcCreaturePilotRegistrationKey(0x020007DD,0)).Directory,FString(TEXT("drudge")));
	TestTrue(TEXT("null directory stays Local"),Rows.FindRef(AcCreaturePilotRegistrationKey(0x020007DD,1632)).bStaysLocal);
	const TArray<FAcCreaturePilotException> Exceptions = AcCreaturePilotSetupExceptions(Rows,0x020007DD);
	TestEqual(TEXT("both exact rows are the setup row's exceptions"),Exceptions.Num(),2);

	AcObject Creature{};
	Creature.object_id = 100; Creature.setup_id = 0x020007DD; Creature.cell_id = 1; Creature.scale = 1.0f;
	Creature.weenie_class_id = 1464;
	TestFalse(TEXT("Robber falls to the setup row"),UAcCreaturePilotSetComponent::IsExcluded(Creature,Exceptions,nullptr));
	Creature.weenie_class_id = 193;
	TestTrue(TEXT("Slinker belongs to its exception"),UAcCreaturePilotSetComponent::IsExcluded(Creature,Exceptions,nullptr));
	Creature.weenie_class_id = 1632;
	TestTrue(TEXT("Local exception is not the setup row's"),UAcCreaturePilotSetComponent::IsExcluded(Creature,Exceptions,nullptr));

	FSHAHash Slinker, Slave, Robber;
	Slinker.FromString(TEXT("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
	Slave.FromString(TEXT("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"));
	Robber.FromString(TEXT("cccccccccccccccccccccccccccccccccccccccc"));
	Creature.weenie_class_id = AcCorpseWeenieClassId;
	TestTrue(TEXT("corpse waits for its identity"),UAcCreaturePilotSetComponent::IsExcluded(Creature,Exceptions,nullptr));
	TestFalse(TEXT("Robber corpse falls to the setup row"),UAcCreaturePilotSetComponent::IsExcluded(Creature,Exceptions,&Robber));
	TestTrue(TEXT("Slinker corpse belongs to its exception"),UAcCreaturePilotSetComponent::IsExcluded(Creature,Exceptions,&Slinker));
	TestTrue(TEXT("Slave corpse stays Local"),UAcCreaturePilotSetComponent::IsExcluded(Creature,Exceptions,&Slave));
	Creature.scale = 1.3f;
	TestFalse(TEXT("scale-qualified exception leaves other scales to the setup row"),
		UAcCreaturePilotSetComponent::IsExcluded(Creature,Exceptions,&Slinker));
	TestFalse(TEXT("no exceptions keeps the legacy setup-wide claim"),
		UAcCreaturePilotSetComponent::IsExcluded(Creature,{},nullptr));

	// Retail draws several templates in one look: exact rows sharing a payload may share the
	// corpse appearance, and the lowest template claims those corpses.
	const FString Shared = TEXT(R"({"version":5,"replacements":[)"
		R"({"setup_id":"0x02000AAC","directory":"olthoi-worker"},)"
		R"({"setup_id":"0x02000AAC","weenie_class_id":31007,"directory":"olthoi-slasher","corpse_appearance":"dddddddddddddddddddddddddddddddddddddddd"},)"
		R"({"setup_id":"0x02000AAC","weenie_class_id":24271,"directory":"olthoi-slasher","corpse_appearance":"dddddddddddddddddddddddddddddddddddddddd"}]})");
	if (!TestTrue(TEXT("one look may share a payload"),AcReadCreaturePilotRegistrations(Shared,Rows,Error))) { return false; }
	TestTrue(TEXT("lowest template claims the shared look's corpses"),
		AcCreaturePilotClaimsCorpses(Rows,AcCreaturePilotRegistrationKey(0x02000AAC,24271)));
	TestFalse(TEXT("the other leaves them to it"),AcCreaturePilotClaimsCorpses(Rows,AcCreaturePilotRegistrationKey(0x02000AAC,31007)));
	TestFalse(TEXT("one look in two payloads is ambiguous"),
		AcReadCreaturePilotRegistrations(Shared.Replace(TEXT(R"(24271,"directory":"olthoi-slasher")"),TEXT(R"(24271,"directory":"olthoi-slayer")")),Rows,Error));
	// Several templates of one retail look kept Local (Lady Aerfalle and her apprentices): unambiguous.
	const FString LocalLook = Shared.Replace(TEXT(R"("directory":"olthoi-slasher")"),TEXT(R"("directory":null)"));
	TestTrue(TEXT("one look kept Local by several templates"),AcReadCreaturePilotRegistrations(
		LocalLook.Replace(TEXT(R"(24271,"directory":"olthoi-slasher")"),TEXT(R"(24271,"directory":null)")),Rows,Error));
	TestFalse(TEXT("one look Local for one template and a payload for another is ambiguous"),
		AcReadCreaturePilotRegistrations(Shared.Replace(TEXT(R"(24271,"directory":"olthoi-slasher")"),TEXT(R"(24271,"directory":null)")),Rows,Error));

	const FString Setup = TEXT(R"({"setup_id":"0x020007DD","directory":"drudge"},)");
	for (const FString& Invalid : {
		Catalog.Replace(*Setup,TEXT("")),                                         // Local exception without a setup row
		Catalog.Replace(*Setup,*(Setup + Setup)),                                 // two setup rows
		Catalog.Replace(TEXT(R"("directory":"drudge")"),TEXT(R"("directory":null)")), // Local setup row
		Catalog.Replace(TEXT("\"version\":5"),TEXT("\"version\":4")),            // setup rows need version 5
		Catalog.Replace(TEXT("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"),TEXT("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"))})
	{
		TestFalse(TEXT("invalid version 5 catalog rejected"),AcReadCreaturePilotRegistrations(Invalid,Rows,Error));
		TestTrue(TEXT("failed catalog cannot partially activate"),Rows.IsEmpty());
	}
	return true;
}
#endif
