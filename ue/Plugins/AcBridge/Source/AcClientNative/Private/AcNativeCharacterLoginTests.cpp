#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

#include <initializer_list>

using FAcNativeCharacterLoginTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeCharacterLoginTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCharacterLoginTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker(EAcNativeSessionPhase Phase)
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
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
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterLoginErrorTest,
	"Mattekar.NativeCore.Session.CharacterLoginErrorText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterLoginErrorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcNativeCharacterLoginTestAccess;
	for (const EAcNativeSessionPhase Phase : {EAcNativeSessionPhase::Connecting,
		EAcNativeSessionPhase::CharacterList, EAcNativeSessionPhase::Entering})
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(Phase);
		Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType});
		FAcNativeSessionUpdate Update;
		Worker->Poll(Update);
		TestTrue(TEXT("a truncated refusal does not end login"),
			Update.Phase == Phase && Update.Error == EAcNativeSessionError::None && Update.ErrorText.IsEmpty());
		Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType, 1});
		TestTrue(TEXT("the refusal reason is published before teardown"), Worker->Poll(Update) &&
			Update.Phase == EAcNativeSessionPhase::Closing && Update.Error == EAcNativeSessionError::Character &&
			Update.ErrorText.Contains(TEXT("account is already logged in")));
		const FString OriginalText = Update.ErrorText;
		Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType, 15});
		Access::Finish(*Worker);
		TestTrue(TEXT("the reason survives later errors and final teardown"), Worker->Poll(Update) &&
			Update.Phase == EAcNativeSessionPhase::Failed && Update.ErrorText == OriginalText);
	}
	FAcNativeSessionUpdate Update;
	for (const uint32 Code : {15u, 1234u})
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(EAcNativeSessionPhase::CharacterList);
		Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType, Code});
		Update = {};
		TestTrue(TEXT("known and unknown errors retain their numeric fallback without installed DATs"),
			Worker->Poll(Update) && Update.Error == EAcNativeSessionError::Character &&
			Update.ErrorText.Contains(FString::FromInt(Code)));
	}
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(EAcNativeSessionPhase::InWorld);
	Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType, 1});
	Update = {};
	Worker->Poll(Update);
	TestTrue(TEXT("unrelated login errors are still ignored in world"),
		Update.Phase == EAcNativeSessionPhase::InWorld && Update.Error == EAcNativeSessionError::None &&
		Update.ErrorText.IsEmpty());
	return true;
}

#endif
