#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Count.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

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
	return true;
}

#endif
