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

static FString DeriveNativeAccountScope(const FString& Host, uint16 Port, const FString& Account)
{
	// Same v1 scope as the hosted lobby, so switching the backend keeps per-account settings.
	const FString Identity = FString::Printf(TEXT("%s:%u\n%s"), *Host, static_cast<uint32>(Port), *Account);
	uint64 Hash = 14695981039346656037ull;
	for (TCHAR Unit : Identity)
	{
		Hash ^= static_cast<uint16>(Unit >= TEXT('A') && Unit <= TEXT('Z') ? Unit + (TEXT('a') - TEXT('A')) : Unit);
		Hash *= 1099511628211ull;
	}
	return FString::Printf(TEXT("v1-%016llx"), static_cast<unsigned long long>(Hash));
}

bool UAcLobbyDomain::StartNative(const FString& Host, uint16 Port, const FString& Account, FString& Password,
	bool bOpenDecalEndpoint, const FString& DatFolderId)
{
	FGenericCrashContext::SetGameData(TEXT("Mattekar.NativeSessionEnd"), FString());
	const FString DatDirectory = AcResolveNativeDatDirectory(DatFolderId);
	const FText DatProblem = DescribeLoginDatProblem(DatDirectory);
	if (!DatProblem.IsEmpty())
	{
		AcLobbyCredentials::Scrub(Password);
		SetStatus(DatProblem, EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	const FString AccountScope = DeriveNativeAccountScope(Host, Port, Account);
	WaitForRetiringNativeAccount(AccountScope);
	ApplyNativeRynthCoreChoice();
	Native->Session = FAcNativeSession::Start(Host, Port, Account, Password, DatDirectory, bOpenDecalEndpoint,
		AcResolveDatOverlaySourceKey(DatDirectory, DatFolderId));
	if (!Native->Session)
	{
		SetStatus(NSLOCTEXT("MattekarLobby", "NativeStartup", "Mattekar couldn't start the native session."), EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	Native->AccountScope = AccountScope;
	Native->LocalContentError.Reset();
	LoginAccountName = Account;
	LoginServerHost = Host;
	LoginServerPort = Port;
	Native->Update = {};
	Native->AdvanceSessionEpoch();
	Native->bEnterRequested = false;
	// -MattekarNativeDecal opens the endpoint for a plugin host the developer attaches by hand
	// (re/wire/native-decal-actions.md); the endpoint takes one host, so the lobby starts none.
	Native->bManualDecalHost = FParse::Param(FCommandLine::Get(), TEXT("MattekarNativeDecal"));
	Native->DecalHost.BeginLogin();
	Native->bDecalHostEntry = false;
	Native->bDecalHostList = false;
	Phase = EAcLobbyPhase::LoggingIn;
	SetStatus(NSLOCTEXT("MattekarLobby", "NativeConnecting", "Connecting to the server..."), EAcUiTone::Normal);
	Broadcast();
	return true;
}

void UAcLobbyDomain::ApplyNativeDecalChoice()
{
	if (!Native || Native->bManualDecalHost)
	{
		return;
	}
	if (!State.bLoadDecal || !IsDecalInstalled())
	{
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

void UAcLobbyDomain::TickNative()
{
	Native->DecalHost.Tick(FPlatformTime::Seconds(), State.bLoadDecal ? Subsystem.Get() : nullptr);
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
			IsDecalInstalled(), ResolveLoginDatFolder(Request.Host, static_cast<uint16>(Request.Port))))
		{
			Native->LauncherCharacter.Reset();
		}
		AcLobbyCredentials::Scrub(Request.Password);
	}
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
			AcWorldSet::RefreshSource(Native->Session->GetDatDirectory());
			if (Subsystem && !Subsystem->SelectSessionContent(
				Native->Session->GetDatDirectory(), true, Native->LocalContentError))
			{
				CloseNative();
				SetStatus(FText::FromString(Native->LocalContentError), EAcUiTone::Negative);
				Broadcast();
				return true;
			}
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
		SetStatus(Native->Update.ErrorText.IsEmpty()
			? NSLOCTEXT("MattekarLobby", "NativeDisconnecting", "Closing the connection to the server...")
			: FText::FromString(Native->Update.ErrorText),
			Native->Update.ErrorText.IsEmpty() ? EAcUiTone::Muted : EAcUiTone::Negative);
		break;
	case EAcNativeSessionPhase::Closed:
	case EAcNativeSessionPhase::Failed:
	{
		const bool bFailed = Native->Update.Phase == EAcNativeSessionPhase::Failed;
		if (bFailed && Native->Update.Error == EAcNativeSessionError::NoServerResponse)
		{
			RefreshFailedLoginServerStatus();
		}
		const FString EndState = FString::Printf(TEXT("logoff_confirmed=%u error=%u world_entries=%llu"),
			Native->Update.bLogoffConfirmed ? 1u : 0u, static_cast<uint32>(Native->Update.Error),
			Native->Update.WorldEntrySequence);
		FGenericCrashContext::SetGameData(TEXT("Mattekar.NativeSessionEnd"), EndState);
		UE_LOG(LogAcUi, Log, TEXT("Native session teardown begin: %s"), *EndState);
		Native->LauncherCharacter.Reset();
		Native->DecalHost.Release(FPlatformTime::Seconds());
		SetStatus(!Native->LocalContentError.IsEmpty() ? FText::FromString(Native->LocalContentError)
			: !Native->Update.ErrorText.IsEmpty() ? FText::FromString(Native->Update.ErrorText)
			: bFailed ? AcLobbyNativeStatus::DescribeError(Native->Update.Error)
			: (Native->Update.bLogoffConfirmed ? NSLOCTEXT("MattekarLobby", "NativeLoggedOut", "Logged out.")
				: FText::GetEmpty()), bFailed || !Native->LocalContentError.IsEmpty() ? EAcUiTone::Negative : EAcUiTone::Muted);
		Native->Session.Reset();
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

bool UAcLobbyDomain::CloseNative()
{
	if (!Native->Session || Phase == EAcLobbyPhase::ClientEnding)
	{
		return false;
	}
	Native->Session->RequestClose();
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
	CloseNative();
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

bool UAcLobbyDomain::PlayDeveloperProfile(const FString& RequestedProfile)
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
	// Load Decal as a player's Play has it.
	return StartNative(Host, static_cast<uint16>(Port), Account, Password, IsDecalInstalled(),
		ResolveLoginDatFolder(Host, static_cast<uint16>(Port)));
}
#endif
