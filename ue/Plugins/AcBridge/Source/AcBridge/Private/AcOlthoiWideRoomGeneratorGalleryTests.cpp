#if WITH_DEV_AUTOMATION_TESTS

#include "AcOlthoiWideRoomGeneratorFloors.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "Misc/AutomationTest.h"

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

// Expected values come from CPython 3.14: repr(float), and OlthoiWideRoomSpines/Sanctuary/floor_profiles.py
// mound / bank on the same inputs; exact.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorReprTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.Repr",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorReprTest::RunTest(const FString&)
{
	// The gallery layouts order rows and portals by str() of their float lists, so repr must be CPython's.
	const TPair<double, const TCHAR*> Cases[] = {{0.1, TEXT("0.1")}, {-0.0, TEXT("-0.0")}, {1e-05, TEXT("1e-05")}, {0.0001, TEXT("0.0001")},
		{1e16, TEXT("1e+16")}, {1.5e-07, TEXT("1.5e-07")}, {123456789012345680.0, TEXT("1.2345678901234568e+17")}, {2000.0, TEXT("2000.0")},
		{-0.5068, TEXT("-0.5068")}, {14.799, TEXT("14.799")}, {1.0 / 3.0, TEXT("0.3333333333333333")}};
	for (const TPair<double, const TCHAR*>& Case : Cases)
	{
		TestEqual(FString::Printf(TEXT("repr(%.17g)"), Case.Key), AcOlthoiGeneratorMath::Repr(Case.Key), FString(Case.Value));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorFloorProfilesTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.FloorProfiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorFloorProfilesTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	const auto Expect = [this](const TCHAR* What, double Actual, double Expected)
	{
		if (Actual != Expected) { AddError(FString::Printf(TEXT("%s: %.17g, expected %.17g"), What, Actual, Expected)); }
	};
	Expect(TEXT("mound shoulder"), MoundHeight(120.5, -37.25, 500., 300., .3), 232.2569173838591);
	Expect(TEXT("mound outside"), MoundHeight(-410., 260., 500., 300., .8), -106.00000000000003);
	Expect(TEXT("mound crest"), MoundHeight(0., 0., 500., 300., 0.), 305.0);
	Expect(TEXT("bank free"), BankHeight(-300., 60., .6, .4, 1.), 48.15184856446607);
	Expect(TEXT("bank fading"), BankHeight(470., -120., .6, .9, .25), -3.8352457883149316);
	Expect(TEXT("bank covered"), BankHeight(10., 150., .6, 0., 0.), 86.0);
	return true;
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif

#endif
