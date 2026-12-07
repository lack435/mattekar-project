#include "AcCreaturePilotRegistration.h"
#include "AcCreaturePilotSetComponent.h"
#include "AcCreatureAppearance.h"
#include "ac_bridge_protocol.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureCorpseScaleTest,
	"AcBridge.CreaturePilot.CorpseScale", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreatureCorpseScaleTest::RunTest(const FString& Parameters)
{
	const FString Catalog = TEXT(R"({"version":4,"replacements":[{"setup_id":"0x020007DD","weenie_class_id":1632,"directory":"robber","corpse_appearance":"f8312c5b361a9103aa9399eb27e1116f11edd2ca","corpse_scale":1.2},{"setup_id":"0x020007DD","weenie_class_id":30490,"directory":"baron","corpse_appearance":"f8312c5b361a9103aa9399eb27e1116f11edd2ca","corpse_scale":1.5}]})");
	TMap<uint64,FAcCreaturePilotRegistration> Rows;
	FString Error;
	if (!TestTrue(TEXT("same appearance at different scales is unambiguous"),AcReadCreaturePilotRegistrations(Catalog,Rows,Error))) { return false; }
	const auto Robber = Rows.FindRef(AcCreaturePilotRegistrationKey(0x020007DD,1632));
	const auto Baron = Rows.FindRef(AcCreaturePilotRegistrationKey(0x020007DD,30490));
	AcObject Corpse{};
	Corpse.object_id = 100; Corpse.setup_id = 0x020007DD; Corpse.cell_id = 1;
	Corpse.weenie_class_id = AcCorpseWeenieClassId; Corpse.scale = 1.2f;
	auto Matches = [&Corpse](uint32 Class, const FAcCreaturePilotRegistration& Row)
	{
		return UAcCreaturePilotSetComponent::Matches(Corpse,Corpse.setup_id,99,Class,
			Row.CorpseAppearance.GetPtrOrNull(),Row.CorpseAppearance.GetPtrOrNull(),Row.CorpseScale);
	};
	TestTrue(TEXT("new corpse matches without a previously seen living object"),Matches(1632,Robber));
	TestFalse(TEXT("same appearance does not select the other scale"),Matches(30490,Baron));
	Corpse.scale = 1.5f;
	TestFalse(TEXT("Baron corpse cannot become robber"),Matches(1632,Robber));
	TestTrue(TEXT("Baron corpse has its own selector"),Matches(30490,Baron));
	Corpse.weenie_class_id = 1632;
	TestTrue(TEXT("living template identity does not depend on scale"),Matches(1632,Robber));
	for (const TCHAR* Invalid : {TEXT("1.2"),TEXT("1.20000001"),TEXT("0"),TEXT("-1"),TEXT("1e100"),TEXT("1e-100"),TEXT("null"),TEXT("true"),TEXT("\"1.5\"")})
	{
		TestFalse(TEXT("overlap or invalid float32 scale rejected"),AcReadCreaturePilotRegistrations(
			Catalog.Replace(TEXT("\"corpse_scale\":1.5"),*(FString(TEXT("\"corpse_scale\":"))+Invalid)),Rows,Error));
		TestTrue(TEXT("failed catalog cannot partially activate"),Rows.IsEmpty());
	}
	TestFalse(TEXT("legacy wildcard overlaps a qualified appearance"),AcReadCreaturePilotRegistrations(
		Catalog.Replace(TEXT(",\"corpse_scale\":1.5"),TEXT("")),Rows,Error));
	const FString Distinct = Catalog.Replace(TEXT("f8312c5b361a9103aa9399eb27e1116f11edd2ca\",\"corpse_scale\":1.5"),
		TEXT("616c49e30db82324e33a72935fcfcd1bb5ca23af\""));
	TestTrue(TEXT("version 4 retains unrelated legacy corpse selectors"),AcReadCreaturePilotRegistrations(Distinct,Rows,Error));
	TestFalse(TEXT("version 3 cannot silently accept scale qualification"),AcReadCreaturePilotRegistrations(
		Catalog.Replace(TEXT("\"version\":4"),TEXT("\"version\":3")),Rows,Error));
	return true;
}
#endif
