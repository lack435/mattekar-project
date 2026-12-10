#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeDecalChannel.h"
#include "AcNativeRynthLink.h"
#include "AcCore/AcRynthLink.h"
#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

// RynthLink (re/wire/native-rynthlink.md): the native session's connection to a RynthHost, tested against a fake
// Rynth listening on loopback, with its own discovery file.

namespace RynthFrames = AcCore::RynthLink;

/** A stand-in Rynth: a loopback listener, its discovery file, and the one connection it accepted. */
class FFakeRynth final
{
public:
	explicit FFakeRynth(ISocketSubsystem& InSockets)
		: Sockets(InSockets)
	{
		Listener = Sockets.CreateUniqueSocket(NAME_Stream, TEXT("Fake Rynth"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetLoopbackAddress();
		Address->SetPort(0);
		if (!Listener || !Listener->Bind(*Address) || !Listener->Listen(4) || !Listener->SetNonBlocking(true))
		{
			Listener.Reset();
			return;
		}
		DiscoveryPath = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RynthLink"),
			FGuid::NewGuid().ToString(), TEXT("link.json"));
		FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"port\":%d,\"token\":\"%s\"}"), Listener->GetPortNo(), Token),
			*DiscoveryPath);
	}

	~FFakeRynth()
	{
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(DiscoveryPath), false, true);
	}

	bool IsListening() const { return Listener.IsValid(); }

	/** Pumps the link until this fake has accepted its connection. */
	bool Accept(FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& OutRequests)
	{
		Client.Reset();
		Reader.Reset();
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (FPlatformTime::Seconds() < Deadline)
		{
			Link.Pump(Now, OutRequests);
			bool bPending = false;
			if (Listener->HasPendingConnection(bPending) && bPending)
			{
				Client = FUniqueSocket(Listener->Accept(TEXT("Fake Rynth client")), FSocketDeleter(&Sockets));
				if (Client)
				{
					Client->SetNonBlocking(true);
					return true;
				}
			}
			FPlatformProcess::Sleep(0.005f);
		}
		return false;
	}

	/** The next frame the link sent, pumping it meanwhile; false after a timeout or once the link closed. */
	bool Read(FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& OutRequests, RynthFrames::FFrame& OutFrame)
	{
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (FPlatformTime::Seconds() < Deadline)
		{
			if (Reader.Next(OutFrame) == RynthFrames::FFrameReader::EStatus::Frame)
			{
				return true;
			}
			Link.Pump(Now, OutRequests);
			uint8 Buffer[4096];
			int32 Count = 0;
			if (!Client->Recv(Buffer, sizeof(Buffer), Count))
			{
				return false;
			}
			if (Count > 0)
			{
				Reader.Append(Buffer, static_cast<size_t>(Count));
				continue;
			}
			FPlatformProcess::Sleep(0.005f);
		}
		return false;
	}

	/** Pumps the link until a frame arrives and returns its type; 0 when none came. */
	int32 ReadType(FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& OutRequests, RynthFrames::FFrame& OutFrame)
	{
		return Read(Link, Now, OutRequests, OutFrame) ? OutFrame.Type : 0;
	}

	void Send(uint8 Type, const std::vector<uint8_t>& Body)
	{
		std::vector<uint8_t> Frame;
		RynthFrames::AppendFrame(Frame, Type, Body.data(), Body.size());
		SendRaw(Frame);
	}

	void SendText(uint8 Type, const FString& Text)
	{
		const FTCHARToUTF8 Utf8(*Text);
		Send(Type, std::vector<uint8_t>(reinterpret_cast<const uint8*>(Utf8.Get()), reinterpret_cast<const uint8*>(Utf8.Get()) + Utf8.Length()));
	}

	void SendRaw(const std::vector<uint8_t>& Bytes)
	{
		int32 Sent = 0;
		Client->Send(Bytes.data(), static_cast<int32>(Bytes.size()), Sent);
	}

	void Drop() { Client.Reset(); }

	static constexpr const TCHAR* Token = TEXT("fixture-token");
	FString DiscoveryPath;

private:
	ISocketSubsystem& Sockets;
	FUniqueSocket Listener;
	FUniqueSocket Client;
	RynthFrames::FFrameReader Reader;
};

static TSharedPtr<FJsonObject> RynthTestParseJson(const RynthFrames::FFrame& Frame)
{
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Frame.Body.data()), static_cast<int32>(Frame.Body.size()));
	TSharedPtr<FJsonObject> Object;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), Object);
	return Object;
}

static std::vector<uint8_t> RynthTestWords(std::initializer_list<uint32> Values)
{
	std::vector<uint8_t> Bytes;
	for (const uint32 Value : Values)
	{
		for (int32 Shift = 0; Shift < 32; Shift += 8)
		{
			Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
		}
	}
	return Bytes;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthLinkConnectionTest,
	"Mattekar.NativeCore.RynthLink.Connection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthLinkConnectionTest::RunTest(const FString& Parameters)
{
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FFakeRynth Rynth(Sockets);
	if (!TestTrue(TEXT("the fake Rynth listens"), Rynth.IsListening()))
	{
		return false;
	}
	FAcRynthLinkHello Hello;
	Hello.ClientName = TEXT("Mattekar");
	Hello.Account = TEXT("fixture");
	Hello.DatDirectory = TEXT("D:\\dat");
	Hello.Capabilities = {TEXT("select"), TEXT("own_actions")};
	FAcNativeRynthLink Link(Sockets, Hello, Rynth.DiscoveryPath);

	// Before world entry the login waits for a Rynth that connects later.
	constexpr uint16 Queue = 9;
	const std::vector<uint8_t> CharacterList = RynthTestWords({0xF658, 0, 1});
	Link.SendServerMessage(Queue, CharacterList.data(), CharacterList.size());
	Link.SendPose(AcCore::FObjectPosition{}, true); // nothing to send it to: dropped, not kept

	double Now = 100.0;
	FAcRynthLinkRequests Requests;
	if (!TestTrue(TEXT("the link connects"), Rynth.Accept(Link, Now, Requests)))
	{
		return false;
	}
	RynthFrames::FFrame Frame;
	TestEqual(TEXT("the first frame is HELLO"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::Hello));
	const TSharedPtr<FJsonObject> HelloJson = RynthTestParseJson(Frame);
	if (TestTrue(TEXT("HELLO is JSON"), HelloJson.IsValid()))
	{
		TestEqual(TEXT("with the protocol"), HelloJson->GetIntegerField(TEXT("protocol")), 1);
		TestEqual(TEXT("the token from the discovery file"), HelloJson->GetStringField(TEXT("token")), FString(FFakeRynth::Token));
		TestEqual(TEXT("the account"), HelloJson->GetStringField(TEXT("account")), FString(TEXT("fixture")));
		TestEqual(TEXT("the DAT folder"), HelloJson->GetStringField(TEXT("datDir")), FString(TEXT("D:\\dat")));
		TestEqual(TEXT("and two capabilities"), HelloJson->GetArrayField(TEXT("capabilities")).Num(), 2);
	}
	TestEqual(TEXT("the kept login follows"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::ServerMessage));
	TestTrue(TEXT("byte for byte"), Frame.Body == CharacterList);
	TestFalse(TEXT("not ready before Rynth answers"), Link.IsReady());

	// Rynth's answer, a line to show, a selection, two actions (one a type Rynth never sends) and a frame never offered.
	Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[\"/ra\",\"/rynth\"],\"features\":[]}"));
	std::vector<uint8_t> PrintBody = RynthTestWords({0x1A});
	PrintBody.insert(PrintBody.end(), {'R', 'y', 'n', 't', 'h', ' ', 'h', 'e', 'r', 'e'});
	Rynth.Send(RynthFrames::Print, PrintBody);
	Rynth.Send(RynthFrames::Select, RynthTestWords({0x80001234}));
	Rynth.Send(RynthFrames::SendAction, RynthTestWords({0x4A, 0x80001234, 42}));
	Rynth.Send(RynthFrames::SendActionTracked, RynthTestWords({7, 0x1B, 0x80001234}));
	Rynth.Send(0x90, RynthTestWords({0x45000005, 1}));
	const double Deadline = FPlatformTime::Seconds() + 3.0;
	FAcRynthLinkRequests Answer;
	while ((Answer.Prints.IsEmpty() || !Answer.Select || Answer.Actions.Num() < 2) && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(Now, Answer);
		FPlatformProcess::Sleep(0.005f);
	}
	TestTrue(TEXT("ready after HELLO_ACK"), Link.IsReady() && Answer.bReadyChanged);
	TestEqual(TEXT("with Rynth's command prefixes"), static_cast<int32>(Link.GetCommandPrefixes().size()), 2);
	if (TestEqual(TEXT("one line to show"), Answer.Prints.Num(), 1))
	{
		TestEqual(TEXT("its chat type"), Answer.Prints[0].ChatType, 0x1Au);
		TestEqual(TEXT("its text"), Answer.Prints[0].Text, FString(TEXT("Rynth here")));
	}
	TestEqual(TEXT("the selection Rynth asked for"), Answer.Select.Get(0), 0x80001234u);
	if (TestEqual(TEXT("both actions are handed up"), Answer.Actions.Num(), 2))
	{
		const FAcRynthLinkAction& Cast = Answer.Actions[0];
		TestTrue(TEXT("a targeted cast, untracked"), Cast.bValid && !Cast.bTracked && Cast.Action.Type == 0x4Au);
		TestTrue(TEXT("its target and spell"), Cast.Action.Object == 0x80001234u && Cast.Action.Second == 42u);
		const FAcRynthLinkAction& Drop = Answer.Actions[1];
		TestTrue(TEXT("a drop is not Rynth's: refused, with its id to answer"),
			!Drop.bValid && Drop.bTracked && Drop.Id == 7u && Drop.Action.Type == 0x1Bu);
	}
	TestTrue(TEXT("the unknown frame left the connection up"), Link.IsConnected());

	// What the session sends once Rynth is ready.
	Link.SendCommand(TEXT("/ra help"));
	TestEqual(TEXT("a typed command"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::Command));
	TestEqual(TEXT("as UTF-8"), FString(FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(Frame.Body.data()),
		static_cast<int32>(Frame.Body.size()))), FString(TEXT("/ra help")));
	const std::vector<uint8_t> Use = RynthTestWords({0xF7B1, 9, 0x36, 0x80001234});
	Link.SendOwnAction(Use.data(), Use.size());
	TestEqual(TEXT("an own action"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::OwnAction));
	TestTrue(TEXT("without the envelope or sequence"), Frame.Body == RynthTestWords({0x36, 0x80001234}));
	Link.SendActionResult(7, AcCore::RynthLink::EActionStatus::Refused, 0);
	TestEqual(TEXT("an action result"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::ActionResult));
	TestTrue(TEXT("id, status, code"), Frame.Body == std::vector<uint8_t>({7, 0, 0, 0, 2, 0, 0, 0, 0}));
	const std::vector<uint8_t> Event = RynthTestWords({0xF7B0, 0x50001234, 3, 0x1C9});
	Link.SendOwnAction(Event.data(), Event.size()); // not an action: nothing goes
	Link.SendSelection(0x80005678);
	TestEqual(TEXT("the selection, and nothing before it"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::Selection));

	// A malformed frame ends the connection; the link tries again a while later and replays the kept login.
	Rynth.SendRaw(RynthTestWords({0}));
	FAcRynthLinkRequests Broken;
	const double BreakDeadline = FPlatformTime::Seconds() + 3.0;
	while (Link.IsConnected() && FPlatformTime::Seconds() < BreakDeadline)
	{
		Link.Pump(Now, Broken);
		FPlatformProcess::Sleep(0.005f);
	}
	TestFalse(TEXT("a zero-length frame closes the link"), Link.IsConnected());
	TestTrue(TEXT("and it is no longer ready"), Broken.bReadyChanged && Link.GetCommandPrefixes().empty());
	Link.SendCommand(TEXT("/ra help")); // no Rynth: dropped
	Rynth.Drop();
	TestFalse(TEXT("no retry before its time"), Rynth.Accept(Link, Now + 1.0, Requests));
	Now += FAcNativeRynthLink::RetrySeconds + 1.0;
	if (TestTrue(TEXT("it reconnects later"), Rynth.Accept(Link, Now, Requests)))
	{
		TestEqual(TEXT("hello again"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::Hello));
		TestEqual(TEXT("the kept login again"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::ServerMessage));
		TestTrue(TEXT("unchanged"), Frame.Body == CharacterList);
	}

	// In the world the history waits for Rynth's answer, then comes as a replay; live traffic follows it.
	Link.SetInWorld(true);
	const std::vector<uint8_t> Earlier = RynthTestWords({0x0FFF, 1});
	Link.SendServerMessage(Queue, Earlier.data(), Earlier.size());
	Rynth.Drop();
	FAcRynthLinkRequests Dropped;
	const double DropDeadline = FPlatformTime::Seconds() + 3.0;
	while (Link.IsConnected() && FPlatformTime::Seconds() < DropDeadline)
	{
		Link.Pump(Now, Dropped);
		FPlatformProcess::Sleep(0.005f);
	}
	TestFalse(TEXT("a closed connection is noticed"), Link.IsConnected());
	Now += FAcNativeRynthLink::RetrySeconds + 1.0;
	if (TestTrue(TEXT("it reconnects in the world"), Rynth.Accept(Link, Now, Requests)))
	{
		TestEqual(TEXT("hello"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::Hello));
		const std::vector<uint8_t> Waiting = RynthTestWords({0x0FFF, 2});
		Link.SendServerMessage(Queue, Waiting.data(), Waiting.size());
		Link.SendSelection(0x80005678);
		TestEqual(TEXT("before the answer, no server message goes"), Rynth.ReadType(Link, Now, Requests, Frame),
			static_cast<int32>(RynthFrames::Selection));
		Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[\"replay\"]}"));
		TestEqual(TEXT("the replay begins"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::ReplayBegin));
		TestTrue(TEXT("an empty marker"), Frame.Body.empty());
		const std::vector<uint8_t>* Expected[] = {&CharacterList, &Earlier, &Waiting};
		for (const std::vector<uint8_t>* Message : Expected)
		{
			TestTrue(TEXT("the history, in order"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::ServerMessage
				&& Frame.Body == *Message);
		}
		TestEqual(TEXT("the replay ends"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::ReplayEnd));
		const std::vector<uint8_t> Live = RynthTestWords({0x0FFF, 3});
		Link.SendServerMessage(Queue, Live.data(), Live.size());
		TestEqual(TEXT("then live traffic"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::ServerMessage));
		TestTrue(TEXT("the live message"), Frame.Body == Live);
	}

	// A Rynth that takes no replay gets live traffic only (it asks for a relog).
	Rynth.Drop();
	while (Link.IsConnected() && FPlatformTime::Seconds() < DropDeadline + 3.0)
	{
		Link.Pump(Now, Dropped);
		FPlatformProcess::Sleep(0.005f);
	}
	Now += FAcNativeRynthLink::RetrySeconds + 1.0;
	if (TestTrue(TEXT("it reconnects again"), Rynth.Accept(Link, Now, Requests)))
	{
		TestEqual(TEXT("hello"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::Hello));
		Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
		const std::vector<uint8_t> Live = RynthTestWords({0x0FFF, 4});
		FAcRynthLinkRequests Acked;
		const double AckDeadline = FPlatformTime::Seconds() + 3.0;
		while (!Link.IsReady() && FPlatformTime::Seconds() < AckDeadline)
		{
			Link.Pump(Now, Acked);
			FPlatformProcess::Sleep(0.005f);
		}
		Link.SendServerMessage(Queue, Live.data(), Live.size());
		TestTrue(TEXT("only live traffic"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::ServerMessage
			&& Frame.Body == Live);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthLinkAbsentTest,
	"Mattekar.NativeCore.RynthLink.NoRynthRunning", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthLinkAbsentTest::RunTest(const FString& Parameters)
{
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const FString Folder = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("RynthLink"), FGuid::NewGuid().ToString());
	FAcNativeRynthLink Missing(Sockets, FAcRynthLinkHello{}, FPaths::Combine(Folder, TEXT("link.json")));
	FAcRynthLinkRequests Requests;
	Missing.Pump(1.0, Requests);
	TestFalse(TEXT("no discovery file: no connection"), Missing.IsConnected());

	// A file left by a Rynth that was killed names a port nobody listens on: the game must not wait on it.
	const FString Stale = FPaths::Combine(Folder, TEXT("stale.json"));
	FFileHelper::SaveStringToFile(TEXT("{\"port\":1,\"token\":\"t\"}"), *Stale);
	FAcNativeRynthLink Orphan(Sockets, FAcRynthLinkHello{}, Stale);
	const double Start = FPlatformTime::Seconds();
	Orphan.Pump(1.0, Requests);
	TestTrue(TEXT("connecting does not block"), FPlatformTime::Seconds() - Start < 0.1);
	Orphan.Pump(1.0 + FAcNativeRynthLink::ConnectTimeoutSeconds + 0.1, Requests);
	TestFalse(TEXT("and gives up after its timeout"), Orphan.IsConnected());
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthLinkHandshakeTest,
	"Mattekar.NativeCore.RynthLink.Handshake", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthLinkHandshakeTest::RunTest(const FString& Parameters)
{
	// Only an answer naming protocol 1 makes the link ready; anything else closes it before Rynth can act.
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const TCHAR* Answers[] = {
		TEXT("{\"commandPrefixes\":[\"/ra\"]}"),
		TEXT("{\"protocol\":\"1\",\"commandPrefixes\":[\"/ra\"]}"),
		TEXT("{\"protocol\":2,\"commandPrefixes\":[\"/ra\"]}"),
	};
	for (const TCHAR* Answer : Answers)
	{
		FFakeRynth Rynth(Sockets);
		FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
		FAcRynthLinkRequests Requests;
		RynthFrames::FFrame Frame;
		if (!TestTrue(TEXT("the fake Rynth accepts"), Rynth.IsListening() && Rynth.Accept(Link, 1.0, Requests))
			|| !TestEqual(TEXT("and hears hello"), Rynth.ReadType(Link, 1.0, Requests, Frame), static_cast<int32>(RynthFrames::Hello)))
		{
			return false;
		}
		Rynth.SendText(RynthFrames::HelloAck, Answer);
		Rynth.Send(RynthFrames::Select, RynthTestWords({0x80001234}));
		FAcRynthLinkRequests Answered;
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (Link.IsConnected() && FPlatformTime::Seconds() < Deadline)
		{
			Link.Pump(1.0, Answered);
			FPlatformProcess::Sleep(0.005f);
		}
		TestFalse(*FString::Printf(TEXT("%s closes the link"), Answer), Link.IsConnected());
		TestFalse(TEXT("never ready"), Link.IsReady() || Answered.bReadyChanged);
		TestTrue(TEXT("and nothing after it is applied"), Link.GetCommandPrefixes().empty() && !Answered.Select);
	}
	return true;
}

using FAcNativeRynthChatTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeRynthChatTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRynthChatTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
		Worker->PlayerId = 0x50001234;
		Worker->GameplayCommands.Open();
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static void SetPrefixes(FAcNativeSessionWorker& Worker, std::vector<std::string> Prefixes)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.RynthCommandPrefixes = MoveTemp(Prefixes);
	}

	static TArray<FString> QueuedForRynth(const FAcNativeSessionWorker& Worker)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		return Worker.QueuedRynthCommands;
	}

	static int32 GameplayCommandCount(const FAcNativeSessionWorker& Worker) { return Worker.GameplayCommands.Num(); }

	static void AttachDecalHost(FAcNativeSessionWorker& Worker)
	{
		Worker.Decal = MakeUnique<FAcNativeDecalChannel>();
		Worker.DecalEndpoint = TEXT("1.fixture");
		Worker.SetDecalHostActive(true);
	}

	static int32 QueuedOffers(const FAcNativeSessionWorker& Worker) { return Worker.QueuedChatOffers.Num(); }

	static void AnswerOffer(FAcNativeSessionWorker& Worker, uint32 Sequence, bool bEaten, double Now)
	{
		Worker.SendChatOffers(Now);
		Worker.AnswerChatOffer(Sequence, bEaten, Now);
		Worker.ReleaseChatOffers(Now);
	}

	static void ReleaseOffers(FAcNativeSessionWorker& Worker, double Now) { Worker.ReleaseChatOffers(Now); }

	static void RequestCharacterLogoff(FAcNativeSessionWorker& Worker) { Worker.bCharacterLogoffRequested.store(true); }

	static AcCore::RynthLink::EActionStatus Run(FAcNativeSessionWorker& Worker, const AcCore::RynthLink::FAction& Action)
	{
		return Worker.RunRynthAction(Action, FPlatformTime::Seconds());
	}

	// Whether Send keeps an outgoing game action from OWN_ACTION, sent by the player or inside Rynth's own action.
	static bool TakeEcho(FAcNativeSessionWorker& Worker, const std::vector<uint8_t>& Message, bool bInRynthAction)
	{
		Worker.RynthSend = {};
		Worker.RynthSend.bActive = bInRynthAction;
		const bool bTaken = Worker.TakeRynthEcho(Message);
		Worker.RynthSend = {};
		return bTaken;
	}

	static void WaitForCombat(FAcNativeSessionWorker& Worker, uint32 Id, uint32 ActionType, double Deadline,
		uint32 Object = 0, uint32 Second = 0, float Power = 0.0f)
	{
		Worker.RynthCombatResults.Add({Id, ActionType, Deadline, Object, Second, Power});
	}

	static FAcNativeRynthLink& AttachRynth(FAcNativeSessionWorker& Worker, ISocketSubsystem& Sockets, const FString& DiscoveryPath)
	{
		Worker.RynthLink = MakeUnique<FAcNativeRynthLink>(Sockets, FAcRynthLinkHello{}, DiscoveryPath);
		return *Worker.RynthLink;
	}

	static int32 CombatWaits(const FAcNativeSessionWorker& Worker) { return Worker.RynthCombatResults.Num(); }

	static void ExpireCombat(FAcNativeSessionWorker& Worker, double Now) { Worker.ExpireRynthCombatResults(Now); }

	static void Select(FAcNativeSessionWorker& Worker, uint32 ObjectId)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.SelectedObjectId = ObjectId;
	}

	static TArray<FAcNativeChatCommand> DrainChat(FAcNativeSessionWorker& Worker)
	{
		TArray<FAcNativeChatCommand> Lines;
		FAcNativeGameplayCommand Command;
		while (Worker.GameplayCommands.Dequeue(Command))
		{
			if (FAcNativeChatCommand* Chat = std::get_if<FAcNativeChatCommand>(&Command))
			{
				Lines.Add(MoveTemp(*Chat));
			}
		}
		return Lines;
	}

	static TArray<FString> DrainServerLines(FAcNativeSessionWorker& Worker)
	{
		TArray<FString> Lines;
		FAcNativeGameplayCommand Command;
		while (Worker.GameplayCommands.Dequeue(Command))
		{
			if (const FAcNativeChatCommand* Chat = std::get_if<FAcNativeChatCommand>(&Command))
			{
				Lines.Add(Chat->Text);
			}
		}
		return Lines;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthChatRoutingTest,
	"Mattekar.NativeCore.RynthLink.ChatRouting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthChatRoutingTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRynthChatTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();

	// No Rynth ready: an /ra line is ordinary chat.
	Worker->RequestChatCommand(TEXT("/ra start"));
	TestEqual(TEXT("no Rynth: nothing for Rynth"), Access::QueuedForRynth(*Worker).Num(), 0);
	const int32 Before = Access::GameplayCommandCount(*Worker);

	Access::SetPrefixes(*Worker, {"/ra"});
	TestEqual(TEXT("Rynth's line is taken"), Worker->RequestChatCommand(TEXT("  /RA start  ")), EAcNativeGameplayResult::Queued);
	const TArray<FString> Queued = Access::QueuedForRynth(*Worker);
	if (TestEqual(TEXT("for Rynth"), Queued.Num(), 1))
	{
		TestEqual(TEXT("trimmed"), Queued[0], FString(TEXT("/RA start")));
	}
	TestEqual(TEXT("and never queued for the server"), Access::GameplayCommandCount(*Worker), Before);
	Worker->RequestChatCommand(TEXT("/rain"));
	TestEqual(TEXT("another word is not Rynth's"), Access::QueuedForRynth(*Worker).Num(), 1);

	// With Decal plugins running they see the line first; Rynth gets only a line they did not eat.
	Access::AttachDecalHost(*Worker);
	Access::DrainServerLines(*Worker);
	Worker->RequestChatCommand(TEXT("/ra one"));
	TestEqual(TEXT("offered to the plugins first"), Access::QueuedOffers(*Worker), 1);
	TestEqual(TEXT("not yet Rynth's"), Access::QueuedForRynth(*Worker).Num(), 1);
	Access::AnswerOffer(*Worker, 1, true, 1.0);
	TestEqual(TEXT("an eaten line never reaches Rynth"), Access::QueuedForRynth(*Worker).Num(), 1);
	Worker->RequestChatCommand(TEXT("/ra two"));
	Access::AnswerOffer(*Worker, 2, false, 2.0);
	const TArray<FString> AfterDecal = Access::QueuedForRynth(*Worker);
	if (TestEqual(TEXT("an uneaten line goes to Rynth"), AfterDecal.Num(), 2))
	{
		TestEqual(TEXT("the uneaten line"), AfterDecal[1], FString(TEXT("/ra two")));
	}
	TestEqual(TEXT("and not to the server"), Access::GameplayCommandCount(*Worker), 0);

	// Typed order holds across the two destinations: Rynth's line waits for the server line before it.
	Worker->RequestChatCommand(TEXT("/say first"));
	Worker->RequestChatCommand(TEXT("/ra three"));
	Access::AnswerOffer(*Worker, 3, false, 3.0);
	Access::AnswerOffer(*Worker, 4, false, 3.0);
	TestEqual(TEXT("the later Rynth line waits"), Access::QueuedForRynth(*Worker).Num(), 2);
	const TArray<FString> ServerLines = Access::DrainServerLines(*Worker);
	if (TestEqual(TEXT("the earlier line goes to the server"), ServerLines.Num(), 1))
	{
		TestEqual(TEXT("the earlier line"), ServerLines[0], FString(TEXT("first")));
	}
	Access::ReleaseOffers(*Worker, 3.1);
	TestEqual(TEXT("then the Rynth line follows"), Access::QueuedForRynth(*Worker).Num(), 3);

	// Logging off, the server queue is not pumped again: Rynth's line is not held behind it.
	Worker->RequestChatCommand(TEXT("/say last"));
	Worker->RequestChatCommand(TEXT("/ra four"));
	Access::RequestCharacterLogoff(*Worker);
	Access::AnswerOffer(*Worker, 5, false, 4.0);
	Access::AnswerOffer(*Worker, 6, false, 4.0);
	TestEqual(TEXT("logging off, the Rynth line is not held"), Access::QueuedForRynth(*Worker).Num(), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthActionsTest,
	"Mattekar.NativeCore.RynthLink.Actions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthActionsTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRynthChatTestAccess;
	using AcCore::RynthLink::EActionStatus;
	namespace Types = AcCore::RynthLink::ActionType;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();

	// Chat goes to the gameplay queue as the session's own chat command; the game's strings are Latin-1.
	AcCore::RynthLink::FAction Talk;
	Talk.Type = Types::Talk;
	Talk.Text = "caf\xe9 @heal";
	TestEqual(TEXT("talk is accepted"), Access::Run(*Worker, Talk), EActionStatus::Accepted);
	AcCore::RynthLink::FAction Tell;
	Tell.Type = Types::Tell;
	Tell.Text = "hi";
	Tell.Name = "Bob";
	TestEqual(TEXT("a tell is accepted"), Access::Run(*Worker, Tell), EActionStatus::Accepted);
	AcCore::RynthLink::FAction Soul;
	Soul.Type = Types::SoulEmote;
	Soul.Text = "waves";
	TestEqual(TEXT("a soul emote is accepted"), Access::Run(*Worker, Soul), EActionStatus::Accepted);
	const TArray<FAcNativeChatCommand> Chat = Access::DrainChat(*Worker);
	if (TestEqual(TEXT("three chat commands"), Chat.Num(), 3))
	{
		TestEqual(TEXT("Latin-1 text"), Chat[0].Text, FString(TEXT("caf")) + FString::Chr(0xE9) + TEXT(" @heal"));
		TestTrue(TEXT("plain talk"), Chat[0].Recipient.IsEmpty() && Chat[0].Emote == EAcNativeEmote::None);
		TestTrue(TEXT("the tell's recipient"), Chat[1].Text == TEXT("hi") && Chat[1].Recipient == TEXT("Bob"));
		TestTrue(TEXT("a soul emote"), Chat[2].Text == TEXT("waves") && Chat[2].Emote == EAcNativeEmote::Soul);
	}

	// An item action is planned and sent at once and answered by whether it reached the server: a use of an object
	// the session does not know is refused there, and frees the item route again.
	AcCore::RynthLink::FAction Use;
	Use.Type = Types::Use;
	Use.Object = 0x80000010u;
	TestEqual(TEXT("a use the plan refuses is refused"), Access::Run(*Worker, Use), EActionStatus::Refused);
	AcCore::RynthLink::FAction Give;
	Give.Type = Types::Give;
	Give.Object = 0x50000002u;
	Give.Second = 0x80000011u;
	Give.Amount = 1;
	TestEqual(TEXT("the refusal left the route free"), Access::Run(*Worker, Give), EActionStatus::Refused);
	// One item action at a time, as the player's: behind the player's queued one, Rynth's is busy.
	TestEqual(TEXT("the player's item action queues"),
		Worker->RequestInventory({AcCore::EInventoryIntent::Move, 0x80000012u}, 1), EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("Rynth's behind it is busy"), Access::Run(*Worker, Use), EActionStatus::Busy);

	// Rynth counts its own uses and casts busy: one sent inside its action is not reported back as the player's. A use
	// of Rynth's that went nowhere owes nothing, so the player's next use is still reported.
	const std::vector<uint8_t> UseMessage = RynthTestWords({0xF7B1, 3, Types::Use, 0x80000010u});
	const std::vector<uint8_t> CastMessage = RynthTestWords({0xF7B1, 4, Types::CastUntargeted, 42});
	const std::vector<uint8_t> TalkMessage = RynthTestWords({0xF7B1, 5, Types::Talk, 0});
	TestFalse(TEXT("after Rynth's refused use, the player's use is an own action"), Access::TakeEcho(*Worker, UseMessage, false));
	TestFalse(TEXT("so is the player's cast"), Access::TakeEcho(*Worker, CastMessage, false));
	TestTrue(TEXT("Rynth's own use is not"), Access::TakeEcho(*Worker, UseMessage, true));
	TestTrue(TEXT("nor its own cast"), Access::TakeEcho(*Worker, CastMessage, true));
	TestFalse(TEXT("Rynth's other actions are reported as the player's are"), Access::TakeEcho(*Worker, TalkMessage, true));

	// A combat action the combat bar holds is answered when it goes: accepted if it went as Rynth asked, refused if
	// the player changed it, and refused once the bar drops it unsent.
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FFakeRynth Rynth(Sockets);
	FAcNativeRynthLink& Link = Access::AttachRynth(*Worker, Sockets, Rynth.DiscoveryPath);
	FAcRynthLinkRequests Requests;
	RynthFrames::FFrame Frame;
	if (!TestTrue(TEXT("a fake Rynth hears the session"), Rynth.IsListening() && Rynth.Accept(Link, 1.0, Requests)
		&& Rynth.ReadType(Link, 1.0, Requests, Frame) == RynthFrames::Hello))
	{
		return false;
	}
	const auto ReadResult = [&]() -> std::vector<uint8_t>
	{
		return Rynth.ReadType(Link, 1.0, Requests, Frame) == RynthFrames::ActionResult ? Frame.Body : std::vector<uint8_t>{};
	};
	const auto PowerBits = [](float Power)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Power, sizeof(Bits));
		return Bits;
	};
	Access::WaitForCombat(*Worker, 11, Types::ChangeCombatMode, 100.0, 0, 2);
	Access::WaitForCombat(*Worker, 12, Types::MeleeAttack, 100.0, 0x80000020u, 2, 0.5f);
	TestFalse(TEXT("the stance going out is still reported"),
		Access::TakeEcho(*Worker, RynthTestWords({0xF7B1, 6, Types::ChangeCombatMode, 2}), false));
	TestTrue(TEXT("the stance Rynth asked for is accepted"), ReadResult() == std::vector<uint8_t>({11, 0, 0, 0, 0, 0, 0, 0, 0}));
	Access::TakeEcho(*Worker, RynthTestWords({0xF7B1, 7, Types::MeleeAttack, 0x80000020u, 2, PowerBits(0.9f)}), false);
	TestTrue(TEXT("an attack whose power the player changed is refused"),
		ReadResult() == std::vector<uint8_t>({12, 0, 0, 0, 2, 0, 0, 0, 0}));
	Access::WaitForCombat(*Worker, 13, Types::MeleeAttack, 100.0, 0x80000020u, 2, 0.5f);
	Access::TakeEcho(*Worker, RynthTestWords({0xF7B1, 8, Types::MeleeAttack, 0x80000020u, 2, PowerBits(0.5f)}), false);
	TestTrue(TEXT("the attack Rynth asked for is accepted"), ReadResult() == std::vector<uint8_t>({13, 0, 0, 0, 0, 0, 0, 0, 0}));
	Access::WaitForCombat(*Worker, 14, Types::MeleeAttack, 100.0, 0x80000020u, 2, 0.5f);
	Access::ExpireCombat(*Worker, 50.0);
	TestTrue(TEXT("an attack the bar no longer holds is refused"), Access::CombatWaits(*Worker) == 0
		&& ReadResult() == std::vector<uint8_t>({14, 0, 0, 0, 2, 0, 0, 0, 0}));

	// Health: the session queries the selection itself; another object's query would take the server's target.
	Access::Select(*Worker, 0x80000020u);
	AcCore::RynthLink::FAction Health;
	Health.Type = Types::QueryHealth;
	Health.Object = 0x80000020u;
	TestEqual(TEXT("the selection's health"), Access::Run(*Worker, Health), EActionStatus::Accepted);
	Health.Object = 0x80000021u;
	TestEqual(TEXT("another object's health is refused"), Access::Run(*Worker, Health), EActionStatus::Refused);

	// No attack outside a matching stance, no salvage without its tool's panel, nothing for an unknown type.
	AcCore::RynthLink::FAction Attack;
	Attack.Type = Types::MeleeAttack;
	Attack.Object = 0x80000020u;
	Attack.Second = 2;
	Attack.Power = 0.5f;
	TestEqual(TEXT("no attack out of melee"), Access::Run(*Worker, Attack), EActionStatus::Refused);
	AcCore::RynthLink::FAction Salvage;
	Salvage.Type = Types::Salvage;
	Salvage.Object = 0x80000030u;
	Salvage.Items = {0x80000031u};
	TestEqual(TEXT("no salvage without the panel"), Access::Run(*Worker, Salvage), EActionStatus::Refused);
	AcCore::RynthLink::FAction Drop;
	Drop.Type = 0x1B;
	TestEqual(TEXT("an unknown type is refused"), Access::Run(*Worker, Drop), EActionStatus::Refused);

	// Logging off, nothing more is started.
	Access::RequestCharacterLogoff(*Worker);
	TestEqual(TEXT("refused while logging off"), Access::Run(*Worker, Talk), EActionStatus::Refused);
	return true;
}

/** Little-endian bytes for a panel frame body. */
class FRynthTestBytes final
{
public:
	FRynthTestBytes& U8(uint8 Value)
	{
		Bytes.push_back(Value);
		return *this;
	}

	FRynthTestBytes& U16(uint16 Value)
	{
		return U8(static_cast<uint8>(Value)).U8(static_cast<uint8>(Value >> 8));
	}

	FRynthTestBytes& U32(uint32 Value)
	{
		return U16(static_cast<uint16>(Value)).U16(static_cast<uint16>(Value >> 16));
	}

	FRynthTestBytes& U64(uint64 Value)
	{
		return U32(static_cast<uint32>(Value)).U32(static_cast<uint32>(Value >> 32));
	}

	FRynthTestBytes& F32(float Value)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		return U32(Bits);
	}

	std::vector<uint8_t> Bytes;
};

/** A UI_FRAME body with one draw list: a quad (four vertices, six indices) drawn by one command. */
static std::vector<uint8_t> RynthTestUiFrame(uint32 Sequence, uint8 Flags, uint32 VertexOffset = 0, uint32 ElementCount = 6)
{
	FRynthTestBytes Body;
	Body.U32(Sequence).U8(Flags).U32(1);
	Body.U32(4).U32(6).U32(1);
	const float Corners[4][2] = {{10.0f, 20.0f}, {110.0f, 20.0f}, {110.0f, 70.0f}, {10.0f, 70.0f}};
	for (const auto& Corner : Corners)
	{
		Body.F32(Corner[0]).F32(Corner[1]).F32(0.5f).F32(0.25f).U8(255).U8(128).U8(0).U8(200);
	}
	const uint16 Indices[] = {0, 1, 2, 0, 2, 3};
	for (const uint16 Index : Indices)
	{
		Body.U16(Index);
	}
	Body.F32(0.0f).F32(0.0f).F32(640.0f).F32(480.0f).U64(RynthFrames::Ui::FontAtlas).U32(VertexOffset).U32(0).U32(ElementCount);
	return Body.Bytes;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthPanelsTest,
	"Mattekar.NativeCore.RynthLink.Panels", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthPanelsTest::RunTest(const FString& Parameters)
{
	// The decoding itself is rynth_link_test's; here, what reaches the session and what goes back.
	FRynthTestBytes Atlas;
	Atlas.U64(RynthFrames::Ui::FontAtlas).U8(1).U16(2).U16(1);
	Atlas.Bytes.insert(Atlas.Bytes.end(), {1, 2, 3, 4, 5, 6, 7, 8});
	std::vector<uint8_t> Short = Atlas.Bytes;
	Short.pop_back();
	// Over the link: textures in order and the last good frame reach the session; the view and input go back to Rynth.
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FFakeRynth Rynth(Sockets);
	FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
	FAcRynthLinkRequests Requests;
	RynthFrames::FFrame Frame;
	if (!TestTrue(TEXT("the fake Rynth accepts"), Rynth.IsListening() && Rynth.Accept(Link, 1.0, Requests))
		|| !TestEqual(TEXT("and hears hello"), Rynth.ReadType(Link, 1.0, Requests, Frame), static_cast<int32>(RynthFrames::Hello)))
	{
		return false;
	}
	Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
	Rynth.Send(RynthFrames::UiTexture, Atlas.Bytes);
	Rynth.Send(RynthFrames::UiTexture, Short);
	FRynthTestBytes DeleteSeven;
	DeleteSeven.U64(7).U8(0);
	Rynth.Send(RynthFrames::UiTexture, DeleteSeven.Bytes);
	Rynth.Send(RynthFrames::UiFrame, RynthTestUiFrame(3, RynthFrames::Ui::KeyboardCaptured));
	Rynth.Send(RynthFrames::UiFrame, RynthTestUiFrame(4, 0, 0, 7));
	Rynth.Send(RynthFrames::Select, RynthTestWords({0x80001234}));
	FAcRynthLinkRequests Panels;
	const double Deadline = FPlatformTime::Seconds() + 3.0;
	while (!Panels.Select && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(1.0, Panels);
		FPlatformProcess::Sleep(0.005f);
	}
	TestTrue(TEXT("the link is ready"), Link.IsReady());
	TestTrue(TEXT("the good textures, in order"), Panels.UiTextures.Num() == 2 && Panels.UiTextures[0].bSet
		&& Panels.UiTextures[0].Id == RynthFrames::Ui::FontAtlas && !Panels.UiTextures[1].bSet && Panels.UiTextures[1].Id == 7);
	TestTrue(TEXT("the last good frame"), Panels.UiFrame.IsValid() && Panels.UiFrame->Sequence == 3
		&& Panels.UiFrame->Flags == RynthFrames::Ui::KeyboardCaptured);

	FAcNativeRynthUiView View;
	View.Width = 1280.0f;
	View.Height = 720.0f;
	View.Scale = 1.5f;
	View.bVisible = true;
	Link.SendUiView(View);
	FRynthTestBytes ExpectedView;
	ExpectedView.F32(1280.0f).F32(720.0f).F32(1.5f).U8(1);
	TestTrue(TEXT("the view goes to Rynth"), Rynth.ReadType(Link, 1.0, Panels, Frame) == RynthFrames::UiView
		&& Frame.Body == ExpectedView.Bytes);
	std::vector<uint8_t> Events;
	RynthFrames::AppendUiMousePosition(Events, 70.0f, 178.0f);
	RynthFrames::AppendUiMouseButton(Events, 0, true);
	RynthFrames::AppendUiMouseButton(Events, 0, false);
	RynthFrames::AppendUiWheel(Events, 0.0f, -1.0f);
	RynthFrames::AppendUiKey(Events, 0x0D, true);
	RynthFrames::AppendUiCharacter(Events, 0x1F600);
	RynthFrames::AppendUiFocusLost(Events);
	Link.SendUiInput(Events);
	FRynthTestBytes ExpectedInput;
	ExpectedInput.U8(RynthFrames::Ui::MousePosition).F32(70.0f).F32(178.0f);
	ExpectedInput.U8(RynthFrames::Ui::MouseButton).U8(0).U8(1).U8(RynthFrames::Ui::MouseButton).U8(0).U8(0);
	ExpectedInput.U8(RynthFrames::Ui::Wheel).F32(0.0f).F32(-1.0f);
	ExpectedInput.U8(RynthFrames::Ui::KeyEvent).U16(0x0D).U8(1);
	ExpectedInput.U8(RynthFrames::Ui::Character).U32(0x1F600);
	ExpectedInput.U8(RynthFrames::Ui::FocusLost);
	TestTrue(TEXT("the input goes to Rynth as one frame"), Rynth.ReadType(Link, 1.0, Panels, Frame) == RynthFrames::UiInput
		&& Frame.Body == ExpectedInput.Bytes);
	return true;
}

#endif
