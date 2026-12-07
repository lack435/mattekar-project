#include "AcEditorConsole.h"

#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"
#include "AcSurfaceTierSaveHook.h"
#include "Containers/Array.h"
#include "Engine/Engine.h"
#include "IPythonScriptPlugin.h"
#include "Misc/CoreDelegates.h"
#include "Misc/OutputDevice.h"
#include "Misc/Parse.h"
#include "Templates/UnrealTemplate.h"
#include "ToolsetRegistry/ToolCallAsyncResultString.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	struct FPendingConsoleCommand
	{
		FString Command;
		TStrongObjectPtr<UToolCallAsyncResultString> Result;
	};

	class FConsoleOutput final : public FOutputDevice
	{
	public:
		void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (!Output.IsEmpty())
			{
				Output += TEXT("\n");
			}
			Output += Text;
			bFailed |= Verbosity == ELogVerbosity::Error || Verbosity == ELogVerbosity::Fatal;
		}

		const FString& GetText() const { return Output; }
		bool HasFailed() const { return bFailed; }

	private:
		FString Output;
		bool bFailed = false;
	};
}

static TArray<FPendingConsoleCommand> PendingCommands;
static FDelegateHandle EndFrameHandle;
static bool bExecutingCommands = false;

static void ExecuteConsoleCommand(const FString& Command, UToolCallAsyncResultString& Result)
{
	if (!GEngine)
	{
		Result.SetError(TEXT("GEngine not available."));
		return;
	}

	const TCHAR* PythonSource = *Command;
	if (FParse::Command(&PythonSource, TEXT("PY")))
	{
		// The console's PY handler returns 'handled' even when Python fails, and may
		// silently defer until initialization. Use the same executor with its real result.
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (!Python || !Python->IsPythonInitialized())
		{
			Result.SetError(TEXT("Python is not initialized. Wait for the editor to finish starting and retry."));
			return;
		}
		FPythonCommandEx PythonCommand{};
		PythonCommand.Command = PythonSource;
		if (!Python->ExecPythonCommandEx(PythonCommand))
		{
			Result.SetError(PythonCommand.CommandResult.IsEmpty()
				? TEXT("Python command failed; see the editor log.") : PythonCommand.CommandResult);
			return;
		}
		TArray<FString> Output;
		for (const FPythonLogOutputEntry& Entry : PythonCommand.LogOutput)
		{
			Output.Add(Entry.Output);
		}
		// Author the tier sets of the masters the command saved now (issue #4591), so an importer
		// run through the console reports that refresh, and fails with it, in this same call.
		FString TierLog;
		const bool bTiersAuthored = AcSurfaceTierSaveHook::Flush(TierLog);
		if (!TierLog.IsEmpty())
		{
			Output.Add(TierLog);
		}
		const FString Text = FString::Join(Output, TEXT("\n"));
		if (!bTiersAuthored)
		{
			Result.SetError(TEXT("The command ran, but authoring the surface tier sets of the masters it saved "
				"failed:\n") + Text);
			return;
		}
		Result.SetValue(Text.IsEmpty() ? TEXT("ok") : Text);
		return;
	}

	FConsoleOutput Output;
	// Resolve the world when executing: PIE may have ended while the call was queued.
	const bool bHandled = GEngine->Exec(AcBridgeToolsetPrivate::GetActiveWorld(), *Command, Output);
	if (!bHandled || Output.HasFailed())
	{
		Result.SetError(Output.GetText().IsEmpty()
			? FString::Printf(TEXT("Console command was not handled: %s"), *Command) : Output.GetText());
		return;
	}
	Result.SetValue(Output.GetText().IsEmpty() ? TEXT("ok") : Output.GetText());
}

static void DrainConsoleCommands()
{
	if (bExecutingCommands || PendingCommands.IsEmpty())
	{
		return;
	}
	TGuardValue<bool> ExecutingGuard(bExecutingCommands, true);
	// Baking can pump the core ticker and receive more MCP calls. Keep those for the
	// next frame, and never execute commands recursively inside the current command.
	TArray<FPendingConsoleCommand> Commands = MoveTemp(PendingCommands);
	PendingCommands.Reset();
	for (const FPendingConsoleCommand& Pending : Commands)
	{
		ExecuteConsoleCommand(Pending.Command, *Pending.Result);
	}
}

void AcEditorConsole::Initialize()
{
	if (!EndFrameHandle.IsValid())
	{
		// LaunchEngineLoop broadcasts after FTSTicker::Tick has returned. A game-thread
		// task or another ticker callback is not safe: material baking pumps both.
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddStatic(&DrainConsoleCommands);
	}
}

void AcEditorConsole::Shutdown()
{
	FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
	EndFrameHandle.Reset();
	TArray<FPendingConsoleCommand> Commands = MoveTemp(PendingCommands);
	PendingCommands.Reset();
	for (const FPendingConsoleCommand& Pending : Commands)
	{
		Pending.Result->SetError(TEXT("Editor console shut down before the command ran."));
	}
}

UToolCallAsyncResultString* UAcBridgeToolset::ExecConsole(const FString& Command)
{
	UToolCallAsyncResultString* Result = NewObject<UToolCallAsyncResultString>();
	if (!EndFrameHandle.IsValid())
	{
		Result->SetError(TEXT("Editor console is unavailable or shutting down."));
	}
	else if (Command.TrimStartAndEnd().IsEmpty())
	{
		Result->SetError(TEXT("empty command."));
	}
	else
	{
		PendingCommands.Add({Command, TStrongObjectPtr<UToolCallAsyncResultString>(Result)});
	}
	return Result;
}
