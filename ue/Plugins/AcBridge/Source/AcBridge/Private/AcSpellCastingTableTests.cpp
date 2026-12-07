#include "AcSpellCastingTable.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellCastingTableTest,
	"AcBridge.SpellEffects.CastingTable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellCastingTableTest::RunTest(const FString& Parameters)
{
	const FString Json = TEXT(R"({
		"schema": "mattekar.spell-casting.v1",
		"system": "/Game/Fx/NS_Windup.NS_Windup",
		"edge_tints": {"white": "#0000FF", "purple": "#FF00FF"},
		"animations": {"0x030005A0": 75},
		"hands": ["0x32000109"],
		"stages": {"0x3200011E": {"stage": 1, "set": "white"}, "0x32000125": {"stage": 10, "set": "white"},
		           "0x320005A6": {"stage": 7, "set": "purple"}}
	})");
	FAcSpellCastingTable Table;
	FString Error;
	if (!TestTrue(TEXT("a well-formed table loads"), Table.LoadFromString(Json, Error)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("the first stage is 0"), Table.Classify(0x3200011Eu).IsStage() && Table.Classify(0x3200011Eu).Stage == 0.0f);
	TestEqual(TEXT("the tenth is 1"), Table.Classify(0x32000125u).Stage, 1.0f);
	TestTrue(TEXT("a purple stage is purple"), Table.Classify(0x320005A6u).bPurple);
	TestTrue(TEXT("a hand emitter is a hand"), Table.Classify(0x32000109u).IsHand());
	TestFalse(TEXT("anything else is not the windup's"), Table.Classify(0x32000001u).IsStage() ||
		Table.Classify(0x32000001u).IsHand());
	TestTrue(TEXT("the purple edge"), Table.GetEdgeTint(true).Equals(FLinearColor(1.0f, 0.0f, 1.0f, 1.0f)));
	TestEqual(TEXT("a windup animation's last frame"), Table.GetWindupFrames(0x030005A0u), 75.0f);
	TestEqual(TEXT("another animation is no windup"), Table.GetWindupFrames(0x0300059Cu), 0.0f);

	const TCHAR* Refused[] = {
		// A stage past the tenth.
		TEXT(R"({"schema": "mattekar.spell-casting.v1", "system": "/Game/A.A", "edge_tints": {"white": "#FFFFFF",
			"purple": "#FFFFFF"}, "animations": {}, "hands": [], "stages": {"0x3200011E": {"stage": 11, "set": "white"}}})"),
		// A hand a stage already claims.
		TEXT(R"({"schema": "mattekar.spell-casting.v1", "system": "/Game/A.A", "edge_tints": {"white": "#FFFFFF",
			"purple": "#FFFFFF"}, "animations": {}, "hands": ["0x3200011E"], "stages": {"0x3200011E": {"stage": 1, "set": "white"}}})"),
		// No animations.
		TEXT(R"({"schema": "mattekar.spell-casting.v1", "system": "/Game/A.A", "edge_tints": {"white": "#FFFFFF",
			"purple": "#FFFFFF"}, "hands": [], "stages": {"0x3200011E": {"stage": 1, "set": "white"}}})"),
		// No edge tints.
		TEXT(R"({"schema": "mattekar.spell-casting.v1", "system": "/Game/A.A", "hands": [],
			"stages": {"0x3200011E": {"stage": 1, "set": "white"}}})"),
	};
	for (const TCHAR* Bad : Refused)
	{
		FAcSpellCastingTable Rejected;
		TestFalse(TEXT("a malformed table is refused"), Rejected.LoadFromString(Bad, Error));
		TestTrue(TEXT("and left empty"), Rejected.GetSystemPath().IsEmpty());
	}
	return true;
}
#endif
