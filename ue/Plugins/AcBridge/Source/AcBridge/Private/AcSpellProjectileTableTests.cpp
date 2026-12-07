#include "AcSpellProjectileTable.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellProjectileTableTest,
	"AcBridge.SpellEffects.ProjectileTable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellProjectileTableTest::RunTest(const FString& Parameters)
{
	// Two looks on one shared carrier Setup, told apart by their emitters; the second has no impact system.
	const FString Json = TEXT(R"({
		"schema": "mattekar.spell-projectiles.v1",
		"looks": [
			{"name": "firebolt", "system": "/Game/Fx/NS_Fire.NS_Fire", "impact_system": "/Game/Fx/NS_FireHit.NS_FireHit",
			 "colour": "#FF0000", "projectiles": [1499], "setups": ["0x0200040D"],
			 "flight": {"0x3200001A": 0, "0x3200001B": 1}, "impact": {"0x32000174": 0.5}},
			{"name": "healthbolt", "system": "/Game/Fx/NS_Health.NS_Health", "setups": ["0x0200040D", "0x02000881"],
			 "flight": {"0x320001E7": 0}}
		]})");
	FAcSpellProjectileTable Table;
	FString Error;
	if (!TestTrue(TEXT("a well-formed table loads"), Table.LoadFromString(Json, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("both looks"), Table.GetLookCount(), 2);
	TestTrue(TEXT("a look is found by its name"), Table.FindLook(TEXT("healthbolt")) == 1 &&
		Table.FindLook(TEXT("nothing")) == INDEX_NONE);
	const FAcSpellProjectileClaim Flight = Table.Classify(0x0200040D, 0x3200001B);
	TestTrue(TEXT("a flight emitter on its Setup is the first look's flight at its level"),
		Flight.Look == 0 && Flight.Phase == EAcSpellProjectilePhase::Flight && Flight.Level == 1.0f);
	const FAcSpellProjectileClaim Impact = Table.Classify(0x0200040D, 0x32000174);
	TestTrue(TEXT("an impact emitter is the impact"), Impact.Look == 0 &&
		Impact.Phase == EAcSpellProjectilePhase::Impact && Impact.Level == 0.5f);
	TestEqual(TEXT("the shared carrier's other emitter is the other look"), Table.Classify(0x0200040D, 0x320001E7).Look, 1);
	TestEqual(TEXT("so is it on that look's second Setup"), Table.Classify(0x02000881, 0x320001E7).Look, 1);
	TestFalse(TEXT("a claimed emitter on another Setup stays retail"), Table.Classify(0x02000881, 0x3200001A).IsClaimed());
	TestTrue(TEXT("a look without an impact system names none"), Table.GetLook(1) &&
		Table.GetLook(1)->ImpactSystemPath.IsEmpty());
	TestTrue(TEXT("a look's colour, linear"), Table.GetLook(0)->bHasColour &&
		Table.GetLook(0)->Colour.Equals(FLinearColor(1.0f, 0.0f, 0.0f, 1.0f)));
	TestFalse(TEXT("a look without one has none"), Table.GetLook(1)->bHasColour);

	// A pair claimed twice, a bad level and a system outside /Game are refused, leaving the table empty.
	const TCHAR* Refused[] = {
		TEXT(R"({"schema": "mattekar.spell-projectiles.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "setups": ["0x0200040D"], "flight": {"0x3200001A": 0}},
			{"name": "b", "system": "/Game/B.B", "setups": ["0x0200040D"], "impact": {"0x3200001A": 0}}]})"),
		TEXT(R"({"schema": "mattekar.spell-projectiles.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "setups": ["0x0200040D"], "flight": {"0x3200001A": 1.5}}]})"),
		TEXT(R"({"schema": "mattekar.spell-projectiles.v1", "looks": [
			{"name": "a", "system": "/Script/A.A", "setups": ["0x0200040D"], "flight": {"0x3200001A": 0}}]})"),
		TEXT(R"({"schema": "mattekar.spell-projectiles.v1", "looks": [
			{"name": "Fire", "system": "/Game/A.A", "setups": ["0x0200040D"]}]})"),
	};
	for (const TCHAR* Bad : Refused)
	{
		FAcSpellProjectileTable Rejected;
		TestFalse(TEXT("a malformed table is refused"), Rejected.LoadFromString(Bad, Error));
		TestEqual(TEXT("and left empty"), Rejected.GetLookCount(), 0);
	}

	return true;
}
#endif
