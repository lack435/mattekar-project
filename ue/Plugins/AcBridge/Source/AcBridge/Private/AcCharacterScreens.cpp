#include "AcCharacterScreens.h"

#include "AcBridgeLog.h"
#include "AcInstallRelease.h"
#include "MattekarGpuCrashDiagnostics.h"

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"

static TAutoConsoleVariable<int32> CVarCharacterScreens(
	TEXT("ac.CharacterScreens"), 0,
	TEXT("Character select and create built around the character (#9476).\n")
	TEXT(" 0: off, the current screens (the default, the editor included)\n")
	TEXT(" 1: each character in a scene of their own behind the select screen (the test channel's default)"),
	ECVF_Default);

bool AcCharacterScreens::IsEnabled()
{
	return CVarCharacterScreens.GetValueOnGameThread() != 0;
}

bool AcCharacterScreens::ApplyChannelDefault(IConsoleVariable& Variable, const FString& Channel)
{
	return MattekarGpuCrashDiagnostics::ApplyTestChannelDefault(Variable, Channel);
}

void AcCharacterScreens::ApplyStartupDefault()
{
	const TOptional<FAcInstallRelease> Release =
		AcInstallRelease::Find(FPlatformProcess::ExecutablePath(), GIsEditor);
	if (Release.IsSet() && ApplyChannelDefault(*CVarCharacterScreens.AsVariable(), Release->Channel))
	{
		UE_LOG(LogAcBridge, Log, TEXT("The new character screens are on for the test channel (#9476)"));
	}
}

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterScreensDefaultTest,
	"Mattekar.UI.PreWorld.CharacterScreens.OnForTestOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterScreensDefaultTest::RunTest(const FString&)
{
	IConsoleManager& Console = IConsoleManager::Get();
	const TCHAR* const Name = TEXT("Mattekar.Test.CharacterScreens");
	ON_SCOPE_EXIT
	{
		Console.UnregisterConsoleObject(Name, false);
	};
	for (const TCHAR* Channel : {TEXT("test"), TEXT("beta"), TEXT("stable"), TEXT("")})
	{
		const bool bExpectedOn = FCString::Strcmp(Channel, TEXT("test")) == 0;
		IConsoleVariable* Fresh = Console.RegisterConsoleVariable(Name, 0, TEXT("test only"), ECVF_Default);
		if (!TestNotNull(TEXT("registered"), Fresh))
		{
			return false;
		}
		AcCharacterScreens::ApplyChannelDefault(*Fresh, Channel);
		TestEqual(FString::Printf(TEXT("the default on '%s'"), Channel), Fresh->GetInt() != 0, bExpectedOn);
		Fresh->Set(TEXT("0"), ECVF_SetByConsole);
		TestEqual(FString::Printf(TEXT("turned off after the default on '%s'"), Channel), Fresh->GetInt(), 0);
		Console.UnregisterConsoleObject(Name, false);

		for (const int32 PlayerValue : {0, 1})
		{
			IConsoleVariable* Player = Console.RegisterConsoleVariable(Name, 0, TEXT("test only"), ECVF_Default);
			Player->Set(*FString::FromInt(PlayerValue), ECVF_SetBySystemSettingsIni);
			AcCharacterScreens::ApplyChannelDefault(*Player, Channel);
			TestEqual(FString::Printf(TEXT("the player's %d kept on '%s'"), PlayerValue, Channel),
				Player->GetInt(), PlayerValue);
			Console.UnregisterConsoleObject(Name, false);
		}
	}
	return true;
}

#endif
