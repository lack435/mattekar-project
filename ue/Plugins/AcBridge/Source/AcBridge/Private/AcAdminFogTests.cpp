#if WITH_DEV_AUTOMATION_TESTS

#include "AcAdminFog.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAdminFogEaseTest, "AcBridge.Weather.AdminFog.EasesInAndClears",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAdminFogEaseTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Red = 0xFF960000u;
	constexpr uint32 Black = 0xFF000000u;
	constexpr float Frame = 0.1f;
	FAcAdminFog Fog;
	Fog.Advance(0u, false, Frame);
	TestEqual(TEXT("No fog mode has no strength"), Fog.GetStrength(), 0.0f);
	TestTrue(TEXT("No fog mode leaves the light alone"), Fog.GetLightTint() == FLinearColor::White);

	Fog.Advance(Red, false, Frame);
	TestTrue(TEXT("It eases in"), Fog.GetStrength() > 0.0f && Fog.GetStrength() < 0.1f);
	TestTrue(TEXT("It eases in with its own colour"), Fog.GetFogColor().R > Fog.GetFogColor().G);
	for (int32 Index = 0; Index < 50; ++Index)
	{
		Fog.Advance(Red, false, Frame);
	}
	TestEqual(TEXT("It comes in whole"), Fog.GetStrength(), 1.0f);
	TestTrue(TEXT("Its light is red"), Fog.GetLightTint().R > Fog.GetLightTint().B);

	Fog.Advance(0u, false, Frame);
	TestTrue(TEXT("It eases out, still red"), Fog.GetStrength() < 1.0f && Fog.GetStrength() > 0.9f &&
		Fog.GetFogColor().R > Fog.GetFogColor().G);
	for (int32 Index = 0; Index < 50; ++Index)
	{
		Fog.Advance(0u, false, Frame);
	}
	TestEqual(TEXT("A clear leaves nothing"), Fog.GetStrength(), 0.0f);
	TestTrue(TEXT("A clear leaves the light alone"), Fog.GetLightTint() == FLinearColor::White);

	Fog.Advance(Black, true, Frame);
	TestEqual(TEXT("An arrival starts with it whole"), Fog.GetStrength(), 1.0f);
	const FLinearColor Tint = Fog.GetLightTint();
	TestTrue(TEXT("Black fog gives the light no hue and leaves most of it"),
		Tint.R == Tint.G && Tint.G == Tint.B && Tint.R > 0.7f && Tint.R <= 1.0f);
	TestTrue(TEXT("Black fog is not pure black"), Fog.GetFogColor().R > 0.0f);
	return true;
}

#endif
