#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include <cstring>

using FAcNativeInscriptionTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeInscriptionTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeInscriptionTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Item = 0x80000001;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		for (const std::vector<uint32>& Words : {std::vector<uint32>{0xF746, Player},
			std::vector<uint32>{0xF745, Item, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2}})
		{
			AcCore::FInboundMessage Message;
			Worker->WorldState.Consume(reinterpret_cast<const uint8*>(Words.data()), Words.size() * sizeof(uint32), Message);
		}
		return Worker;
	}

	static void Appraise(FAcNativeSessionWorker& Worker, uint32 ObjectId, bool bSuccessful)
	{
		AcCore::FInboundMessage Message;
		AcCore::FAppraisalResponse Reply;
		Reply.ObjectId = ObjectId;
		Reply.Profile.WireSuccess = bSuccessful ? 1 : 0;
		Reply.Profile.Strings.Entries[7].Text = "Returned words";
		Reply.Profile.Strings.Entries[8].Text = "Original Scribe";
		Reply.Profile.Integers.Entries[174] = 1;
		Message.Payload = MoveTemp(Reply);
		Worker.ObserveAppraisal(Message);
	}

	static bool TakeCommand(FAcNativeSessionWorker& Worker, FAcNativeInscriptionCommand& Out)
	{
		FAcNativeGameplayCommand Command;
		if (!Worker.GameplayCommands.Dequeue(Command))
		{
			return false;
		}
		if (FAcNativeInscriptionCommand* Inscription = std::get_if<FAcNativeInscriptionCommand>(&Command))
		{
			Out = MoveTemp(*Inscription);
			return true;
		}
		return false;
	}

	static void Reject(FAcNativeSessionWorker& Worker, const FAcNativeInscriptionCommand& Command)
	{
		Worker.SendInscription(Command);
	}

	static uint32 SentActions(const FAcNativeSessionWorker& Worker) { return Worker.LastActionSequence.load(); }
	static void Close(FAcNativeSessionWorker& Worker) { Worker.Publish(EAcNativeSessionPhase::Closing); }
	/** The transport thread's own phase change, before it publishes (Publish sets Phase outside UpdateMutex). */
	static void StageTransportPhase(FAcNativeSessionWorker& Worker, EAcNativeSessionPhase Phase) { Worker.Phase = Phase; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeInscriptionPublishedPhaseTest,
	"Mattekar.NativeCore.Gameplay.InscriptionPublishedPhase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeInscriptionPublishedPhaseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// #6502: the game thread answers from the phase published under UpdateMutex, never from the transport
	// thread's unlocked Phase.
	using Access = FAcNativeInscriptionTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::Appraise(*Worker, Access::Item, true);
	Access::StageTransportPhase(*Worker, EAcNativeSessionPhase::ReturningToCharacterList);
	uint32 Revision = 0;
	TArray<FAcNativeAppraisalRef> Appraisals;
	TestTrue(TEXT("appraisals follow the published phase"), Worker->CopyAppraisals(Revision, Appraisals));
	FAcNativeInscriptionCommand Command;
	Command.PlayerId = Access::Player;
	Command.ItemId = Access::Item;
	Command.AppraisalGeneration = Appraisals.Num() ? Appraisals[0]->Inscription.Generation : 0;
	Command.Text = "Changed words";
	uint32 Sequence = 0;
	TestTrue(TEXT("an inscription follows the published phase"), Worker->RequestInscription(Command, Sequence));
	Access::Close(*Worker);
	Revision = 0;
	TestFalse(TEXT("appraisals end with the published close"), Worker->CopyAppraisals(Revision, Appraisals));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeInscriptionFlowTest, "Mattekar.NativeCore.Gameplay.Inscription",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeInscriptionFlowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcNativeInscriptionTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::Appraise(*Worker, Access::Item, true);
	uint32 Revision = 0;
	TArray<FAcNativeAppraisalRef> Appraisals;
	TestTrue(TEXT("Appraisal publication is separate from inventory changes"),
		Worker->CopyAppraisals(Revision, Appraisals));
	TestEqual(TEXT("One retained appraisal"), Appraisals.Num(), 1);
	TestEqual(TEXT("Returned words retained for item details"), FString(Appraisals[0]->Inscription.Text.c_str()), FString(TEXT("Returned words")));
	TestTrue(TEXT("Successful source retained"), Appraisals[0]->Inscription.bSuccessful);
	TestTrue(TEXT("Item payload survives the cache publication"), Appraisals[0]->Profile.Integers.Entries.contains(174));
	TestFalse(TEXT("Unchanged publication is not repeated"), Worker->CopyAppraisals(Revision, Appraisals));
	FAcNativeInscriptionCommand Command;
	Command.PlayerId = Access::Player;
	Command.ItemId = Access::Item;
	Command.AppraisalGeneration = Appraisals[0]->Inscription.Generation;
	Command.Text = "Changed words";
	uint32 Sequence = 0;
	TestTrue(TEXT("Request enters the native command queue"), Worker->RequestInscription(Command, Sequence));
	TestFalse(TEXT("Single-flight rejects a second request"), Worker->RequestInscription(Command, Sequence));
	FAcNativeInscriptionCommand Queued;
	TestTrue(TEXT("Pump sees the inscription command"), Access::TakeCommand(*Worker, Queued));
	TestEqual(TEXT("Request keeps appraisal generation"), Queued.AppraisalGeneration, Command.AppraisalGeneration);
	TestEqual(TEXT("Request keeps its item"), Queued.ItemId, Command.ItemId);
	Access::Reject(*Worker, Queued); // the item is not owned: never send
	FAcNativeInscriptionResult Result;
	TestTrue(TEXT("Refusal reaches the consumer"), Worker->CopyInscriptionResult(Result));
	TestEqual(TEXT("Refusal preserves the request sequence"), Result.Sequence, Queued.Sequence);
	TestEqual(TEXT("Ownership is checked at dispatch"), Result.Refusal, static_cast<uint32>(AC_INSCRIPTION_REFUSAL_NOT_OWNED));
	TestEqual(TEXT("Refused write emits no action"), Access::SentActions(*Worker), 0u);
	Access::Appraise(*Worker, Access::Item, false);
	TestTrue(TEXT("Failed re-appraisal publishes a new generation"), Worker->CopyAppraisals(Revision, Appraisals));
	TestFalse(TEXT("Failed re-appraisal replaces old authority"), Appraisals[0]->Inscription.bSuccessful);
	for (uint32 Index = 1; Index <= 256; ++Index)
	{
		Access::Appraise(*Worker, Access::Item + Index, false);
	}
	TestTrue(TEXT("Bounded cache publishes"), Worker->CopyAppraisals(Revision, Appraisals));
	TestEqual(TEXT("Retained set is bounded"), Appraisals.Num(), 256);
	Access::Close(*Worker);
	TestFalse(TEXT("Closed session cannot authorize a write"), Worker->RequestInscription(Command, Sequence));
	TestFalse(TEXT("Closed session clears answers"), Worker->CopyInscriptionResult(Result));
	return true;
}

#endif
