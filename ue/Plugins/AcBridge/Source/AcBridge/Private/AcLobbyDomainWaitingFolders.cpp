#include "AcLobbyDomain.h"

#include "AcBridgeLog.h"
#include "AcLobbyNativeSession.h"
#include "AcLobbyStore.h"
#include "AcNativeDatDirectory.h"
#include "AcWaitingFolders.h"
#include "Algo/AnyOf.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "MattekarContentBootstrap.h"
#include "Misc/Paths.h"
#include "RenderTimer.h"

// #10296: servers whose game data folder Setup has not prepared yet. The list says so, a login to one waits for it
// (the dialog, AcLobbyScreenFolderWait.cpp) and then goes on by itself. Setup's worker runs at full speed while the lobby
// is up, and beside play only as FAcQuietWorkPace allows.

static constexpr double PollSeconds = 0.5;
/** In play nobody sees the list. */
static constexpr double PlayPollSeconds = 10.0;
/** A worker that ended by itself beside play (no memory, a metered network) is tried again this much later. */
static constexpr double PlayRestartSeconds = 300.0;
/** Folder settings and the DAT files themselves can change under the lobby too. */
static constexpr double LookSeconds = 5.0;
static constexpr double RestartSeconds = 5.0;
static constexpr double UnaskedRestartSeconds = 20.0;
static constexpr int32 UnaskedStartLimit = 2;
/** With no worker for this long, the player is told. */
static constexpr double LongestSilenceSeconds = 30.0;

FAcLobbyFolders& UAcLobbyDomain::UseFolders()
{
	if (!Folders)
	{
		Folders = MakeShared<FAcLobbyFolders>();
		Folders->HasSlot = [](const FString& Directory)
		{
			bool bHasIndex = false;
			return !FMattekarContentBootstrap::FindPreparedBaseSourceKey(Directory, bHasIndex).IsEmpty();
		};
		Folders->FindConfigured = []
		{
			TArray<FString> Directories;
			for (const FAcNativeDatFolder& Folder : AcConfiguredDatFolders())
			{
				Directories.Add(Folder.Directory);
			}
			return Directories;
		};
		const FString Setup = FindInstalledSetup();
		if (!Setup.IsEmpty())
		{
			Folders->Setup = MakeUnique<FAcWaitingFolders>(
				FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT")), FPaths::GetPath(FPaths::GetPath(Setup)), Setup);
		}
	}
	return *Folders;
}

FAcFolderStatus UAcLobbyDomain::FindServerFolder(const FAcLobbyServer& Server) const
{
	const FAcFolderStatus* const Status = Folders ? Folders->NotReady.Find(
		Folders->bPosed ? Server.Id : Server.DatFolderId) : nullptr;
	return Status ? *Status : FAcFolderStatus();
}

const FAcFolderWait* UAcLobbyDomain::GetFolderWait() const
{
	return Folders ? Folders->Wait.GetPtrOrNull() : nullptr;
}

bool UAcLobbyDomain::BeginFolderWait(const FString& DatDirectory, const FString& ServerName)
{
	FAcLobbyFolders& Use = UseFolders();
	if (Use.IsOn())
	{
		Use.Setup->Refresh();
	}
	if (Use.FindStatus(DatDirectory).State == EAcFolderState::Ready)
	{
		return false;
	}
	UE_LOG(LogAcUi, Log, TEXT("Lobby: the login waits until its game data folder is prepared"));
	FAcFolderWait& Wait = Use.Wait.Emplace();
	Wait.Directory = DatDirectory;
	Wait.ServerName = ServerName;
	Wait.Status.State = EAcFolderState::Failed;
	Phase = EAcLobbyPhase::LoggingIn;
	SetStatus(FText::GetEmpty(), EAcUiTone::Muted);
	RetryFolderWait();
	return true;
}

bool UAcLobbyDomain::RetryFolderWait()
{
	FAcFolderWait* const Wait = Folders ? Folders->Wait.GetPtrOrNull() : nullptr;
	if (!Wait || Wait->Status.State != EAcFolderState::Failed)
	{
		return false;
	}
	Wait->Status = {};
	Wait->Status.State = EAcFolderState::Preparing;
	Wait->LastSignSeconds = FPlatformTime::Seconds();
	const FAcFolderStatus Before = Folders->FindStatus(Wait->Directory);
	Wait->OldFailure.Reset();
	if (Before.State == EAcFolderState::Failed)
	{
		Wait->OldFailure = Before.FailedAt;
	}
	if (Folders->Setup && !Folders->Setup->Want(Wait->Directory))
	{
		Wait->Status.State = EAcFolderState::Failed;
		Wait->Status.Reason = NSLOCTEXT("MattekarLobby", "FolderWaitNotSaved",
			"Mattekar couldn't write to its own folder. Check that the drive has free space.").ToString();
	}
	Folders->NextStartSeconds = 0.0;
	Folders->NextPollSeconds = 0.0;
	Broadcast();
	return true;
}

bool UAcLobbyDomain::CancelFolderWait()
{
	if (!GetFolderWait())
	{
		return false;
	}
	// Only the login ends. The folder stays first in line, as the player will want it again.
	Folders->Wait.Reset();
	if (Native && Native->PendingLogin)
	{
		EndServerDataLogin({}, EAcUiTone::Muted);
	}
	else
	{
		Broadcast();
	}
	return true;
}

void UAcLobbyDomain::PoseFolders(bool bWait, bool bFailed)
{
#if !UE_BUILD_SHIPPING
	if (IsNativeBackend() && Phase == EAcLobbyPhase::Idle)
	{
		// The sample servers stand in for the player's own until ClearFolderPose, in memory only.
		bServerStatusPreview = true;
		PrepareServerStatusPreview();
	}
	else
#endif
	{
		SetPreview(true, false, true);
		if (!bPreview)
		{
			return;
		}
	}
	Folders = MakeShared<FAcLobbyFolders>();
	Folders->bPosed = true;
	FAcLobbyServer Ready = State.Servers[0];
	Ready.Id = AcLobbyStore::NewId();
	Ready.Name = TEXT("Arwic");
	State.Servers.Add(Ready);
	const auto Pose = [this](int32 Server, EAcFolderState FolderState)
	{
		FAcFolderStatus& Status = Folders->NotReady.Add(State.Servers[Server].Id);
		Status.State = FolderState;
		if (FolderState == EAcFolderState::Preparing)
		{
			Status.Percent = 42;
			Status.Step = TEXT("Building models and textures");
		}
		else if (FolderState == EAcFolderState::Failed)
		{
			Status.Reason = TEXT("Drive C: needs 6 GB more free space.");
		}
		return Status;
	};
	const FAcFolderStatus Preparing = Pose(0, EAcFolderState::Preparing);
	Pose(1, EAcFolderState::Waiting);
	const FAcFolderStatus Failed = Pose(2, EAcFolderState::Failed);
	if (bWait)
	{
		FAcFolderWait& Wait = Folders->Wait.Emplace();
		Wait.ServerName = State.Servers[bFailed ? 2 : 0].Name;
		Wait.Status = bFailed ? Failed : Preparing;
	}
	Broadcast();
}

bool UAcLobbyDomain::ClearFolderPose()
{
	if (!Folders || !Folders->bPosed)
	{
		return false;
	}
	Folders.Reset();
	if (IsNativeBackend())
	{
		bServerStatusPreview = false;
		StoreDirectory = AcLobbyStore::DefaultDirectory();
		LoadStore();
		Broadcast();
	}
	return true;
}

bool UAcLobbyDomain::LookAtFolders()
{
	TMap<FString, FAcFolderStatus> NotReady;
	const TArray<FAcNativeDatFolder> Configured = AcConfiguredDatFolders();
	for (const FAcNativeDatFolder& Folder : Configured)
	{
		const FAcFolderStatus Status = Folders->FindStatus(Folder.Directory);
		if (Status.State != EAcFolderState::Ready)
		{
			NotReady.Add(Folder.Id, Status);
		}
	}
	// A server with no folder of its own uses the retail one, or the one an older Setup saved (AcResolveNativeDatDirectory).
	const auto IsConfigured = [&Configured](const TCHAR* Id)
	{
		return Configured.ContainsByPredicate([Id](const FAcNativeDatFolder& Folder) { return Folder.Id == Id; });
	};
	if (const FAcFolderStatus* const Default = NotReady.Find(IsConfigured(TEXT("retail")) ? TEXT("retail") : TEXT("legacy")))
	{
		const FAcFolderStatus Status = *Default;
		NotReady.Add(FString(), Status);
	}
	const auto IsSame = [](const FAcFolderStatus& Left, const FAcFolderStatus& Right)
	{
		return Left.State == Right.State && Left.Percent == Right.Percent;
	};
	bool bSame = NotReady.Num() == Folders->NotReady.Num();
	for (const TPair<FString, FAcFolderStatus>& Folder : NotReady)
	{
		const FAcFolderStatus* const Before = Folders->NotReady.Find(Folder.Key);
		bSame &= Before && IsSame(*Before, Folder.Value);
	}
	Folders->NotReady = MoveTemp(NotReady);
	return !bSame;
}

void UAcLobbyDomain::TickFolders(bool bCalm)
{
	const double Now = FPlatformTime::Seconds();
	FAcLobbyFolders& Use = UseFolders();
	if (Use.bPosed || !Use.Setup)
	{
		return;
	}
	const bool bMayWork = Phase == EAcLobbyPhase::Idle || Use.Wait.IsSet();
	if (Use.IsOn())
	{
		if (!bMayWork)
		{
			Use.Pace.Tick(Now, bCalm, Use.bWorkerSeen, FPlatformTime::ToSeconds(FMath::Max(GGameThreadTime, GRenderThreadTime)));
		}
		using ESays = FAcWaitingFolders::ESays;
		Use.Setup->Say(Use.Wait ? ESays::LoginWaits : bMayWork ? ESays::Nothing :
			Use.Pace.MayWork() ? ESays::Playing : ESays::PlayingHold);
	}
	if (Now < Use.NextPollSeconds && bMayWork == Use.bMayWork)
	{
		return;
	}
	Use.NextPollSeconds = Now + PollSeconds;
	const bool bChanged = Use.Setup->Refresh();
	if (!Use.IsOn())
	{
		return;
	}
	if (bMayWork != Use.bMayWork)
	{
		Use.bMayWork = bMayWork;
		Use.Pace.Reset();
		Use.UnaskedStarts = 0;
		Use.NextLookSeconds = 0.0;
		Use.NextStartSeconds = 0.0;
	}
	if (!bMayWork)
	{
		if (bCalm)
		{
			Use.NextPollSeconds = Now + PlayPollSeconds;
			Use.bWorkerSeen = Use.Setup->IsAnyWorkerRunning();
			if (Use.Pace.MayWork() && !Use.bWorkerSeen && Now >= Use.NextStartSeconds && Use.Setup->HasWork() &&
				!FPlatformMisc::IsRunningOnBattery())
			{
				Use.NextStartSeconds = Now + PlayRestartSeconds;
				Use.Setup->StartWorkerBesidePlay();
			}
			return;
		}
		if (bChanged && LookAtFolders())
		{
			// The list behind the login no longer says that a folder is being prepared.
			ServerStatusChanged.Broadcast();
		}
		return;
	}
	if (bChanged || Now >= Use.NextLookSeconds)
	{
		Use.NextLookSeconds = Now + LookSeconds;
		Use.UnaskedStarts = bChanged ? 0 : Use.UnaskedStarts;
		if (LookAtFolders())
		{
			ServerStatusChanged.Broadcast();
		}
	}
	if (Use.Wait)
	{
		TickFolderWait(Now);
		return;
	}
	const bool bWork = Algo::AnyOf(Use.NotReady, [](const TPair<FString, FAcFolderStatus>& Folder)
	{
		return Folder.Value.State != EAcFolderState::Failed;
	});
	if (bWork && Use.UnaskedStarts < UnaskedStartLimit && Now >= Use.NextStartSeconds && !Use.Setup->IsWorkerRunning())
	{
		++Use.UnaskedStarts;
		Use.NextStartSeconds = Now + UnaskedRestartSeconds;
		Use.Setup->StartWorker();
	}
}

void UAcLobbyDomain::TickFolderWait(double Now)
{
	FAcFolderWait& Wait = *Folders->Wait;
	if (Wait.Status.State == EAcFolderState::Failed)
	{
		return;
	}
	FAcFolderStatus Status = Folders->FindStatus(Wait.Directory);
	if (Status.State == EAcFolderState::Ready)
	{
		UE_LOG(LogAcUi, Log, TEXT("Lobby: the game data folder is ready; the login goes on"));
		Folders->Setup->ForgetWanted(Wait.Directory);
		Folders->Wait.Reset();
		LookAtFolders();
		if (Native && Native->PendingLogin)
		{
			ContinueNativeLogin();
		}
		return;
	}
	if (Status.State == EAcFolderState::Failed && Wait.OldFailure && *Wait.OldFailure == Status.FailedAt)
	{
		// That is from before: Setup has not come to this request yet.
		Status = {};
	}
	if (Status.State != EAcFolderState::Failed)
	{
		Status.State = EAcFolderState::Preparing;
		if (!Folders->Setup->IsWanted())
		{
			// Another game's request took this one's place and is done.
			Folders->Setup->Want(Wait.Directory);
		}
	}
	if (Folders->Setup->IsAnyWorkerRunning())
	{
		Wait.LastSignSeconds = Now;
	}
	else if (Status.State == EAcFolderState::Preparing && Now - Wait.LastSignSeconds > LongestSilenceSeconds)
	{
		Status = {};
		Status.State = EAcFolderState::Failed;
		Status.Reason = NSLOCTEXT("MattekarLobby", "FolderWaitSilent",
			"Mattekar Setup is busy or couldn't start. Try again in a moment.").ToString();
	}
	else if (Status.State == EAcFolderState::Preparing && Now >= Folders->NextStartSeconds)
	{
		Folders->NextStartSeconds = Now + RestartSeconds;
		Folders->Setup->StartWorker();
	}
	if (Status.State != Wait.Status.State || Status.Percent != Wait.Status.Percent || Status.Step != Wait.Status.Step)
	{
		UE_CLOG(Status.State == EAcFolderState::Failed, LogAcUi, Warning,
			TEXT("Lobby: the game data folder could not be prepared: %s"), *Status.Reason);
		Wait.Status = MoveTemp(Status);
		ServerStatusChanged.Broadcast();
	}
}
