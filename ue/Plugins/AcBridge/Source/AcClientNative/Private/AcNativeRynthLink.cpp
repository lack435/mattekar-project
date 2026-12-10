#include "AcNativeRynthLink.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "IPAddress.h"
#include "Logging/LogMacros.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcRynthLink, Log, All);

namespace RynthFrames = AcCore::RynthLink;

static constexpr int32 RynthReceiveChunkBytes = 64 * 1024;
static constexpr int32 RynthSendChunkBytes = 1024 * 1024;
// The history's directions, as Decal's replay log reads them.
static constexpr uint8_t HistoryInbound = 1;
static constexpr uint8_t HistoryOutbound = 2;

FAcNativeRynthLink::FAcNativeRynthLink(ISocketSubsystem& InSockets, FAcRynthLinkHello InHello, FString InDiscoveryPath)
	: Sockets(InSockets)
	, Hello(MoveTemp(InHello))
	, DiscoveryPath(MoveTemp(InDiscoveryPath))
{
}

FAcNativeRynthLink::~FAcNativeRynthLink() = default;

FString FAcNativeRynthLink::DefaultDiscoveryPath()
{
	const FString LocalAppData = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
	return LocalAppData.IsEmpty() ? FString() : FPaths::Combine(LocalAppData, TEXT("RynthCore"), TEXT("link.json"));
}

void FAcNativeRynthLink::Pump(double Now, FAcRynthLinkRequests& OutRequests)
{
	if (bPendingClose)
	{
		bPendingClose = false;
		Close(*PendingCloseReason, Now, OutRequests);
	}
	if (State == EState::Idle && Now >= NextAttempt)
	{
		BeginConnect(Now);
	}
	if (State == EState::Connecting)
	{
		if (Socket->GetConnectionState() == SCS_ConnectionError)
		{
			Close(TEXT("Rynth did not answer"), Now, OutRequests);
		}
		else if (Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::Zero()))
		{
			FinishConnect();
		}
		else if (Now >= ConnectDeadline)
		{
			Close(TEXT("Rynth did not answer in time"), Now, OutRequests);
		}
	}
	if (IsConnected())
	{
		Flush(Now, OutRequests);
	}
	if (IsConnected())
	{
		Receive(Now, OutRequests);
	}
}

void FAcNativeRynthLink::BeginConnect(double Now)
{
	NextAttempt = Now + RetrySeconds;
	FString Problem;
	FString Text;
	TSharedPtr<FJsonObject> Discovery;
	int32 Port = 0;
	FString Token;
	if (DiscoveryPath.IsEmpty() || !FFileHelper::LoadFileToString(Text, *DiscoveryPath))
	{
		Problem = TEXT("no Rynth is running (no discovery file)");
	}
	else if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Discovery) || !Discovery.IsValid()
		|| !Discovery->TryGetNumberField(TEXT("port"), Port) || !Discovery->TryGetStringField(TEXT("token"), Token)
		|| Port <= 0 || Port > 65535 || Token.IsEmpty())
	{
		Problem = TEXT("the discovery file is not readable");
	}
	if (Problem.IsEmpty())
	{
		Socket = Sockets.CreateUniqueSocket(NAME_Stream, TEXT("Mattekar RynthLink"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetLoopbackAddress();
		Address->SetPort(Port);
		if (!Socket || !Socket->SetNonBlocking(true) || !Socket->SetNoDelay(true) || !Socket->Connect(*Address))
		{
			Socket.Reset();
			Problem = TEXT("could not open a socket to Rynth");
		}
	}
	if (!Problem.IsEmpty())
	{
		if (Problem != LastConnectProblem)
		{
			UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: %s; trying again every %.0f s."), *Problem, RetrySeconds);
			LastConnectProblem = MoveTemp(Problem);
		}
		return;
	}
	State = EState::Connecting;
	ConnectDeadline = Now + ConnectTimeoutSeconds;
	Outgoing.clear();
	OutgoingSent = 0;
	Reader.Reset();
	const std::string HelloJson = MakeHello(Token);
	RynthFrames::AppendFrame(Outgoing, RynthFrames::Hello, reinterpret_cast<const uint8_t*>(HelloJson.data()), HelloJson.size());
}

void FAcNativeRynthLink::FinishConnect()
{
	State = EState::AwaitingAck;
	LastConnectProblem.Reset();
	bLateAttach = bInWorld;
	if (bLateAttach)
	{
		UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: connected to Rynth in the world; the history waits for its answer."));
		return;
	}
	// Before world entry the history is the login so far, sent as it happened (no replay markers).
	const size_t Before = Outgoing.size();
	AppendHistory(Outgoing);
	UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: connected to Rynth; %llu history bytes follow the hello."),
		static_cast<uint64>(Outgoing.size() - Before));
}

void FAcNativeRynthLink::AppendHistory(std::vector<uint8_t>& Out) const
{
	for (const AcCore::FReplayRecord* Record : History.GetRecords())
	{
		if (Record->Direction == HistoryInbound && !Record->Bytes.empty())
		{
			RynthFrames::AppendFrame(Out, RynthFrames::ServerMessage, Record->Bytes.data(), Record->Bytes.size());
		}
	}
}

void FAcNativeRynthLink::Replay(bool bRynthReplays)
{
	bLateAttach = false;
	if (!bRynthReplays)
	{
		UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: this Rynth takes no replay; it asks for a relog."));
		return;
	}
	if (History.IsOverflowed())
	{
		UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: the history overflowed; Rynth asks for a relog."));
		return;
	}
	std::vector<uint8_t> Frames;
	RynthFrames::AppendFrame(Frames, RynthFrames::ReplayBegin, nullptr, 0);
	AppendHistory(Frames);
	RynthFrames::AppendFrame(Frames, RynthFrames::ReplayEnd, nullptr, 0);
	UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: replaying %llu records (%llu bytes) to Rynth."),
		static_cast<uint64>(History.GetRecordCount()), static_cast<uint64>(Frames.size()));
	Enqueue(Frames);
}

void FAcNativeRynthLink::Close(const TCHAR* Reason, double Now, FAcRynthLinkRequests& OutRequests)
{
	if (State == EState::Ready)
	{
		OutRequests.bReadyChanged = true;
	}
	if (State == EState::AwaitingAck || State == EState::Ready)
	{
		UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: connection closed: %s."), Reason);
	}
	else if (LastConnectProblem != Reason)
	{
		UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: %s; trying again every %.0f s."), Reason, RetrySeconds);
		LastConnectProblem = Reason;
	}
	Socket.Reset();
	State = EState::Idle;
	NextAttempt = Now + RetrySeconds;
	Outgoing.clear();
	Outgoing.shrink_to_fit();
	OutgoingSent = 0;
	Reader.Reset();
	CommandPrefixes.clear();
}

void FAcNativeRynthLink::Flush(double Now, FAcRynthLinkRequests& OutRequests)
{
	while (OutgoingSent < Outgoing.size())
	{
		const int32 Count = static_cast<int32>(FMath::Min<size_t>(Outgoing.size() - OutgoingSent, RynthSendChunkBytes));
		int32 Sent = 0;
		if (!Socket->Send(Outgoing.data() + OutgoingSent, Count, Sent))
		{
			if (Sockets.GetLastErrorCode() != SE_EWOULDBLOCK)
			{
				Close(TEXT("sending to Rynth failed"), Now, OutRequests);
			}
			break;
		}
		if (Sent <= 0)
		{
			break;
		}
		OutgoingSent += static_cast<size_t>(Sent);
	}
	if (!IsConnected())
	{
		return;
	}
	if (OutgoingSent == Outgoing.size())
	{
		Outgoing.clear();
		OutgoingSent = 0;
	}
	else if (OutgoingSent >= static_cast<size_t>(RynthSendChunkBytes))
	{
		Outgoing.erase(Outgoing.begin(), Outgoing.begin() + static_cast<std::ptrdiff_t>(OutgoingSent));
		OutgoingSent = 0;
	}
}

void FAcNativeRynthLink::Receive(double Now, FAcRynthLinkRequests& OutRequests)
{
	uint8 Buffer[RynthReceiveChunkBytes];
	while (IsConnected())
	{
		int32 Read = 0;
		if (!Socket->Recv(Buffer, RynthReceiveChunkBytes, Read))
		{
			Close(TEXT("Rynth closed the connection"), Now, OutRequests);
			return;
		}
		if (Read <= 0)
		{
			break;
		}
		Reader.Append(Buffer, static_cast<size_t>(Read));
	}
	RynthFrames::FFrame Frame;
	while (IsConnected())
	{
		const RynthFrames::FFrameReader::EStatus Status = Reader.Next(Frame);
		if (Status == RynthFrames::FFrameReader::EStatus::NeedMore)
		{
			break;
		}
		if (Status == RynthFrames::FFrameReader::EStatus::Malformed)
		{
			Close(TEXT("a malformed frame from Rynth"), Now, OutRequests);
			break;
		}
		Dispatch(Frame, OutRequests);
		if (bPendingClose)
		{
			// Nothing after a frame that broke the connection is applied.
			bPendingClose = false;
			Close(*PendingCloseReason, Now, OutRequests);
		}
	}
}

void FAcNativeRynthLink::Dispatch(const RynthFrames::FFrame& Frame, FAcRynthLinkRequests& OutRequests)
{
	switch (Frame.Type)
	{
	case RynthFrames::HelloAck:
	{
		const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Frame.Body.data()), static_cast<int32>(Frame.Body.size()));
		TSharedPtr<FJsonObject> Ack;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Converted.Length(), Converted.Get())), Ack)
			|| !Ack.IsValid())
		{
			bPendingClose = true;
			PendingCloseReason = TEXT("Rynth's hello answer is not readable");
			return;
		}
		// A JSON number, exactly this client's protocol (a string value would convert, so check the type).
		const TSharedPtr<FJsonValue> ProtocolField = Ack->TryGetField(TEXT("protocol"));
		if (!ProtocolField.IsValid() || ProtocolField->Type != EJson::Number)
		{
			bPendingClose = true;
			PendingCloseReason = TEXT("Rynth's hello answer names no protocol");
			return;
		}
		if (ProtocolField->AsNumber() != static_cast<double>(RynthFrames::Protocol))
		{
			bPendingClose = true;
			PendingCloseReason = FString::Printf(TEXT("Rynth speaks protocol %g, not %d"), ProtocolField->AsNumber(), RynthFrames::Protocol);
			return;
		}
		CommandPrefixes.clear();
		const TArray<TSharedPtr<FJsonValue>>* Prefixes = nullptr;
		if (Ack->TryGetArrayField(TEXT("commandPrefixes"), Prefixes))
		{
			for (const TSharedPtr<FJsonValue>& Prefix : *Prefixes)
			{
				FString Value;
				if (Prefix.IsValid() && Prefix->TryGetString(Value) && !Value.IsEmpty())
				{
					const FTCHARToUTF8 Utf8(*Value);
					CommandPrefixes.emplace_back(reinterpret_cast<const char*>(Utf8.Get()), Utf8.Length());
				}
			}
		}
		UE_LOG(LogAcRynthLink, Log, TEXT("RynthLink: Rynth accepted the hello with %d command prefixes."),
			static_cast<int32>(CommandPrefixes.size()));
		bool bRynthReplays = false;
		const TArray<TSharedPtr<FJsonValue>>* Features = nullptr;
		if (Ack->TryGetArrayField(TEXT("features"), Features))
		{
			for (const TSharedPtr<FJsonValue>& Feature : *Features)
			{
				FString Value;
				bRynthReplays |= Feature.IsValid() && Feature->TryGetString(Value) && Value == TEXT("replay");
			}
		}
		if (State != EState::Ready)
		{
			State = EState::Ready;
			OutRequests.bReadyChanged = true;
			if (bLateAttach)
			{
				Replay(bRynthReplays);
			}
		}
		return;
	}
	case RynthFrames::Print:
	{
		RynthFrames::FPrintRequest Request;
		if (RynthFrames::DecodePrint(Frame.Body, Request))
		{
			const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Request.Text.data()), static_cast<int32>(Request.Text.size()));
			OutRequests.Prints.Add({Request.ChatType, FString(Converted.Length(), Converted.Get())});
		}
		return;
	}
	case RynthFrames::SendAction:
	case RynthFrames::SendActionTracked:
	{
		FAcRynthLinkAction Request;
		Request.bTracked = Frame.Type == RynthFrames::SendActionTracked;
		uint32 ActionType = 0;
		const uint8_t* Payload = nullptr;
		size_t PayloadSize = 0;
		if (!RynthFrames::SplitSendAction(Frame.Body, Request.bTracked, Request.Id, ActionType, Payload, PayloadSize))
		{
			// Too short to name an action, or an id to answer.
			return;
		}
		Request.bValid = RynthFrames::DecodeAction(ActionType, Payload, PayloadSize, Request.Action);
		Request.Action.Type = ActionType;
		OutRequests.Actions.Add(MoveTemp(Request));
		return;
	}
	case RynthFrames::Select:
	{
		uint32 ObjectId = 0;
		if (RynthFrames::DecodeObjectId(Frame.Body, ObjectId))
		{
			OutRequests.Select = ObjectId;
		}
		return;
	}
	case RynthFrames::Key:
	case RynthFrames::Autorun:
	case RynthFrames::Stop:
	case RynthFrames::Face:
	case RynthFrames::Jump:
	{
		RynthFrames::FMoveRequest Move;
		if (RynthFrames::DecodeMove(Frame.Type, Frame.Body, Move))
		{
			OutRequests.Moves.Add(Move);
		}
		return;
	}
	case RynthFrames::UiTexture:
	{
		RynthFrames::FUiTexture Texture;
		if (RynthFrames::DecodeUiTexture(Frame.Body, Texture))
		{
			OutRequests.UiTextures.Add(MoveTemp(Texture));
		}
		else
		{
			UE_LOG(LogAcRynthLink, Verbose, TEXT("RynthLink: dropped a malformed panel texture."));
		}
		return;
	}
	case RynthFrames::UiFrame:
	{
		TSharedRef<RynthFrames::FUiFrame, ESPMode::ThreadSafe> Ui = MakeShared<RynthFrames::FUiFrame, ESPMode::ThreadSafe>();
		if (RynthFrames::DecodeUiFrame(Frame.Body, *Ui))
		{
			OutRequests.UiFrame = Ui;
		}
		else
		{
			UE_LOG(LogAcRynthLink, Verbose, TEXT("RynthLink: dropped a malformed panel frame."));
		}
		return;
	}
	default:
		// A newer Rynth, or a capability this client did not offer: ignore what is not understood.
		return;
	}
}

void FAcNativeRynthLink::Enqueue(const std::vector<uint8_t>& Frame)
{
	if (bPendingClose)
	{
		return;
	}
	if (Outgoing.size() - OutgoingSent + Frame.size() > MaxQueuedBytes)
	{
		bPendingClose = true;
		PendingCloseReason = TEXT("Rynth stopped reading");
		return;
	}
	Outgoing.insert(Outgoing.end(), Frame.begin(), Frame.end());
}

void FAcNativeRynthLink::SendServerMessage(uint16 Queue, const uint8* Bytes, size_t Size)
{
	if (!Bytes || Size == 0 || Size + 1 > RynthFrames::MaxFrameLength)
	{
		return;
	}
	// Kept even while connected, so a Rynth restarted later still catches up.
	History.Observe(++HistorySequence, HistoryInbound, Queue, Bytes, Size);
	if (IsConnected() && !bLateAttach)
	{
		std::vector<uint8_t> Frame;
		Frame.reserve(Size + RynthFrames::FrameHeaderSize);
		RynthFrames::AppendFrame(Frame, RynthFrames::ServerMessage, Bytes, Size);
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::RecordSent(uint16 Queue, const uint8* Bytes, size_t Size)
{
	if (Bytes && Size > 0)
	{
		History.Observe(++HistorySequence, HistoryOutbound, Queue, Bytes, Size);
	}
}

void FAcNativeRynthLink::SendActionResult(uint32 Id, AcCore::RynthLink::EActionStatus Status, uint32 Code)
{
	if (IsConnected())
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendActionResult(Frame, Id, Status, Code);
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::SendPose(const AcCore::FObjectPosition& Position, bool bOnGround)
{
	if (IsConnected())
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendPose(Frame, Position, bOnGround);
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::SendServerTime(double Seconds)
{
	if (IsConnected())
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendServerTime(Frame, Seconds);
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::SendCommand(const FString& Line)
{
	if (IsReady() && !Line.IsEmpty())
	{
		const FTCHARToUTF8 Utf8(*Line);
		std::vector<uint8_t> Frame;
		RynthFrames::AppendFrame(Frame, RynthFrames::Command, reinterpret_cast<const uint8_t*>(Utf8.Get()), Utf8.Length());
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::SendOwnAction(const uint8* Message, size_t Size)
{
	uint32_t ActionType = 0;
	const uint8_t* Payload = nullptr;
	size_t PayloadSize = 0;
	if (IsConnected() && RynthFrames::SplitGameAction(Message, Size, ActionType, Payload, PayloadSize))
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendOwnAction(Frame, ActionType, Payload, PayloadSize);
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::SendSelection(uint32 ObjectId)
{
	if (IsConnected())
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendSelection(Frame, ObjectId);
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::SendUiView(const FAcNativeRynthUiView& View)
{
	if (IsReady())
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendUiView(Frame, View.Width, View.Height, View.Scale, View.bVisible);
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::SendUiInput(const std::vector<uint8_t>& Events)
{
	if (IsReady() && !Events.empty())
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendFrame(Frame, RynthFrames::UiInput, Events.data(), Events.size());
		Enqueue(Frame);
	}
}

void FAcNativeRynthLink::SetInWorld(bool bNowInWorld)
{
	bInWorld = bNowInWorld;
}

std::string FAcNativeRynthLink::MakeHello(const FString& Token) const
{
	FString Json;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json);
	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("protocol"), RynthFrames::Protocol);
	Writer->WriteValue(TEXT("token"), Token);
	Writer->WriteValue(TEXT("client"), Hello.ClientName);
	Writer->WriteValue(TEXT("account"), Hello.Account);
	Writer->WriteValue(TEXT("datDir"), Hello.DatDirectory);
	Writer->WriteArrayStart(TEXT("capabilities"));
	for (const FString& Capability : Hello.Capabilities)
	{
		Writer->WriteValue(Capability);
	}
	Writer->WriteArrayEnd();
	Writer->WriteObjectEnd();
	Writer->Close();
	const FTCHARToUTF8 Utf8(*Json);
	return std::string(reinterpret_cast<const char*>(Utf8.Get()), Utf8.Length());
}
