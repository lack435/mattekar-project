#include "AcNativeStartupDiagnostics.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeWorldFrame.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeStartup, Log, All);

static constexpr double FirstFrameWarningSeconds = 5.0;
static constexpr uint16 StartupSmartBoxQueue = 10;
static constexpr size_t StartupPositionStampIndex = 0;
static constexpr size_t StartupTeleportStampIndex = 4;
static constexpr size_t StartupInstanceStampIndex = 8;
static std::atomic<uint32> NextStartupAttempt{1};

static const TCHAR* ReceiveResultName(AcCore::ETransportReceiveResult Result)
{
	static const TCHAR* const Names[] = {TEXT("time/address"), TEXT("header"), TEXT("peer"), TEXT("iteration"),
		TEXT("connect"), TEXT("packet"), TEXT("accepted"), TEXT("provisional-ack"), TEXT("confirmed")};
	static_assert(UE_ARRAY_COUNT(Names) == static_cast<uint8>(AcCore::ETransportReceiveResult::Count));
	return Names[static_cast<uint8>(Result)];
}

static const TCHAR* FrameGateName(EAcNativeFrameGate Gate)
{
	switch (Gate)
	{
	case EAcNativeFrameGate::NotPolled: return TEXT("not-polled");
	case EAcNativeFrameGate::SessionPhase: return TEXT("session-phase");
	case EAcNativeFrameGate::PlayerIdentity: return TEXT("player-identity");
	case EAcNativeFrameGate::MissingObject: return TEXT("missing-object");
	case EAcNativeFrameGate::MissingPosition: return TEXT("missing-position");
	case EAcNativeFrameGate::MissingCell: return TEXT("missing-cell");
	case EAcNativeFrameGate::MissingSetup: return TEXT("missing-setup");
	case EAcNativeFrameGate::InvalidScale: return TEXT("invalid-scale");
	case EAcNativeFrameGate::InvalidPose: return TEXT("invalid-pose");
	case EAcNativeFrameGate::Ready: return TEXT("frame-ready");
	}
	return TEXT("unknown");
}

int32 FAcNativeStartupDiagnostics::ElapsedMilliseconds(double Now) const
{
	return FMath::RoundToInt32((Now - LoginStart) * 1000.0);
}

void FAcNativeStartupDiagnostics::BeginLogin(uint16 Port)
{
	Attempt = NextStartupAttempt.fetch_add(1);
	LoginStart = FPlatformTime::Seconds();
	LoginPort = Port;
	bLoginActive = true;
	for (int32& Mark : LoginMarks)
	{
		Mark = -1;
	}
}

void FAcNativeStartupDiagnostics::MarkLogin(EAcNativeLoginMark Mark)
{
	const uint8 Index = static_cast<uint8>(Mark);
	if (bLoginActive && LoginMarks[Index] == -1)
	{
		LoginMarks[Index] = ElapsedMilliseconds(FPlatformTime::Seconds());
	}
}

void FAcNativeStartupDiagnostics::RecordPump(double Now)
{
	if (bLoginActive)
	{
		MaximumPumpGap = FMath::Max(MaximumPumpGap, LastPump > 0.0 ? Now - LastPump : 0.0);
		LastPump = Now;
	}
}

void FAcNativeStartupDiagnostics::RecordTransport(const AcCore::FTransportStep& Step)
{
	using AcCore::ETransportReceiveResult;
	using AcCore::ETransportState;
	if (!bLoginActive)
	{
		return;
	}
	if (Step.Deadline)
	{
		LastOpenTransport = Step.State;
	}
	if (!Step.ReceiveObservation)
	{
		return;
	}

	const AcCore::FTransportReceiveObservation& Receive = *Step.ReceiveObservation;
	const uint8 PortGroup = Receive.SourcePort == LoginPort ? 0 :
		Receive.SourcePort == static_cast<uint32>(LoginPort) + 1 ? 1 : 2;
	++PortReceived[PortGroup];
	PortRejected[PortGroup] += !Step.bAccepted;
	++ReceiveResults[static_cast<uint8>(Receive.Result)];
	const uint32 Ordinal = ++ReceiveCount;
	const uint32 SampleIndex = Ordinal <= 2 ? Ordinal - 1 : 2 + (Ordinal - 3) % (ReceiveSlots - 2);
	ReceiveSamples[SampleIndex] = {Receive, Ordinal, PortGroup};
	if (Step.bAccepted && Receive.bHasHeader)
	{
		LastSequence = Receive.Sequence;
		HighestSequence = FMath::Max(HighestSequence, Receive.Sequence);
	}
	if (Step.bAccepted && Step.State == ETransportState::AwaitingConfirmation &&
		Receive.Result == ETransportReceiveResult::Accepted)
	{
		MarkLogin(EAcNativeLoginMark::Challenge);
	}
	if (Receive.Result == ETransportReceiveResult::Confirmed && ReceiveResults[static_cast<uint8>(Receive.Result)] == 1)
	{
		ConfirmationSequence = Receive.Sequence;
		ConfirmationFlags = Receive.Flags;
		MarkLogin(EAcNativeLoginMark::Confirmed);
	}
}

void FAcNativeStartupDiagnostics::RecordSend(AcCore::ETransportState State, bool bSent)
{
	if (!bLoginActive || (State != AcCore::ETransportState::AwaitingConnect &&
		State != AcCore::ETransportState::AwaitingConfirmation))
	{
		return;
	}
	const uint32 Index = State == AcCore::ETransportState::AwaitingConnect ? 0 : 1;
	++InitialSends[Index];
	FailedSends[Index] += !bSent;
	if (Index == 1)
	{
		MarkLogin(EAcNativeLoginMark::Cookie);
	}
}

void FAcNativeStartupDiagnostics::FinishLogin(bool bRoster, EAcNativeSessionPhase Phase,
	AcCore::ETransportState State, EAcNativeSessionError Error)
{
	if (!bLoginActive)
	{
		return;
	}
	bLoginActive = false;
	const TCHAR* Outcome = bRoster ? TEXT("roster") : Error == EAcNativeSessionError::None ? TEXT("closed") : TEXT("failed");
	UE_LOG(LogAcNativeStartup, Log, TEXT("Native startup %u login=%s ms=%d phase=%u transport=%u lastOpen=%u error=%u ")
		TEXT("recv(login/world/other)=%u/%u/%u rejected=%u/%u/%u provisional=%u confirmed=%u confirmHeader(seq/flags)=%u/%08x ")
		TEXT("seq(last/highest)=%u/%u ")
		TEXT("send(logon/cookie)=%u/%u failed=%u/%u pumpGapMs=%.1f ")
		TEXT("ms(dns/socket/challenge/cookie/confirm/message/dddInterrogation/dddEndSent/rosterDecoded)=%d/%d/%d/%d/%d/%d/%d/%d/%d"),
		Attempt, Outcome, ElapsedMilliseconds(FPlatformTime::Seconds()), static_cast<uint32>(Phase),
		static_cast<uint32>(State), static_cast<uint32>(LastOpenTransport), static_cast<uint32>(Error),
		PortReceived[0], PortReceived[1], PortReceived[2], PortRejected[0], PortRejected[1], PortRejected[2],
		ReceiveResults[static_cast<uint8>(AcCore::ETransportReceiveResult::ProvisionalAcknowledgment)],
		ReceiveResults[static_cast<uint8>(AcCore::ETransportReceiveResult::Confirmed)], ConfirmationSequence,
		ConfirmationFlags, LastSequence, HighestSequence,
		InitialSends[0], InitialSends[1], FailedSends[0], FailedSends[1], MaximumPumpGap * 1000.0,
		LoginMarks[0], LoginMarks[1], LoginMarks[2], LoginMarks[3], LoginMarks[4], LoginMarks[5], LoginMarks[6], LoginMarks[7],
		LoginMarks[8]);
	if (!bRoster && Error != EAcNativeSessionError::None)
	{
		for (uint8 Index = 0; Index < static_cast<uint8>(AcCore::ETransportReceiveResult::Accepted); ++Index)
		{
			if (ReceiveResults[Index])
			{
				UE_LOG(LogAcNativeStartup, Log, TEXT("Native startup %u login rejection=%s count=%u"),
					Attempt, ReceiveResultName(static_cast<AcCore::ETransportReceiveResult>(Index)), ReceiveResults[Index]);
			}
		}
		for (const FReceiveSample& Sample : ReceiveSamples)
		{
			if (Sample.Ordinal)
			{
				UE_LOG(LogAcNativeStartup, Log, TEXT("Native startup %u login packet=%u portGroup=%u outcome=%s header=%u flags=%08x seq=%u"),
					Attempt, Sample.Ordinal, static_cast<uint32>(Sample.PortGroup), ReceiveResultName(Sample.Header.Result),
					static_cast<uint32>(Sample.Header.bHasHeader), Sample.Header.Flags, Sample.Header.Sequence);
			}
		}
	}
}

void FAcNativeStartupDiagnostics::ObservePhase(EAcNativeSessionPhase Phase, EAcNativeSessionError Error)
{
	if (!Attempt)
	{
		return;
	}
	if (Phase == EAcNativeSessionPhase::Entering)
	{
		FScopeLock Lock(&EntryMutex);
		// One transport login can now contain several independent world entries.
		EntryStart = FPlatformTime::Seconds();
		WorldEntered = 0.0;
		FirstQueueTen = -1;
		FirstFrameReady = -1;
		Admitted = 0;
		QueueTenAdmissions = 0;
		EntrySampleCount = 0;
		ReplayCount = 0;
		LocalEvictions = 0;
		GateTransitions = 0;
		FirstGate = {};
		LastGate = {};
		bReportedStall = false;
		for (FEntrySample& Sample : EntrySamples)
		{
			Sample = {};
		}
		bEntryPending.store(true);
	}
	else if (IsTrackingEntry())
	{
		FScopeLock Lock(&EntryMutex);
		if (!IsTrackingEntry())
		{
			return;
		}
		if (Phase == EAcNativeSessionPhase::InWorld)
		{
			WorldEntered = FPlatformTime::Seconds();
		}
		else if (Phase >= EAcNativeSessionPhase::ReturningToCharacterList)
		{
			WriteEntry(TEXT("closed"), 0, Error, FPlatformTime::Seconds());
			bEntryPending.store(false);
		}
	}
}

static bool IsLocalEntryMessage(uint32 Opcode, uint32 Event, uint32 ObjectId, uint32 SelectedId)
{
	if (Opcode == AcCore::PlayerTeleportMessageType)
	{
		return true; // This bare opcode is local and carries no object prefix.
	}
	if (!SelectedId || ObjectId != SelectedId)
	{
		return false;
	}
	switch (Opcode)
	{
	case AcCore::CreatePlayerMessageType:
	case AcCore::CreateObjectMessageType:
	case AcCore::UpdateObjectMessageType:
	case AcCore::UpdatePositionMessageType:
	case AcCore::UpdatePositionAndMovementMessageType:
		return true;
	case AcCore::GameEventMessageType:
		return Event == AcCore::PlayerDescriptionEventType;
	default:
		return false;
	}
}

uint32 FAcNativeStartupDiagnostics::Admit(const AcCore::FTransportMessage& Message, uint32 SelectedId)
{
	MarkLogin(EAcNativeLoginMark::FirstMessage);
	if (!IsTrackingEntry())
	{
		return 0;
	}
	FScopeLock Lock(&EntryMutex);
	if (!IsTrackingEntry())
	{
		return 0;
	}
	const uint32 Ordinal = ++Admitted;
	if (Message.QueueId == StartupSmartBoxQueue && ++QueueTenAdmissions == 1)
	{
		FirstQueueTen = ElapsedMilliseconds(FPlatformTime::Seconds());
	}

	AcCore::FByteReader Reader(Message.Bytes.data(), Message.Bytes.size());
	uint32 Opcode = 0;
	uint32 ObjectId = 0;
	uint32 Event = 0;
	Reader.ReadU32(Opcode);
	Reader.ReadU32(ObjectId);
	if (Opcode == AcCore::GameEventMessageType)
	{
		uint32 Sequence = 0;
		Reader.ReadU32(Sequence);
		Reader.ReadU32(Event);
	}
	if (!IsLocalEntryMessage(Opcode, Event, ObjectId, SelectedId))
	{
		return 0;
	}
	const uint32 Index = EntrySampleCount++;
	FEntrySample& Sample = EntrySamples[Index < 4 ? Index : 4 + (Index - 4) % (EntrySlots - 4)];
	Sample = {};
	Sample.Ordinal = Ordinal;
	Sample.Opcode = Opcode;
	Sample.Event = Event;
	Sample.Queue = Message.QueueId;
	return Ordinal;
}

void FAcNativeStartupDiagnostics::Reduce(uint32 Admission, const AcCore::FInboundMessage& Message, uint32 SelectedId,
	AcCore::EInboundDecode Decode, const AcCore::FInboundDispatchObservation& Observation,
	const AcCore::FShadowState& World, bool bReplay)
{
	if (!IsTrackingEntry() || (!Admission && !Observation.EvictedObjectId && !bReplay))
	{
		return;
	}
	FScopeLock Lock(&EntryMutex);
	if (!IsTrackingEntry())
	{
		return;
	}
	LocalEvictions += SelectedId && Observation.EvictedObjectId == SelectedId;
	if (bReplay)
	{
		ReplayCount += IsLocalEntryMessage(Message.Type.Opcode, Message.Type.Event, Message.ObjectId, SelectedId);
		return;
	}
	if (!Admission)
	{
		return;
	}
	for (FEntrySample& Sample : EntrySamples)
	{
		if (Sample.Ordinal != Admission)
		{
			continue;
		}
		Sample.bReduced = true;
		Sample.Decode = static_cast<uint8>(Decode);
		Sample.Disposition = static_cast<uint8>(Observation.Disposition);
		const AcCore::FPositionPack* Position = nullptr;
		if (const AcCore::FUpdatePosition* Update = std::get_if<AcCore::FUpdatePosition>(&Message.Payload))
		{
			Position = &Update->Position;
		}
		else if (const AcCore::FUpdatePositionAndMovement* Combined =
			std::get_if<AcCore::FUpdatePositionAndMovement>(&Message.Payload))
		{
			Position = &Combined->Position;
		}
		if (Position)
		{
			Sample.WireInstance = Position->InstanceTimestamp;
			Sample.WirePosition = Position->PositionTimestamp;
			Sample.WireTeleport = Position->TeleportTimestamp;
		}
		else if (const AcCore::FCreateObject* Object = std::get_if<AcCore::FCreateObject>(&Message.Payload))
		{
			Sample.WireInstance = Object->Physics.Timestamps[StartupInstanceStampIndex];
			Sample.WirePosition = Object->Physics.Timestamps[StartupPositionStampIndex];
			Sample.WireTeleport = Object->Physics.Timestamps[StartupTeleportStampIndex];
		}
		else if (const AcCore::FPlayerTeleport* Teleport = std::get_if<AcCore::FPlayerTeleport>(&Message.Payload))
		{
			Sample.WireTeleport = Teleport->TeleportTimestamp;
		}
		const auto Player = World.GetObjects().find(SelectedId);
		if (Player != World.GetObjects().end())
		{
			const AcCore::FPhysicsDesc& Physics = Player->second.Description.Physics;
			Sample.Instance = Physics.Timestamps[StartupInstanceStampIndex];
			Sample.Position = Physics.Timestamps[StartupPositionStampIndex];
			Sample.Teleport = Physics.Timestamps[StartupTeleportStampIndex];
			Sample.Placement = 1 | ((Physics.Flags & AcCore::PhysicsDescFlags::HasPosition) ? 2 : 0) |
				(Physics.Position.CellId ? 4 : 0) | (Physics.SetupId ? 8 : 0);
		}
		break;
	}
}

void FAcNativeStartupDiagnostics::ObserveFrameGate(EAcNativeFrameGate Gate)
{
	FScopeLock Lock(&EntryMutex);
	if (IsTrackingEntry() && Gate != LastGate)
	{
		if (!GateTransitions++)
		{
			FirstGate = Gate;
		}
		LastGate = Gate;
		if (Gate == EAcNativeFrameGate::Ready && FirstFrameReady == -1)
		{
			FirstFrameReady = ElapsedMilliseconds(FPlatformTime::Seconds());
		}
	}
}

void FAcNativeStartupDiagnostics::ObservePublishedFrame(uint32 Epoch)
{
	if (IsTrackingEntry())
	{
		FScopeLock Lock(&EntryMutex);
		if (IsTrackingEntry())
		{
			WriteEntry(bReportedStall ? TEXT("recovered") : TEXT("published"), Epoch, EAcNativeSessionError::None,
				FPlatformTime::Seconds());
			bEntryPending.store(false);
		}
	}
}

void FAcNativeStartupDiagnostics::ReportIfStalled(double Now)
{
	if (!IsTrackingEntry())
	{
		return;
	}
	FScopeLock Lock(&EntryMutex);
	if (IsTrackingEntry() && !bReportedStall && WorldEntered && Now - WorldEntered >= FirstFrameWarningSeconds)
	{
		bReportedStall = true;
		WriteEntry(TEXT("stalled"), 0, EAcNativeSessionError::None, Now, true);
	}
}

void FAcNativeStartupDiagnostics::WriteEntry(const TCHAR* Outcome, uint32 Epoch, EAcNativeSessionError Error, double Now,
	bool bWarning)
{
	const int32 Entered = WorldEntered ? ElapsedMilliseconds(WorldEntered) : -1;
	const FString Summary = FString::Printf(TEXT("Native startup %u entry=%s ms=%d enter=%d loginComplete=%d ")
		TEXT("queue10First=%d frameReady=%d admissions=%u queue10=%u localReplays=%u localEvictions=%u ")
		TEXT("gate(first/last/count)=%s/%s/%u epoch=%u error=%u"), Attempt, Outcome, ElapsedMilliseconds(Now),
		ElapsedMilliseconds(EntryStart), Entered, FirstQueueTen, FirstFrameReady, Admitted, QueueTenAdmissions,
		ReplayCount, LocalEvictions, FrameGateName(FirstGate), FrameGateName(LastGate), GateTransitions,
		Epoch, static_cast<uint32>(Error));
	if (bWarning)
	{
		UE_LOG(LogAcNativeStartup, Warning, TEXT("%s"), *Summary);
	}
	else
	{
		UE_LOG(LogAcNativeStartup, Log, TEXT("%s"), *Summary);
	}
	if (!Epoch || bReportedStall)
	{
		for (const FEntrySample& Sample : EntrySamples)
		{
			if (Sample.Ordinal)
			{
				UE_LOG(LogAcNativeStartup, Log, TEXT("Native startup %u entry message=%u queue=%u opcode=%04x event=%04x ")
					TEXT("reduced=%u decode=%u disposition=%u placement=%x wire(instance/pos/tele)=%u/%u/%u shadow=%u/%u/%u"),
					Attempt, Sample.Ordinal, static_cast<uint32>(Sample.Queue), Sample.Opcode, Sample.Event,
					static_cast<uint32>(Sample.bReduced), static_cast<uint32>(Sample.Decode),
					static_cast<uint32>(Sample.Disposition), static_cast<uint32>(Sample.Placement),
					static_cast<uint32>(Sample.WireInstance), static_cast<uint32>(Sample.WirePosition),
					static_cast<uint32>(Sample.WireTeleport), static_cast<uint32>(Sample.Instance),
					static_cast<uint32>(Sample.Position), static_cast<uint32>(Sample.Teleport));
			}
		}
	}
}
