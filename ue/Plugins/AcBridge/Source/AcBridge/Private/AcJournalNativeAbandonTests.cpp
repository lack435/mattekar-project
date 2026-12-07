#include "AcJournalDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiModelTestAccess.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"

// #5403: Abandon on the native session is single-flight, as the bridge's mailbox is: one 0x0316 is sent, and every
// Abandon after it sends nothing until the server's tracker update removes the row, the session's epoch changes, or
// the wait times out.

static FAcJournalSnapshotState MakeNativeAbandonSnapshot(uint32 Epoch, uint64 Generation,
	std::initializer_list<uint32> ContractIds)
{
	FAcJournalSnapshotState Snapshot;
	Snapshot.bValid = true;
	Snapshot.bComplete = true;
	Snapshot.PlayerIid = 0x50000001u;
	Snapshot.ActionBridgeEpoch = Epoch;
	Snapshot.ActionPlayerEpoch = Epoch;
	Snapshot.Generation = Generation;
	for (const uint32 Id : ContractIds)
	{
		FAcJournalContractState& Row = Snapshot.Contracts.AddDefaulted_GetRef();
		Row.ContractId = Id;
		Row.Stage = 2u;
	}
	Snapshot.SourceCount = static_cast<uint32>(Snapshot.Contracts.Num());
	return Snapshot;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalNativeAbandonTest,
	"Mattekar.Journal.NativeAbandonSingleFlight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalNativeAbandonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcJournalDomain* Domain = FAcUiModelTestAccess::MakeJournalDomain();
	TArray<TPair<uint32, uint32>> Sent;
	const auto Send = [&Sent](uint32 ContractId, uint32 Epoch)
	{
		Sent.Add({ContractId, Epoch});
		return true;
	};
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Domain, MakeNativeAbandonSnapshot(7, 1, {2, 9}));

	// Two quick clicks: one request.
	TestTrue(TEXT("The first Abandon is sent"), FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 2, Send, 100.0));
	TestFalse(TEXT("The second, before the row goes, is not"),
		FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 2, Send, 100.2));
	TestFalse(TEXT("nor another contract's"), FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 9, Send, 100.3));
	TestTrue(TEXT("One request, for the contract, in the session's epoch"),
		Sent.Num() == 1 && Sent[0].Key == 2u && Sent[0].Value == 7u);

	// A snapshot that still has the row keeps waiting; the server's removal ends it.
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Domain, MakeNativeAbandonSnapshot(7, 2, {2, 9}));
	TestFalse(TEXT("The row still there: still waiting"),
		FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 9, Send, 101.0));
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Domain, MakeNativeAbandonSnapshot(7, 3, {9}));
	TestEqual(TEXT("The row gone: done"), Domain->GetModel()->GetContractOperationStatus(),
		EAcContractOperationStatus::Succeeded);
	TestTrue(TEXT("and Abandon is free again"), FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 9, Send, 102.0));
	TestEqual(TEXT("Two requests in all"), Sent.Num(), 2);

	// A new session epoch ends the wait.
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Domain, MakeNativeAbandonSnapshot(8, 1, {9}));
	TestTrue(TEXT("Another epoch: free again"), FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 9, Send, 103.0));
	TestTrue(TEXT("sent in the new epoch"), Sent.Num() == 3 && Sent[2].Value == 8u);

	// No removal within the wait: free again, the outcome unknown.
	FAcUiModelTestAccess::ExpireNativeAbandon(*Domain, 112.9);
	TestFalse(TEXT("Not before the wait ends"), FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 9, Send, 112.9));
	FAcUiModelTestAccess::ExpireNativeAbandon(*Domain, 113.0);
	TestEqual(TEXT("Timed out: unknown"), Domain->GetModel()->GetContractOperationStatus(),
		EAcContractOperationStatus::Indeterminate);
	TestTrue(TEXT("and free again"), FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 9, Send, 113.1));

	// A request the session refuses leaves nothing waiting.
	FAcUiModelTestAccess::ExpireNativeAbandon(*Domain, 200.0);
	const auto Refuse = [](uint32, uint32) { return false; };
	TestFalse(TEXT("A refused request"), FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 9, Refuse, 201.0));
	TestTrue(TEXT("holds nothing"), FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 9, Send, 201.1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalIncrementalBeforeTableTest,
	"Mattekar.Journal.IncrementalBeforeTable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalIncrementalBeforeTableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcJournalDomain* Domain = FAcUiModelTestAccess::MakeJournalDomain();
	UAcJournalModel* Model = Domain->GetModel();
	FAcJournalSnapshotState Snapshot = MakeNativeAbandonSnapshot(7, 1, {});
	Snapshot.bComplete = false;
	FAcUiModelTestAccess::ReceiveJournalSnapshot(*Domain, Snapshot, Snapshot.PlayerIid);
	TestTrue(TEXT("An empty incremental-only login is readable"), Model->IsValid());
	TestFalse(TEXT("It does not certify a full table"), Model->IsComplete());
	FString Reason;
	TestFalse(TEXT("An unknown row cannot be abandoned"), Domain->CanAbandonContract(197, Reason));

	Snapshot = MakeNativeAbandonSnapshot(7, 2, {197});
	Snapshot.bComplete = false;
	Snapshot.Contracts[0].Name = TEXT("Sea Temple Catacombs");
	FAcUiModelTestAccess::ReceiveJournalSnapshot(*Domain, Snapshot, Snapshot.PlayerIid);
	TestEqual(TEXT("The first learned contract appears without a full table"), Model->GetContractValues().Num(), 1);
	TestFalse(TEXT("The list remains partial"), Model->IsComplete());
	TestTrue(TEXT("The known row can be abandoned"), Domain->CanAbandonContract(197, Reason));
	uint32 SentId = 0u;
	uint32 SentEpoch = 0u;
	TestTrue(TEXT("Abandon sends the known row in its session"),
		FAcUiModelTestAccess::SubmitNativeAbandon(*Domain, 197, [&SentId, &SentEpoch](uint32 Id, uint32 Epoch)
		{
			SentId = Id;
			SentEpoch = Epoch;
			return true;
		}, 100.0));
	TestEqual(TEXT("The selected contract is sent"), SentId, 197u);
	TestEqual(TEXT("The current epoch is sent"), SentEpoch, 7u);
	Snapshot = MakeNativeAbandonSnapshot(7, 3, {});
	Snapshot.bComplete = false;
	FAcUiModelTestAccess::ReceiveJournalSnapshot(*Domain, Snapshot, Snapshot.PlayerIid);
	TestEqual(TEXT("A partial row removal settles Abandon"), Model->GetContractOperationStatus(),
		EAcContractOperationStatus::Succeeded);
	TestTrue(TEXT("The empty partial list stays readable"), Model->IsValid());
	TestFalse(TEXT("Removal does not certify the table"), Model->IsComplete());

	Snapshot = MakeNativeAbandonSnapshot(7, 4, {9});
	FAcUiModelTestAccess::ReceiveJournalSnapshot(*Domain, Snapshot, Snapshot.PlayerIid);
	TestTrue(TEXT("A full table certifies completeness"), Model->IsComplete());
	FAcUiModelTestAccess::ReceiveJournalSnapshot(*Domain, Snapshot, Snapshot.PlayerIid + 1u);
	TestFalse(TEXT("Another character's rows are unavailable"), Model->IsValid());
	Snapshot.bValid = false;
	FAcUiModelTestAccess::ReceiveJournalSnapshot(*Domain, Snapshot, Snapshot.PlayerIid);
	TestFalse(TEXT("An invalid snapshot is unavailable"), Model->IsValid());
	Snapshot.bValid = true;
	FAcUiModelTestAccess::ReceiveJournalSnapshot(*Domain, Snapshot, 0u);
	TestFalse(TEXT("No in-world player is unavailable"), Model->IsValid());
	return true;
}

#endif
