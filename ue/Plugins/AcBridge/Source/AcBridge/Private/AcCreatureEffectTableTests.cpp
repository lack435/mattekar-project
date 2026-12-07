#include "AcCreatureEffectTable.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureEffectTableTest,
	"AcBridge.SpellEffects.CreatureEffectTable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreatureEffectTableTest::RunTest(const FString& Parameters)
{
	// The Dreamslayer's dream-fire, and the Virindi glints dropped: one emitter id serves two setups' looks.
	const FString Json = TEXT(R"({
		"schema": "mattekar.creature-effects.v1",
		"looks": [
			{"name": "virindiglints", "system": "", "tint": "#FFFFFF", "height_cm": 210, "radius_cm": 60,
			 "setups": {"0x020009F6": ["0x320005C1", "0x320005C5"]}},
			{"name": "virindidreamfire", "system": "/Game/Fx/NS_Dream.NS_Dream", "tint": "#3C5CFF", "height_cm": 210, "radius_cm": 60,
			 "setups": {"0x02001A8B": ["0x320005C1", "0x32000A12"]}}
		]})");
	FAcCreatureEffectTable Table;
	FString Error;
	if (!TestTrue(TEXT("a well-formed table loads"), Table.LoadFromString(Json, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("an emitter belongs to its setup's look"), Table.Classify(0x02001A8Bu, 0x32000A12u), 1);
	TestEqual(TEXT("the same emitter on another setup is that setup's look"), Table.Classify(0x020009F6u, 0x320005C1u), 0);
	TestEqual(TEXT("an emitter no setup lists stays retail"), Table.Classify(0x02001A8Bu, 0x320005C5u),
		static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("a setup no look names stays retail"), Table.Classify(0x02000041u, 0x320005C1u),
		static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("an empty system hides only"), Table.GetLook(0)->IsHideOnly());
	TestFalse(TEXT("a system draws"), Table.GetLook(1)->IsHideOnly());
	TestTrue(TEXT("in its tint, linear"), Table.GetLook(1)->Tint.Equals(FLinearColor(FColor::FromHex(TEXT("#3C5CFF")))));
	TestTrue(TEXT("sized to its creature"), Table.GetLook(1)->HeightCm == 210.0f && Table.GetLook(1)->RadiusCm == 60.0f);

	const TCHAR* Refused[] = {
		// One setup and emitter in two looks.
		TEXT(R"({"schema": "mattekar.creature-effects.v1", "looks": [
			{"name": "a", "system": "", "tint": "#FFFFFF", "height_cm": 210, "radius_cm": 60, "setups": {"0x02000001": ["0x32000001"]}},
			{"name": "b", "system": "", "tint": "#FFFFFF", "height_cm": 210, "radius_cm": 60, "setups": {"0x02000001": ["0x32000001"]}}]})"),
		// Not a setup id.
		TEXT(R"({"schema": "mattekar.creature-effects.v1", "looks": [
			{"name": "a", "system": "", "tint": "#FFFFFF", "height_cm": 210, "radius_cm": 60, "setups": {"0x01000001": ["0x32000001"]}}]})"),
		// Not an emitter id.
		TEXT(R"({"schema": "mattekar.creature-effects.v1", "looks": [
			{"name": "a", "system": "", "tint": "#FFFFFF", "height_cm": 210, "radius_cm": 60, "setups": {"0x02000001": ["0x33000001"]}}]})"),
		// A system outside /Game.
		TEXT(R"({"schema": "mattekar.creature-effects.v1", "looks": [
			{"name": "a", "system": "NS_A", "tint": "#FFFFFF", "height_cm": 210, "radius_cm": 60, "setups": {"0x02000001": ["0x32000001"]}}]})"),
		// No creature size.
		TEXT(R"({"schema": "mattekar.creature-effects.v1", "looks": [
			{"name": "a", "system": "", "tint": "#FFFFFF", "setups": {"0x02000001": ["0x32000001"]}}]})"),
		// Another table's schema.
		TEXT(R"({"schema": "mattekar.spell-auras.v1", "looks": []})"),
	};
	for (const TCHAR* Bad : Refused)
	{
		FAcCreatureEffectTable Rejected;
		TestFalse(TEXT("a malformed table is refused"), Rejected.LoadFromString(Bad, Error));
		TestEqual(TEXT("and left empty"), Rejected.GetLookCount(), 0);
	}
	return true;
}
#endif
