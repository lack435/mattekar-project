#include "AcCharacterScreens.h"

#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarCharacterScreens(
	TEXT("ac.CharacterScreens"), 1,
	TEXT("Character select and create built around the character (#9476).\n")
	TEXT(" 0: the old screens\n")
	TEXT(" 1: each character in a scene of their own behind the select screen (the default)"),
	ECVF_Default);

bool AcCharacterScreens::IsEnabled()
{
	return CVarCharacterScreens.GetValueOnGameThread() != 0;
}

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterScreensDefaultTest,
	"Mattekar.UI.PreWorld.CharacterScreens.OnUnlessTurnedOff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterScreensDefaultTest::RunTest(const FString&)
{
	IConsoleVariable& Switch = *CVarCharacterScreens.AsVariable();
	TestEqual(TEXT("the default, whatever the install's channel"), Switch.GetDefaultValue(), FString(TEXT("1")));
	const FString Before = Switch.GetString();
	ON_SCOPE_EXIT
	{
		Switch.SetWithCurrentPriority(*Before);
	};
	Switch.SetWithCurrentPriority(TEXT("0"));
	TestFalse(TEXT("0 gives the old screens"), AcCharacterScreens::IsEnabled());
	Switch.SetWithCurrentPriority(TEXT("1"));
	TestTrue(TEXT("1 gives the new ones"), AcCharacterScreens::IsEnabled());
	return true;
}

#endif
