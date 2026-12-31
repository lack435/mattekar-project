#include "AcNativeSessionWorker.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeDecalChannel.h"
#include "AcNativeRynthLink.h"
#include "AcNativeRynthTestHost.h"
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

#include <limits>

// RynthLink (re/wire/native-rynthlink.md): the native session's connection to a RynthHost, tested against a fake
// Rynth listening on loopback, with its own discovery file.

// How long to look for a connection that must not come. The link opens one inside Pump, over loopback, so it would be
// there within the first few.
static constexpr double RynthTestNoConnectionSeconds = 0.2;

static TSharedPtr<FJsonObject> RynthTestParseJson(const RynthFrames::FFrame& Frame)
{
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Frame.Body.data()), static_cast<int32>(Frame.Body.size()));
	TSharedPtr<FJsonObject> Object;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get())), Object);
	return Object;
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
	Hello.Plugins = {TEXT("RynthSort"), TEXT("RynthLua")};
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
		TArray<FString> AskedPlugins;
		HelloJson->TryGetStringArrayField(TEXT("plugins"), AskedPlugins);
		TestEqual(TEXT("the optional plugins it asks for, by name"), AskedPlugins, Hello.Plugins);
		TestEqual(TEXT("the distance units"), HelloJson->GetStringField(TEXT("units")), FString(TEXT("metric")));
	}
	TestEqual(TEXT("the kept login follows"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::ServerMessage));
	TestTrue(TEXT("byte for byte"), Frame.Body == CharacterList);
	TestFalse(TEXT("not ready before Rynth answers"), Link.IsReady());

	// Rynth's answer, a line to show, a selection, two actions (one a type Rynth never sends) and a frame never offered.
	Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[\"/ra\",\"/rynth\"],\"features\":[],")
		TEXT("\"plugins\":[\"RynthAi\",\"RynthNav\",\"RynthSort\"],\"optionalPlugins\":[\"RynthLua\",\"RynthSort\",\"RynthVision\"]}"));
	std::vector<uint8_t> PrintBody = RynthTestWords({0x1A});
	PrintBody.insert(PrintBody.end(), {'R', 'y', 'n', 't', 'h', ' ', 'h', 'e', 'r', 'e'});
	Rynth.Send(RynthFrames::Print, PrintBody);
	Rynth.Send(RynthFrames::Select, RynthTestWords({0x80001234}));
	Rynth.Send(RynthFrames::SendAction, RynthTestWords({0x4A, 0x80001234, 42}));
	Rynth.Send(RynthFrames::SendActionTracked, RynthTestWords({7, 0x01E9}));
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
	TestEqual(TEXT("what runs for this client"), Link.GetPlugins(),
		TArray<FString>{TEXT("RynthAi"), TEXT("RynthNav"), TEXT("RynthSort")});
	TestEqual(TEXT("and what it could also ask for"), Link.GetOptionalPlugins().Num(), 3);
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
		const FAcRynthLinkAction& Ping = Answer.Actions[1];
		TestTrue(TEXT("a ping is not Rynth's: refused, with its id to answer"),
			!Ping.bValid && Ping.bTracked && Ping.Id == 7u && Ping.Action.Type == 0x01E9u);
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
	TestFalse(TEXT("no retry before its time"), Rynth.Accept(Link, Now + 1.0, Requests, RynthTestNoConnectionSeconds));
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
	const FString Folder = FPaths::Combine(AcTestScratch::Dir(), TEXT("RynthLink"), FGuid::NewGuid().ToString());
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthLinkConnectGateTest,
	"Mattekar.NativeCore.RynthLink.ConnectGate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthLinkConnectGateTest::RunTest(const FString& Parameters)
{
	// Load RynthCore off at login, ticked at character select: the link kept the login and connects only then.
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FFakeRynth Rynth(Sockets);
	if (!TestTrue(TEXT("the fake Rynth listens"), Rynth.IsListening()))
	{
		return false;
	}
	FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
	Link.SetConnectAllowed(false);
	constexpr uint16 Queue = 9;
	const std::vector<uint8_t> CharacterList = RynthTestWords({0xF658, 0, 1});
	Link.SendServerMessage(Queue, CharacterList.data(), CharacterList.size());
	FAcRynthLinkRequests Requests;
	const double Deadline = FPlatformTime::Seconds() + 0.2;
	while (FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(1.0, Requests);
		FPlatformProcess::Sleep(0.005f);
	}
	TestFalse(TEXT("off: no connection though a Rynth runs"), Link.IsConnected());

	Link.SetConnectAllowed(true);
	RynthFrames::FFrame Frame;
	if (!TestTrue(TEXT("on: the link connects"), Rynth.Accept(Link, 1.0, Requests))
		|| !TestEqual(TEXT("and says hello"), Rynth.ReadType(Link, 1.0, Requests, Frame), static_cast<int32>(RynthFrames::Hello)))
	{
		return false;
	}
	TestEqual(TEXT("the login kept while off follows"), Rynth.ReadType(Link, 1.0, Requests, Frame),
		static_cast<int32>(RynthFrames::ServerMessage));
	TestTrue(TEXT("byte for byte"), Frame.Body == CharacterList);

	Link.SetConnectAllowed(false);
	Link.Pump(2.0, Requests);
	TestFalse(TEXT("off again: the connection closes"), Link.IsConnected());
	Link.Pump(2.0 + FAcNativeRynthLink::RetrySeconds + 1.0, Requests);
	TestFalse(TEXT("and stays closed past the retry delay"), Link.IsConnected());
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
		const TSharedPtr<FJsonObject> HelloJson = RynthTestParseJson(Frame);
		TestTrue(TEXT("a hello asking for no plugins leaves \"plugins\" out (only the bot)"),
			HelloJson.IsValid() && !HelloJson->HasField(TEXT("plugins")));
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

	static double LastPlayerCommand(const FAcNativeSessionWorker& Worker)
	{
		return Worker.GameplayCommands.GetLastPlayerCommandSeconds();
	}

	static double LastAdminTarget(const FAcNativeSessionWorker& Worker)
	{
		return Worker.GameplayCommands.GetLastAdminTargetSeconds();
	}

	static void RunDecalLine(FAcNativeSessionWorker& Worker, const FString& Line) { Worker.RunDecalCommand(Line); }

	static void AddObject(FAcNativeSessionWorker& Worker, uint32 ObjectId)
	{
		const uint32 Words[] = {0xF745, ObjectId, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0};
		AcCore::FInboundMessage Message;
		Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words), sizeof(Words), Message, 5.0);
	}

	static void PumpRynth(FAcNativeSessionWorker& Worker, double Now)
	{
		Worker.PumpRynthLink(Now);
	}

	static void ApplyTimeSync(FAcNativeSessionWorker& Worker, double ClockOffset, double Now)
	{
		AcCore::FTransportStep Step;
		Step.bAccepted = true;
		Step.State = AcCore::ETransportState::Connected;
		Step.Deadline = Now + 60.0;
		Step.ServerClockOffset = ClockOffset;
		Worker.Apply(std::move(Step));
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

// #9325: hover appraisals stand back after the player's own commands. A plugin selects and chats all the time, so its
// activity must not count as the player's, or no hovered item is ever filled in.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePluginActivityTest,
	"Mattekar.NativeCore.RynthLink.PluginActivity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePluginActivityTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRynthChatTestAccess;
	constexpr uint32 Creature = 0x80000001;
	const TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::AddObject(*Worker, Creature);

	Worker->SetSelection(Creature, /*bFromPlugin=*/true);
	TestEqual(TEXT("a plugin's selection is not the player's activity"), Access::LastPlayerCommand(*Worker), 0.0);
	AcCore::RynthLink::FAction Say;
	Say.Type = AcCore::RynthLink::ActionType::Talk;
	Say.Text = "looting";
	Access::Run(*Worker, Say);
	Access::RunDecalLine(*Worker, TEXT("/say looting"));
	Access::RunDecalLine(*Worker, TEXT("@delete"));
	TestEqual(TEXT("the plugins' lines are queued"), Access::GameplayCommandCount(*Worker), 3);
	TestEqual(TEXT("but are not the player's activity"), Access::LastPlayerCommand(*Worker), 0.0);
	TestEqual(TEXT("nor hold the admin target"), Access::LastAdminTarget(*Worker), 0.0);

	Worker->SetSelection(0);
	const double Selected = Access::LastPlayerCommand(*Worker);
	TestTrue(TEXT("the player's selection is"), Selected > 0.0);
	FPlatformProcess::Sleep(0.01f);
	Worker->RequestChatCommand(TEXT("@delete"));
	TestTrue(TEXT("so is their command"), Access::LastPlayerCommand(*Worker) > Selected);
	TestTrue(TEXT("which holds the admin target"), Access::LastAdminTarget(*Worker) > 0.0);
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
	// #7793: Rynth salvages with the panel closed, but only with a salvage tool the player owns.
	AcCore::RynthLink::FAction Salvage;
	Salvage.Type = Types::Salvage;
	Salvage.Object = 0x80000030u;
	Salvage.Items = {0x80000031u};
	TestEqual(TEXT("salvage with an unknown tool is refused"), Access::Run(*Worker, Salvage), EActionStatus::Refused);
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

	// No attack outside a matching stance, nothing for an unknown type.
	AcCore::RynthLink::FAction Attack;
	Attack.Type = Types::MeleeAttack;
	Attack.Object = 0x80000020u;
	Attack.Second = 2;
	Attack.Power = 0.5f;
	TestEqual(TEXT("no attack out of melee"), Access::Run(*Worker, Attack), EActionStatus::Refused);
	AcCore::RynthLink::FAction Ping;
	Ping.Type = 0x01E9;
	TestEqual(TEXT("an unknown type is refused"), Access::Run(*Worker, Ping), EActionStatus::Refused);

	// Logging off, nothing more is started.
	Access::RequestCharacterLogoff(*Worker);
	TestEqual(TEXT("refused while logging off"), Access::Run(*Worker, Talk), EActionStatus::Refused);
	AcCore::RynthLink::FAction Recall;
	Recall.Type = Types::RecallMarketplace;
	TestEqual(TEXT("a recall too"), Access::Run(*Worker, Recall), EActionStatus::Refused);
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

	// #9331: asking for a frame hides and shows the view, which Rynth always answers.
	using Access = FAcNativeRynthChatTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FFakeRynth SessionRynth(Sockets);
	FAcNativeRynthLink& SessionLink = Access::AttachRynth(*Worker, Sockets, SessionRynth.DiscoveryPath);
	if (!TestTrue(TEXT("the session connects"), SessionRynth.IsListening() && SessionRynth.Accept(SessionLink, 1.0, Requests)))
	{
		return false;
	}
	SessionRynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
	Worker->SetRynthUiView(View);
	const double ReadyDeadline = FPlatformTime::Seconds() + 3.0;
	while (!Worker->IsRynthUiReady() && FPlatformTime::Seconds() < ReadyDeadline)
	{
		Access::PumpRynth(*Worker, 1.0);
		FPlatformProcess::Sleep(0.005f);
	}
	Worker->RequestRynthUiFrame();
	Access::PumpRynth(*Worker, 1.0);
	Access::PumpRynth(*Worker, 1.0);
	Access::Select(*Worker, 0x80000010u);
	Access::PumpRynth(*Worker, 1.0);
	std::vector<uint8_t> Shown;
	bool bSelectionSeen = false;
	while (!bSelectionSeen && SessionRynth.Read(SessionLink, 1.0, Requests, Frame))
	{
		if (Frame.Type == RynthFrames::UiView)
		{
			Shown.push_back(Frame.Body.back());
		}
		bSelectionSeen = Frame.Type == RynthFrames::Selection && Frame.Body == RynthTestWords({0x80000010u});
	}
	TestTrue(TEXT("the view is shown, then once hidden and shown again"), Shown == std::vector<uint8_t>{1, 0, 1});
	return true;
}

/** Accepts the link's next connection, answers its hello and hands it the view; false when a step fails. */
static bool RynthTestConnectAndShow(FFakeRynth& Rynth, FAcNativeRynthLink& Link, double Now, const FAcNativeRynthUiView& View,
	FAcRynthLinkRequests& Requests, float (&OutView)[3], double WaitSeconds = 3.0)
{
	RynthFrames::FFrame Frame;
	if (!Rynth.Accept(Link, Now, Requests, WaitSeconds) || Rynth.ReadType(Link, Now, Requests, Frame) != RynthFrames::Hello)
	{
		return false;
	}
	Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
	const double Deadline = FPlatformTime::Seconds() + 3.0;
	while (!Link.IsReady() && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(Now, Requests);
		FPlatformProcess::Sleep(0.005f);
	}
	Link.SendUiView(View);
	if (Rynth.ReadType(Link, Now, Requests, Frame) != RynthFrames::UiView || Frame.Body.size() != 13)
	{
		return false;
	}
	FMemory::Memcpy(OutView, Frame.Body.data(), sizeof(OutView));
	return true;
}

static bool RynthTestDropAndNotice(FFakeRynth& Rynth, FAcNativeRynthLink& Link, double Now, FAcRynthLinkRequests& Requests)
{
	Rynth.Drop();
	const double Deadline = FPlatformTime::Seconds() + 3.0;
	while (Link.IsConnected() && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(Now, Requests);
		FPlatformProcess::Sleep(0.005f);
	}
	return !Link.IsConnected();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthLargeFontsTest,
	"Mattekar.NativeCore.RynthLink.LargeFonts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthLargeFontsTest::RunTest(const FString& Parameters)
{
	// #9815: at 4K Rynth's fonts at the real scale make an atlas past the largest frame, and Rynth drops the client.
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FAcNativeRynthUiView View;
	View.Width = 3840.0f;
	View.Height = 2160.0f;
	View.Scale = 2.0f;
	View.bVisible = true;
	constexpr uint16 AtlasWidth = 4096;
	// As Rynth's own fonts measure: 4096 x 421 at scale 1, growing with its square.
	const auto AtlasBody = [AtlasWidth](float Scale)
	{
		const uint16 Height = static_cast<uint16>(FMath::CeilToInt(421.0f * Scale * Scale));
		FRynthTestBytes Body;
		Body.U64(RynthFrames::Ui::FontAtlas).U8(1).U16(AtlasWidth).U16(Height);
		Body.Bytes.resize(Body.Bytes.size() + static_cast<size_t>(AtlasWidth) * Height * 4);
		return Body.Bytes;
	};
	FFakeRynth Rynth(Sockets);
	FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
	FAcRynthLinkRequests Requests;
	double Now = 100.0;
	float Sent[3] = {};
	if (!TestTrue(TEXT("the first connection shows the panels"), Rynth.IsListening()
		&& RynthTestConnectAndShow(Rynth, Link, Now, View, Requests, Sent)))
	{
		return false;
	}
	std::vector<uint8_t> Atlas = AtlasBody(Sent[2]);
	if (!TestTrue(TEXT("the scale sent makes an atlas that fits a frame"), Atlas.size() < RynthFrames::MaxFrameLength))
	{
		return false;
	}
	const float Larger = View.Scale / Sent[2];
	TestTrue(TEXT("the area shrinks as the scale does, so the panels keep their share of it"),
		FMath::IsNearlyEqual(Sent[0] * Larger, 3840.0f, 0.01f) && FMath::IsNearlyEqual(Sent[1] * Larger, 2160.0f, 0.01f));

	// What Rynth draws comes back at the player's size, and the pointer and camera go out in Rynth's.
	Requests = {};
	TestTrue(TEXT("the atlas arrives"), Rynth.SendLarge(Link, Now, Requests, RynthFrames::UiTexture, Atlas));
	// The socket may still be full of the atlas, so this waits for room too.
	TestTrue(TEXT("a frame goes out"), Rynth.SendLarge(Link, Now, Requests, RynthFrames::UiFrame, RynthTestUiFrame(3, 0)));
	const double Deadline = FPlatformTime::Seconds() + 3.0;
	while (!Requests.UiFrame && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(Now, Requests);
		FPlatformProcess::Sleep(0.005f);
	}
	if (TestTrue(TEXT("a frame arrives"), Requests.UiTextures.Num() == 1 && Requests.UiFrame.IsValid()))
	{
		const RynthFrames::FUiDrawList& List = Requests.UiFrame->Lists[0];
		TestTrue(TEXT("magnified, with its clip"), FMath::IsNearlyEqual(List.Vertices[2].X, 110.0f * Larger, 0.01f)
			&& FMath::IsNearlyEqual(List.Vertices[2].Y, 70.0f * Larger, 0.01f)
			&& FMath::IsNearlyEqual(List.Commands[0].ClipX1, 640.0f * Larger, 0.01f));
	}
	std::vector<uint8_t> Events;
	RynthFrames::AppendUiMousePosition(Events, 110.0f * Larger, 70.0f * Larger);
	Link.SendUiInput(Events);
	RynthFrames::FFrame Frame;
	float Pointer[2] = {};
	if (TestTrue(TEXT("the pointer goes out"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::UiInput && Frame.Body.size() == 9))
	{
		FMemory::Memcpy(Pointer, Frame.Body.data() + 1, sizeof(Pointer));
		TestTrue(TEXT("on the same corner"), FMath::IsNearlyEqual(Pointer[0], 110.0f, 0.01f) && FMath::IsNearlyEqual(Pointer[1], 70.0f, 0.01f));
	}
	FAcNativeRynthCamera Camera;
	Camera.Width = View.Width;
	Camera.Height = View.Height;
	Link.SendCamera(Camera);
	float CameraSize[2] = {};
	if (TestTrue(TEXT("the camera goes out"), Rynth.ReadType(Link, Now, Requests, Frame) == RynthFrames::Camera && Frame.Body.size() == 76))
	{
		FMemory::Memcpy(CameraSize, Frame.Body.data() + 68, sizeof(CameraSize));
		TestTrue(TEXT("with the area's size"), CameraSize[0] == Sent[0] && CameraSize[1] == Sent[1]);
	}

	// The next connection takes the largest scale the measured atlas allows, with some room.
	TestTrue(TEXT("the drop is noticed"), RynthTestDropAndNotice(Rynth, Link, Now, Requests));
	Now += 60.0;
	if (TestTrue(TEXT("it connects again"), RynthTestConnectAndShow(Rynth, Link, Now, View, Requests, Sent)))
	{
		const double Share = static_cast<double>(AtlasBody(Sent[2]).size()) / RynthFrames::MaxFrameLength;
		TestTrue(FString::Printf(TEXT("the atlas fills most of a frame (%.2f at scale %.3f)"), Share, Sent[2]), Share > 0.85 && Share < 0.95);
	}

	// A screen that needs no more than fits is sent as it is.
	FFakeRynth SmallRynth(Sockets);
	FAcNativeRynthLink SmallLink(Sockets, FAcRynthLinkHello{}, SmallRynth.DiscoveryPath);
	View.Width = 1920.0f;
	View.Height = 1080.0f;
	View.Scale = 1.0f;
	TestTrue(TEXT("1080p goes out unchanged"), RynthTestConnectAndShow(SmallRynth, SmallLink, Now, View, Requests, Sent)
		&& Sent[0] == 1920.0f && Sent[1] == 1080.0f && Sent[2] == 1.0f);

	// The game's window changes size: Rynth keeps its placed windows in pixels, so its scale stays and its area follows.
	for (const float Scale : {1.5f, 0.75f})
	{
		View.Width = 1920.0f * Scale;
		View.Height = 1200.0f * Scale;
		View.Scale = Scale;
		SmallLink.SendUiView(View);
		if (TestTrue(TEXT("the new size goes out"), SmallRynth.ReadType(SmallLink, Now, Requests, Frame) == RynthFrames::UiView
			&& Frame.Body.size() >= sizeof(Sent)))
		{
			FMemory::Memcpy(Sent, Frame.Body.data(), sizeof(Sent));
			TestTrue(TEXT("at the connection's scale"), Sent[0] == 1920.0f && Sent[1] == 1200.0f && Sent[2] == 1.0f);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthKeepsDroppingTest,
	"Mattekar.NativeCore.RynthLink.KeepsDropping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthKeepsDroppingTest::RunTest(const FString& Parameters)
{
	// #9815: a Rynth that drops the client at its first visible frame, every time. Each connection starts its plugins
	// afresh, so the link must not go on.
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FFakeRynth Rynth(Sockets);
	FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
	Link.SetInWorld(true);
	FAcNativeRynthUiView View;
	View.Width = 3840.0f;
	View.Height = 2160.0f;
	View.Scale = 2.0f;
	View.bVisible = true;
	FAcRynthLinkRequests Requests;
	double Now = 100.0;
	int32 Connections = 0;
	float LastScale = View.Scale;
	bool bSmallerEachTime = true;
	const auto RunUntilStopped = [&]()
	{
		Connections = 0;
		float Sent[3] = {};
		// Three connections are expected, and then none.
		while (Connections < 6 && RynthTestConnectAndShow(Rynth, Link, Now, View, Requests, Sent,
			Connections < 3 ? 3.0 : RynthTestNoConnectionSeconds))
		{
			++Connections;
			bSmallerEachTime &= Sent[2] < LastScale;
			LastScale = Sent[2];
			Now += 3.0;
			RynthTestDropAndNotice(Rynth, Link, Now, Requests);
			Now += FAcNativeRynthLink::RetrySeconds + 1.0;
		}
	};
	RunUntilStopped();
	TestEqual(TEXT("it stops after three connections"), Connections, 3);
	TestTrue(TEXT("each with smaller fonts than the last"), bSmallerEachTime);
	TestEqual(TEXT("and says so once"), Requests.Prints.Num(), 1);

	// Staying in the world changes nothing; the next world entry tries again.
	Link.SetInWorld(true);
	Now += 600.0;
	Link.Pump(Now, Requests);
	TestFalse(TEXT("no more tries in this world"), Link.IsConnected());
	Link.SetInWorld(false);
	Link.SetInWorld(true);
	float Sent[3] = {};
	TestTrue(TEXT("the next world entry connects"), RynthTestConnectAndShow(Rynth, Link, Now, View, Requests, Sent));

	// Drops that come after a good while are a Rynth being restarted: the link always comes back.
	for (int32 Restart = 0; Restart < 4; ++Restart)
	{
		Now += 120.0;
		RynthTestDropAndNotice(Rynth, Link, Now, Requests);
		Now += FAcNativeRynthLink::RetrySeconds + 1.0;
		if (!TestTrue(TEXT("a restarted Rynth is found again"), RynthTestConnectAndShow(Rynth, Link, Now, View, Requests, Sent)))
		{
			break;
		}
	}
	TestEqual(TEXT("with nothing more said"), Requests.Prints.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthDraw3DTest,
	"Mattekar.NativeCore.RynthLink.Draw3D", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthDraw3DTest::RunTest(const FString& Parameters)
{
	// The decoding itself is rynth_link_test's; here, the newest set reaches the session and the camera goes back.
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
	FAcNativeRynthCamera Camera;
	Camera.Landblock = 0xA9B40000;
	Camera.ViewProjection[0] = 1.0f;
	Camera.ViewProjection[15] = 1.0f;
	Camera.Width = 1920.0f;
	Camera.Height = 1080.0f;
	Link.SendCamera(Camera); // not ready yet: nothing goes
	Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
	FRynthTestBytes Route;
	Route.U32(0xA9B40000).U32(1).U8(RynthFrames::Shapes::Line).U32(0xFF00FF00);
	for (const float Value : {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 0.25f})
	{
		Route.F32(Value);
	}
	FRynthTestBytes Cleared;
	Cleared.U32(0).U32(0);
	Rynth.Send(RynthFrames::Draw3D, Route.Bytes);
	Rynth.Send(RynthFrames::Draw3D, {1, 2, 3}); // malformed: dropped
	Rynth.Send(RynthFrames::Select, RynthTestWords({0x80001234}));
	FAcRynthLinkRequests Shapes;
	double Deadline = FPlatformTime::Seconds() + 3.0;
	while (!Shapes.Select && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(1.0, Shapes);
		FPlatformProcess::Sleep(0.005f);
	}
	TestTrue(TEXT("the route reaches the session"), Shapes.Shapes.IsValid() && Shapes.Shapes->Landblock == 0xA9B40000
		&& Shapes.Shapes->Shapes.size() == 1 && Shapes.Shapes->Shapes[0].Values[6] == 0.25f);
	Rynth.Send(RynthFrames::Draw3D, Cleared.Bytes);
	Rynth.Send(RynthFrames::Select, RynthTestWords({0x80001235}));
	FAcRynthLinkRequests Clear;
	Deadline = FPlatformTime::Seconds() + 3.0;
	while (!Clear.Select && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(1.0, Clear);
		FPlatformProcess::Sleep(0.005f);
	}
	TestTrue(TEXT("an empty set clears them"), Clear.Shapes.IsValid() && Clear.Shapes->Shapes.empty());

	Link.SendCamera(Camera);
	FRynthTestBytes Expected;
	Expected.U32(0xA9B40000);
	for (const float Value : Camera.ViewProjection)
	{
		Expected.F32(Value);
	}
	Expected.F32(1920.0f).F32(1080.0f);
	TestTrue(TEXT("the camera goes to Rynth once it is ready"), Rynth.ReadType(Link, 1.0, Clear, Frame) == RynthFrames::Camera
		&& Frame.Body == Expected.Bytes);
	return true;
}

static bool ReadServerTimeValue(const RynthFrames::FFrame& Frame, double& OutSeconds)
{
	if (Frame.Type != RynthFrames::ServerTime || Frame.Body.size() != sizeof(double))
	{
		return false;
	}
	FMemory::Memcpy(&OutSeconds, Frame.Body.data(), sizeof(double));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthServerTimeTest,
	"Mattekar.NativeCore.RynthLink.ServerTime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthServerTimeTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRynthChatTestAccess;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	// Link level: SERVER_TIME is dropped before HELLO_ACK and sent once ready.
	{
		FFakeRynth Rynth(Sockets);
		FAcNativeRynthLink Link(Sockets, FAcRynthLinkHello{}, Rynth.DiscoveryPath);
		FAcRynthLinkRequests Requests;
		RynthFrames::FFrame Frame;
		if (!TestTrue(TEXT("link test accepts"), Rynth.IsListening() && Rynth.Accept(Link, 1.0, Requests))
			|| !TestEqual(TEXT("hears hello"), Rynth.ReadType(Link, 1.0, Requests, Frame), static_cast<int32>(RynthFrames::Hello)))
		{
			return false;
		}
		Link.SendServerTime(1000.0);
		Link.SendSelection(0x80000001u);
		TestEqual(TEXT("SERVER_TIME does not go before HELLO_ACK"), Rynth.ReadType(Link, 1.0, Requests, Frame),
			static_cast<int32>(RynthFrames::Selection));
		Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
		const double AckDeadline = FPlatformTime::Seconds() + 3.0;
		while (!Link.IsReady() && FPlatformTime::Seconds() < AckDeadline)
		{
			Link.Pump(1.0, Requests);
			FPlatformProcess::Sleep(0.005f);
		}
		TestTrue(TEXT("link becomes ready"), Link.IsReady());
		Link.SendServerTime(310000123.5);
		double Seconds = 0.0;
		TestTrue(TEXT("SERVER_TIME goes once ready"), Rynth.Read(Link, 1.0, Requests, Frame)
			&& ReadServerTimeValue(Frame, Seconds) && FMath::IsNearlyEqual(Seconds, 310000123.5, 1e-6));
	}

	// Session level: waits for HELLO_ACK, sends immediately on ready, keeps 1 s cadence, and sends immediately on TimeSync re-sync.
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FFakeRynth Rynth(Sockets);
	FAcNativeRynthLink& Link = Access::AttachRynth(*Worker, Sockets, Rynth.DiscoveryPath);
	double Now = 100.0;
	Access::ApplyTimeSync(*Worker, 300000000.0, Now);
	FAcRynthLinkRequests Requests;
	RynthFrames::FFrame Frame;
	if (!TestTrue(TEXT("session test accepts"), Rynth.IsListening() && Rynth.Accept(Link, Now, Requests))
		|| !TestEqual(TEXT("hears hello"), Rynth.ReadType(Link, Now, Requests, Frame), static_cast<int32>(RynthFrames::Hello)))
	{
		return false;
	}
	Access::PumpRynth(*Worker, Now);
	TestEqual(TEXT("session sends no SERVER_TIME before HELLO_ACK"), Rynth.ReadType(Link, Now, Requests, Frame),
		static_cast<int32>(RynthFrames::Selection));

	Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[]}"));
	const double ReadyDeadline = FPlatformTime::Seconds() + 3.0;
	while (!Link.IsReady() && FPlatformTime::Seconds() < ReadyDeadline)
	{
		Access::PumpRynth(*Worker, Now);
		FPlatformProcess::Sleep(0.005f);
	}
	TestTrue(TEXT("session link is ready"), Link.IsReady());
	TestEqual(TEXT("UI_VIEW precedes SERVER_TIME when becoming ready"), Rynth.ReadType(Link, Now, Requests, Frame),
		static_cast<int32>(RynthFrames::UiView));
	double Seconds = 0.0;
	TestTrue(TEXT("sends SERVER_TIME immediately when ready"), Rynth.Read(Link, Now, Requests, Frame)
		&& ReadServerTimeValue(Frame, Seconds) && FMath::IsNearlyEqual(Seconds, 300000100.0, 1e-6));

	// Half a second later: still inside the 1 s cadence, so only a sentinel selection goes.
	Access::Select(*Worker, 0x80000010u);
	Access::PumpRynth(*Worker, Now + 0.5);
	TestEqual(TEXT("no extra SERVER_TIME before 1 s cadence"), Rynth.ReadType(Link, Now + 0.5, Requests, Frame),
		static_cast<int32>(RynthFrames::Selection));

	// One second later: periodic SERVER_TIME goes.
	Access::PumpRynth(*Worker, Now + 1.0);
	TestTrue(TEXT("sends periodic SERVER_TIME at 1 s cadence"), Rynth.Read(Link, Now + 1.0, Requests, Frame)
		&& ReadServerTimeValue(Frame, Seconds) && FMath::IsNearlyEqual(Seconds, 300000101.0, 1e-6));

	// 0.2 s later, a TimeSync re-sync advances the server clock: SERVER_TIME goes immediately.
	Access::ApplyTimeSync(*Worker, 300000005.0, Now + 1.2);
	Access::PumpRynth(*Worker, Now + 1.2);
	TestTrue(TEXT("sends SERVER_TIME immediately on TimeSync re-sync"), Rynth.Read(Link, Now + 1.2, Requests, Frame)
		&& ReadServerTimeValue(Frame, Seconds) && FMath::IsNearlyEqual(Seconds, 300000106.2, 1e-6));

	// Cadence restarts from the re-sync: quiet at +0.5 s, periodic send at +1.0 s.
	Access::Select(*Worker, 0x80000011u);
	Access::PumpRynth(*Worker, Now + 1.7);
	TestEqual(TEXT("cadence holds after re-sync"), Rynth.ReadType(Link, Now + 1.7, Requests, Frame),
		static_cast<int32>(RynthFrames::Selection));
	Access::PumpRynth(*Worker, Now + 2.2);
	TestTrue(TEXT("1 s cadence resumes after re-sync"), Rynth.Read(Link, Now + 2.2, Requests, Frame)
		&& ReadServerTimeValue(Frame, Seconds) && FMath::IsNearlyEqual(Seconds, 300000107.2, 1e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthCoordinateClickTest,
	"Mattekar.NativeCore.RynthLink.CoordinateClick", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthCoordinateClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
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
	// Before HELLO_ACK, coordinate clicks are dropped.
	Link.SendCoordinateClick(-61.4, 82.5);
	Rynth.SendText(RynthFrames::HelloAck, TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[\"coordinate_click\"]}"));
	double Deadline = FPlatformTime::Seconds() + 3.0;
	while (!Link.IsReady() && FPlatformTime::Seconds() < Deadline)
	{
		Link.Pump(1.0, Requests);
		FPlatformProcess::Sleep(0.005f);
	}
	if (!TestTrue(TEXT("link becomes ready"), Link.IsReady()))
	{
		return false;
	}
	TestTrue(TEXT("this Rynth takes coordinate clicks"), Link.TakesCoordinateClicks());
	// Non-finite values are ignored; a valid click delivers NS then EW as two IEEE 754 doubles.
	Link.SendCoordinateClick(std::numeric_limits<double>::quiet_NaN(), 82.5);
	Link.SendCoordinateClick(-61.4, 82.5);
	if (!TestEqual(TEXT("Rynth receives COORDINATE_CLICK"), Rynth.ReadType(Link, 1.0, Requests, Frame),
		static_cast<int32>(RynthFrames::CoordinateClick))
		|| !TestEqual(TEXT("body is 16 bytes"), static_cast<int32>(Frame.Body.size()), 16))
	{
		return false;
	}
	double NorthSouth = 0.0;
	double EastWest = 0.0;
	FMemory::Memcpy(&NorthSouth, Frame.Body.data(), sizeof(double));
	FMemory::Memcpy(&EastWest, Frame.Body.data() + sizeof(double), sizeof(double));
	TestEqual(TEXT("NS is -61.4"), NorthSouth, -61.4);
	TestEqual(TEXT("EW is 82.5"), EastWest, 82.5);
	return true;
}

// #10473: the session says whether a click was the plugins' to answer. Every ready Rynth hears it, but only one that
// named coordinate_click keeps it from the Map, and each connection answers for itself.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthCoordinateClickTakenTest,
	"Mattekar.NativeCore.RynthLink.CoordinateClickTaken", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthCoordinateClickTakenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcNativeRynthChatTestAccess;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FFakeRynth Rynth(Sockets);
	FAcNativeRynthLink& Link = Access::AttachRynth(*Worker, Sockets, Rynth.DiscoveryPath);
	FAcRynthLinkRequests Requests;
	const auto PumpUntil = [&](double Now, bool bReady)
	{
		const double Deadline = FPlatformTime::Seconds() + 3.0;
		while (Link.IsReady() != bReady && FPlatformTime::Seconds() < Deadline)
		{
			Access::PumpRynth(*Worker, Now);
			FPlatformProcess::Sleep(0.005f);
		}
		return Link.IsReady() == bReady;
	};
	TestFalse(TEXT("no Rynth: the click is the game's"), Worker->RequestChatCoordinateClick(-61.4, 82.5));
	struct FConnection { const TCHAR* Features; bool bTaken; };
	const FConnection Connections[] = {{TEXT("\"coordinate_click\""), true}, {TEXT(""), false}, {TEXT("\"coordinate_click\""), true}};
	double Now = 1.0;
	for (const FConnection& Connection : Connections)
	{
		if (!TestTrue(TEXT("Rynth connects"), Rynth.IsListening() && Rynth.Accept(Link, Now, Requests)))
		{
			return false;
		}
		Rynth.SendText(RynthFrames::HelloAck, FString::Printf(
			TEXT("{\"protocol\":1,\"commandPrefixes\":[],\"features\":[%s]}"), Connection.Features));
		if (!TestTrue(TEXT("and is ready"), PumpUntil(Now, true)))
		{
			return false;
		}
		TestEqual(FString::Printf(TEXT("features [%s]: the click is the plugins'"), Connection.Features),
			Worker->RequestChatCoordinateClick(-61.4, 82.5), Connection.bTaken);
		Rynth.Drop();
		if (!TestTrue(TEXT("gone again"), PumpUntil(Now, false)))
		{
			return false;
		}
		TestFalse(TEXT("dropped: the click is the game's"), Worker->RequestChatCoordinateClick(-61.4, 82.5));
		Now += 60.0;
	}
	return true;
}

#endif
