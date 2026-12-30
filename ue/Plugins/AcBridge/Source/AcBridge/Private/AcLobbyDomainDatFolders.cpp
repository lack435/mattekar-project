#include "AcLobbyDomain.h"

#include "AcBridgeLog.h"
#include "AcLobbyScreen.h"
#include "AcWaitingFolders.h"
#include "Async/Async.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

// The lobby's DAT folder upkeep: the installed Setup's stamp check before a login, and the hand-off of a folder
// with no prepared content to that Setup (#8020). The game never generates content itself.

/** A directory as one quoted Windows argument: a separator before the closing quote would escape it (a drive root
 * such as C:\), so such a path ends in "." instead. */
static FString AcQuotableDirectory(FString Directory)
{
	FPaths::NormalizeDirectoryName(Directory);
	if (Directory.EndsWith(TEXT("/")) || Directory.EndsWith(TEXT("\\")))
	{
		Directory += TEXT(".");
	}
	return Directory;
}

FString UAcLobbyDomain::FindInstalledSetup()
{
#if PLATFORM_WINDOWS
	const FString InstallRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT"));
	FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeDirectoryName(Project);
	const FString Version = FPaths::GetPath(FPaths::GetPath(Project));
	const FString Setup = Version / TEXT("setup/MattekarSetup.exe");
	if (InstallRoot.IsEmpty() || !FPaths::IsUnderDirectory(Version, InstallRoot / TEXT("versions")) ||
		!FPaths::FileExists(Setup))
	{
		return FString();
	}
	return Setup;
#else
	return FString();
#endif
}

void UAcLobbyDomain::OfferPrepareDatFolder(const FString& DatDirectory)
{
	// Only a stamp check the installed Setup ran gets here, so that Setup is there to prepare the folder.
	FAcLobbyStatusMessage Message;
	Message.Headline = NSLOCTEXT("MattekarLobby", "PrepareDatFolderOfferHead", "This data folder isn't prepared");
	Message.Detail = NSLOCTEXT("MattekarLobby", "PrepareDatFolderOfferDetail",
		"Choose Prepare Now to prepare it in Mattekar Setup.");
	Message.Action = EAcLobbyStatusAction::PrepareDataFolder;
	SetStatus(Message, EAcUiTone::Negative);
	PrepareDatDirectory = DatDirectory;
}

bool UAcLobbyDomain::CanPrepareDatFolder() const
{
	return !PrepareDatDirectory.IsEmpty() && !PrepareProcess.IsValid() && !bCheckingDatStamps &&
		Phase == EAcLobbyPhase::Idle;
}

bool UAcLobbyDomain::PrepareDatFolder()
{
	const FString Setup = FindInstalledSetup();
	if (!CanPrepareDatFolder() || Setup.IsEmpty())
	{
		return false;
	}
	const FString FolderDirectory = PrepareDatDirectory;
	const FString Arguments = FString::Printf(TEXT("--prepare-dat-folder \"%s\""), *AcQuotableDirectory(FolderDirectory));
	// Setup's own window shows the progress; the game waits for its exit code (0: prepared).
	PrepareProcess = FPlatformProcess::CreateProc(*Setup, *Arguments, false, false, false, nullptr, 0,
		*FPaths::GetPath(Setup), nullptr);
	if (!PrepareProcess.IsValid())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: Mattekar Setup did not start to prepare %s"), *FolderDirectory);
		FAcLobbyStatusMessage Message;
		Message.Headline = NSLOCTEXT("MattekarLobby", "PrepareSetupFailedHead", "Mattekar Setup didn't start");
		Message.Detail = NSLOCTEXT("MattekarLobby", "PrepareSetupFailedDetail",
			"Run Mattekar Setup to prepare this game data folder.");
		SetStatus(Message, EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	UE_LOG(LogAcUi, Log, TEXT("Lobby: Mattekar Setup is preparing %s"), *FolderDirectory);
	SetStatus(NSLOCTEXT("MattekarLobby", "PreparingDatFolder", "Mattekar Setup is preparing this DAT folder."),
		EAcUiTone::Normal);
	PreparingDatDirectory = FolderDirectory;
	Broadcast();
	return true;
}

void UAcLobbyDomain::TickPrepareDatFolder()
{
	if (!PrepareProcess.IsValid() || FPlatformProcess::IsProcRunning(PrepareProcess))
	{
		return;
	}
	int32 ExitCode = 1;
	const bool bExited = FPlatformProcess::GetProcReturnCode(PrepareProcess, &ExitCode);
	FPlatformProcess::CloseProc(PrepareProcess);
	UE_LOG(LogAcUi, Log, TEXT("Lobby: Mattekar Setup exited %d after preparing %s"), ExitCode, *PreparingDatDirectory);
	FinishPrepareDatFolder(PreparingDatDirectory, bExited && ExitCode == 0);
}

void UAcLobbyDomain::FinishPrepareDatFolder(const FString& DatDirectory, bool bPrepared)
{
	PreparingDatDirectory.Reset();
	if (bPrepared)
	{
		// Play reads the folder's prepared slot afresh (SelectSessionContent), so no restart is needed.
		SetStatus(NSLOCTEXT("MattekarLobby", "PreparedDatFolder", "This DAT folder is ready. Press Play."),
			EAcUiTone::Positive);
	}
	else
	{
		FAcLobbyStatusMessage Message;
		Message.Headline = NSLOCTEXT("MattekarLobby", "PrepareDatFolderUnfinishedHead",
			"Mattekar Setup didn't finish preparing this folder");
		Message.Detail = NSLOCTEXT("MattekarLobby", "PrepareDatFolderUnfinishedDetail",
			"Choose Prepare Now to try again.");
		Message.Action = EAcLobbyStatusAction::PrepareDataFolder;
		SetStatus(Message, EAcUiTone::Negative);
		PrepareDatDirectory = DatDirectory;
	}
	Broadcast();
}

bool UAcLobbyDomain::RefreshDatStamps(const FString& DatDirectory, const FString& ServerId, const FString& AccountId)
{
#if PLATFORM_WINDOWS
	const FString Setup = FindInstalledSetup();
	if (Setup.IsEmpty())
	{
		return false;
	}
	const FString Arguments = FString::Printf(TEXT("--refresh-dat-stamps \"%s\""), *AcQuotableDirectory(DatDirectory));
	bCheckingDatStamps = true;
	SetStatus(NSLOCTEXT("MattekarLobby", "CheckingDatStamps", "Checking game data..."), EAcUiTone::Normal);
	const TWeakObjectPtr<UAcLobbyDomain> WeakThis(this);
	Async(EAsyncExecution::ThreadPool, [WeakThis, Setup, Arguments, DatDirectory, ServerId, AccountId]()
	{
		int32 ExitCode = 1;
		const bool bVerified = FPlatformProcess::ExecProcess(*Setup, *Arguments, &ExitCode, nullptr, nullptr) &&
			ExitCode == 0;
		AsyncTask(ENamedThreads::GameThread, [WeakThis, bVerified, DatDirectory, ServerId, AccountId]()
		{
			if (UAcLobbyDomain* Lobby = WeakThis.Get())
			{
				Lobby->bCheckingDatStamps = false;
				if (Lobby->Phase == EAcLobbyPhase::Idle)
				{
					const bool bSameSelection = Lobby->Screen && Lobby->Screen->GetPlayServerId() == ServerId &&
						Lobby->Screen->GetPlayAccountId() == AccountId;
					if (!bSameSelection)
					{
						Lobby->SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
					}
					else if (bVerified)
					{
						Lobby->SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
						Lobby->RequestPlayInternal(ServerId, AccountId, false);
					}
					else if (Lobby->UseFolders().IsOn())
					{
						// The login goes on to wait for the folder, or says why it cannot.
						Lobby->SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
						Lobby->RequestPlayInternal(ServerId, AccountId, false);
					}
					else
					{
						Lobby->OfferPrepareDatFolder(DatDirectory);
					}
				}
				Lobby->Broadcast();
			}
		});
	});
	Broadcast();
	return true;
#else
	return false;
#endif
}
