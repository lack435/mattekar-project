#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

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
	return true;
}

#endif
