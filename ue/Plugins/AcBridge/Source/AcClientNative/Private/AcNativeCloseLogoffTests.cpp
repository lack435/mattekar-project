#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcAccountNotices.h"
#include "AcCore/AcLoginMessages.h"
#include "Algo/Count.h"
#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCloseLogoffTest,
	"Mattekar.Native.Session.CloseLogoffConfirmation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCloseLogoffTest>
{
	static bool Run(FAcNativeCloseLogoffTest& Test, const FString& Parameters);
};

bool FAcNativeCloseLogoffTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeCloseLogoffTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeCloseLogoffTest>::Run(FAcNativeCloseLogoffTest& Test, const FString& Parameters)
{
	const auto MakeWorker = []()
	{
		FString Password;
		return MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
	};
	const uint8 Confirmation[] = {0x53, 0xF6, 0, 0};
	TUniquePtr<FAcNativeSessionWorker> Closing = MakeWorker();
	Closing->PlayerId = 0x50001234;
	Closing->Phase = EAcNativeSessionPhase::Closing;
	Closing->bAwaitingLogoff = true;
	Closing->HandleMessage(Confirmation, sizeof(Confirmation), 0, 1.0);
	Test.TestTrue(TEXT("Quit records the server's bodyless F653 confirmation"), Closing->bLogoffConfirmed);
	Test.TestFalse(TEXT("Quit stops waiting for confirmation"), Closing->bAwaitingLogoff);
	Test.TestEqual(TEXT("Confirmed Quit is not connection loss"), Closing->Error, EAcNativeSessionError::None);
	Test.TestEqual(TEXT("Confirmed Quit retains terminal closing phase"), Closing->Phase, EAcNativeSessionPhase::Closing);

	TUniquePtr<FAcNativeSessionWorker> Unconfirmed = MakeWorker();
	Unconfirmed->PlayerId = 0x50001234;
	Unconfirmed->Phase = EAcNativeSessionPhase::Closing;
	Unconfirmed->bAwaitingLogoff = true;
	Unconfirmed->Disconnect();
	Test.TestFalse(TEXT("Disconnect alone cannot confirm character logoff"), Unconfirmed->bLogoffConfirmed);
	Test.TestEqual(TEXT("Unconfirmed character disconnect remains an error"),
		Unconfirmed->Error, EAcNativeSessionError::ConnectionLost);

	TUniquePtr<FAcNativeSessionWorker> Returning = MakeWorker();
	Returning->PlayerId = 0x50001234;
	Returning->Phase = EAcNativeSessionPhase::InWorld;
	Returning->bAwaitingLogoff = true;
	Returning->bCharacterLogoffRequested.store(true);
	Returning->HandleMessage(Confirmation, sizeof(Confirmation), 0, 1.0);
	Test.TestTrue(TEXT("Return to roster also records confirmation"), Returning->bLogoffConfirmed);
	Test.TestEqual(TEXT("Return still waits in-world for the presenter"), Returning->Phase, EAcNativeSessionPhase::InWorld);
	const double PresentationDeadline = Returning->ApplicationDeadline;
	Returning->HandleMessage(Confirmation, sizeof(Confirmation), 0, 2.0);
	Test.TestEqual(TEXT("Duplicate confirmation does not renew the presentation deadline"),
		Returning->ApplicationDeadline, PresentationDeadline);

	// #9712: no logoff in mid-air, and an item move goes first; neither ever keeps the player in the world for good.
	const auto MakeInWorld = [&MakeWorker]()
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeWorker();
		Worker->PlayerId = 0x50001234;
		Worker->Phase = EAcNativeSessionPhase::InWorld;
		Worker->Update.Phase = EAcNativeSessionPhase::InWorld;
		return Worker;
	};
	const auto CountNotices = [](const FAcNativeSessionWorker& Worker, const TCHAR* Text)
	{
		return static_cast<int32>(Algo::CountIf(Worker.UiEvents, [Text](const FAcNativeUiEvent& Event)
		{
			const FAcNativeGameplayText* Notice = std::get_if<FAcNativeGameplayText>(&Event.Payload);
			return Notice && Notice->Text == Text;
		}));
	};
	TUniquePtr<FAcNativeSessionWorker> Falling = MakeInWorld();
	Falling->bPlayerInMidAir = true;
	Falling->RequestCharacterLogoff();
	Test.TestFalse(TEXT("No logoff starts in mid-air"), Falling->bCharacterLogoffRequested.load());
	Test.TestEqual(TEXT("and the player is told"), CountNotices(*Falling, TEXT("Cannot log off while in mid-air.")), 1);
	Falling->bPlayerInMidAir = false;
	Falling->RequestCharacterLogoff();
	Test.TestTrue(TEXT("It starts once landed"), Falling->bCharacterLogoffRequested.load());
	Test.TestEqual(TEXT("and says so"), CountNotices(*Falling, TEXT("Logging off...")), 1);

	const double Now = FPlatformTime::Seconds();
	const auto StartBehind = [&MakeInWorld](AcCore::EInventoryActionType Type)
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeInWorld();
		Worker->HoldInventoryLocked();
		Worker->PendingInventory.Type = Type;
		Worker->RequestCharacterLogoff();
		return Worker;
	};
	TUniquePtr<FAcNativeSessionWorker> Moving = StartBehind(AcCore::EInventoryActionType::PutInContainer);
	Moving->PumpLogoffAfterItemMove(Now + 1.0);
	Test.TestFalse(TEXT("The logoff waits for an item move"), Moving->bCharacterLogoffRequested.load());
	Moving->bInventoryQueued = false;
	Moving->PendingInventory = {};
	Moving->PumpLogoffAfterItemMove(Now + 1.1);
	Test.TestTrue(TEXT("and goes once it is answered"), Moving->bCharacterLogoffRequested.load());
	TUniquePtr<FAcNativeSessionWorker> Unanswered = StartBehind(AcCore::EInventoryActionType::Drop);
	Unanswered->PumpLogoffAfterItemMove(Now + 16.0);
	Test.TestTrue(TEXT("A move the server never answers does not hold it"), Unanswered->bCharacterLogoffRequested.load());
	TUniquePtr<FAcNativeSessionWorker> Using = StartBehind(AcCore::EInventoryActionType::Use);
	Using->PumpLogoffAfterItemMove(Now);
	Test.TestTrue(TEXT("An item use does not hold it"), Using->bCharacterLogoffRequested.load());
	TUniquePtr<FAcNativeSessionWorker> Quitting = StartBehind(AcCore::EInventoryActionType::Drop);
	Quitting->bPlayerInMidAir = true;
	Quitting->RequestQuitClose();
	Quitting->PumpRequests(Now);
	Test.TestEqual(TEXT("Closing the game waits for neither"), Quitting->Phase, EAcNativeSessionPhase::Closing);

	// #10233: a UI message waits behind SmartBox ones for the physics frame, and a logoff runs no more of those.
	const auto Deliver = [Now](FAcNativeSessionWorker& Worker, uint16 Queue, std::initializer_list<uint32> Words)
	{
		AcCore::FTransportStep Step;
		Step.State = AcCore::ETransportState::Connected;
		Step.Deadline = Now + 60.0;
		const uint8* Bytes = reinterpret_cast<const uint8*>(Words.begin());
		Step.Messages.push_back({Queue, {Bytes, Bytes + Words.size() * sizeof(uint32)}});
		Worker.Apply(MoveTemp(Step));
	};
	constexpr uint16 SmartBoxQueue = 10;
	constexpr uint16 UiQueue = FAcNativeSessionWorker::UiQueue;
	const auto StartLogoff = [&MakeInWorld, &Deliver, SmartBoxQueue, UiQueue]()
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeInWorld();
		Worker->bAwaitingLogoff = true;
		Worker->bCharacterLogoffRequested.store(true);
		Deliver(*Worker, SmartBoxQueue, {AcCore::PickupEventMessageType, 0x80001234, 0});
		Deliver(*Worker, UiQueue, {AcCore::CharacterLogoffMessageType});
		return Worker;
	};
	TUniquePtr<FAcNativeSessionWorker> Waiting = StartLogoff();
	Test.TestFalse(TEXT("The logoff answer waits behind an object's message"), Waiting->bLogoffConfirmed);
	Waiting->PumpMovement(Now);
	Test.TestTrue(TEXT("and is taken with the next physics frame"), Waiting->bLogoffConfirmed);
	Deliver(*Waiting, SmartBoxQueue, {AcCore::PickupEventMessageType, 0x80001234, 0});
	Deliver(*Waiting, UiQueue, {AcCore::CharacterListMessageType, 0, 0, 0, 11, 0, 1, 1});
	Test.TestTrue(TEXT("The character list that follows waits for nothing"), Waiting->PendingRoster.has_value());
	TUniquePtr<FAcNativeSessionWorker> ClosingBehind = StartLogoff();
	ClosingBehind->Stop();
	ClosingBehind->PumpRequests(Now);
	Test.TestTrue(TEXT("A close takes a logoff answer still waiting"), ClosingBehind->bLogoffConfirmed);
	Test.TestFalse(TEXT("so it does not wait for another"), ClosingBehind->bAwaitingLogoff);
	TUniquePtr<FAcNativeSessionWorker> Booted = MakeInWorld();
	Deliver(*Booted, SmartBoxQueue, {AcCore::PickupEventMessageType, 0x80001234, 0});
	Deliver(*Booted, UiQueue, {static_cast<uint32>(AcCore::EAccountNoticeType::AccountBooted), 0});
	Test.TestEqual(TEXT("A boot notice waits too"), Booted->Error, EAcNativeSessionError::None);
	AcCore::FTransportStep Ended;
	Ended.State = AcCore::ETransportState::Closed;
	Booted->Apply(MoveTemp(Ended));
	Test.TestEqual(TEXT("and is read when the connection ends first"), Booted->Error, EAcNativeSessionError::AccountBooted);

	// Classic GDL refuses a logoff during a swing, cast or recall with "You're too busy!" alone.
	const uint32 Busy[] = {static_cast<uint32>(AcCore::ECommunicationEventType::WeenieError), AcBusyErrorCode};
	const auto Refuse = [&Busy](FAcNativeSessionWorker& Worker, double At)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Busy), sizeof(Busy), 0, At);
	};
	// The logoff is really sent here, so these workers get a connection: the handshake is synthetic, the packets go to
	// a loopback socket nobody reads.
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native logoff peer"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Destination->SetIp(0x7F000001u);
	Destination->SetPort(0);
	if (!Test.TestTrue(TEXT("The loopback peer is bound"), Peer && Peer->Bind(*Destination)))
	{
		return false;
	}
	Destination->SetPort(Peer->GetPortNo());
	const auto Connect = [&Test, &Sockets, &Destination, Now](FAcNativeSessionWorker& Worker)
	{
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Endpoint{{127, 0, 0, 1}, static_cast<uint16>(Destination->GetPort())};
		Worker.Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native logoff client"), FNetworkProtocolTypes::IPv4);
		Worker.SendAddress = &Destination.Get();
		Worker.Connection.BeginLogin(Endpoint, {}, Now);
		Worker.Connection.Receive(Endpoint, Challenge, sizeof(Challenge), Now);
		Test.TestEqual(TEXT("The transport connects"), Worker.Connection.Receive(Endpoint, Confirm, sizeof(Confirm), Now).State,
			AcCore::ETransportState::Connected);
	};
	const auto StartRefused = [&MakeInWorld, &Refuse, &Connect, Now](const AcCore::FClientRuleProfile& Rules)
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeInWorld();
		Connect(*Worker);
		Worker->ClientRules.store(&Rules);
		Worker->RequestCharacterLogoff();
		Worker->BeginCharacterLogoff(Now);
		Refuse(*Worker, Now + 0.1);
		return Worker;
	};
	const TCHAR* Waits = TEXT("Logging off when your current action ends.");
	TUniquePtr<FAcNativeSessionWorker> Refused = StartRefused(AcCore::ClassicGdlClientRules);
	Test.TestFalse(TEXT("A refused logoff gives the controls back"), Refused->bCharacterLogoffRequested.load());
	Test.TestTrue(TEXT("and stops its own deadline"), Refused->ApplicationDeadline > Now + 1000.0);
	Test.TestEqual(TEXT("and says that it waits"), CountNotices(*Refused, Waits), 1);
	Test.TestEqual(TEXT("without the server's words"), CountNotices(*Refused, TEXT("You're too busy!")), 0);
	Refused->PumpLogoffRetry(Now + 0.5);
	Test.TestTrue(TEXT("It is not asked again at once"), Refused->bLogoffRetryRefused);
	Refused->PumpLogoffRetry(Now + 1.2);
	Test.TestFalse(TEXT("but after a second"), Refused->bLogoffRetryRefused);
	Refuse(*Refused, Now + 1.3);
	Test.TestEqual(TEXT("A further refusal says nothing new"), CountNotices(*Refused, Waits), 1);
	Refused->PumpLogoffRetry(Now + 2.4);
	Refused->PumpLogoffRetry(Now + 3.5);
	Test.TestTrue(TEXT("Not refused, the logoff is under way"), Refused->bCharacterLogoffRequested.load());
	Refused->BeginCharacterLogoff(Now + 3.5);
	Refused->HandleMessage(Confirmation, sizeof(Confirmation), 0, Now + 5.0);
	Test.TestTrue(TEXT("and ends on the server's confirmation"), Refused->bLogoffConfirmed);

	// A targeted use is refused in the same words, so a logoff is not sent while one is unanswered.
	TUniquePtr<FAcNativeSessionWorker> Picking = MakeInWorld();
	Picking->ClientRules.store(&AcCore::ClassicGdlClientRules);
	Picking->HoldInventoryLocked();
	Picking->PendingInventory.Type = AcCore::EInventoryActionType::UseWithTarget;
	Picking->RequestCharacterLogoff();
	Picking->PumpLogoffAfterItemMove(Now);
	Test.TestFalse(TEXT("A logoff waits for an item used on a target"), Picking->bCharacterLogoffRequested.load());
	Picking->ClientRules.store(&AcCore::RetailClientRules);
	Picking->PumpLogoffAfterItemMove(Now);
	Test.TestTrue(TEXT("but not on other servers"), Picking->bCharacterLogoffRequested.load());
	TUniquePtr<FAcNativeSessionWorker> PickingLater = StartRefused(AcCore::ClassicGdlClientRules);
	PickingLater->PendingInventory.Type = AcCore::EInventoryActionType::UseWithTarget;
	PickingLater->PumpLogoffRetry(Now + 1.2);
	Test.TestTrue(TEXT("A repeated one waits too"), PickingLater->bLogoffRetryRefused);
	PickingLater->PendingInventory = {};
	PickingLater->PumpLogoffRetry(Now + 1.3);
	Test.TestFalse(TEXT("and goes with the answer"), PickingLater->bLogoffRetryRefused);

	TUniquePtr<FAcNativeSessionWorker> Covered = MakeInWorld();
	Connect(*Covered);
	Covered->ClientRules.store(&AcCore::ClassicGdlClientRules);
	Covered->RequestCharacterLogoff();
	Covered->BeginCharacterLogoff(Now);
	Covered->bLogoffCovered = true;
	Refuse(*Covered, Now + 0.1);
	Test.TestFalse(TEXT("A refusal takes the cover back with the visual"), Covered->bLogoffCovered);

	TUniquePtr<FAcNativeSessionWorker> Early = StartRefused(AcCore::ClassicGdlClientRules);
	Early->PumpLogoffRetry(Now + 1.2);
	Early->HandleMessage(Confirmation, sizeof(Confirmation), 0, Now + 1.4);
	Test.TestEqual(TEXT("A confirmation before the next try returns to the list too"), Early->Phase,
		EAcNativeSessionPhase::InWorld);
	Test.TestTrue(TEXT("as a logoff"), Early->bCharacterLogoffRequested.load() && Early->bLogoffConfirmed);

	TUniquePtr<FAcNativeSessionWorker> Held = StartRefused(AcCore::ClassicGdlClientRules);
	double At = Now + 1.2;
	for (; Held->LogoffRetryAt && At < Now + 60.0; At += 1.2)
	{
		Held->PumpLogoffRetry(At);
		Refuse(*Held, At + 0.05);
	}
	Test.TestTrue(TEXT("A server that stays busy is asked for 25 seconds"), At > Now + 25.0 && At < Now + 28.0);
	Test.TestEqual(TEXT("then the player stays in the world"), Held->Phase, EAcNativeSessionPhase::InWorld);
	Test.TestTrue(TEXT("and can ask again"), Held->RequestCharacterLogoff() && Held->bCharacterLogoffRequested.load());

	TUniquePtr<FAcNativeSessionWorker> Leaving = MakeInWorld();
	Connect(*Leaving);
	Leaving->State = AcCore::ETransportState::Connected;
	Leaving->ClientRules.store(&AcCore::ClassicGdlClientRules);
	Leaving->BeginClose(EAcNativeSessionError::None);
	Test.TestTrue(TEXT("Closing the connection logs off first"), Leaving->bAwaitingLogoff);
	Refuse(*Leaving, Now + 0.1);
	Test.TestTrue(TEXT("and does not wait when that is refused"), Leaving->State != AcCore::ETransportState::Connected &&
		CountNotices(*Leaving, Waits) == 0);

	TUniquePtr<FAcNativeSessionWorker> Other = StartRefused(AcCore::RetailClientRules);
	Test.TestTrue(TEXT("Other servers' logoff keeps waiting for its confirmation"),
		Other->bAwaitingLogoff && Other->bCharacterLogoffRequested.load() && !Other->LogoffRetryAt);
	// #10667: it may have dropped the logoff in those words, so it is asked once more for each such answer.
	Other->PumpCharacterLogoff(Now + 0.5);
	Test.TestEqual(TEXT("It is not asked again at once"), Other->LogoffsSent, 1);
	Other->PumpCharacterLogoff(Now + 1.2);
	Other->PumpCharacterLogoff(Now + 3.0);
	Test.TestEqual(TEXT("but once after a second"), Other->LogoffsSent, 2);
	Test.AddExpectedMessage(TEXT("never confirmed; sent 2 time.*last error while waiting 0x1D"), ELogVerbosity::Warning);
	Other->PumpCharacterLogoff(Now + 26.0);
	Test.TestEqual(TEXT("until the logoff times out"), Other->Error, EAcNativeSessionError::LogoffTimeout);
	return true;
}

#endif
