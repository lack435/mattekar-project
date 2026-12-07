#include "AcLobbyDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLoginLobbyBackendScenarioTest,
	"Mattekar.Lobby.Scenario.BackendBeforeLogin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLoginLobbyBackendScenarioTest::RunTest(const FString&)
{
	// Backend selection is a launch option, not an in-session lobby checkbox.
	const FString Previous = FCommandLine::Get();
	ON_SCOPE_EXIT { FCommandLine::Set(*Previous); };
	FCommandLine::Set(TEXT("-MattekarBackend=retail"));
	TestFalse(TEXT("the retail choice selects the retail login route"), UAcLobbyDomain::IsNativeBackendRequested());
	FCommandLine::Set(TEXT("-MattekarBackend=NaTiVe"));
	TestTrue(TEXT("switching before login selects native case-insensitively"), UAcLobbyDomain::IsNativeBackendRequested());
	FCommandLine::Set(TEXT("-MattekarBackend=retail"));
	TestFalse(TEXT("switching back does not retain the previous backend"), UAcLobbyDomain::IsNativeBackendRequested());
	return true;
}

#endif
