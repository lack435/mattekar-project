#if WITH_DEV_AUTOMATION_TESTS

#include "AcLastPress.h"

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLastPressTest, "Mattekar.Input.LastPress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLastPressTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcLastPress Press;
	TestEqual(TEXT("nothing pressed yet"), Press.Describe(1.0), FString(TEXT("no press yet")));
	Press.Note(EKeys::LeftMouseButton, false, false, 1.0);
	Press.Note(EKeys::LeftMouseButton, false, true, 1.2);
	TestEqual(TEXT("a double click is the second press"), Press.Describe(1.25),
		FString(TEXT("press 2: LeftMouseButton, double click, 0.05 s ago")));
	Press.Note(EKeys::F, false, false, 2.0);
	Press.Note(EKeys::F, true, false, 2.5);
	Press.Note(EKeys::F, true, false, 2.6);
	TestEqual(TEXT("a held key's repeats keep its press"), Press.Describe(2.6),
		FString(TEXT("press 3: F, held, repeat 2, 0.60 s ago")));
	Press.Note(EKeys::G, false, false, 2.7);
	Press.Note(EKeys::F, true, false, 2.8);
	TestEqual(TEXT("an older key still held is no new press"), Press.Describe(2.8), FString(TEXT("press 4: G, 0.10 s ago")));
	Press.Note(EKeys::F, false, false, 3.0);
	TestEqual(TEXT("pressed again it is a new press"), Press.Describe(3.0), FString(TEXT("press 5: F, 0.00 s ago")));
	return true;
}

#endif
