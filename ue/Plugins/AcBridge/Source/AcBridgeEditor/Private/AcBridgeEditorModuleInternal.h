#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

DECLARE_LOG_CATEGORY_EXTERN(LogAcBridgeHarness, Log, All);

// Shared internals for the FAcBridgeEditorModule implementation, split across cohesive TUs.
namespace AcBridgeEditorModulePrivate
{
	extern const FName AcBridgeHarnessTabName;

	struct FHarnessRunResult
	{
		FCriticalSection Mutex;
		bool bComplete = false;
		bool bStarted = false;
		int32 ReturnCode = -1;
		FString Label;
		FString StdOut;
		FString StdErr;
	};

	struct FStackRunResult
	{
		FCriticalSection Mutex;
		bool bComplete = false;
		bool bStarted = false;
		int32 ReturnCode = -1;
		FString Command;
		FString Label;
		FString StdOut;
		FString StdErr;
	};

	FString RepoRoot();

	/** True when an injected client bridge has a production section published right now.
	 *  The Synthetic Mirror guard can't rely on GetMirrorStatus alone: the mirror subsystem
	 *  only exists in Game/PIE worlds, so before PIE it reports disconnected even while a
	 *  live client is publishing. */
	bool IsProductionBridgePresent();
}
