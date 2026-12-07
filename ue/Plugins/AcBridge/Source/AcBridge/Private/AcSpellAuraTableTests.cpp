#include "AcSpellAuraTable.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellAuraTableTest,
	"AcBridge.SpellEffects.AuraTable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellAuraTableTest::RunTest(const FString& Parameters)
{
	const FString Json = TEXT(R"({
		"schema": "mattekar.spell-auras.v1",
		"looks": [
			{"name": "attribup", "family": "Attrib Up", "system": "/Game/Fx/NS_Up.NS_Up", "sheen": "/Game/Fx/M_Up.M_Up",
			 "scripts": {"0x3300007A": {"level": 0, "tint": "#FF0000", "tint2": "#00FF00", "accent": "#0000FF", "drift": 90,
			                            "blend": "over"},
			             "0x33000047": {"level": 1, "tint": "#0000FF"}}},
			{"name": "attribdown", "system": "/Game/Fx/NS_Down.NS_Down",
			 "scripts": {"0x33000042": {"level": 0.5, "tint": "#FFFFFF"}}}
		]})");
	FAcSpellAuraTable Table;
	FString Error;
	if (!TestTrue(TEXT("a well-formed table loads"), Table.LoadFromString(Json, Error)))
	{
		AddError(Error);
		return false;
	}
	const FAcSpellAuraClaim Up = Table.Classify(0x33000047u);
	TestTrue(TEXT("a family's script is its look at its level"), Up.Look == 0 && Up.Level == 1.0f);
	TestTrue(TEXT("in its colour's tint, linear"), Up.Tint.Equals(FLinearColor(0.0f, 0.0f, 1.0f, 1.0f)));
	TestTrue(TEXT("its second colour is its first where it has one"), Up.Tint2.Equals(Up.Tint));
	const FAcSpellAuraClaim Varied = Table.Classify(0x3300007Au);
	TestTrue(TEXT("a second colour of its own"), Varied.Tint2.Equals(FLinearColor(0.0f, 1.0f, 0.0f, 1.0f)));
	TestTrue(TEXT("its texture's accent and hue drift"),
		Varied.Accent.Equals(FLinearColor(0.0f, 0.0f, 1.0f, 1.0f)) && FMath::IsNearlyEqual(Varied.HueDrift, UE_HALF_PI));
	TestTrue(TEXT("none where it names none"), Up.Accent.Equals(FLinearColor::Black) && Up.HueDrift == 0.0f);
	TestTrue(TEXT("laid over the picture only where it says so"), Varied.bLaidOver && !Up.bLaidOver);
	TestEqual(TEXT("the other family"), Table.Classify(0x33000042u).Look, 1);
	TestFalse(TEXT("no script claims nothing"), Table.Classify(0).IsClaimed());
	TestFalse(TEXT("an unknown script stays retail"), Table.Classify(0x33000099u).IsClaimed());
	TestEqual(TEXT("found by name"), Table.FindLook(TEXT("attribdown")), 1);
	TestEqual(TEXT("a look's sheen"), Table.GetLook(0)->SheenPath, FString(TEXT("/Game/Fx/M_Up.M_Up")));
	TestTrue(TEXT("a look need not have one"), Table.GetLook(1)->SheenPath.IsEmpty());
	const TArray<TPair<uint32, FAcSpellAuraClaim>> Scripts = Table.GetScripts(0);
	TestTrue(TEXT("a look's scripts in order"), Scripts.Num() == 2 && Scripts[0].Key == 0x33000047u);

	const TCHAR* Refused[] = {
		// One script in two looks.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "scripts": {"0x3300007A": {"level": 0, "tint": "#FFFFFF"}}},
			{"name": "b", "system": "/Game/B.B", "scripts": {"0x3300007A": {"level": 0, "tint": "#FFFFFF"}}}]})"),
		// Not a script id.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "scripts": {"0x3200007A": {"level": 0, "tint": "#FFFFFF"}}}]})"),
		// A tint that is not #RRGGBB.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "scripts": {"0x3300007A": {"level": 0, "tint": "red"}}}]})"),
		// A sheen that is no /Game asset.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "sheen": "M_Sheen",
			 "scripts": {"0x3300007A": {"level": 0, "tint": "#FFFFFF"}}}]})"),
		// A second tint that is not #RRGGBB.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "scripts": {"0x3300007A": {"level": 0, "tint": "#FFFFFF", "tint2": 7}}}]})"),
		// A drift past a quarter turn.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "scripts": {"0x3300007A": {"level": 0, "tint": "#FFFFFF", "drift": 120}}}]})"),
		// A blend that is neither.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": [
			{"name": "a", "system": "/Game/A.A", "scripts": {"0x3300007A": {"level": 0, "tint": "#FFFFFF", "blend": "dark"}}}]})"),
		// No scripts.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": [{"name": "a", "system": "/Game/A.A", "scripts": {}}]})"),
	};
	for (const TCHAR* Bad : Refused)
	{
		FAcSpellAuraTable Rejected;
		TestFalse(TEXT("a malformed table is refused"), Rejected.LoadFromString(Bad, Error));
		TestEqual(TEXT("and left empty"), Rejected.GetLookCount(), 0);
	}
	return true;
}
#endif
