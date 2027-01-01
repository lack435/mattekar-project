#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"
#include "AcNativeActionPipe.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeGameplay.h"
#include "AcNativeOperationHistory.h"
#include "AcNativeOperationText.h"
#include "AcNativeRynthLink.h"
#include "AcNativeSpellbook.h"

#include "AddressInfoTypes.h"
#include "Containers/StringConv.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "IPAddress.h"
#include "Logging/LogMacros.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Timespan.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include "AcCore/AcLoginMessages.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcCore/AcDatOverlay.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcPlayerDescription.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcTransportConnection.h"

#include <atomic>
#include <initializer_list>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
#include "ac_message_ring.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_MODULE(FDefaultModuleImpl, AcClientNative);

// The lobby sets this for each login when the player has chosen to load RynthCore plugins.
static TAutoConsoleVariable<bool> CVarRynthLink(TEXT("ac.Native.RynthLink"), false,
	TEXT("Connect the next native login to RynthHost (RynthCore plugins over RynthLink). ")
	TEXT("-MattekarRynthLink on the command line turns it on too."));

// RynthLink 0.5: RynthHost always runs the bot (RynthAi, RynthNav); the rest of the suite runs only when the client
// names it, and ignores a name it does not have. The radar is asked for under its current name (EhRadar) and its
// name from the next RynthCore release (RynthRadar), so it loads with either host.
static TAutoConsoleVariable<FString> CVarRynthPlugins(TEXT("ac.Native.RynthPlugins"),
	TEXT("EhRadar,RynthChat,RynthDefective,RynthInventory,RynthLua,RynthNet,RynthOracle,RynthRadar,RynthSort,")
	TEXT("RynthTracker,RynthVision"),
	TEXT("The optional RynthCore plugins the next native login asks its RynthHost for, comma-separated (empty for ")
	TEXT("only the bot). In game, /rynth off NAME turns one off for the account."));

DEFINE_LOG_CATEGORY(LogAcNativeSession);

static void AppendWord(std::vector<uint8_t>& Bytes, uint32 Value)
{
	for (uint32 Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
	}
}

std::vector<uint8_t> FAcNativeSessionWorker::Words(std::initializer_list<uint32> Values)
{
	std::vector<uint8_t> Bytes;
	Bytes.reserve(Values.size() * sizeof(uint32));
	for (uint32 Value : Values)
	{
		AppendWord(Bytes, Value);
	}
	return Bytes;
}

static void Scrub(FString& Password)
{
	FPlatformMemory::Memzero(Password.GetCharArray().GetData(), Password.Len() * sizeof(TCHAR));
	Password.Reset();
}

static void ScrubBytes(void* Data, size_t Size)
{
	// The optimizer must keep these stores even when the allocation is about to be released.
	volatile uint8* Bytes = static_cast<uint8*>(Data);
	for (size_t Index = 0; Index < Size; ++Index)
	{
		Bytes[Index] = 0;
	}
}

static AcCore::FTransportEndpoint ToEndpoint(const FInternetAddr& Address)
{
	uint32 Ip = 0;
	Address.GetIp(Ip);
	return {{static_cast<uint8>(Ip >> 24), static_cast<uint8>(Ip >> 16),
		static_cast<uint8>(Ip >> 8), static_cast<uint8>(Ip)}, static_cast<uint16>(Address.GetPort())};
}

static bool HasDarkDestinyDats(const FString& DatDirectory)
{
	return !DatDirectory.IsEmpty() &&
		AcCore::IsDarkDestinyPortalDat(std::filesystem::path(*(DatDirectory / TEXT("client_portal.dat"))));
}

FAcNativeSessionWorker::FAcNativeSessionWorker(ISocketSubsystem& InSockets, const FString& InHost, uint16 InPort,
	const FString& InAccount, FString& InOutPassword, const FString& InDatDirectory, bool bInDecalEndpoint,
	const FString& InOverlaySourceKey, bool bInGdleServer, bool bInKnownClassicGdl)
	: Sockets(InSockets), Host(InHost), Port(InPort),
	  ClientRules(&AcCore::FindClientRuleProfile(TCHAR_TO_UTF8(*InHost), InPort,
		  HasDarkDestinyDats(InDatDirectory))),
	  Account(InAccount), DatDirectory(InDatDirectory), OverlaySourceKey(InOverlaySourceKey),
	  bDecalEndpoint(bInDecalEndpoint), bGdleServer(bInGdleServer), bKnownClassicGdl(bInKnownClassicGdl),
	  Password(MoveTemp(InOutPassword))
{
}

FAcNativeSessionWorker::~FAcNativeSessionWorker()
{
	Stop();
	if (Thread)
	{
		Thread->WaitForCompletion();
		// Destroying the runnable thread may call Stop again. Its lock and queues are still live here.
		Thread.Reset();
	}
	Scrub(Password);
}

bool FAcNativeSessionWorker::Start()
{
	Thread.Reset(FRunnableThread::Create(this, TEXT("AcNativeSession")));
	return Thread.IsValid();
}

uint32 FAcNativeSessionWorker::Run()
{
	ON_SCOPE_EXIT
	{
		bFinished.store(true);
	};
	Startup.BeginLogin(Port);
	OpenDatOverlay();
	const FAddressInfoResult Result = Sockets.GetAddressInfo(*Host, nullptr,
		EAddressInfoFlags::Default, FNetworkProtocolTypes::IPv4, SOCKTYPE_Datagram);
	if (bCloseRequested.load())
	{
		Finish(EAcNativeSessionError::None);
		return 0;
	}
	if (Result.Results.IsEmpty())
	{
		Finish(EAcNativeSessionError::Socket);
		return 0;
	}
	Startup.MarkLogin(EAcNativeLoginMark::DnsResolved);
	Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Mattekar native session"), FNetworkProtocolTypes::IPv4);
	if (!Socket || !Socket->SetNonBlocking(true))
	{
		Finish(EAcNativeSessionError::Socket);
		return 0;
	}
	Startup.MarkLogin(EAcNativeLoginMark::SocketReady);
	const TSharedRef<FInternetAddr> Source = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	SendAddress = &Destination.Get();
	AcCore::FTransportEndpoint Server = ToEndpoint(Result.Results[0].Address.Get());
	Server.Port = Port;

	AcCore::FTransportLogon Auth;
	const FTCHARToUTF8 AccountUtf8(*Account);
	const bool bAuthenticated = BuildAuth(AccountUtf8, Auth);
	if (!bAuthenticated)
	{
		Finish(EAcNativeSessionError::Authentication);
		return 0;
	}
	AccountBytes.assign(AccountUtf8.Get(), AccountUtf8.Length());
	Auth.Version = GetClientRules().LogonVersion;
	const double Now = FPlatformTime::Seconds();
	AcCore::FTransportStep Login = Connection.BeginLogin(Server, Auth, Now,
		(bKnownClassicGdl ? AcCore::ClassicGdlClientRules : GetClientRules()).LogonRetryInterval);
	ScrubBytes(Auth.ExtraData.data(), Auth.ExtraData.size());
	ScrubBytes(Auth.Account.data(), Auth.Account.size()); // A GDLE login carries the password here.
	if (!Login.bAccepted)
	{
		Finish(EAcNativeSessionError::Authentication);
		return 0;
	}
	ApplicationDeadline = Now + LoginTimeoutSeconds;
	if (bGdleServer)
	{
		OldGdlCheck = MakeUnique<FAcNativeOldGdlCheck>(Sockets, Server);
	}
	Startup.RecordPump(Now);
	if (bDecalEndpoint)
	{
		Decal = MakeUnique<FAcNativeDecalChannel>();
		if (!Decal->Open())
		{
			UE_LOG(LogAcNativeSession, Warning, TEXT("Could not open the local native Decal endpoint."));
			Decal.Reset();
		}
		else
		{
			FScopeLock Lock(&UpdateMutex);
			DecalEndpoint = Decal->GetEndpoint();
		}
	}
	OpenCommandEndpoint();
	OpenRynthLink();
	Apply(std::move(Login));

	std::array<uint8, AcCore::TransportMaxDatagramSize> Buffer{};
	while (Deadline)
	{
		const double PumpTime = FPlatformTime::Seconds();
		Startup.RecordPump(PumpTime);
		if (Decal && ServerClockOffset)
		{
			Decal->PublishGameClock(PumpTime + *ServerClockOffset);
		}
		if (State == AcCore::ETransportState::Connected)
		{
			PumpOldGdlCheck(PumpTime);
		}
		PumpRequests(PumpTime);
		if (std::optional<std::vector<uint8_t>> LoginComplete = TakeInitialLoginComplete(PumpTime))
		{
			ConfirmEnterWorld(std::move(*LoginComplete));
		}
		if (RynthLink)
		{
			PumpRynthLink(PumpTime);
		}
		PublishDecalBusyState();
		if (!Deadline)
		{
			break;
		}
		double Wake = FMath::Min(Deadline.value(), ApplicationDeadline);
		if (Phase == EAcNativeSessionPhase::InWorld)
		{
			Wake = FMath::Min(Wake, SmartBoxFrames.GetDeadline());
			if (const double AppraisalInterval = GetClientRules().AppraisalInterval; AppraisalInterval > 0.0)
			{
				FScopeLock Lock(&UpdateMutex);
				Wake = FMath::Min(Wake, AppraisalPacer.GetNextWakeSeconds(AppraisalInterval));
			}
		}
		const double WaitSeconds = FMath::Clamp(Wake - FPlatformTime::Seconds(), 0.0, GetSocketPollSeconds(PumpTime));
		int32 Size = 0;
		if (Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(WaitSeconds)) &&
			Socket->RecvFrom(Buffer.data(), static_cast<int32>(Buffer.size()), Size, Source.Get()) && Size > 0)
		{
			Apply(Connection.Receive(ToEndpoint(Source.Get()), Buffer.data(),
				static_cast<size_t>(Size), FPlatformTime::Seconds()));
		}
		const double Time = FPlatformTime::Seconds();
		if (Deadline && Time >= *Deadline)
		{
			if (bQuitClose.load() && State == AcCore::ETransportState::Connected && Connection.HasReceiveExpired(Time))
			{
				// The exit's logoff and close must go out while the transport can still send them; a timed-out one
				// cannot. The exit may have arrived during the wait, before any pump began the close.
				if (Phase != EAcNativeSessionPhase::Closing)
				{
					BeginClose(EAcNativeSessionError::None);
				}
				if (State == AcCore::ETransportState::Connected)
				{
					Disconnect();
				}
			}
			else
			{
				Apply(Connection.Advance(Time));
			}
		}
	}
	Socket.Reset();
	Finish(Error);
	RynthLink.Reset();
	return 0;
}

void FAcNativeSessionWorker::RequestQuitClose()
{
	// Before the close request, so the pump that sees the close sees that it is the exit too.
	bQuitClose.store(true);
	Stop();
}

void FAcNativeSessionWorker::Stop()
{
	bCloseRequested.store(true);
	FScopeLock Lock(&UpdateMutex);
	GameplayCommands.Close();
	AppraisalPacer.Reset();
	MovementInputs.Reset();
	UiEvents.Reset();
	UiEventSequence = 0;
	UiReadSequence = 0;
}

FAcNativeGameplayStatus FAcNativeSessionWorker::GetGameplayStatus() const
{
	FScopeLock Lock(&UpdateMutex);
	return {GameplayCommands.Num(), LastActionSequence.load(), MovementSnapshot.ForceCorrections,
		MovementSnapshot.LastServerDistance, MovementSnapshot.MaximumServerDistance, MovementSnapshot.ObjectId != 0};
}

bool FAcNativeSessionWorker::BuildAuth(const FTCHARToUTF8& AccountUtf8, AcCore::FTransportLogon& OutAuth)
{
	FTCHARToUTF8 PasswordUtf8(*Password, Password.Len());
	const std::string_view AccountName(AccountUtf8.Get(), AccountUtf8.Length());
	const std::string_view PasswordText(PasswordUtf8.Get(), PasswordUtf8.Length());
	// Old GDL servers drop the login form ACE takes; stock launchers send every GDLE server the older one. It cannot
	// carry an account name with a colon, which a later GDLE still accepts in the other form.
	const bool bAccepted = bGdleServer && AccountName.find(':') == std::string_view::npos
		? AcCore::MakeTransportAccountPasswordAuth(AccountName, PasswordText, 0, OutAuth)
		: AcCore::MakeTransportPasswordAuth(AccountName, PasswordText, 0, OutAuth);
	ScrubBytes(const_cast<char*>(PasswordUtf8.Get()), PasswordUtf8.Length());
	Scrub(Password);
	return bAccepted;
}

void FAcNativeSessionWorker::Finish(EAcNativeSessionError InError)
{
	Startup.FinishLogin(false, Phase, State, InError);
	Scrub(Password);
	RemoteMovement.Reset();
	{
		FScopeLock Lock(&UpdateMutex);
		RemoteMovementSnapshot.clear();
	}
	Error = InError;
	Publish(InError == EAcNativeSessionError::None ? EAcNativeSessionPhase::Closed : EAcNativeSessionPhase::Failed);
	UE_LOG(LogAcNativeSession, Log, TEXT("Native session ended: logoff confirmed=%s, error=%u"),
		bLogoffConfirmed ? TEXT("yes") : TEXT("no"), static_cast<uint32>(Error));
}

void FAcNativeSessionWorker::Publish(EAcNativeSessionPhase InPhase)
{
	if ((InPhase == EAcNativeSessionPhase::InWorld) != (Phase == EAcNativeSessionPhase::InWorld))
	{
		AcCore::EnableWorldDatRequests(InPhase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load());
	}
	const EAcNativeSessionPhase PreviousPhase = Phase;
	Phase = InPhase;
	ObserveRynthPhase(InPhase, PreviousPhase);
	FScopeLock Lock(&UpdateMutex);
	Startup.ObservePhase(InPhase, Error);
	if (InPhase >= EAcNativeSessionPhase::ReturningToCharacterList)
	{
		ResetCharacterLocked();
		if (InPhase == EAcNativeSessionPhase::ReturningToCharacterList)
		{
			Update.LastPlayedCharacterId = PlayerId;
			PlayerId = 0;
			SelectedId = 0;
			bCharacterLogoffRequested.store(false);
		}
		else
		{
			Decal.Reset();
			DecalEndpoint.Reset();
			Commands.Reset();
			CommandEndpoint.Reset();
		}
	}
	else if (InPhase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load())
	{
		bLogoffConfirmed = false;
		LogoffsSent = 0;
		LastLogoffError = 0;
		++Update.WorldEntrySequence;
		GameplayCommands.Open();
		// ACE omits the initial event when the stored squelch database is empty.
		if (!SocialSquelch)
		{
			SocialSquelch.emplace();
			++SocialRevision;
		}
		StartEntryUiEventsLocked();
	}
	else
	{
		ClearInscriptionLocked();
		EntryText.Reset(); // #5871: a new attempt starts empty; one back at the character list drops what it held
		PendingServerChatOffers.Reset();
	}
	Update.Phase = Phase;
	Update.Error = Error;
	Update.ActiveCharacterId = PlayerId;
	Update.bLogoffConfirmed = bLogoffConfirmed;
	++Update.Revision;
}

void FAcNativeSessionWorker::Apply(AcCore::FTransportStep Step)
{
	Startup.RecordTransport(Step);
	LinkStatus.Observe(Step, FPlatformTime::Seconds());
	if (Step.ServerClockOffset)
	{
		{
			FScopeLock Lock(&UpdateMutex);
			ServerClockOffset = Step.ServerClockOffset;
		}
		// Send the newly synced clock to Rynth on the next pump rather than waiting for the 1 s cadence.
		RynthClockTime = 0.0;
	}
	const AcCore::FTransportNetError* NetError = Step.NetError ? &*Step.NetError : nullptr;
	if (NetError && (NetError->StringId || NetError->TableId))
	{
		UE_LOG(LogAcNativeSession, Log, TEXT("Native transport reason %u (table %d)"), NetError->StringId, NetError->TableId);
	}
	if (Step.State != AcCore::ETransportState::Connected)
	{
		// What waits came before the connection ended, and may say why it did.
		SmartBoxFrames.Release([this](const FQueuedSmartBoxMessage& Message)
		{
			HandleWaitingMessage(Message, FPlatformTime::Seconds());
		});
	}
	for (AcCore::FTransportDatagram& Datagram : Step.Datagrams)
	{
		SendDatagram(Datagram, Step.State);
		if (Step.State == AcCore::ETransportState::AwaitingConnect)
		{
			ScrubBytes(Datagram.Bytes.data(), Datagram.Bytes.size());
		}
	}
	const bool bServerDidNotRespond = State == AcCore::ETransportState::AwaitingConnect &&
		Step.State == AcCore::ETransportState::TimedOut;
	State = Step.State;
	Deadline = Step.Deadline;
	if (State == AcCore::ETransportState::Refused)
	{
		Error = Step.OldRefusal == AcCore::EOldLoginRefusal::ServerFull
			? EAcNativeSessionError::ServerFull : EAcNativeSessionError::Authentication;
	}
	else if (!Deadline && Error == EAcNativeSessionError::None && Phase != EAcNativeSessionPhase::Closing)
	{
		if (bServerDidNotRespond)
		{
			Error = EAcNativeSessionError::NoServerResponse;
		}
		else
		{
			Error = Phase == EAcNativeSessionPhase::Connecting && State == AcCore::ETransportState::TimedOut
				? EAcNativeSessionError::LoginTimeout : EAcNativeSessionError::ConnectionLost;
		}
	}
	else if (!Deadline && PlayerId && !bLogoffConfirmed && Error == EAcNativeSessionError::None && !bQuitClose.load())
	{
		Error = EAcNativeSessionError::ConnectionLost;
	}
	for (AcCore::FTransportMessage& Message : Step.Messages)
	{
		if (State == AcCore::ETransportState::Connected)
		{
			const uint32 StartupAdmission = Startup.Admit(Message, SelectedId);
			uint32 DecalRecordSequence = 0;
			if (Decal && Phase < EAcNativeSessionPhase::Closing)
			{
				const uint32 Size = static_cast<uint32>(Message.Bytes.size());
				DecalRecordSequence = Decal->Record(AC_MESSAGE_DIR_INBOUND, Message.QueueId, Message.Bytes.data(), Size);
			}
			if (RynthLink && Phase < EAcNativeSessionPhase::Closing)
			{
				// Rynth sees every message, before the session handles it (RynthLink SERVER_MESSAGE).
				RynthLink->SendServerMessage(Message.QueueId, Message.Bytes.data(), Message.Bytes.size());
			}
			// A confirmed logoff runs no more physics frames, and the character list still has to come through.
			if (SmartBoxFrames.MustWait(Message.QueueId, Phase == EAcNativeSessionPhase::InWorld && !bLogoffConfirmed))
			{
				SmartBoxFrames.Admit({std::move(Message.Bytes), Message.QueueId, DecalRecordSequence, StartupAdmission});
			}
			else
			{
				HandleMessage(Message.Bytes.data(), Message.Bytes.size(), DecalRecordSequence, FPlatformTime::Seconds(),
					false, StartupAdmission);
			}
		}
	}
}

void FAcNativeSessionWorker::SendDatagram(const AcCore::FTransportDatagram& Datagram, AcCore::ETransportState StepState)
{
	const std::array<uint8_t, 4>& Address = Datagram.Destination.Address;
	SendAddress->SetIp((uint32{Address[0]} << 24) | (uint32{Address[1]} << 16) |
		(uint32{Address[2]} << 8) | uint32{Address[3]});
	SendAddress->SetPort(Datagram.Destination.Port);
	const int32 Size = static_cast<int32>(Datagram.Bytes.size());
	int32 BytesSent = 0;
	// Loss here is handled by the transport in the same way as loss on the wire.
	const bool bSent = Socket->SendTo(Datagram.Bytes.data(), Size, BytesSent, *SendAddress);
	Startup.RecordSend(StepState, bSent && BytesSent == Size);
}

bool FAcNativeSessionWorker::Send(uint16 Queue, std::vector<uint8_t> Bytes)
{
	const bool bRynthObserves = RynthLink && Queue == GameQueue;
	const std::vector<uint8_t> Observed = Decal || RynthLink ? Bytes : std::vector<uint8_t>{};
	FString Operation;
	const bool bOperation = Queue == GameQueue && AcNativeOperationText::DescribeGameAction(Bytes.data(), Bytes.size(), Operation);
	AcCore::FTransportStep Step = Connection.SendMessage({Queue, std::move(Bytes)}, FPlatformTime::Seconds());
	const bool bAccepted = Step.bAccepted;
	if (bOperation)
	{
		FAcOperationHistory::Add(bAccepted ? Operation : Operation + TEXT(" (not accepted: the connection is closing)"));
	}
	if (Decal && bAccepted)
	{
		Decal->Record(AC_MESSAGE_DIR_OUTBOUND, Queue, Observed.data(), static_cast<uint32>(Observed.size()));
	}
	if (RynthLink && bAccepted)
	{
		// Rynth's history reads what was sent too (EnterWorld, the combat mode), as Decal's replay log does.
		RynthLink->RecordSent(Queue, Observed.data(), Observed.size());
	}
	if (bRynthObserves && bAccepted && !TakeRynthEcho(Observed))
	{
		// The player's own game actions (RynthLink OWN_ACTION), so Rynth counts the character busy correctly. A use
		// or cast Rynth asked for is not one: Rynth counted it already.
		RynthLink->SendOwnAction(Observed.data(), Observed.size());
	}
	Apply(std::move(Step));
	if (!bAccepted)
	{
		BeginClose(EAcNativeSessionError::ConnectionLost);
	}
	return bAccepted;
}

void FAcNativeSessionWorker::PumpRequests(double Now)
{
	if (Phase == EAcNativeSessionPhase::Closing)
	{
		if (bQuitClose.load() && State == AcCore::ETransportState::Connected)
		{
			PumpQuitFlush(Now);
			return;
		}
		if (State == AcCore::ETransportState::Connected && Now >= ApplicationDeadline)
		{
			LogLogoffTimeout(Now);
			Error = EAcNativeSessionError::LogoffTimeout;
			Disconnect();
		}
		return;
	}
	// Answered before any early return below, so a tool never waits out its deadline.
	PumpCommandEndpoint();
	if (bCloseRequested.load() || bLogoffConfirmed)
	{
		// No physics frame follows, and the server's logoff answer may be among the messages waiting for one.
		SmartBoxFrames.Release([this, Now](const FQueuedSmartBoxMessage& Message) { HandleWaitingMessage(Message, Now); });
	}
	if (bCloseRequested.load())
	{
		if (Phase == EAcNativeSessionPhase::InWorld)
		{
			FlushPlayerOptions();
		}
		if (Phase != EAcNativeSessionPhase::Closing)
		{
			BeginClose(EAcNativeSessionError::None);
		}
		if (bQuitClose.load() && State == AcCore::ETransportState::Connected)
		{
			PumpQuitFlush(Now);
		}
		return;
	}
	if (Phase == EAcNativeSessionPhase::ReturningToCharacterList)
	{
		if (Now >= ApplicationDeadline)
		{
			LogLogoffTimeout(Now);
			BeginClose(EAcNativeSessionError::LogoffTimeout);
			return;
		}
		PumpDecalPreWorld();
		return;
	}
	PumpLogoffAfterItemMove(Now);
	PumpLogoffRetry(Now);
	if (Phase == EAcNativeSessionPhase::InWorld && bCharacterLogoffRequested.load())
	{
		// The plugin that requested logoff may still be returning its synchronous chat answer.
		PumpDecalAction(Now);
		PumpCharacterLogoff(Now);
		return;
	}
	if (Phase == EAcNativeSessionPhase::Connecting)
	{
		PumpDatPatch(Now);
	}
	if (Now >= ApplicationDeadline)
	{
		BeginClose(Phase == EAcNativeSessionPhase::Entering
			? EAcNativeSessionError::EnterTimeout : EAcNativeSessionError::LoginTimeout);
		return;
	}
	if (Phase == EAcNativeSessionPhase::InWorld)
	{
		Startup.ReportIfStalled(Now);
		PumpMovement(Now);
		if (Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load() || !PumpSelectionQueries(Now))
		{
			return;
		}
		PumpWorldDatRequests();
		if (Phase != EAcNativeSessionPhase::InWorld)
		{
			return;
		}
		PumpAllegianceRefresh();
		PumpGameplay(Now);
		if (Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load())
		{
			TickPlayerOptions(Now);
			PumpFellowshipUpdates();
		}
		if (Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load())
		{
			PumpCombat(Now);
			PumpDecalAction(Now);
		}
		return;
	}
	PumpDecalPreWorld(); // Before the mutation pumps' early returns: a plugin's request is answered at once.
	if (PumpCharacterDeletion(Now) || PumpCharacterRestore(Now) || PumpCharacterCreation(Now))
	{
		return;
	}
	PumpCharacterEntry(Now);
}

FAcNativeSession::FAcNativeSession() = default;
FAcNativeSession::~FAcNativeSession() = default;

const FString& FAcNativeSession::GetDatDirectory() const
{
	return Worker->GetDatDirectory();
}

const AcCore::FClientRuleProfile& FAcNativeSession::GetClientRules() const
{
	return Worker ? Worker->GetClientRules() : AcCore::RetailClientRules;
}

TUniquePtr<FAcNativeSession> FAcNativeSession::Start(const FString& Host, uint16 Port, const FString& Account,
	FString& Password, const FString& DatDirectory, bool bDecalEndpoint, const FString& OverlaySourceKey,
	bool bRynthLinkEndpoint, bool bGdleServer, bool bKnownClassicGdl)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets)
	{
		Scrub(Password);
		return nullptr;
	}
	TUniquePtr<FAcNativeSession> Session(new FAcNativeSession);
	// A plugin host the developer attaches by hand is taken as running for the whole session.
	const bool bManualDecalHost = FParse::Param(FCommandLine::Get(), TEXT("MattekarNativeDecal"));
	Session->Worker = MakeUnique<FAcNativeSessionWorker>(*Sockets, Host, Port, Account, Password, DatDirectory,
		bDecalEndpoint || bManualDecalHost, OverlaySourceKey, bGdleServer, bKnownClassicGdl);
	Session->Worker->SetDecalHostActive(bManualDecalHost);
	const bool bRynthConnect = CVarRynthLink.GetValueOnAnyThread()
		|| FParse::Param(FCommandLine::Get(), TEXT("MattekarRynthLink"));
	Session->Worker->SetRynthLinkEnabled(bRynthLinkEndpoint || bRynthConnect);
	Session->Worker->SetRynthLinkConnect(bRynthConnect);
	TArray<FString> RynthPlugins;
	CVarRynthPlugins.GetValueOnAnyThread().ParseIntoArray(RynthPlugins, TEXT(","), true);
	for (FString& Plugin : RynthPlugins)
	{
		Plugin.TrimStartAndEndInline();
	}
	RynthPlugins.RemoveAll([](const FString& Plugin) { return Plugin.IsEmpty(); });
	Session->Worker->SetRynthPlugins(MoveTemp(RynthPlugins));
	return Session->Worker->Start() ? MoveTemp(Session) : nullptr;
}
