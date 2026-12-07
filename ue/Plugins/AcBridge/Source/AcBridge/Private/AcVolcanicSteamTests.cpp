#include "AcVolcanicSteam.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVolcanicSteamRetirementTest,
	"Mattekar.Weather.VolcanicSteamRetirement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVolcanicSteamRetirementTest::RunTest(const FString&)
{
	const FVector A(100, 0, 0), B(200, 0, 0), C(300, 0, 0), D(400, 0, 0);
	TArray<FAcVolcanicSteamVent> Vents;
	AdvanceVolcanicSteamVents(Vents, {A, B, C}, 0.0f);
	AdvanceVolcanicSteamVents(Vents, {A, B, C}, 2.0f);
	AdvanceVolcanicSteamVents(Vents, {C, A, B}, 0.1f);
	TestEqual(TEXT("Distance sorting preserves first vent"), Vents[0].Anchor, A);
	TestEqual(TEXT("Distance sorting preserves last vent"), Vents[2].Anchor, C);
	TestEqual(TEXT("Kept vent remains fully visible"), Vents[0].Visibility, 1.0f);
	AdvanceVolcanicSteamVents(Vents, {D, B, C}, 0.5f);
	TestEqual(TEXT("Retiring vent stays at its old contact"), Vents[0].Anchor, A);
	TestEqual(TEXT("Retiring vent fades instead of snapping"), Vents[0].Visibility, 0.75f);
	AdvanceVolcanicSteamVents(Vents, {D, B, C}, 1.5f);
	TestEqual(TEXT("Replacement occupies retired slot"), Vents[0].Anchor, D);
	TestEqual(TEXT("Replacement begins invisible"), Vents[0].Visibility, 0.0f);
	AdvanceVolcanicSteamVents(Vents, {D, B, C}, 0.5f);
	TestEqual(TEXT("Replacement fades in"), Vents[0].Visibility, 0.25f);
	AdvanceVolcanicSteamVents(Vents, {}, 2.0f);
	TestFalse(TEXT("Missing contacts retire all slots"), Vents.ContainsByPredicate(
		[](const FAcVolcanicSteamVent& V) { return V.bOccupied || V.Visibility != 0.0f; }));
	return true;
}
#endif
