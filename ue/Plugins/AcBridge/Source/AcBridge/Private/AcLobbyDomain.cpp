#include "AcLobbyDomain.h"
#include "AcNativeDatDirectory.h"
#include "AcWorldSet.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterScreens.h"
#include "AcInstallMove.h"
#include "AcLobbyLink.h"
#include "AcLobbyNativeStatus.h"
#include "AcLobbyScreen.h"
#include "AcLocalSettingsScope.h"
#include "AcNativeConsoleCommands.h"
#include "AcNativeDecalSidecar.h"
#include "AcNativeSessionTypes.h"
#include "AcPresentationFrame.h"
#include "AcTeleportGate.h"
#include "AcUiZBands.h"
#include "AcWaitingFolders.h"
#include "Async/Async.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "MattekarContentBootstrap.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Util/AcAtomicFile.h"

THIRD_PARTY_INCLUDES_START
#include "ac_lobby_link.h"
THIRD_PARTY_INCLUDES_END

/** How long the host's pipe may take to appear before the lobby says the host is gone. */
static constexpr double AcLobbyConnectTimeoutSeconds = 15.0;
static const FName AcLobbyCursorLease(TEXT("lobby.screen"));

TOptional<bool> UAcLobbyDomain::GetNativeBackendLaunchOverride()
{
	FString Backend;
	if (FParse::Value(FCommandLine::Get(), TEXT("MattekarBackend="), Backend))
	{
		return Backend.Equals(TEXT("native"), ESearchCase::IgnoreCase);
	}
	// The retail host's lobby link names the retail backend even without the switch.
	FString LobbyPipe;
	if (FParse::Value(FCommandLine::Get(), TEXT("MattekarLobby="), LobbyPipe))
	{
		return false;
	}
	return {};
}

/** A pipe name as the host gives it, accepted only in its own form (a bare Mattekar.Lobby.<pid> gets its prefix). */
static FString AcLobbyNormalizePipe(FString Value)
{
	Value.TrimStartAndEndInline();
	if (Value.StartsWith(TEXT("Mattekar.Lobby."), ESearchCase::IgnoreCase))
	{
		Value = TEXT("\\\\.\\pipe\\") + Value;
	}
	return AcLobbyLinkCodec::IsLobbyPipeName(Value) ? Value : FString();
}

/** The pipe the host named on the command line, or empty. */
static FString AcLobbyPipeFromCommandLine()
{
	FString Value;
	if (!FParse::Value(FCommandLine::Get(), TEXT("MattekarLobby="), Value, false) || Value.IsEmpty())
	{
		return FString();
	}
	const FString Pipe = AcLobbyNormalizePipe(Value);
	if (Pipe.IsEmpty())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: -MattekarLobby does not name a lobby pipe; lobby mode is off"));
	}
	return Pipe;
}

void UAcLobbyDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	InstalledSetup = FindInstalledSetup();
	RefreshSkippedUpdate();
	const bool bNative = IsNativeBackendRequested();
	UE_LOG(LogAcUi, Log, TEXT("Mattekar backend: %s"), bNative ? TEXT("native") : TEXT("retail"));
	if (bNative)
	{
		EnterNativeLobby();
		return;
	}
	const FString Pipe = AcLobbyPipeFromCommandLine();
	if (!Pipe.IsEmpty())
	{
		EnterLobbyMode(Pipe);
	}
}

bool UAcLobbyDomain::AttachToHost(const FString& InPipeName)
{
	const FString Pipe = AcLobbyNormalizePipe(InPipeName);
	if (IsLobbyMode() || Pipe.IsEmpty())
	{
		return false;
	}
	if (bPreview)
	{
		SetPreview(false, false);
	}
	EnterLobbyMode(Pipe);
	Broadcast();
	return true;
}

void UAcLobbyDomain::EnterLobbyMode(const FString& InPipeName)
{
	PipeName = InPipeName;
	Link = MakeShared<FAcLobbyLink>();
	StoreDirectory = AcLobbyStore::DefaultDirectory();
	LoadStore();
	Phase = EAcLobbyPhase::Connecting;
	ConnectDeadlineSeconds = FPlatformTime::Seconds() + AcLobbyConnectTimeoutSeconds;
	SetStatus(NSLOCTEXT("MattekarLobby", "Starting", "Starting the lobby..."), EAcUiTone::Muted);
	UE_LOG(LogAcUi, Log, TEXT("Lobby: lobby mode (ADR 0054); waiting for the host's pipe"));
}

void UAcLobbyDomain::InitializeForTests(const FString& InStoreDirectory)
{
	PipeName = FString(ANSI_TO_TCHAR(AC_LOBBY_PIPE_PREFIX)) + TEXT("0");
	StoreDirectory = InStoreDirectory;
	LoadStore();
	Phase = EAcLobbyPhase::Waiting;
	bDirectoryRequested = true;
}

void UAcLobbyDomain::Deinitialize()
{
	TeardownScreen();
	if (Link)
	{
		Link->Close();
	}
	Link.Reset();
	LeaveNativeLobby();
	if (PrepareProcess.IsValid())
	{
		// Setup goes on preparing on its own; the game only stops waiting for it.
		FPlatformProcess::CloseProc(PrepareProcess);
	}
	if (UpdateProcess.IsValid())
	{
		FPlatformProcess::CloseProc(UpdateProcess);
	}
	Subsystem = nullptr;
	Phase = EAcLobbyPhase::Inactive;
}

void UAcLobbyDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	if (Phase == EAcLobbyPhase::Inactive)
	{
		return;
	}
	TickPrepareDatFolder();
	const UAcTeleportGate* const Gate = Subsystem ? Subsystem->GetTeleportGate() : nullptr;
	// This tick runs before the frame is read: Ctx does not know yet whether the player is in the world.
	TickFolders(Subsystem && Subsystem->WasLastFrameInWorld() && !(Gate && Gate->IsHolding()));
	TickUpdateCheck();
	if (IsNativeBackend())
	{
		TickNative();
		ApplyNativeModernBehaviours(Ctx.World);
	}
	else
	{
		PumpLink();
		TrackBridge();
	}
	UpdateScreenAndGameplayInput();
	TickServerStatus();
	UpdateNativeRenderDiagnostics();
}

void UAcLobbyDomain::UpdateNativeRenderDiagnostics()
{
	if (!IsNativeBackend())
	{
		return;
	}
	const UWorld* World = GetWorld();
	const UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	const bool bWorldRenderingDisabled = Viewport && Viewport->bDisableWorldRendering;
	const uint32 RenderState = static_cast<uint32>(Phase) | (IsScreenPresent() ? 0x100u : 0u)
		| (bWorldRenderingDisabled ? 0x200u : 0u);
	const double NowSeconds = FPlatformTime::Seconds();
	const bool bChanged = RenderState != LastNativeRenderState;
	if (bChanged)
	{
		LastNativeRenderState = RenderState;
		NativeRenderStateSinceSeconds = NowSeconds;
		// Retain the frontend state even when the GPU faults many frames after teardown.
		FGenericCrashContext::SetGameData(TEXT("Mattekar.NativeFrontend"), DescribeNativeRenderState(RenderState));
		constexpr uint32 WorldRenderingBit = 0x200u;
		if (LoggedNativeRenderState != MAX_uint32 && ((RenderState ^ LoggedNativeRenderState) & ~WorldRenderingBit) == 0)
		{
			// A world_rendering-only flip: the portal gate renders the covered world at 4 Hz during a
			// load (#7828), so log it once it settles rather than every flip.
			++NativeRenderFlipsSinceLog;
			return;
		}
	}
	else if (NativeRenderFlipsSinceLog == 0 || NowSeconds - NativeRenderStateSinceSeconds < 1.0)
	{
		return;
	}
	const FString Flips = NativeRenderFlipsSinceLog > 0 ? FString::Printf(TEXT(" (%s %d world_rendering flips)"),
		bChanged ? TEXT("after") : TEXT("settled after"), NativeRenderFlipsSinceLog) : FString();
	UE_LOG(LogAcUi, Log, TEXT("Native frontend rendering: %s%s"), *DescribeNativeRenderState(RenderState), *Flips);
	LoggedNativeRenderState = RenderState;
	NativeRenderFlipsSinceLog = 0;
}

FString UAcLobbyDomain::DescribeNativeRenderState(uint32 RenderState)
{
	return FString::Printf(TEXT("phase=%u lobby=%u world_rendering=%s"), RenderState & 0xFFu,
		(RenderState & 0x100u) ? 1u : 0u, (RenderState & 0x200u) ? TEXT("disabled") : TEXT("enabled"));
}

void UAcLobbyDomain::UpdateScreenAndGameplayInput()
{
	if (ShouldShowScreen())
	{
		EnsureScreen();
	}
	else
	{
		TeardownScreen();
	}
	if (Phase != EAcLobbyPhase::NativeInWorld)
	{
		bGameplayInputRestored = false;
	}
	else if (!bGameplayInputRestored)
	{
		const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
		const UWorld* World = GetWorld();
		UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
		if (Viewport && (!Input || !Input->IsGameplayInputSuppressed()))
		{
			// The controller can already be bound, and Settings may have left the roster in UI-only mode.
			Viewport->SetIgnoreInput(false);
			UAcBridgeInput::RestoreGameplayMouseCapture(*Viewport);
			bGameplayInputRestored = true;
		}
	}
}

bool UAcLobbyDomain::AllowsBridgeConnect() const
{
	return !IsNativeBackend() && (!IsLobbyMode() || Phase == EAcLobbyPhase::Ready);
}

bool UAcLobbyDomain::IsBusy() const
{
	return bCheckingDatStamps || PrepareProcess.IsValid() || Phase == EAcLobbyPhase::Connecting || Phase == EAcLobbyPhase::Waiting ||
		Phase == EAcLobbyPhase::LoggingIn || Phase == EAcLobbyPhase::Ready ||
		Phase == EAcLobbyPhase::ClientEnding || (bPreview && bPreviewBusy);
}

void UAcLobbyDomain::SetStatus(const FText& Text, EAcUiTone Tone)
{
	SetStatus(FAcLobbyStatusMessage::MakePlain(Text), Tone);
}

void UAcLobbyDomain::SetStatus(const FAcLobbyStatusMessage& Message, EAcUiTone Tone)
{
	StatusMessage = Message;
	StatusText = Message.ToFlatText();
	StatusTone = Tone;
	PrepareDatDirectory.Reset();
}

FString UAcLobbyDomain::FindStatusServerId(const FString& FallbackServerId) const
{
	if (!LoginServerHost.IsEmpty() && LoginServerPort > 0)
	{
		if (const FAcLobbyServer* Server = State.FindServerAt(LoginServerHost, LoginServerPort))
		{
			return Server->Id;
		}
	}
	return FallbackServerId;
}

void UAcLobbyDomain::LoseHost(const FText& Text)
{
	if (Link)
	{
		Link->Close();
	}
	Phase = EAcLobbyPhase::HostLost;
	SetStatus(Text, EAcUiTone::Negative);
	UE_LOG(LogAcUi, Warning, TEXT("Lobby: the host link is gone (%s)"), *Text.ToString());
	Broadcast();
}

void UAcLobbyDomain::PumpLink()
{
	if (!Link || bPreview || Phase == EAcLobbyPhase::HostLost)
	{
		return;
	}
	if (!Link->IsOpen())
	{
		if (Phase != EAcLobbyPhase::Connecting)
		{
			LoseHost(NSLOCTEXT("MattekarLobby", "HostGone", "The Mattekar launcher closed, so you can't log in. Quit and start Mattekar again."));
			return;
		}
		if (Link->TryOpen(PipeName))
		{
			Phase = EAcLobbyPhase::Waiting;
			UE_LOG(LogAcUi, Log, TEXT("Lobby: connected to the host's pipe"));
			Broadcast();
		}
		else if (FPlatformTime::Seconds() >= ConnectDeadlineSeconds)
		{
			LoseHost(NSLOCTEXT("MattekarLobby", "HostMissing", "The Mattekar launcher isn't answering, so you can't log in. Quit and start Mattekar again."));
		}
		return;
	}
	TArray<FAcLobbyMessage> Messages;
	const bool bOpen = Link->Poll(Messages);
	for (const FAcLobbyMessage& Message : Messages)
	{
		HandleMessage(Message);
	}
	if (!bOpen && Phase != EAcLobbyPhase::HostLost)
	{
		LoseHost(NSLOCTEXT("MattekarLobby", "HostGone", "The Mattekar launcher closed, so you can't log in. Quit and start Mattekar again."));
	}
}

void UAcLobbyDomain::HandleMessageForTests(const FAcLobbyMessage& Message)
{
	HandleMessage(Message);
}

void UAcLobbyDomain::HandleMessage(const FAcLobbyMessage& Message)
{
	switch (Message.Kind)
	{
	case EAcLobbyMessageKind::Hello:
		if (Message.Version != AC_LOBBY_LINK_VERSION)
		{
			UE_LOG(LogAcUi, Warning, TEXT("Lobby: the host speaks link version %u, this build %u"),
				Message.Version, static_cast<uint32>(AC_LOBBY_LINK_VERSION));
			LoseHost(NSLOCTEXT("MattekarLobby", "VersionMismatch", "This Mattekar doesn't match its launcher. Reinstall Mattekar."));
			return;
		}
		if (Phase == EAcLobbyPhase::Waiting || Phase == EAcLobbyPhase::Connecting)
		{
			Phase = EAcLobbyPhase::Idle;
			SetStatus(FText::GetEmpty(), EAcUiTone::Muted);
		}
		break;
	case EAcLobbyMessageKind::Status:
		if (Phase == EAcLobbyPhase::LoggingIn)
		{
			SetStatus(Message.Text.IsEmpty() ? NSLOCTEXT("MattekarLobby", "StartingGame", "Starting the game...")
				: FText::FromString(Message.Text), EAcUiTone::Normal);
		}
		break;
	case EAcLobbyMessageKind::Ready:
		// The account scope first: every store that reads it on the coming connection must see this account's.
		AcLocalSettingsScope::SetAccountScope(Message.AccountScope);
		if (!AcLocalSettingsScope::IsValidV1Token(Message.AccountScope))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Lobby: READY carried no valid account scope; local settings are read-only"));
		}
		Phase = EAcLobbyPhase::Ready;
		bConnectedSinceReady = false;
		SetStatus(NSLOCTEXT("MattekarLobby", "Ready", "Logged in. Loading your characters..."), EAcUiTone::Normal);
		UE_LOG(LogAcUi, Log, TEXT("Lobby: the host reports the client ready"));
		break;
	case EAcLobbyMessageKind::Failed:
		FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_RETAIL_DAT_DIRECTORY"), TEXT(""));
		Phase = EAcLobbyPhase::Idle;
		// The player's own Cancel ends in FAILED too ("The login was cancelled."): no error colour for it.
		SetStatus(Message.Text.IsEmpty() ? NSLOCTEXT("MattekarLobby", "Failed", "The login failed.") :
			FText::FromString(Message.Text), bCancelRequested ? EAcUiTone::Muted : EAcUiTone::Negative);
		bCancelRequested = false;
		UE_LOG(LogAcUi, Log, TEXT("Lobby: the host reports the login failed"));
		break;
	case EAcLobbyMessageKind::ClientClosed:
		FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_RETAIL_DAT_DIRECTORY"), TEXT(""));
		Phase = EAcLobbyPhase::Idle;
		bConnectedSinceReady = false;
		SetStatus(Message.Text.IsEmpty() ? NSLOCTEXT("MattekarLobby", "ClientClosed", "The game closed.") :
			FText::FromString(Message.Text), EAcUiTone::Normal);
		UE_LOG(LogAcUi, Log, TEXT("Lobby: the host reports the client closed"));
		break;
	default:
		return;
	}
	Broadcast();
}

void UAcLobbyDomain::TrackBridge()
{
	const bool bConnected = Subsystem && Subsystem->GetReader() && Subsystem->GetReader()->IsConnected();
	if (bConnected != bReaderConnected)
	{
		// Play waits for a closing client's section to go; the screen hears when it has.
		bReaderConnected = bConnected;
		Broadcast();
	}
	if (Phase != EAcLobbyPhase::Ready)
	{
		return;
	}
	if (bConnected)
	{
		bConnectedSinceReady = true;
	}
	else if (bConnectedSinceReady)
	{
		// The client went away under character select or the world; the host's CLIENT_CLOSED says how.
		bConnectedSinceReady = false;
		Phase = EAcLobbyPhase::ClientEnding;
		SetStatus(NSLOCTEXT("MattekarLobby", "ClientEnded", "The game closed. Returning to the server list..."),
			EAcUiTone::Muted);
		Broadcast();
	}
}

bool UAcLobbyDomain::ShouldShowScreen() const
{
	if (bPreview)
	{
		return true;
	}
	if (IsNativeBackend())
	{
		return Phase != EAcLobbyPhase::Ready && Phase != EAcLobbyPhase::NativeInWorld;
	}
	const bool bConnected = Subsystem && Subsystem->GetReader() && Subsystem->GetReader()->IsConnected();
	// While a client is up it owns the screen: after READY, and after a host loss (the game goes on).
	return !bConnected || !(Phase == EAcLobbyPhase::Ready || Phase == EAcLobbyPhase::HostLost);
}

void UAcLobbyDomain::EnsureScreen()
{
	UWorld* World = GetWorld();
	if (Screen || !World || !World->GetGameViewport())
	{
		return;
	}
	Screen = CreateWidget<UAcLobbyScreen>(World, UAcLobbyScreen::StaticClass());
	if (!Screen)
	{
		return;
	}
	Screen->SetLobbyDomain(this);
	if (IsNativeBackend())
	{
		// The lobby only needs ordinary pointer interaction while it owns the viewport.
		UGameViewportClient& Viewport = *World->GetGameViewport();
		Viewport.SetMouseCaptureMode(EMouseCaptureMode::NoCapture);
		Viewport.SetHideCursorDuringCapture(false);
	}
	Screen->AddToViewport(AcUiZBands::Lobby);
	AcInstallMove::RecordAtNormalClose();
	if (UGameInstance* GameInstance = World->GetGameInstance())
	{
		if (UMattekarCursorSubsystem* Cursor = GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Cursor->SetVisibilityLease(AcLobbyCursorLease, true, 1000, true);
		}
	}
	if (!bDirectoryRequested && !bServerStatusPreview)
	{
		bDirectoryRequested = true;
		RefreshDirectory();
	}
}

void UAcLobbyDomain::TeardownScreen()
{
	ServerStatus.Reset();
	if (!Screen)
	{
		return;
	}
	// On to character select over the same scene, it fades out by itself.
	if (Phase != EAcLobbyPhase::Ready || !Screen->LeaveOverScene())
	{
		Screen->RemoveFromParent();
	}
	Screen = nullptr;
	const UWorld* World = GetWorld();
	if (UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr)
	{
		if (UMattekarCursorSubsystem* Cursor = GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Cursor->ClearVisibilityLease(AcLobbyCursorLease);
		}
	}
}

bool UAcLobbyDomain::IsNativeDecalHostInstalled()
{
	return !FAcNativeDecalSidecar::FindExecutable().IsEmpty();
}

void UAcLobbyDomain::LoadStore()
{
	FString Diagnostic;
	bStoreUnreadable = AcLobbyStore::Load(AcLobbyStore::StatePath(StoreDirectory), State, Diagnostic)
		== EAcLobbyLoadResult::Unreadable;
	if (!Diagnostic.IsEmpty())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: %s"), *Diagnostic);
	}
	AccountsWithPassword.Reset();
	for (const FAcLobbyAccount& Account : State.Accounts)
	{
		FString Password;
		if (AcLobbyCredentials::Read(Account.Id, Password))
		{
			AccountsWithPassword.Add(Account.Id);
		}
		AcLobbyCredentials::Scrub(Password);
	}
	bDecalInstalled = !AcLobbyStore::FindDecalInject().IsEmpty();
	bDecalHostInstalled = IsNativeDecalHostInstalled();
}

bool UAcLobbyDomain::SaveStore()
{
	if (bStoreUnreadable)
	{
		// The saved lobby could not be read, so State does not hold it: saving would wipe it (#9059).
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: not saved, lobby.json could not be read this session"));
		return false;
	}
	FString Diagnostic;
	const bool bSaved = AcLobbyStore::Save(AcLobbyStore::StatePath(StoreDirectory), State, Diagnostic);
	if (!bSaved)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: %s"), *Diagnostic);
	}
	return bSaved;
}

bool UAcLobbyDomain::CommitStore(const FAcLobbyState& Before, FText& OutError)
{
	if (SaveStore())
	{
		return true;
	}
	State = Before;
	if (bStoreUnreadable)
	{
		OutError = NSLOCTEXT("MattekarLobby", "StoreUnreadable", "Mattekar couldn't read your saved servers and accounts, so it won't save over them. Close anything that may hold the Mattekar folder in your local app data (such as a virus scan) and restart Mattekar.");
		return false;
	}
	OutError = NSLOCTEXT("MattekarLobby", "StoreNotSaved", "Mattekar couldn't save your servers and accounts, so nothing changed. Check that the Mattekar folder in your local app data can be written.");
	return false;
}

FString UAcLobbyDomain::SaveServer(const FAcLobbyServer& Server, FText& OutError)
{
	FAcLobbyServer Clean = Server;
	Clean.Name.TrimStartAndEndInline();
	Clean.Host.TrimStartAndEndInline();
	Clean.Description.TrimStartAndEndInline();
	if (Clean.Name.IsEmpty())
	{
		OutError = NSLOCTEXT("MattekarLobby", "ServerNameMissing", "Give the server a name.");
		return FString();
	}
	if (!AcLobbyStore::IsValidHost(Clean.Host))
	{
		OutError = NSLOCTEXT("MattekarLobby", "ServerHostInvalid", "Enter the server's address: a host name or IP address, without the port.");
		return FString();
	}
	if (!AcLobbyStore::IsValidPort(Clean.Port))
	{
		OutError = NSLOCTEXT("MattekarLobby", "ServerPortInvalid", "Enter a port from 1 to 65535.");
		return FString();
	}
	if (!Clean.DatFolderId.IsEmpty() && AcResolveNativeDatDirectory(Clean.DatFolderId).IsEmpty())
	{
		OutError = DescribeLoginDatProblem(FString()).ToFlatText();
		return FString();
	}
	const FAcLobbyState Before = State;
	if (FAcLobbyServer* Existing = Clean.Id.IsEmpty() ? nullptr : State.FindServer(Clean.Id))
	{
		// The links are the directory's; editing never adds one.
		Clean.WebsiteUrl = Existing->WebsiteUrl;
		Clean.DiscordUrl = Existing->DiscordUrl;
		*Existing = Clean;
	}
	else
	{
		Clean.Id = AcLobbyStore::NewId();
		State.Servers.Add(Clean);
	}
	if (!CommitStore(Before, OutError))
	{
		return FString();
	}
	Broadcast();
	return Clean.Id;
}

bool UAcLobbyDomain::RemoveServer(const FString& ServerId)
{
	const FAcLobbyState Before = State;
	if (State.Servers.RemoveAll([&ServerId](const FAcLobbyServer& Server) { return Server.Id == ServerId; }) == 0)
	{
		return false;
	}
	if (State.LastServerId == ServerId)
	{
		State.LastServerId.Reset();
	}
	FText Error;
	if (!CommitStore(Before, Error))
	{
		return false;
	}
	Broadcast();
	return true;
}

FString UAcLobbyDomain::AddAccount(const FString& Alias, const FString& UserName, FString& Password, FText& OutError)
{
	FAcLobbyAccount Account;
	Account.Id = AcLobbyStore::NewId();
	Account.Alias = Alias.TrimStartAndEnd();
	Account.UserName = UserName.TrimStartAndEnd();
	if (Account.UserName.IsEmpty())
	{
		AcLobbyCredentials::Scrub(Password);
		OutError = NSLOCTEXT("MattekarLobby", "AccountNameMissing", "Enter the account name.");
		return FString();
	}
	if (Password.IsEmpty())
	{
		OutError = NSLOCTEXT("MattekarLobby", "AccountPasswordMissing", "Enter the account's password.");
		return FString();
	}
	const bool bStored = AcLobbyCredentials::Write(Account.Id, Account.UserName, Password);
	AcLobbyCredentials::Scrub(Password);
	if (!bStored)
	{
		OutError = NSLOCTEXT("MattekarLobby", "AccountPasswordNotStored", "Windows didn't save the password, so the account wasn't added.");
		return FString();
	}
	const FAcLobbyState Before = State;
	State.Accounts.Add(Account);
	if (!CommitStore(Before, OutError))
	{
		// The account was never saved, so its password must not stay behind in Credential Manager.
		AcLobbyCredentials::Delete(Account.Id);
		return FString();
	}
	AccountsWithPassword.Add(Account.Id);
	Broadcast();
	return Account.Id;
}

bool UAcLobbyDomain::UpdateAccount(const FString& AccountId, const FString& Alias, const FString& UserName,
	FString& Password, FText& OutError)
{
	FAcLobbyAccount* Account = State.Accounts.FindByPredicate(
		[&AccountId](const FAcLobbyAccount& Candidate) { return Candidate.Id == AccountId; });
	const FString CleanName = UserName.TrimStartAndEnd();
	if (!Account || CleanName.IsEmpty())
	{
		AcLobbyCredentials::Scrub(Password);
		OutError = NSLOCTEXT("MattekarLobby", "AccountNameMissing", "Enter the account name.");
		return false;
	}
	const bool bCredentialChange = !Password.IsEmpty() || CleanName != Account->UserName;
	// lobby.json first: if it cannot be written, the credential is never touched.
	const FAcLobbyState Before = State;
	Account->Alias = Alias.TrimStartAndEnd();
	Account->UserName = CleanName;
	if (!CommitStore(Before, OutError))
	{
		AcLobbyCredentials::Scrub(Password);
		return false;
	}
	if (bCredentialChange)
	{
		// A new user name keeps the stored password unless a new one is given; the credential names the user.
		FString Stored;
		if (Password.IsEmpty())
		{
			AcLobbyCredentials::Read(AccountId, Stored);
		}
		const FString& NewPassword = Password.IsEmpty() ? Stored : Password;
		const bool bStored = NewPassword.IsEmpty() || AcLobbyCredentials::Write(AccountId, CleanName, NewPassword);
		const bool bHasPassword = !NewPassword.IsEmpty();
		AcLobbyCredentials::Scrub(Stored);
		AcLobbyCredentials::Scrub(Password);
		if (!bStored)
		{
			// Put the saved details back so they still match the credential Windows kept.
			State = Before;
			SaveStore();
			Broadcast();
			OutError = NSLOCTEXT("MattekarLobby", "AccountPasswordNotUpdated", "Windows didn't save the password.");
			return false;
		}
		if (bHasPassword)
		{
			AccountsWithPassword.Add(AccountId);
		}
	}
	Broadcast();
	return true;
}

bool UAcLobbyDomain::RemoveAccount(const FString& AccountId)
{
	const FAcLobbyState Before = State;
	if (State.Accounts.RemoveAll([&AccountId](const FAcLobbyAccount& Account) { return Account.Id == AccountId; }) == 0)
	{
		return false;
	}
	if (State.LastAccountId == AccountId)
	{
		State.LastAccountId.Reset();
	}
	// The credential goes only once the account is gone from lobby.json, so a failed save keeps both.
	FText Error;
	if (!CommitStore(Before, Error))
	{
		return false;
	}
	if (!AcLobbyCredentials::Delete(AccountId))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: a removed account's saved password could not be deleted"));
	}
	AccountsWithPassword.Remove(AccountId);
	Broadcast();
	return true;
}

void UAcLobbyDomain::SetLastSelection(const FString& ServerId, const FString& AccountId)
{
	const FString Server = State.FindServer(ServerId) ? ServerId : FString();
	const FString Account = State.FindAccount(AccountId) ? AccountId : FString();
	if (Server == State.LastServerId && Account == State.LastAccountId)
	{
		return;
	}
	// Only the remembered choice for the next start: a failed save (logged) keeps the one on disk, and
	// the screen's current selection is unaffected.
	const FAcLobbyState Before = State;
	State.LastServerId = Server;
	State.LastAccountId = Account;
	FText Error;
	CommitStore(Before, Error);
}

bool UAcLobbyDomain::SetLoadDecal(bool bLoad)
{
	if (State.bLoadDecal == bLoad)
	{
		ApplyNativeDecalChoice();
		return true;
	}
	const FAcLobbyState Before = State;
	State.bLoadDecal = bLoad;
	FText Error;
	const bool bSaved = CommitStore(Before, Error);
	if (!bSaved)
	{
		SetStatus(Error, EAcUiTone::Negative);
	}
	else
	{
		ApplyNativeDecalChoice();
	}
	Broadcast();
	return bSaved;
}

bool UAcLobbyDomain::SetLoadRynthCore(bool bLoad)
{
	if (State.bLoadRynthCore == bLoad)
	{
		return true;
	}
	const FAcLobbyState Before = State;
	State.bLoadRynthCore = bLoad;
	FText Error;
	const bool bSaved = CommitStore(Before, Error);
	if (!bSaved)
	{
		SetStatus(Error, EAcUiTone::Negative);
	}
	else
	{
		ApplyRunningRynthCoreChoice();
	}
	Broadcast();
	return bSaved;
}

void UAcLobbyDomain::RefreshDirectory()
{
	if (bDirectoryLoading || bServerStatusPreview)
	{
		return;
	}
	bDirectoryLoading = true;
	DirectoryStatus = NSLOCTEXT("MattekarLobby", "DirectoryLoading", "Getting the community server list...");
	if (Directory.IsEmpty())
	{
		LoadDirectoryCache(FText::GetEmpty());
		DirectoryStatus = NSLOCTEXT("MattekarLobby", "DirectoryLoading", "Getting the community server list...");
	}
	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(AcLobbyDirectory::SourceUrl());
	Request->SetVerb(TEXT("GET"));
	Request->SetTimeout(20.0f);
	Request->OnProcessRequestComplete().BindWeakLambda(this,
		[this](FHttpRequestPtr, FHttpResponsePtr Response, bool bSucceeded)
		{
			const int32 Code = Response.IsValid() ? Response->GetResponseCode() : 0;
			const FString Body = bSucceeded && Response.IsValid() &&
				Response->GetContent().Num() <= AcLobbyDirectory::MaxBytes ? Response->GetContentAsString() : FString();
			HandleDirectoryResponse(bSucceeded, Code, Body);
		});
	if (!Request->ProcessRequest())
	{
		HandleDirectoryResponse(false, 0, FString());
	}
	Broadcast();
}

void UAcLobbyDomain::HandleDirectoryResponse(bool bSucceeded, int32 ResponseCode, const FString& Body)
{
	bDirectoryLoading = false;
	TArray<FAcLobbyDirectoryEntry> Parsed;
	FString Error;
	if (bSucceeded && ResponseCode == 200 && AcLobbyDirectory::Parse(Body, Parsed, Error))
	{
		Directory = MoveTemp(Parsed);
		DirectoryStatus = FText::Format(NSLOCTEXT("MattekarLobby", "DirectoryCount", "{0} community {0}|plural(one=server,other=servers)."), FText::AsNumber(Directory.Num()));
		const FString CachePath = AcLobbyDirectory::CachePath(StoreDirectory);
		if (!CachePath.IsEmpty())
		{
			FTCHARToUTF8 Utf8(*Body, Body.Len());
			AcUtil::AcWriteFileAtomically(CachePath,
				TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
		}
	}
	else
	{
		UE_LOG(LogAcUi, Log, TEXT("Lobby: the community server list did not load (HTTP %d%s%s)"), ResponseCode,
			Error.IsEmpty() ? TEXT("") : TEXT(", "), *Error);
		LoadDirectoryCache(NSLOCTEXT("MattekarLobby", "DirectoryOffline", "Couldn't reach the community server list. Showing the copy saved earlier."));
	}
	Broadcast();
}

void UAcLobbyDomain::LoadDirectoryCache(const FText& Reason)
{
	const FString CachePath = AcLobbyDirectory::CachePath(StoreDirectory);
	FString Body;
	TArray<FAcLobbyDirectoryEntry> Parsed;
	FString Error;
	const bool bCached = !CachePath.IsEmpty() && IFileManager::Get().FileSize(*CachePath) > 0 &&
		IFileManager::Get().FileSize(*CachePath) <= AcLobbyDirectory::MaxBytes &&
		FFileHelper::LoadFileToString(Body, *CachePath) && AcLobbyDirectory::Parse(Body, Parsed, Error);
	if (bCached)
	{
		Directory = MoveTemp(Parsed);
		DirectoryStatus = Reason;
	}
	else if (!Reason.IsEmpty())
	{
		DirectoryStatus = Directory.IsEmpty()
			? NSLOCTEXT("MattekarLobby", "DirectoryUnavailable", "Couldn't reach the community server list. Try Refresh, or add a server yourself.")
			: Reason;
	}
}

FString UAcLobbyDomain::ResolveLoginDatFolder(const FString& Host, uint16 Port) const
{
	const FAcLobbyServer* Server = State.FindServerAt(Host, Port);
	return Server ? Server->DatFolderId : FString();
}

FAcLobbyStatusMessage UAcLobbyDomain::DescribeLoginDatProblem(const FString& Directory)
{
	return AcLobbyNativeStatus::DescribeDatProblem(Directory);
}

FString UAcLobbyDomain::AddDirectoryServer(int32 DirectoryIndex)
{
	if (!Directory.IsValidIndex(DirectoryIndex))
	{
		return FString();
	}
	const FAcLobbyDirectoryEntry& Entry = Directory[DirectoryIndex];
	if (const FAcLobbyServer* Existing = State.FindServerAt(Entry.Host, Entry.Port))
	{
		return Existing->Id;
	}
	FAcLobbyServer Server = AcLobbyDirectory::ToSavedServer(Entry);
	const FAcLobbyState Before = State;
	State.Servers.Add(Server);
	FText Error;
	if (!CommitStore(Before, Error))
	{
		DirectoryStatus = Error;
		Broadcast();
		return FString();
	}
	Broadcast();
	return Server.Id;
}

bool UAcLobbyDomain::CanPlay(const FString& ServerId, const FString& AccountId, FText& OutReason) const
{
	if (bPreview)
	{
		OutReason = NSLOCTEXT("MattekarLobby", "PlayPreview", "This is a preview without the Mattekar launcher, so Play is off.");
		return false;
	}
	if (Phase == EAcLobbyPhase::HostLost)
	{
		OutReason = NSLOCTEXT("MattekarLobby", "PlayHostLost", "The Mattekar launcher closed. Quit and start Mattekar again.");
		return false;
	}
	if (PrepareProcess.IsValid())
	{
		OutReason = NSLOCTEXT("MattekarLobby", "PlayPreparing", "Mattekar Setup is preparing game data.");
		return false;
	}
	if (Phase != EAcLobbyPhase::Idle || bCheckingDatStamps)
	{
		OutReason = Phase == EAcLobbyPhase::Connecting || Phase == EAcLobbyPhase::Waiting
			? NSLOCTEXT("MattekarLobby", "PlayWaiting", "The lobby is still starting.")
			: Phase == EAcLobbyPhase::ClientEnding && AcCharacterScreens::IsEnabled()
				? NSLOCTEXT("MattekarLobby", "PlayEnding", "Logging out of the last session. You can play again in a moment.")
				: NSLOCTEXT("MattekarLobby", "PlayBusy", "A login is already under way.");
		return false;
	}
	// Native terminal updates precede reader publication; its phase already owns closure.
	if (!IsNativeBackend() && Subsystem && Subsystem->GetReader() && Subsystem->GetReader()->IsConnected())
	{
		OutReason = NSLOCTEXT("MattekarLobby", "PlayClosing", "Wait for the game to finish closing.");
		return false;
	}
	if (!State.FindServer(ServerId))
	{
		OutReason = NSLOCTEXT("MattekarLobby", "PlayNoServer", "Choose a server.");
		return false;
	}
	if (!State.FindAccount(AccountId))
	{
		OutReason = NSLOCTEXT("MattekarLobby", "PlayNoAccount", "Choose an account. Add one on the Accounts page.");
		return false;
	}
	// The host's own rule (GDLE takes "-a account:password"): a colon in the name cannot reach a GDLE server.
	if (!IsNativeBackend() && State.FindServer(ServerId)->Emulator == EAcLobbyEmulator::Gdle &&
		State.FindAccount(AccountId)->UserName.Contains(TEXT(":")))
	{
		OutReason = NSLOCTEXT("MattekarLobby", "PlayGdleColon", "A GDLE server can't log in an account name with a colon.");
		return false;
	}
	if (!AccountsWithPassword.Contains(AccountId))
	{
		OutReason = NSLOCTEXT("MattekarLobby", "PlayNoPassword", "This account has no saved password. Set it on the Accounts page.");
		return false;
	}
	return true;
}

bool UAcLobbyDomain::RequestPlay(const FString& ServerId, const FString& AccountId)
{
	return RequestPlayInternal(ServerId, AccountId, true);
}

bool UAcLobbyDomain::RequestPlayInternal(const FString& ServerId, const FString& AccountId, bool bRefreshDatStamps)
{
	FText Reason;
	if (!CanPlay(ServerId, AccountId, Reason) || (!IsNativeBackend() && (!Link || !Link->IsOpen())))
	{
		return false;
	}
	const FAcLobbyServer& Server = *State.FindServer(ServerId);
	const FAcLobbyAccount& Account = *State.FindAccount(AccountId);
	const bool bNative = IsNativeBackend();
	const bool bHasDatAssignment = !Server.DatFolderId.IsEmpty() || !AcConfiguredDatFolders().IsEmpty();
	const FString DatDirectory = bNative || bHasDatAssignment ? AcResolveNativeDatDirectory(Server.DatFolderId) : FString();
	bool bHasSourceIndex = false;
	if (bRefreshDatStamps && Subsystem && !DatDirectory.IsEmpty() && !UseFolders().IsListed(DatDirectory) &&
		FMattekarContentBootstrap::FindPreparedBaseSourceKey(DatDirectory, bHasSourceIndex).IsEmpty() &&
		bHasSourceIndex && DescribeLoginDatProblem(DatDirectory).IsEmpty() && RefreshDatStamps(DatDirectory, ServerId, AccountId))
	{
		return true;
	}
	FAcLobbyLoginRequest Request;
	Request.ServerName = Server.Name;
	Request.Host = Server.Host;
	Request.Port = Server.Port;
	Request.Emulator = Server.Emulator;
	Request.Account = Account.UserName;
	Request.bLoadDecal = State.bLoadDecal && IsDecalInstalled();
	if (!AcLobbyCredentials::Read(AccountId, Request.Password))
	{
		AccountsWithPassword.Remove(AccountId);
		SetStatus(NSLOCTEXT("MattekarLobby", "PasswordUnreadable", "Windows couldn't read this account's saved password. Set it again on the Accounts page."),
			EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	if (bNative)
	{
		// The endpoint opens wherever Decal is installed; the saved choice decides the host at world entry (#5934).
		if (StartNative(Server.Host, static_cast<uint16>(Server.Port), Account.UserName, Request.Password,
			IsDecalInstalled(), Server.DatFolderId, Server.Emulator))
		{
			SetLastSelection(ServerId, AccountId);
			return true;
		}
		return false;
	}
	if (bHasDatAssignment)
	{
		Request.DatDirectory = DatDirectory;
		FAcLobbyStatusMessage DatProblem = DescribeLoginDatProblem(Request.DatDirectory);
		if (DatProblem.IsEmpty() && UseFolders().FindStatus(Request.DatDirectory).State != EAcFolderState::Ready)
		{
			// Only the native backend waits for it.
			DatProblem = FAcLobbyStatusMessage::MakePlain(NSLOCTEXT("MattekarLobby", "FolderNotReady",
				"Mattekar Setup is still preparing this server's world data. Try again in a few minutes."));
		}
		FString ContentError;
		if (DatProblem.IsEmpty() && Subsystem && !Subsystem->SelectSessionContent(
			Request.DatDirectory, false, ContentError))
		{
			DatProblem = FAcLobbyStatusMessage::MakePlain(FText::FromString(ContentError));
		}
		if (!DatProblem.IsEmpty())
		{
			AcLobbyCredentials::Scrub(Request.Password);
			SetStatus(DatProblem, EAcUiTone::Negative);
			Broadcast();
			return false;
		}
		AcWorldSet::RefreshSource(Request.DatDirectory);
	}
	TArray<uint8> Frame;
	const bool bEncoded = AcLobbyLinkCodec::EncodeLogin(Request, Frame);
	AcLobbyCredentials::Scrub(Request.Password);
	if (!bEncoded)
	{
		SetStatus(NSLOCTEXT("MattekarLobby", "LoginTooLong", "The account name or password is too long."),
			EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	SetLastSelection(ServerId, AccountId);
	LoginAccountName = Account.UserName;
	if (!Link->Send(Frame))
	{
		LoseHost(NSLOCTEXT("MattekarLobby", "HostGone", "The Mattekar launcher closed, so you can't log in. Quit and start Mattekar again."));
		return false;
	}
	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_RETAIL_DAT_DIRECTORY"), *Request.DatDirectory);
	UE_LOG(LogAcUi, Log, TEXT("Lobby: login sent (%s%s)"), AcLobbyStore::EmulatorKey(Server.Emulator),
		Request.bLoadDecal ? TEXT(", Decal") : TEXT(""));
	Phase = EAcLobbyPhase::LoggingIn;
	SetStatus(FText::Format(NSLOCTEXT("MattekarLobby", "LoggingIn", "Starting the game for {0}..."),
		FText::FromString(Server.Name)), EAcUiTone::Normal);
	Broadcast();
	return true;
}

bool UAcLobbyDomain::RequestCloseClient()
{
	if (IsNativeBackend())
	{
		return CloseNative();
	}
	// A login in progress is cancelled the same way: the host closes its client, then sends FAILED.
	const bool bCancellingLogin = Phase == EAcLobbyPhase::LoggingIn;
	if (!IsLobbyMode() || !(Phase == EAcLobbyPhase::Ready || bCancellingLogin) || !Link || !Link->IsOpen())
	{
		return false;
	}
	TArray<uint8> Frame;
	if (!AcLobbyLinkCodec::EncodeCloseClient(Frame) || !Link->Send(Frame))
	{
		LoseHost(NSLOCTEXT("MattekarLobby", "HostGone", "The Mattekar launcher closed, so you can't log in. Quit and start Mattekar again."));
		return false;
	}
	Phase = EAcLobbyPhase::ClientEnding;
	bConnectedSinceReady = false;
	bCancelRequested = bCancellingLogin;
	// The host answers only once the client has exited (it may first show the client's own window).
	SetStatus(bCancellingLogin ? NSLOCTEXT("MattekarLobby", "CancellingLogin", "Cancelling the login...")
		: NSLOCTEXT("MattekarLobby", "ClosingClient", "Closing the game client..."), EAcUiTone::Muted);
	Broadcast();
	return true;
}

void UAcLobbyDomain::RequestQuit()
{
	if (RequestNativeQuit())
	{
		return;
	}
	if (bPreview)
	{
		SetPreview(false, false);
		return;
	}
	const UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	if (UMattekarSettingsSubsystem* Settings = GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr)
	{
		// No client to log off while the lobby shows (the host closes any that is still exiting once UE goes),
		// so the quit is the shutdown's last step, not the System Menu's logoff-first path.
		if (!IsNativeBackend() && Subsystem && Subsystem->IsBridgeConnected())
		{
			Settings->RequestQuitDesktop();
		}
		else
		{
			Settings->CompleteGracefulClientShutdown();
		}
		return;
	}
	FPlatformMisc::RequestExit(false);
}

void UAcLobbyDomain::SetPreview(bool bOn, bool bSample, bool bStatusFixture)
{
	if (IsLobbyMode())
	{
		return;
	}
	bServerStatusPreview = bOn && bStatusFixture;
	ClearFolderPose();
	if (!bOn)
	{
		bPreview = false;
		bPreviewBusy = false;
		Phase = EAcLobbyPhase::Inactive;
		TeardownScreen();
		return;
	}
	bPreview = true;
	bPreviewBusy = false;
	Phase = EAcLobbyPhase::Preview;
	if (bServerStatusPreview)
	{
		PrepareServerStatusPreview();
		return;
	}
	// The sample keeps the player's own lobby out of a capture: it lives under Saved/, never LocalAppData.
	StoreDirectory = bSample ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("LobbyPreview"))
		: AcLobbyStore::DefaultDirectory();
	LoadStore();
	if (bSample && State.Servers.IsEmpty())
	{
		auto AddSample = [this](const TCHAR* Name, const TCHAR* Host, int32 Port, EAcLobbyEmulator Emulator,
			const TCHAR* Description)
		{
			FAcLobbyServer Server;
			Server.Id = AcLobbyStore::NewId();
			Server.Name = Name;
			Server.Host = Host;
			Server.Port = Port;
			Server.Emulator = Emulator;
			Server.Description = Description;
			State.Servers.Add(Server);
		};
		AddSample(TEXT("Local test server"), TEXT("127.0.0.1"), 9000, EAcLobbyEmulator::Ace,
			TEXT("The ACE server on this machine."));
		AddSample(TEXT("Preview Dark Majesty"), TEXT("example.org"), 9060, EAcLobbyEmulator::Gdle,
			TEXT("A sample GDLE entry for the preview."));
		FAcLobbyAccount Account;
		Account.Id = AcLobbyStore::NewId();
		Account.Alias = TEXT("Main");
		Account.UserName = TEXT("testaccount");
		State.Accounts.Add(Account);
		Account.Id = AcLobbyStore::NewId();
		Account.Alias.Reset();
		Account.UserName = TEXT("altaccount");
		State.Accounts.Add(Account);
		State.LastServerId = State.Servers[0].Id;
		State.LastAccountId = State.Accounts[0].Id;
		SaveStore();
	}
	SetStatus(NSLOCTEXT("MattekarLobby", "PreviewStatus", "Preview: no Mattekar launcher is running, so Play is off."), EAcUiTone::Muted);
	Broadcast();
}

void UAcLobbyDomain::SetPreviewStatus(const FText& Text, bool bError, bool bBusy)
{
	if (!bPreview)
	{
		return;
	}
	bPreviewBusy = bBusy;
	SetStatus(Text, bError ? EAcUiTone::Negative : EAcUiTone::Normal);
	Broadcast();
}

bool UAcLobbyDomain::SetScreenFieldText(const FString& FieldName, const FString& Text)
{
	return Screen && Screen->SetFieldTextForTooling(FieldName, Text);
}

bool UAcLobbyDomain::ShowScreenPage(int32 PageIndex)
{
	if (!Screen || PageIndex < 0 || PageIndex >= static_cast<int32>(EAcLobbyPage::Count))
	{
		return false;
	}
	Screen->ClickPageTab(static_cast<EAcLobbyPage>(PageIndex));
	return true;
}

UAcLobbyDomain* AcFindLobbyDomain(UWorld* World)
{
	auto FromWorld = [](UWorld* Candidate) -> UAcLobbyDomain*
	{
		const UAcBridgeSubsystem* Bridge = Candidate ? Candidate->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
	};
	if (UAcLobbyDomain* Found = FromWorld(World))
	{
		return Found;
	}
	if (GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game)
			{
				if (UAcLobbyDomain* Found = FromWorld(Context.World()))
				{
					return Found;
				}
			}
		}
	}
	return nullptr;
}

#if !UE_BUILD_SHIPPING
static FAutoConsoleCommandWithWorldAndArgs GAcNativeLoginCommand(
	TEXT("ac.Native.Login"),
	TEXT("Log in from the native lobby with this checkout's developer credentials, or an explicit profile: "
		"ac.Native.Login [profile] [enter] [ace|gdle]. 'enter' also enters the profile's character from the roster; "
		"'ace' or 'gdle' overrides the server type for a server not saved in the lobby."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		UAcLobbyDomain::FAcDeveloperLoginArgs Parsed;
		if (!Lobby || !UAcLobbyDomain::ParseDeveloperLoginArgs(Args, Parsed) ||
			!Lobby->PlayDeveloperProfile(Parsed.Profile, Parsed.bEnterCharacter, Parsed.ExplicitEmulator))
		{
			UE_LOG(LogAcUi, Warning, TEXT("Native login could not start; check the lobby status."));
		}
	}));

// Tools that reuse a running PIE check it is on the backend they drive (the cvar is read only at PIE start).
static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcBackendCommand(
	TEXT("ac.Backend"),
	TEXT("Report the running game world's backend: native, retail, or none outside a game world."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
	{
		const UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		const TCHAR* Backend = !Lobby ? TEXT("none") : Lobby->IsNativeBackend() ? TEXT("native") : TEXT("retail");
		Ar.Logf(TEXT("ac.Backend: %s"), Backend);
	}));

static FAutoConsoleCommandWithWorldAndArgs GAcNativeLogoffCommand(
	TEXT("ac.Native.Logoff"),
	TEXT("Log off the native session and return to the lobby."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		if (Lobby && Lobby->IsNativeBackend() && Args.IsEmpty())
		{
			Lobby->RequestCloseClient();
		}
	}));

// The result also goes to the caller's output device, so a scripted caller (mcp/music_capture.py) reads it from its
// own console call; anything not accepted is an error there. The log keeps its line for log readers.
void AcReportNativeResult(FOutputDevice& Output, bool bAccepted, const FString& Text)
{
	if (bAccepted)
	{
		UE_LOG(LogAcUi, Log, TEXT("%s"), *Text);
	}
	else
	{
		UE_LOG(LogAcUi, Warning, TEXT("%s"), *Text);
	}
	if (&Output != static_cast<FOutputDevice*>(GLog))
	{
		Output.Log(bAccepted ? ELogVerbosity::Log : ELogVerbosity::Error, Text);
	}
}

const TCHAR* AcDescribeNativeResult(EAcNativeGameplayResult Result)
{
	switch (Result)
	{
	case EAcNativeGameplayResult::Queued:
		return TEXT("queued");
	case EAcNativeGameplayResult::Unsupported:
		return TEXT("unsupported");
	case EAcNativeGameplayResult::InvalidText:
		return TEXT("invalid text (printable ASCII only)");
	case EAcNativeGameplayResult::Busy:
	case EAcNativeGameplayResult::BusyCasting:
		return TEXT("busy");
	case EAcNativeGameplayResult::ChatRoomUnavailable:
		return TEXT("chat room unavailable");
	case EAcNativeGameplayResult::Unavailable:
		break;
	}
	return TEXT("unavailable (not in world)");
}

// #7178: send a chat line or an admin command (@teleloc ...) from the native session, as the chat box would.
static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcNativeSayCommand(
	TEXT("ac.Native.Say"),
	TEXT("Send a chat line or command from the native session, as typed into chat: ac.Native.Say @teleloc 0xA9B40019 84 7.1 94"),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		const FString Line = FString::Join(Args, TEXT(" "));
		if (!Lobby || !Lobby->IsNativeBackend() || Line.IsEmpty())
		{
			AcReportNativeResult(Output, false, TEXT("ac.Native.Say: refused (needs a native session and a line to send)"));
			return;
		}
		const EAcNativeGameplayResult Requested = Lobby->RequestNativeChatCommand(Line);
		AcReportNativeResult(Output, Requested == EAcNativeGameplayResult::Queued,
			FString::Printf(TEXT("ac.Native.Say: %s: %s"), AcDescribeNativeResult(Requested), *Line));
	}));

// #7225: use a world object by its server id, as a double-click on it does (the scene harness opens doors and
// talks to NPCs with it).
static FAutoConsoleCommandWithWorldAndArgs GAcNativeUseCommand(
	TEXT("ac.Native.Use"),
	TEXT("Select and use a world object by its server id from the native session, as a double-click does: ac.Native.Use 0x7DA55020"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		UAcBridgeSubsystem* Bridge = Lobby ? Lobby->GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		uint32 ObjectId = 0;
		if (Args.Num() == 1)
		{
			TCHAR* End = nullptr;
			const uint64 Parsed = FCString::Strtoui64(*Args[0], &End, 0);
			// The whole argument must be one id that fits: 0x100000001 must not become object 1.
			if (End && *End == TEXT('\0') && End != *Args[0] && Parsed <= MAX_uint32)
			{
				ObjectId = static_cast<uint32>(Parsed);
			}
		}
		if (!Bridge || !Lobby->IsNativeBackend() || ObjectId == 0)
		{
			UE_LOG(LogAcUi, Warning, TEXT("ac.Native.Use: refused (needs a native session and one object id)"));
			return;
		}
		Bridge->SendObjectCommand(AC_USE_VERB_USE, ObjectId);
		UE_LOG(LogAcUi, Log, TEXT("ac.Native.Use: sent %#010x"), ObjectId);
	}));

// Development: an editor or PIE session joins a running host's lobby (the host's log names the pipe).
static FAutoConsoleCommandWithWorldAndArgs GAcLobbyAttachCommand(
	TEXT("ac.Lobby.Attach"),
	TEXT("Enter lobby mode on a running MattekarHost's pipe, as -MattekarLobby= does: ac.Lobby.Attach Mattekar.Lobby.<host pid>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		if (!Lobby || Args.Num() < 1 || !Lobby->AttachToHost(Args[0]))
		{
			UE_LOG(LogAcUi, Warning, TEXT("ac.Lobby.Attach: refused (no game world, already in lobby mode, or not a lobby pipe)"));
			return;
		}
		UE_LOG(LogAcUi, Log, TEXT("ac.Lobby.Attach: lobby mode on %s"), *Args[0]);
	}));

// Development: type into a lobby text field by its widget name (never a real password: tool calls are transcript).
static FAutoConsoleCommandWithWorldAndArgs GAcLobbyTypeCommand(
	TEXT("ac.Lobby.Type"),
	TEXT("Set a lobby text field by its widget name: ac.Lobby.Type LobbyServerHost 127.0.0.1. Test values only."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		const FString Text = Args.Num() > 1 ? FString::Join(TArrayView<const FString>(Args).RightChop(1), TEXT(" ")) : FString();
		if (!Lobby || Args.Num() < 1 || !Lobby->SetScreenFieldText(Args[0], Text))
		{
			UE_LOG(LogAcUi, Warning, TEXT("ac.Lobby.Type: refused (no lobby screen or no such field)"));
		}
	}));
#endif

static FAutoConsoleCommandWithWorldAndArgs GAcLobbyPreviewCommand(
	TEXT("ac.Lobby.Preview"),
	TEXT("Show the built-in server lobby without a host (ADR 0054). Args: on (the player's own lobby), sample ")
	TEXT("(sample servers saved under Saved/), status, folders, wait, waitfailed (gallery fixtures), busy, failed, idle, page <0-3>, off."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		UAcLobbyDomain* Lobby = AcFindLobbyDomain(World);
		if (!Lobby)
		{
			UE_LOG(LogAcUi, Warning, TEXT("ac.Lobby.Preview: no game world with the bridge subsystem (start PIE)"));
			return;
		}
		const FString Mode = Args.Num() > 0 ? Args[0].ToLower() : FString(TEXT("on"));
		if (Mode == TEXT("folders") || Mode == TEXT("wait") || Mode == TEXT("waitfailed"))
		{
			Lobby->PoseFolders(Mode != TEXT("folders"), Mode == TEXT("waitfailed"));
			return;
		}
		if (Lobby->IsLobbyMode())
		{
			UE_CLOG(!Lobby->ClearFolderPose(), LogAcUi, Warning, TEXT("ac.Lobby.Preview: refused in lobby mode (a host is running)"));
			return;
		}
		if (Mode == TEXT("page"))
		{
			Lobby->ShowScreenPage(Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 0);
		}
		else if (Mode == TEXT("off"))
		{
			Lobby->SetPreview(false, false);
		}
		else if (Mode == TEXT("busy"))
		{
			Lobby->SetPreviewStatus(NSLOCTEXT("MattekarLobby", "PreviewBusy", "Connecting to Local test server..."), false, true);
		}
		else if (Mode == TEXT("failed"))
		{
			Lobby->SetPreviewStatus(NSLOCTEXT("MattekarLobby", "PreviewFailed", "The server didn't accept that account name and password."), true, false);
		}
		else if (Mode == TEXT("idle"))
		{
			Lobby->SetPreviewStatus(FText::GetEmpty(), false, false);
		}
	else if (Mode == TEXT("status"))
	{
		Lobby->SetPreview(true, false, true);
	}
		else
		{
			Lobby->SetPreview(true, Mode == TEXT("sample"));
		}
	}));
