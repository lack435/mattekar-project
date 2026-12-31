#include "AcInstallMove.h"

#include "AcBridgeLog.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

void AcInstallMove::RecordAtNormalClose()
{
	static bool bArmed = false;
	if (bArmed)
	{
		return;
	}
	bArmed = true;
	FCoreDelegates::OnEnginePreExit.AddLambda([]
	{
		// A crash can unwind through the engine's exit too: nobody asked for that one.
		if (IsEngineExitRequested() && !GIsCriticalError)
		{
			RecordPlayed(FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT")));
		}
	});
}

bool AcInstallMove::RecordPlayed(const FString& InstallRoot)
{
	// The same names as in Setup (InstallMove.cs) and the front door (front_door.h).
	if (InstallRoot.IsEmpty() || !IFileManager::Get().FileExists(*(InstallRoot / TEXT("move.json"))))
	{
		return false;
	}
	const bool bWritten = FFileHelper::SaveStringToFile(TEXT("played\n"), *(InstallRoot / TEXT("move.played")));
	UE_LOG(LogAcUi, Log, TEXT("Install: %s that this moved install was played"), bWritten ? TEXT("noted") : TEXT("could not note"));
	return bWritten;
}
