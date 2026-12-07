#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLegacyViewDomain.h"

// #7121: the retail client's frame exists only on the retail backend; native resolves it to its emulation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewSourceResolveTest,
	"Mattekar.OriginalView.SourceResolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewSourceResolveTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Retail keeps the client frame"), AcResolveOriginalViewSource(0, false), 0);
	TestEqual(TEXT("Native shows its emulation instead"), AcResolveOriginalViewSource(0, true), 1);
	TestEqual(TEXT("The emulation stays on native"), AcResolveOriginalViewSource(1, true), 1);
	TestEqual(TEXT("The UI preview stays on native"), AcResolveOriginalViewSource(2, true), 2);
	return true;
}

#endif
