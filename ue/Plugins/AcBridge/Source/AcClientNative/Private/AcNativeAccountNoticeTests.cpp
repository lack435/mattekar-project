#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

#include <initializer_list>

using FAcNativeAccountNoticeTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeAccountNoticeTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeAccountNoticeTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker(EAcNativeSessionPhase Phase)
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = 0x50001234;
		Worker->Publish(Phase);
		return Worker;
	}

	static void Inbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	static void Finish(FAcNativeSessionWorker& Worker)
	{
		Worker.Finish(Worker.Error);
	}

	static FString LastLine(const FAcNativeSessionWorker& Worker)
	{
		return Worker.UiEvents.IsEmpty() ? FString() : std::get<FAcNativeGameplayText>(Worker.UiEvents.Last().Payload).Text;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAccountNoticeTest,
	"Mattekar.NativeCore.Gameplay.AccountNotices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAccountNoticeTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeAccountNoticeTestAccess;
	for (const EAcNativeSessionPhase Phase : {EAcNativeSessionPhase::Connecting,
		EAcNativeSessionPhase::CharacterList, EAcNativeSessionPhase::InWorld})
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(Phase);
		Access::Inbound(*Worker, {0xF7DC, 0x21250002});
		FAcNativeSessionUpdate Update;
		TestTrue(TEXT("boot reason is published before world teardown"), Worker->Poll(Update) &&
			Update.Phase == EAcNativeSessionPhase::Closing && Update.Error == EAcNativeSessionError::AccountBooted &&
			Update.ErrorText == TEXT("You have been booted from Asheron's Call%!.") );
		Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType, AcCore::CharacterErrorSessionEnded});
		Access::Inbound(*Worker, {0xF7C1, 0, 0});
		Access::Finish(*Worker);
		TestTrue(TEXT("later session-end and account notices preserve the original reason"), Worker->Poll(Update) &&
			Update.Phase == EAcNativeSessionPhase::Failed && Update.Error == EAcNativeSessionError::AccountBooted &&
			Update.ErrorText == TEXT("You have been booted from Asheron's Call%!.") );
	}
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(EAcNativeSessionPhase::CharacterList);
	FAcNativeSessionUpdate Update;
	for (const EAcNativeSessionPhase Phase : {EAcNativeSessionPhase::CharacterList, EAcNativeSessionPhase::InWorld})
	{
		Worker = Access::MakeWorker(Phase);
		Update = {};
		Worker->Poll(Update);
		Access::Inbound(*Worker, {0xF651, 60});
		TestFalse(TEXT("subscription notice does not change lobby state"), Worker->Poll(Update));
		TestTrue(TEXT("subscription leaves the session open with no player-visible line"),
			Update.Phase == Phase && Update.Error == EAcNativeSessionError::None &&
			Update.ErrorText.IsEmpty() && Access::LastLine(*Worker).IsEmpty());
	}
	for (const int32 Seconds : {0, -1, 120})
	{
		Worker = Access::MakeWorker(EAcNativeSessionPhase::InWorld);
		Update = {};
		Access::Inbound(*Worker, {0xF7C1, static_cast<uint32>(Seconds), 0});
		TestTrue(TEXT("ban closes with a retained status"), Worker->Poll(Update) &&
			Update.Error == EAcNativeSessionError::AccountBanned && !Update.ErrorText.IsEmpty());
		TestTrue(TEXT("positive ban duration is temporary"), Seconds > 0
			? Update.ErrorText.StartsWith(TEXT("You have been banned until "))
			: Update.ErrorText == TEXT("You have been banned from Asheron's Call."));
	}
	Worker = Access::MakeWorker(EAcNativeSessionPhase::InWorld);
	Update = {};
	Access::Inbound(*Worker, {0xF7DC, 0});
	TestTrue(TEXT("empty boot reason uses the retail fallback"), Worker->Poll(Update) &&
		Update.ErrorText == TEXT("You have been booted from Asheron's Call for Code of Conduct Violations."));
	return true;
}

#endif
