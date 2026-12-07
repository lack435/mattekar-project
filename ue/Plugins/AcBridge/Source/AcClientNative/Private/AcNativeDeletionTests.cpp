#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcLoginMessages.h"
#include "Misc/AutomationTest.h"

using FAcNativeDeletionTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeDeletionTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeDeletionTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->AccountBytes = "fixture";
		Worker->Phase = EAcNativeSessionPhase::CharacterList;
		Worker->Update.Phase = Worker->Phase;
		Worker->Update.AllowedCharacters = 20;
		Worker->Update.Revision = 7;
		Worker->Update.Characters = {{1, TEXT("Deleted"), 0, true}, {2, TEXT("Al"), 0, false},
			{3, TEXT("Grey"), 600, false}, {4, TEXT("Bea"), 0, false}};
		return Worker;
	}
	static FAcNativeSessionUpdate Read(const FAcNativeSessionWorker& Worker) { return Worker.Update; }
	static std::vector<uint8_t> Take(FAcNativeSessionWorker& Worker) { return Worker.TakeCharacterDeletionRequest(); }
	static void ChangeRoster(FAcNativeSessionWorker& Worker) { ++Worker.Update.Revision; }
	static void ReceiveWorldInfo(FAcNativeSessionWorker& Worker)
	{
		// WorldInfo with a one-character packed world name: X.
		const uint32 Words[] = {AcCore::WorldInfoMessageType, 1, 0, 0x00580001};
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words), sizeof(Words), 0, 1.0);
	}
	static void Pump(FAcNativeSessionWorker& Worker, double Now) { Worker.PumpCharacterDeletion(Now); }
	static void MarkSent(FAcNativeSessionWorker& Worker)
	{
		Worker.bCharacterDeletionSent = true;
		Worker.CharacterDeletionDeadline = 100.0;
	}
	static void Accept(FAcNativeSessionWorker& Worker)
	{
		const uint32 Words[] = {0xF655};
		Worker.ObserveCharacterDeletion(reinterpret_cast<const uint8*>(Words), sizeof(Words));
	}
	static void MarkRestoreSent(FAcNativeSessionWorker& Worker)
	{
		Worker.QueuedCharacterRestoreRevision.Reset();
		Worker.bCharacterRestoreSent = true;
		Worker.CharacterRestoreDeadline = 100.0;
	}
	static void ReplyRestore(FAcNativeSessionWorker& Worker, uint32 Id, uint32 GreyedSeconds = 0)
	{
		const uint32 Words[] = {0xF643, 1, Id, 0x72470004, 0x00007965, GreyedSeconds};
		Worker.ObserveCharacterCreation(reinterpret_cast<const uint8*>(Words), sizeof(Words));
	}
	static void PumpRestore(FAcNativeSessionWorker& Worker, double Now) { Worker.PumpCharacterRestore(Now); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterDeletionLifecycleTest,
	"Mattekar.NativeCore.Session.CharacterDeletion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterDeletionLifecycleTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDeletionTestAccess;
	using EState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	uint32 Request = 0;
	Access::Accept(*Worker);
	TestEqual(TEXT("unsolicited acknowledgment cannot change the roster"), Access::Read(*Worker).Characters.Num(), 4);
	TestFalse(TEXT("wrong name refuses"), Worker->RequestDeleteCharacter(4, TEXT("bea"), 7, Request));
	TestFalse(TEXT("stale roster refuses"), Worker->RequestDeleteCharacter(4, TEXT("Bea"), 6, Request));
	TestFalse(TEXT("greyed row refuses"), Worker->RequestDeleteCharacter(3, TEXT("Grey"), 7, Request));
	TestFalse(TEXT("deleted row refuses"), Worker->RequestDeleteCharacter(1, TEXT("Deleted"), 7, Request));
	TestTrue(TEXT("eligible exact row admits"), Worker->RequestDeleteCharacter(4, TEXT("Bea"), 7, Request));
	const uint32 FirstRequest = Request;
	TestFalse(TEXT("entry cannot race deletion"), Worker->RequestEnter(2));
	AcCore::FCharacterCreation Choice;
	TestFalse(TEXT("creation cannot race deletion"), Worker->RequestCreateCharacter(Choice, Request));
	TestFalse(TEXT("deletion is single flight"), Worker->RequestDeleteCharacter(2, TEXT("Al"), 8, Request));
	Access::ChangeRoster(*Worker);
	Access::Pump(*Worker, 1.0);
	TestTrue(TEXT("changed roster before send rejects"), Access::Read(*Worker).Deletion.State == EState::Rejected);
	TestEqual(TEXT("pre-send rejection preserves every row"), Access::Read(*Worker).Characters.Num(), 4);
	TestTrue(TEXT("fresh confirmation can retry"), Worker->RequestDeleteCharacter(4, TEXT("Bea"),
		Access::Read(*Worker).Revision, Request));
	TestTrue(TEXT("retry has a fresh request identity"), Request != FirstRequest);
	FAcNativeSessionUpdate BeforeWorldInfo;
	TestTrue(TEXT("the queued deletion is published"), Worker->Poll(BeforeWorldInfo));
	const uint64 DeletionRevision = BeforeWorldInfo.Revision;
	Access::ReceiveWorldInfo(*Worker);
	TestTrue(TEXT("late WorldInfo publishes a new world name"), Worker->Poll(BeforeWorldInfo));
	TestEqual(TEXT("the published label comes from WorldInfo"), BeforeWorldInfo.WorldName, FString(TEXT("X")));
	TestEqual(TEXT("WorldInfo preserves the queued deletion revision"), BeforeWorldInfo.Revision, DeletionRevision);
	TestTrue(TEXT("wire slot counts grey active rows and skips deleted rows"),
		Access::Take(*Worker) == AcCore::EncodeCharacterDelete("fixture", 2));
	Access::MarkSent(*Worker);
	TestEqual(TEXT("sending does not delete optimistically"), Access::Read(*Worker).Characters.Num(), 4);
	Access::Accept(*Worker);
	FAcNativeSessionUpdate Update = Access::Read(*Worker);
	TestTrue(TEXT("acknowledgment completes the saved request"), Update.Deletion.State == EState::Succeeded);
	TestFalse(TEXT("only the saved identity is removed"), Update.Characters.ContainsByPredicate(
		[](const FAcNativeCharacter& Entry) { return Entry.Id == 4; }));
	TestEqual(TEXT("other identities are preserved"), Update.Characters.Num(), 3);
	Access::Accept(*Worker);
	TestEqual(TEXT("repeated acknowledgment is harmless"), Access::Read(*Worker).Characters.Num(), 3);
	TestTrue(TEXT("next deletion admits after success"), Worker->RequestDeleteCharacter(2, TEXT("Al"), Update.Revision, Request));
	TestFalse(TEXT("request exists"), Access::Take(*Worker).empty());
	Access::MarkSent(*Worker);
	Access::Pump(*Worker, 101.0);
	TestTrue(TEXT("timeout is indeterminate"), Access::Read(*Worker).Deletion.State == EState::Indeterminate);
	TestFalse(TEXT("unknown outcome blocks entry"), Worker->RequestEnter(2));
	TestFalse(TEXT("unknown outcome blocks creation"), Worker->RequestCreateCharacter(Choice, Request));
	TestFalse(TEXT("unknown outcome blocks resubmission"), Worker->RequestDeleteCharacter(2, TEXT("Al"),
		Access::Read(*Worker).Revision, Request));
	Access::Accept(*Worker);
	TestTrue(TEXT("late acknowledgment settles unknown outcome"), Access::Read(*Worker).Deletion.State == EState::Succeeded);
	Worker = Access::MakeWorker();
	TestTrue(TEXT("entry admits on an idle roster"), Worker->RequestEnter(2));
	TestFalse(TEXT("queued entry blocks deletion"), Worker->RequestDeleteCharacter(4, TEXT("Bea"), 7, Request));
	TestFalse(TEXT("queued entry blocks creation"), Worker->RequestCreateCharacter(Choice, Request));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterRestoreLifecycleTest,
	"Mattekar.NativeCore.Session.CharacterRestore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterRestoreLifecycleTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDeletionTestAccess;
	using EState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	uint32 Request = 0;
	const std::vector<uint8> Expected = {0xD9, 0xF7, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	TestTrue(TEXT("restore sends the IID and two empty packed names"), AcCore::EncodeCharacterRestore(3) == Expected);
	TestFalse(TEXT("stale roster refuses"), Worker->RequestRestoreCharacter(3, 6, Request));
	TestFalse(TEXT("active row refuses"), Worker->RequestRestoreCharacter(4, 7, Request));
	TestFalse(TEXT("deleted-set row refuses"), Worker->RequestRestoreCharacter(1, 7, Request));
	TestTrue(TEXT("greyed active row admits restore"), Worker->RequestRestoreCharacter(3, 7, Request));
	Access::ReplyRestore(*Worker, 3);
	TestTrue(TEXT("reply before send cannot restore"), Access::Read(*Worker).Restoration.State == EState::Pending);
	TestFalse(TEXT("entry is excluded while restoring"), Worker->RequestEnter(4));
	TestFalse(TEXT("delete is excluded while restoring"), Worker->RequestDeleteCharacter(4, TEXT("Bea"),
		Access::Read(*Worker).Revision, Request));
	Access::ChangeRoster(*Worker);
	Access::PumpRestore(*Worker, 1.0);
	TestTrue(TEXT("roster revision change prevents dispatch"), Access::Read(*Worker).Restoration.State == EState::Rejected);
	TestTrue(TEXT("fresh request after rejection"), Worker->RequestRestoreCharacter(3, Access::Read(*Worker).Revision, Request));
	Access::MarkRestoreSent(*Worker);
	Access::ReplyRestore(*Worker, 4);
	TestTrue(TEXT("wrong IID cannot settle restore"), Access::Read(*Worker).Restoration.State == EState::Pending);
	Access::PumpRestore(*Worker, 101.0);
	TestTrue(TEXT("timeout leaves outcome indeterminate"), Access::Read(*Worker).Restoration.State == EState::Indeterminate);
	TestFalse(TEXT("no retry with unknown outcome"), Worker->RequestRestoreCharacter(3, Access::Read(*Worker).Revision, Request));
	Access::ReplyRestore(*Worker, 3);
	const FAcNativeSessionUpdate Update = Access::Read(*Worker);
	TestTrue(TEXT("matching late response settles restore"), Update.Restoration.State == EState::Succeeded);
	TestEqual(TEXT("restored row is ungreyed"), Update.Characters[2].GreyedSeconds, 0u);
	TestEqual(TEXT("other rows are preserved"), Update.Characters.Num(), 4);
	TestTrue(TEXT("same character can enter"), Worker->RequestEnter(3));
	return true;
}

#endif
