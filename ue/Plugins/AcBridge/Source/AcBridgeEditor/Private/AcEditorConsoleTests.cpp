#include "AcBridgeToolset.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "ToolsetRegistry/ToolCallAsyncResultString.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	class FConsoleTestState final
	{
	public:
		explicit FConsoleTestState(FAutomationTestBase& InTest) : Test(InTest)
		{
			PumpCommand = IConsoleManager::Get().RegisterConsoleCommand(
				TEXT("ac.Test.DeferredConsolePump"), TEXT("ExecConsole regression fixture."),
				FConsoleCommandWithOutputDeviceDelegate::CreateLambda([this](FOutputDevice& Output)
				{
					Test.TestFalse(TEXT("Command executes after the request ticker returns"), bRequestTickerActive);
					if (bRequestTickerActive)
					{
						return; // A regression fails the test instead of crashing the editor.
					}
					bInsideCommand = true;
					// Model material baking: pump the core ticker while a command is running.
					FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
					{
						++PumpCount;
						Followup.Reset(UAcBridgeToolset::ExecConsole(TEXT("ac.Test.DeferredConsoleQuiet")));
						Test.TestFalse(TEXT("A request arriving during baking stays pending"), Followup->bIsComplete);
						return false;
					}));
					FTSTicker::GetCoreTicker().Tick(0.0f);
					bInsideCommand = false;
					Output.Log(TEXT("deferred console output"));
				}));
			QuietCommand = IConsoleManager::Get().RegisterConsoleCommand(
				TEXT("ac.Test.DeferredConsoleQuiet"), TEXT("ExecConsole regression fixture."),
				FConsoleCommandDelegate::CreateLambda([this]()
				{
					Test.TestFalse(TEXT("Followup does not execute inside the first command"), bInsideCommand);
					++QuietCount;
				}));
		}

		~FConsoleTestState()
		{
			IConsoleManager::Get().UnregisterConsoleObject(PumpCommand, false);
			IConsoleManager::Get().UnregisterConsoleObject(QuietCommand, false);
		}

		void SubmitFromTicker()
		{
			bRequestTickerActive = true;
			First.Reset(UAcBridgeToolset::ExecConsole(TEXT("ac.Test.DeferredConsolePump")));
			Unknown.Reset(UAcBridgeToolset::ExecConsole(TEXT("ac.Test.NoSuchConsoleCommand2861")));
			Test.TestFalse(TEXT("MCP result stays pending after submission"), First->bIsComplete);
			bRequestTickerActive = false;
		}

		bool CheckCompletion()
		{
			if (!First.IsValid() || !First->bIsComplete || !Followup.IsValid() ||
				!Followup->bIsComplete || !Unknown->bIsComplete)
			{
				if (FPlatformTime::Seconds() < Deadline)
				{
					return false;
				}
				Test.AddError(TEXT("Deferred console requests did not complete within 10 seconds."));
				return true;
			}
			Test.TestTrue(TEXT("Successful command has no error"), First->Error.IsEmpty());
			Test.TestEqual(TEXT("Output survives async dispatch"), First->Value, FString(TEXT("deferred console output")));
			Test.TestEqual(TEXT("No-output command returns ok"), Followup->Value, FString(TEXT("ok")));
			Test.TestFalse(TEXT("Unknown command is an error"), Unknown->Error.IsEmpty());
			Test.TestEqual(TEXT("Core ticker pumped once"), PumpCount, 1);
			Test.TestEqual(TEXT("Queued followup ran exactly once"), QuietCount, 1);
			return true;
		}

	private:
		FAutomationTestBase& Test;
		IConsoleObject* PumpCommand = nullptr;
		IConsoleObject* QuietCommand = nullptr;
		TStrongObjectPtr<UToolCallAsyncResultString> First;
		TStrongObjectPtr<UToolCallAsyncResultString> Followup;
		TStrongObjectPtr<UToolCallAsyncResultString> Unknown;
		double Deadline = FPlatformTime::Seconds() + 10.0;
		int32 PumpCount = 0;
		int32 QuietCount = 0;
		bool bRequestTickerActive = false;
		bool bInsideCommand = false;
	};

	class FWaitForConsoleResults final : public IAutomationLatentCommand
	{
	public:
		explicit FWaitForConsoleResults(const TSharedRef<FConsoleTestState>& InState) : State(InState) {}
		bool Update() override { return State->CheckCompletion(); }

	private:
		TSharedRef<FConsoleTestState> State;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditorConsoleDeferredTest,
	"Mattekar.Editor.Console.DeferredTickerAndCompletion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditorConsoleDeferredTest::RunTest(const FString& Parameters)
{
	UToolCallAsyncResultString* Empty = UAcBridgeToolset::ExecConsole(TEXT(" \t"));
	TestTrue(TEXT("Empty command completes with an error"), Empty->bIsComplete && !Empty->Error.IsEmpty());
	const TSharedRef<FConsoleTestState> State = MakeShared<FConsoleTestState>(*this);
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float)
	{
		State->SubmitFromTicker();
		return false;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FWaitForConsoleResults(State));
	return true;
}

#endif
