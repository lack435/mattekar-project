#include "AcLobbyDomain.h"
#include "AcLobbyLink.h"
#include "AcLobbyNativeSession.h"
#include "AcLobbyNativeStatus.h"
#include "AcLobbyStore.h"
#include "AcNativeLauncherLogin.h"

#include "AcBridgeInstance.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcNativeBookSnapshot.h"
#include "AcNativeInscription.h"
#include "AcNativeCharacterData.h"
#include "AcNativeContracts.h"
#include "AcLocalSettingsScope.h"
#include "ac_bridge_protocol.h"
#include "AcNativeDatDirectory.h"
#include "AcWorldSet.h"
#include "AcNativeCraftingState.h"
#include "AcNativeDecalSidecar.h"
#include "AcNativeRenderDegrades.h"
#include "AcNativeSession.h"
#include "AcNativeSocialState.h"
#include "AcNativeUiEvent.h"
#include "AcWorldNameQuery.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "ac_bridge_protocol.h"
#include "AcNotificationsDomain.h"
#include "AcUiModel.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

#if WITH_EDITOR
static TAutoConsoleVariable<int32> CVarNativeBackend(
	TEXT("ac.NativeBackend"), 1,
	TEXT("Use the native client (1, the default) or the retail client and bridge (0) in the next PIE session. The process launch option takes priority."));
#endif

// One plugin host per login: it keeps the endpoint across character select. Each stay at the character list and
// each world entry tries once, so a host that exits is started again at the next one, never in a loop within one.
static void StartDecalHostOnce(FAcNativeLobbySession& Native, bool bWanted, bool& bOutTried)
{
	if (!bWanted || Native.bManualDecalHost || Native.DecalHost.IsStopping() || bOutTried)
	{
		return;
	}
	bOutTried = true;
	if (!Native.DecalHost.IsRunning())
	{
		Native.DecalHost.Start(Native.Session->GetDecalEndpoint());
	}
	Native.Session->SetDecalHostActive(Native.DecalHost.IsRunning());
}

bool UAcLobbyDomain::IsNativeBackendRequested()
{
	if (const TOptional<bool> Override = GetNativeBackendLaunchOverride(); Override.IsSet())
	{
		return Override.GetValue();
	}
#if WITH_EDITOR
	// #7178: the editor and its -game mirror run native unless asked for retail (ac.NativeBackend 0, the toolbar or
	// -MattekarBackend=retail), which stock comparisons and the bridge tools select.
	return CVarNativeBackend.GetValueOnGameThread() != 0;
#else
	// Native is the player default (ADR 0059 section 3, stage 5); -MattekarBackend=retail selects retail.
	return true;
#endif
}

void UAcLobbyDomain::EnterNativeLobby()
{
	Native = MakeShared<FAcNativeLobbySession>();
	Native->PreviousAccountScope = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE"));
	StoreDirectory = AcLobbyStore::DefaultDirectory();
	LoadStore();
	Native->ServerDataSource = MakeShared<FAcLobbyServerDataSource>();
	Native->ServerDataSource->Open(StoreDirectory);
	Phase = EAcLobbyPhase::Idle;
	FString LauncherPipe;
	if (FParse::Value(FCommandLine::Get(), TEXT("MattekarNativeLogin="), LauncherPipe, false))
	{
		if (!AcLobbyLinkCodec::IsLobbyPipeName(LauncherPipe))
		{
			SetStatus(NSLOCTEXT("MattekarLobby", "LauncherLinkName", "The launcher's login link is invalid."), EAcUiTone::Negative);
			return;
		}
		Native->LauncherPipe = MoveTemp(LauncherPipe);
		Native->LauncherLink = MakeUnique<FAcLobbyLink>();
		Native->LauncherDeadline = FPlatformTime::Seconds() + 30.0;
		Phase = EAcLobbyPhase::Connecting;
		SetStatus(NSLOCTEXT("MattekarLobby", "LauncherConnecting", "Receiving the launcher login..."), EAcUiTone::Muted);
	}
}

static TArray<TSharedPtr<FAcNativeLobbySession>> GRetiringNativeSessions;
static FTSTicker::FDelegateHandle GRetiringNativeTickerHandle;
static FDelegateHandle GRetiringNativePreExitHandle;

static bool TickRetiringNativeSessions(float)
{
	const double Now = FPlatformTime::Seconds();
	for (int32 Index = GRetiringNativeSessions.Num() - 1; Index >= 0; --Index)
	{
		FAcNativeLobbySession& Entry = *GRetiringNativeSessions[Index];
		if (Entry.Session)
		{
			if (!Entry.Session->IsFinished())
			{
				continue;
			}
			Entry.Session.Reset();
			Entry.ServerDataInUse.Reset();
			Entry.DecalHost.Release(Now);
		}
		if (Entry.DecalHost.IsRunning())
		{
			Entry.DecalHost.Tick(Now);
		}
		if (!Entry.DecalHost.IsRunning())
		{
			GRetiringNativeSessions.RemoveAtSwap(Index);
		}
	}
	if (GRetiringNativeSessions.IsEmpty())
	{
		GRetiringNativeTickerHandle.Reset();
		return false;
	}
	return true;
}

static void RetireNativeLobbySession(TSharedPtr<FAcNativeLobbySession> Session)
{
	if (!Session || !Session->Session)
	{
		return;
	}
	Session->Session->RequestClose();
	GRetiringNativeSessions.Add(MoveTemp(Session));
	if (!GRetiringNativePreExitHandle.IsValid())
	{
		GRetiringNativePreExitHandle = FCoreDelegates::OnEnginePreExit.AddStatic(
			&UAcLobbyDomain::DrainRetiringNativeSessions);
	}
	if (!GRetiringNativeTickerHandle.IsValid())
	{
		GRetiringNativeTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateStatic(&TickRetiringNativeSessions), 0.1f);
	}
}

static void WaitForRetiringNativeAccount(const FString& AccountScope)
{
	if (GRetiringNativeSessions.IsEmpty())
	{
		return;
	}
	// Reap anything that already finished before deciding whether we must block for this account.
	TickRetiringNativeSessions(0.0f);
	for (int32 Index = GRetiringNativeSessions.Num() - 1; Index >= 0; --Index)
	{
		if (GRetiringNativeSessions[Index]->AccountScope == AccountScope)
		{
			TSharedPtr<FAcNativeLobbySession> Matching = MoveTemp(GRetiringNativeSessions[Index]);
			GRetiringNativeSessions.RemoveAtSwap(Index);
			Matching.Reset(); // Joins this account's graceful logoff before logging in again.
		}
	}
	if (GRetiringNativeSessions.IsEmpty() && GRetiringNativeTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GRetiringNativeTickerHandle);
		GRetiringNativeTickerHandle.Reset();
	}
}

void UAcLobbyDomain::DrainRetiringNativeSessions()
{
	if (GRetiringNativeTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(GRetiringNativeTickerHandle);
		GRetiringNativeTickerHandle.Reset();
	}
	if (GRetiringNativePreExitHandle.IsValid())
	{
		FCoreDelegates::OnEnginePreExit.Remove(GRetiringNativePreExitHandle);
		GRetiringNativePreExitHandle.Reset();
	}
	TArray<TSharedPtr<FAcNativeLobbySession>> Pending = MoveTemp(GRetiringNativeSessions);
	GRetiringNativeSessions.Reset();
	for (TSharedPtr<FAcNativeLobbySession>& Entry : Pending)
	{
		if (Entry && Entry->Session)
		{
			Entry->Session->RequestClose();
		}
	}
	Pending.Reset();
}

void UAcLobbyDomain::LeaveNativeLobby()
{
	if (Native)
	{
		const FString PreviousAccountScope = Native->PreviousAccountScope;
		if (Native->Session && !IsEngineExitRequested())
		{
			// Let the worker finish its graceful ACE logoff handshake off the game thread so Stop PIE
			// does not stall for the server's logout timer (#7353). Same-account relogin and engine exit wait.
			RetireNativeLobbySession(MoveTemp(Native));
		}
		else
		{
			Native.Reset(); // Joins the worker synchronously when exiting or when no session ran.
		}
		AcLocalSettingsScope::SetAccountScope(PreviousAccountScope);
	}
}


bool UAcLobbyDomain::RequestNativeEnter(uint32 CharacterId)
{
	if (!Native || !Native->Session || Native->bEnterRequested ||
		Native->Update.Phase != EAcNativeSessionPhase::CharacterList)
	{
		return false;
	}
	Native->bEnterRequested = Native->Session->RequestEnter(CharacterId);
	return Native->bEnterRequested;
}

bool UAcLobbyDomain::StartNative(const FString& Host, uint16 Port, const FString& Account, FString& Password,
	bool bOpenDecalEndpoint, const FString& DatFolderId, EAcLobbyEmulator Emulator)
{
	FGenericCrashContext::SetGameData(TEXT("Mattekar.NativeSessionEnd"), FString());
	const FString DatDirectory = AcResolveNativeDatDirectory(DatFolderId);
	const FAcLobbyStatusMessage DatProblem = DescribeLoginDatProblem(DatDirectory);
	if (!DatProblem.IsEmpty())
	{
		AcLobbyCredentials::Scrub(Password);
		LoginServerHost = Host;
		LoginServerPort = Port;
		SetStatus(DatProblem, EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	Native->PendingLogin = MakeUnique<FAcNativeLogin>();
	FAcNativeLogin& Login = *Native->PendingLogin;
	Login.Host = Host;
	Login.Port = Port;
	Login.Account = Account;
	Login.Password = Password;
	AcLobbyCredentials::Scrub(Password);
	Login.DatDirectory = DatDirectory;
	Login.DatFolderId = DatFolderId;
	Login.bOpenDecalEndpoint = bOpenDecalEndpoint;
	Login.Emulator = Emulator;
	LoginAccountName = Account;
	LoginServerHost = Host;
	LoginServerPort = Port;
	Native->LocalContentStatus = {};
	Native->bUnsavedDefaultAceLogin = false;
	const FAcLobbyServer* const Server = State.FindServerAt(Host, Port);
	return BeginFolderWait(DatDirectory, Server ? Server->Name : FString()) || ContinueNativeLogin();
}

bool UAcLobbyDomain::ContinueNativeLogin()
{
	const bool bAwaitsList = Native->ServerDataSource && Native->ServerDataSource->IsFirstListComing();
	if (bAwaitsList || BeginServerDataFetch())
	{
		Phase = EAcLobbyPhase::LoggingIn;
		SetStatus(bAwaitsList ? FAcLobbyStatusMessage::MakePlain(NSLOCTEXT("MattekarLobby", "NativeConnecting", "Connecting to the server..."))
			: AcLobbyServerData::DescribeProgress({}), EAcUiTone::Normal);
		Broadcast();
		return true;
	}
	return BeginNativeSession();
}

bool UAcLobbyDomain::BeginNativeSession()
{
	const TUniquePtr<FAcNativeLogin> Login = MoveTemp(Native->PendingLogin);
	const FString& DatDirectory = Login->DatDirectory;
	// A fetch hands over the folder it holds; a login without one takes it here.
	if (!Native->ServerDataInUse && !FAcServerDataFetch::HoldFolder(AcFindNativeDatOverlayDirectory(Login->Host, Login->Port,
		AcResolveDatOverlaySourceKey(DatDirectory, Login->DatFolderId)), Native->ServerDataInUse))
	{
		const bool bCanRetry = State.FindServerAt(LoginServerHost, LoginServerPort) != nullptr;
		EndServerDataLogin(AcLobbyServerData::DescribeFailure(EAcServerDataOutcome::InUse, bCanRetry), EAcUiTone::Negative);
		return false;
	}
	const FString AccountScope = AcLocalSettingsScope::DeriveAccountScope(Login->Host, Login->Port, Login->Account);
	WaitForRetiringNativeAccount(AccountScope);
	ApplyNativeRynthCoreChoice();
	// The link opens wherever RynthHost is installed, so a Load RynthCore ticked at character select can connect it.
	Native->Session = FAcNativeSession::Start(Login->Host, Login->Port, Login->Account, Login->Password, DatDirectory,
		Login->bOpenDecalEndpoint, AcResolveDatOverlaySourceKey(DatDirectory, Login->DatFolderId), IsLoadRynthCoreOffered(),
		Login->Emulator == EAcLobbyEmulator::Gdle, IsKnownClassicGdl(Login->Host, Login->Port));
	if (!Native->Session)
	{
		Native->ServerDataInUse.Reset();
		Phase = EAcLobbyPhase::Idle;
		SetStatus(NSLOCTEXT("MattekarLobby", "NativeStartup", "Mattekar couldn't start the native session."), EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	Native->AccountScope = AccountScope;
	Native->LoggedServerEndText.Reset();
	Native->CustomDatFolderName.Reset();
	// By the folder the login resolved to, so a default that falls back to a custom (legacy) folder is named too.
	for (const FAcNativeDatFolder& Folder : AcConfiguredDatFolders())
	{
		if (Folder.Id != TEXT("retail") && FPaths::IsSamePath(Folder.Directory, DatDirectory))
		{
			Native->CustomDatFolderName = Folder.Name.IsEmpty() ? Folder.Id : Folder.Name;
			break;
		}
	}
	Native->Update = {};
	Native->AdvanceSessionEpoch();
	Native->bEnterRequested = false;
	// -MattekarNativeDecal opens the endpoint for a plugin host the developer attaches by hand
	// (re/wire/native-decal-actions.md); the endpoint takes one host, so the lobby starts none.
	Native->bManualDecalHost = FParse::Param(FCommandLine::Get(), TEXT("MattekarNativeDecal"));
	Native->DecalHost.BeginLogin();
	Native->DecalRestarts.Reset();
	Native->DecalRestartAt.Reset();
	Native->bDecalHostEntry = false;
	Native->bDecalHostList = false;
	Phase = EAcLobbyPhase::LoggingIn;
	SetStatus(NSLOCTEXT("MattekarLobby", "NativeConnecting", "Connecting to the server..."), EAcUiTone::Normal);
	Broadcast();
	return true;
}

void UAcLobbyDomain::ApplyRunningRynthCoreChoice() const
{
	const bool bSessionLive = Phase == EAcLobbyPhase::LoggingIn || Phase == EAcLobbyPhase::Ready
		|| Phase == EAcLobbyPhase::NativeInWorld;
	if (Native && Native->Session && bSessionLive && IsNativeBackend())
	{
		Native->Session->SetRynthLinkConnect(ApplyNativeRynthCoreChoice());
	}
}

void UAcLobbyDomain::ApplyNativeDecalChoice()
{
	if (!Native || Native->bManualDecalHost)
	{
		return;
	}
	if (!State.bLoadDecal || !IsDecalInstalled())
	{
		Native->DecalRestartAt.Reset();
		Native->DecalHost.Stop(FPlatformTime::Seconds());
		Native->bDecalHostList = false;
		Native->bDecalHostEntry = false;
		if (Native->Session)
		{
			Native->Session->SetDecalHostActive(false);
		}
		return;
	}
	if (!Native->Session || Native->DecalHost.HasWineAddressConflict())
	{
		return;
	}
	if (Phase == EAcLobbyPhase::Ready && Native->Update.Phase == EAcNativeSessionPhase::CharacterList)
	{
		StartDecalHostOnce(*Native, true, Native->bDecalHostList);
	}
	else if (Phase == EAcLobbyPhase::NativeInWorld && Native->Update.Phase == EAcNativeSessionPhase::InWorld)
	{
		StartDecalHostOnce(*Native, true, Native->bDecalHostEntry);
	}
}

void UAcLobbyDomain::PostDecalHostNotice(const FText& Text, EAcNotificationSeverity Severity) const
{
	if (UAcNotificationsDomain* Notifications = Subsystem ? Subsystem->GetDomain<UAcNotificationsDomain>() : nullptr)
	{
		Notifications->Post(Text, Severity, true);
	}
}

void UAcLobbyDomain::TickDecalHostRestart(double Now)
{
	if (Native->DecalRestartAt && Native->DecalHost.IsRunning() && !Native->DecalHost.IsStopping())
	{
		// A character list or a world entry reached during the wait has started a host already.
		Native->DecalRestartAt.Reset();
	}
	if (Native->DecalHost.TakeUnexpectedExit() && State.bLoadDecal)
	{
		// A restart still waiting was for an earlier host; this one's end is judged by itself.
		Native->DecalRestartAt.Reset();
		if (Native->DecalRestarts.Allow(Native->DecalHost.GetStartTime(), Now))
		{
			Native->DecalRestartAt = Now + FAcDecalHostRestartPolicy::DelaySeconds;
			PostDecalHostNotice(NSLOCTEXT("MattekarLobby", "DecalHostRestarting",
				"Decal plugins stopped unexpectedly. Restarting them."), EAcNotificationSeverity::Warning);
		}
		else if (Phase == EAcLobbyPhase::NativeInWorld)
		{
			const FText Stopped = NSLOCTEXT("MattekarLobby", "DecalHostStopped",
				"Decal plugins stopped unexpectedly. Type /decal restart to start them again.");
			PostDecalHostNotice(Stopped, EAcNotificationSeverity::Warning);
			// In chat too, as a system line: the notice is gone in seconds, and in a fight nobody reads it.
			if (UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr)
			{
				FAcUiSystemMessage Message;
				Message.Text = Stopped.ToString();
				Message.bLocal = true;
				Model->OnSystemMessage.Broadcast(Message);
			}
		}
		else
		{
			PostDecalHostNotice(NSLOCTEXT("MattekarLobby", "DecalHostStoppedOutsideWorld",
				"Decal plugins stopped. Enter the world to restart them."), EAcNotificationSeverity::Warning);
		}
	}
	if (Native->DecalRestartAt && Now >= *Native->DecalRestartAt && !Native->DecalHost.IsRunning())
	{
		// The next start is the ordinary one for wherever the player now is; the replay log gives it the session (#5578).
		Native->DecalRestartAt.Reset();
		Native->bDecalHostList = false;
		Native->bDecalHostEntry = false;
	}
}

void UAcLobbyDomain::RestartDecalHost()
{
	if (!Native || Native->bManualDecalHost || !State.bLoadDecal || !IsDecalInstalled())
	{
		PostDecalHostNotice(NSLOCTEXT("MattekarLobby", "DecalRestartOff",
			"Decal plugins are off. Turn on Load Decal Plugins at the character list first."), EAcNotificationSeverity::Warning);
		return;
	}
	const double Now = FPlatformTime::Seconds();
	Native->DecalHost.Stop(Now);
	Native->DecalRestartAt = Now;
	PostDecalHostNotice(NSLOCTEXT("MattekarLobby", "DecalRestarting", "Restarting Decal plugins."),
		EAcNotificationSeverity::Info);
}

void UAcLobbyDomain::TickNative()
{
	Native->DecalHost.Tick(FPlatformTime::Seconds(), State.bLoadDecal ? Subsystem.Get() : nullptr);
	TickDecalHostRestart(FPlatformTime::Seconds());
	// Also runs without a network update, so a quick off/on waits for cleanup then starts afresh.
	ApplyNativeDecalChoice();
	// Plugins see typed lines and prompts first only while a host runs for the endpoint (#5934).
	if (Native->Session)
	{
		Native->Session->SetDecalHostActive(Native->bManualDecalHost
			|| (State.bLoadDecal && Native->DecalHost.IsRunning() && !Native->DecalHost.IsStopping()));
	}
	if (Native->LauncherLink)
	{
		const bool bTimedOut = FPlatformTime::Seconds() >= Native->LauncherDeadline;
		FAcLobbyLoginRequest Request;
		bool bReceived = false;
		const bool bOpened = Native->LauncherLink->TryOpen(Native->LauncherPipe);
		const bool bFailed = bTimedOut || (bOpened && !Native->LauncherLink->PollLauncherLogin(Request, bReceived));
		if (!bFailed && !bReceived)
		{
			return;
		}
		Native->LauncherLink.Reset();
		Native->LauncherPipe.Reset();
		Phase = EAcLobbyPhase::Idle;
		if (bFailed)
		{
			AcLobbyCredentials::Scrub(Request.Password);
			SetStatus(NSLOCTEXT("MattekarLobby", "LauncherLinkFailed", "The launcher login could not be received. Restart Mattekar to try again."), EAcUiTone::Negative);
			Broadcast();
			return;
		}
		Native->LauncherCharacter = MoveTemp(Request.Character);
		if (!StartNative(Request.Host, static_cast<uint16>(Request.Port), Request.Account, Request.Password,
			IsDecalInstalled(), ResolveLoginDatFolder(Request.Host, static_cast<uint16>(Request.Port)), Request.Emulator))
		{
			Native->LauncherCharacter.Reset();
		}
		AcLobbyCredentials::Scrub(Request.Password);
	}
	TickServerData();
	SyncNativeSession();
}

bool UAcLobbyDomain::SyncNativeSession()
{
	if (!Native || !Native->Session)
	{
		return false;
	}
	const uint64 PreviousWorldEntry = Native->Update.WorldEntrySequence;
	if (!Native->Session->Poll(Native->Update))
	{
		return false;
	}
	if (Phase == EAcLobbyPhase::ClientEnding && Native->Update.Phase < EAcNativeSessionPhase::Closing)
	{
		return true;
	}
	switch (Native->Update.Phase)
	{
	case EAcNativeSessionPhase::CharacterList:
		if (Phase != EAcLobbyPhase::Ready)
		{
			const FString Address = FString::Printf(TEXT("%s:%d"), *LoginServerHost, LoginServerPort);
			if (Native->Session->GetClientRules().bOriginalHeritagesOnly)
			{
				ClassicGdlServers.Add(Address);
				// Told once, never locked out: an old server could still run later data, and nothing it sends says so.
				const FAcLobbyStatusMessage DatProblem = ToldClassicDatServers.Contains(Address)
					? FAcLobbyStatusMessage()
					: AcLobbyNativeStatus::DescribeClassicServerDats(
						Native->Session->GetDatDirectory(), Native->CustomDatFolderName);
				if (!DatProblem.IsEmpty())
				{
					ToldClassicDatServers.Add(Address);
					UE_LOG(LogAcUi, Warning, TEXT("Classic GDL server %s: the data files in %s are a later version's"),
						*Address, *Native->Session->GetDatDirectory());
					Native->LocalContentStatus = DatProblem;
					CloseNative();
					SetStatus(DatProblem, EAcUiTone::Negative);
					Broadcast();
					return true;
				}
			}
			else
			{
				ClassicGdlServers.Remove(Address);
			}
			AcWorldSet::RefreshSource(Native->Session->GetDatDirectory());
			FString ContentError;
			if (Subsystem && !Subsystem->SelectSessionContent(
				Native->Session->GetDatDirectory(), true, ContentError))
			{
				Native->LocalContentStatus = FAcLobbyStatusMessage::MakePlain(FText::FromString(ContentError));
				CloseNative();
				SetStatus(Native->LocalContentStatus, EAcUiTone::Negative);
				Broadcast();
				return true;
			}
#if WITH_EDITOR
			AcWorldSet::WarnIfCustomWorldDrawsRetailScenery(Native->Session->GetDatDirectory());
#endif
		}
		Native->bEnterRequested = false;
		Native->bDecalHostEntry = false;
		AcLocalSettingsScope::SetAccountScope(Native->AccountScope);
		Phase = EAcLobbyPhase::Ready;
		// From the character list, as retail Decal loads plugins before login: a filter there may pick the
		// character a launcher named (#5956). The saved choice is read now, so a tick here applies at once.
		ApplyNativeDecalChoice();
		if (!Native->LauncherCharacter.IsEmpty())
		{
			const uint32 CharacterId = AcFindLauncherCharacter(Native->Update.Characters, Native->LauncherCharacter);
			Native->LauncherCharacter.Reset(); // exactly one entry attempt, including the missing-name case
			if (!CharacterId || !RequestNativeEnter(CharacterId))
			{
				SetStatus(NSLOCTEXT("MattekarLobby", "LauncherCharacterMissing", "The requested character is unavailable. Choose a character to continue."), EAcUiTone::Negative);
			}
		}
		break;
	case EAcNativeSessionPhase::InWorld:
		if (Native->Update.WorldEntrySequence != PreviousWorldEntry)
		{
			// Each character entry invalidates the previous world's frames and UI requests.
			Native->AdvanceSessionEpoch();
			Native->bDecalHostEntry = false;
		}
		Phase = EAcLobbyPhase::NativeInWorld;
		SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
		Native->bDecalHostList = false;
		ApplyNativeDecalChoice();
		break;
	case EAcNativeSessionPhase::ReturningToCharacterList:
		Phase = EAcLobbyPhase::Ready;
		break;
	case EAcNativeSessionPhase::Closing:
		Native->DecalHost.Release(FPlatformTime::Seconds());
		Phase = EAcLobbyPhase::ClientEnding;
		if (!Native->Update.ErrorText.IsEmpty() && Native->Update.ErrorText != Native->LoggedServerEndText)
		{
			Native->LoggedServerEndText = Native->Update.ErrorText;
			UE_LOG(LogAcUi, Warning, TEXT("Native session server end: %s"), *Native->Update.ErrorText);
		}
		SetStatus(!Native->LocalContentStatus.IsEmpty() ? Native->LocalContentStatus
			: Native->Update.ErrorText.IsEmpty()
				? FAcLobbyStatusMessage::MakePlain(
					NSLOCTEXT("MattekarLobby", "NativeDisconnecting", "Closing the connection to the server..."))
			: AcLobbyNativeStatus::DescribeServerEnd(Native->Update.ErrorText, Native->CustomDatFolderName),
			Native->LocalContentStatus.IsEmpty() && Native->Update.ErrorText.IsEmpty() ? EAcUiTone::Muted : EAcUiTone::Negative);
		break;
	case EAcNativeSessionPhase::Closed:
	case EAcNativeSessionPhase::Failed:
	{
		const bool bFailed = Native->Update.Phase == EAcNativeSessionPhase::Failed;
		if (bFailed && Native->Update.Error == EAcNativeSessionError::NoServerResponse)
		{
			RefreshFailedLoginServerStatus();
		}
		if (!Native->Update.ErrorText.IsEmpty() && Native->Update.ErrorText != Native->LoggedServerEndText)
		{
			Native->LoggedServerEndText = Native->Update.ErrorText;
			UE_LOG(LogAcUi, Warning, TEXT("Native session server end: %s"), *Native->Update.ErrorText);
		}
		const FString EndState = FString::Printf(TEXT("logoff_confirmed=%u error=%u world_entries=%llu"),
			Native->Update.bLogoffConfirmed ? 1u : 0u, static_cast<uint32>(Native->Update.Error),
			Native->Update.WorldEntrySequence);
		FGenericCrashContext::SetGameData(TEXT("Mattekar.NativeSessionEnd"), EndState);
#if !UE_BUILD_SHIPPING
		const TCHAR* UnsavedTimeoutHint = DescribeUnsavedLoginTimeoutHint(
			bFailed, Native->bUnsavedDefaultAceLogin, Native->Update.Error);
		UE_LOG(LogAcUi, Log, TEXT("Native session teardown begin: %s%s"), *EndState, UnsavedTimeoutHint);
#else
		UE_LOG(LogAcUi, Log, TEXT("Native session teardown begin: %s"), *EndState);
#endif
		Native->bUnsavedDefaultAceLogin = false;
		Native->LauncherCharacter.Reset();
		Native->DecalHost.Release(FPlatformTime::Seconds());
		SetStatus(!Native->LocalContentStatus.IsEmpty() ? Native->LocalContentStatus
			: !Native->Update.ErrorText.IsEmpty()
				? AcLobbyNativeStatus::DescribeServerEnd(Native->Update.ErrorText, Native->CustomDatFolderName)
			: bFailed ? DescribeNativeFailure()
			: (Native->Update.bLogoffConfirmed
				? FAcLobbyStatusMessage::MakePlain(NSLOCTEXT("MattekarLobby", "NativeLoggedOut", "Logged out."))
				: FAcLobbyStatusMessage()),
			bFailed || !Native->LocalContentStatus.IsEmpty() || !Native->Update.ErrorText.IsEmpty()
				? EAcUiTone::Negative : EAcUiTone::Muted);
		Native->Session.Reset();
		Native->ServerDataInUse.Reset();
		Native->ServerDataNotice = FText::GetEmpty();
		AcLocalSettingsScope::SetAccountScope(Native->PreviousAccountScope);
		Phase = EAcLobbyPhase::Idle;
		UE_LOG(LogAcUi, Log, TEXT("Native session teardown complete: transport released, account scope restored"));
		if (Native->bQuitAfterClose)
		{
			Native->bQuitAfterClose = false;
			RequestQuit();
		}
		break;
	}
	default:
		break;
	}
	UpdateScreenAndGameplayInput();
	Broadcast();
	return true;
}

bool UAcLobbyDomain::CloseNative(bool bForQuit)
{
	if (CancelFolderWait())
	{
		return true;
	}
	if (Native->PendingLogin && Phase != EAcLobbyPhase::ClientEnding)
	{
		// No session yet: TickServerData ends the login once the fetch has stopped.
		if (Native->ServerDataFetch)
		{
			Native->ServerDataFetch->Cancel();
		}
		Phase = EAcLobbyPhase::ClientEnding;
		SetStatus(NSLOCTEXT("MattekarLobby", "CancellingLogin", "Cancelling the login..."), EAcUiTone::Muted);
		Broadcast();
		return true;
	}
	if (!Native->Session)
	{
		return false;
	}
	if (bForQuit)
	{
		// Also cuts short a close already waiting for the server's answer.
		Native->Session->RequestQuitClose();
	}
	if (Phase == EAcLobbyPhase::ClientEnding)
	{
		return false;
	}
	if (!bForQuit)
	{
		Native->Session->RequestClose();
	}
	Phase = EAcLobbyPhase::ClientEnding;
	SetStatus(NSLOCTEXT("MattekarLobby", "NativeDisconnecting", "Closing the connection to the server..."), EAcUiTone::Muted);
	Broadcast();
	return true;
}

bool UAcLobbyDomain::RequestNativeCharacterLogoff()
{
	return Native && Native->Session && Phase == EAcLobbyPhase::NativeInWorld &&
		Native->Session->RequestCharacterLogoff();
}

bool UAcLobbyDomain::RequestNativeQuit()
{
	if (!Native || !Native->Session)
	{
		return false;
	}
	Native->bQuitAfterClose = true;
	CloseNative(true);
	return true;
}

#if !UE_BUILD_SHIPPING
static bool IsDeveloperProfileLabel(const FString& Label)
{
	if (Label.IsEmpty() || Label.Len() > 64)
	{
		return false;
	}
	for (TCHAR Unit : Label)
	{
		if (!((Unit >= TEXT('a') && Unit <= TEXT('z')) ||
			(Unit >= TEXT('0') && Unit <= TEXT('9')) || Unit == TEXT('-') || Unit == TEXT('_')))
		{
			return false;
		}
	}
	return true;
}

static void ReadDeveloperProfileIndex(const FString& RequestedProfile, FString& OutProfile, FString& OutAccount,
	FString& OutCharacter, FString& OutServer, bool& bOutCheckoutSelected)
{
	bOutCheckoutSelected = !RequestedProfile.IsEmpty();
	const FString IndexPath = AcLocalSettingsScope::AccountsIndexPath();
	const int64 Size = IFileManager::Get().FileSize(*IndexPath);
	FString Text;
	TSharedPtr<FJsonObject> Index;
	if (Size <= 0 || Size > 1024 * 1024 || !FFileHelper::LoadFileToString(Text, *IndexPath) ||
		!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Index) || !Index)
	{
		return;
	}
	const TSharedPtr<FJsonObject>* Profiles = nullptr;
	if (!Index->TryGetObjectField(TEXT("profiles"), Profiles))
	{
		return;
	}
	const uint32 Instance = AcBridgeInstance::Get();
	const TSharedPtr<FJsonObject>* ActiveByInstance = nullptr;
	const TSharedPtr<FJsonObject>* Entry = nullptr;
	if (!RequestedProfile.IsEmpty())
	{
		if (!IsDeveloperProfileLabel(RequestedProfile) || !(*Profiles)->TryGetObjectField(RequestedProfile, Entry))
		{
			return;
		}
		OutProfile = RequestedProfile;
	}
	else if (Instance && Index->TryGetObjectField(TEXT("active_by_instance"), ActiveByInstance) &&
		(*ActiveByInstance)->TryGetStringField(FString::FromInt(Instance), OutProfile) &&
		(*Profiles)->TryGetObjectField(OutProfile, Entry))
	{
		bOutCheckoutSelected = true;
	}
	else if (!Index->TryGetStringField(TEXT("active"), OutProfile) ||
		!(*Profiles)->TryGetObjectField(OutProfile, Entry))
	{
		return;
	}
	(*Entry)->TryGetStringField(TEXT("account"), OutAccount);
	(*Entry)->TryGetStringField(TEXT("char"), OutCharacter);
	(*Entry)->TryGetStringField(TEXT("server"), OutServer);
}

bool UAcLobbyDomain::ParseDeveloperLoginArgs(const TArray<FString>& Args, FAcDeveloperLoginArgs& OutArgs)
{
	OutArgs = {};
	int32 End = Args.Num();
	EAcLobbyEmulator ParsedEmulator = EAcLobbyEmulator::Ace;
	if (End > 0 && AcLobbyStore::ParseEmulator(Args[End - 1], ParsedEmulator))
	{
		OutArgs.ExplicitEmulator = ParsedEmulator;
		--End;
	}
	if (End > 0 && Args[End - 1].Equals(TEXT("enter"), ESearchCase::IgnoreCase))
	{
		OutArgs.bEnterCharacter = true;
		--End;
	}
	if (End > 1)
	{
		return false;
	}
	if (End == 1)
	{
		OutArgs.Profile = Args[0];
	}
	return true;
}

UAcLobbyDomain::FAcDeveloperLoginEmulator UAcLobbyDomain::ResolveDeveloperLoginEmulator(
	TOptional<EAcLobbyEmulator> ExplicitEmulator, const FAcLobbyServer* SavedServer, bool bKnownClassicGdl)
{
	if (ExplicitEmulator.IsSet())
	{
		return {ExplicitEmulator.GetValue(), TEXT("explicit argument"), false};
	}
	if (SavedServer)
	{
		return {SavedServer->Emulator, TEXT("saved in the lobby"), false};
	}
	if (bKnownClassicGdl)
	{
		return {EAcLobbyEmulator::Gdle, TEXT("detected by server status check"), false};
	}
	return {EAcLobbyEmulator::Ace, TEXT("server not saved in the lobby"), true};
}

const TCHAR* UAcLobbyDomain::DescribeUnsavedLoginTimeoutHint(bool bFailed, bool bUnsavedDefaultAceLogin,
	EAcNativeSessionError Error)
{
	if (bFailed && bUnsavedDefaultAceLogin &&
		(Error == EAcNativeSessionError::NoServerResponse || Error == EAcNativeSessionError::LoginTimeout))
	{
		return TEXT(" (server not saved in the lobby, defaulted to ACE; a GDLE server needs its type, e.g. ac.Native.Login [profile] [enter] gdle)");
	}
	return TEXT("");
}

bool UAcLobbyDomain::PlayDeveloperProfile(const FString& RequestedProfile, bool bEnterCharacter,
	TOptional<EAcLobbyEmulator> ExplicitEmulator)
{
	if (!IsNativeBackend() || Phase != EAcLobbyPhase::Idle)
	{
		return false;
	}
	FString Profile;
	FString Account;
	FString Character;
	FString Server;
	bool bCheckoutSelected = false;
	ReadDeveloperProfileIndex(RequestedProfile, Profile, Account, Character, Server, bCheckoutSelected);
	FString Password;
	if (!bCheckoutSelected)
	{
		const FString EnvironmentAccount = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_ACCOUNT"));
		const FString EnvironmentCharacter = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_CHAR"));
		if (!EnvironmentAccount.IsEmpty() && !EnvironmentCharacter.IsEmpty())
		{
			Password = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_PASSWORD"));
			if (!Password.IsEmpty())
			{
				Account = EnvironmentAccount;
				Character = EnvironmentCharacter;
			}
		}
	}
	if (Password.IsEmpty() && IsDeveloperProfileLabel(Profile) && !Character.IsEmpty())
	{
		FString VaultAccount;
		AcLobbyCredentials::ReadDeveloperProfile(Profile, VaultAccount, Password);
		if (Account.IsEmpty())
		{
			Account = MoveTemp(VaultAccount);
		}
	}
	if (Server.IsEmpty())
	{
		Server = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_SERVER"));
	}
	if (Server.IsEmpty())
	{
		Server = TEXT("127.0.0.1:9000");
	}
	FString Host = Server;
	FString PortText;
	int32 Port = 9000;
	const bool bPortValid = !Server.Split(TEXT(":"), &Host, &PortText) || LexTryParseString(Port, *PortText);
	if (Account.IsEmpty() || Password.IsEmpty() || !bPortValid ||
		!AcLobbyStore::IsValidHost(Host) || !AcLobbyStore::IsValidPort(Port))
	{
		AcLobbyCredentials::Scrub(Password);
		SetStatus(NSLOCTEXT("MattekarLobby", "NativeDevProfile", "Choose a developer profile with credentials and a valid server address."), EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	const FAcLobbyServer* SavedServer = State.FindServerAt(Host, Port);
	const FAcDeveloperLoginEmulator Resolved = ResolveDeveloperLoginEmulator(
		ExplicitEmulator, SavedServer, IsKnownClassicGdl(Host, Port));
	UE_LOG(LogAcUi, Log, TEXT("Native login to %s:%d as %s (%s)"),
		*Host, Port, AcLobbyStore::EmulatorKey(Resolved.Emulator), Resolved.Source);
	// Load Decal as a player's Play has it.
	if (!StartNative(Host, static_cast<uint16>(Port), Account, Password, IsDecalInstalled(),
		ResolveLoginDatFolder(Host, static_cast<uint16>(Port)), Resolved.Emulator))
	{
		return false;
	}
	Native->bUnsavedDefaultAceLogin = Resolved.bUnsavedDefaultAce;
	if (bEnterCharacter)
	{
		// As a launcher's -user does: one entry attempt from the first roster, so an unattended run
		// (a staged perf capture) can reach the world without the pre-world tools.
		Native->LauncherCharacter = Character;
	}
	return true;
}
#endif
