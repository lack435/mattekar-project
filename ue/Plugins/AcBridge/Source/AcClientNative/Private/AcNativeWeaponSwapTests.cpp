#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

using FAcNativeWeaponSwapTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeWeaponSwapTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeWeaponSwapTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = 0x50001234;
		Worker->bInventoryQueued = true;
		Worker->PendingInventoryRequestId = 42;
		Worker->PendingInventoryWield = AcCore::FInventoryIntent{AcCore::EInventoryIntent::Wield, 0x80000002};
		Worker->PendingInventory = {AcCore::EInventoryRefusal::None, AcCore::EInventoryActionType::PutInContainer,
			AcCore::FPutInContainer{0x80000001, Worker->PlayerId, 0}};
		Worker->PendingInventoryItem = 0x80000001;
		return Worker;
	}
	static void Acknowledge(FAcNativeSessionWorker& Worker, uint32 ItemId, std::optional<uint32> Error = {})
	{
		AcCore::FInboundMessage Message;
		AcCore::FInventoryEvent Event;
		Event.Envelope.ObjectId = Worker.PlayerId;
		Event.Type = Error ? AcCore::EInventoryEventType::InventoryFailure : AcCore::EInventoryEventType::PutInContainer;
		if (Error)
		{
			Event.Payload = AcCore::FInventoryError{ItemId, *Error};
		}
		else
		{
			AcCore::FPutInContainerEvent Placement;
			Placement.Placement = {ItemId, Worker.PlayerId, 0};
			Event.Payload = Placement;
		}
		Message.Payload = Event;
		Worker.ObserveInventory(Message);
	}
	static bool IsWaitingForStow(const FAcNativeSessionWorker& Worker) { return Worker.PendingInventoryItem != 0; }
	static bool IsReadyToResume(const FAcNativeSessionWorker& Worker)
	{
		return Worker.PendingInventoryWield && Worker.PendingInventory.Type == AcCore::EInventoryActionType::None &&
			Worker.bInventoryQueued && Worker.PendingInventoryRequestId == 42 && !Worker.InventoryResult.RequestId;
	}
	static bool IsCancelled(const FAcNativeSessionWorker& Worker)
	{
		return !Worker.PendingInventoryWield && !Worker.bInventoryQueued;
	}
	static bool HasZeroCodeFailureNotice(const FAcNativeSessionWorker& Worker)
	{
		const auto* Notice = Worker.UiEvents.IsEmpty() ? nullptr :
			std::get_if<FAcNativeGameplayText>(&Worker.UiEvents.Last().Payload);
		return Worker.InventoryResult.RequestId == 42 &&
			Worker.InventoryResult.State == AC_INVENTORY_OPERATION_FAILED && Worker.InventoryResult.ServerError == 0 &&
			Notice && Notice->ChatType == 0x1A && Notice->bScreen && Notice->Text == TEXT("The item can't be put in the container");
	}
	static void Timeout(FAcNativeSessionWorker& Worker)
	{
		Worker.FinishInventory(AC_INVENTORY_OPERATION_TIMED_OUT, AC_INVENTORY_ERROR_TIMEOUT, 0);
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeWeaponSwapTest,
	"Mattekar.NativeCore.Gameplay.WeaponSwap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeWeaponSwapTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeWeaponSwapTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::Acknowledge(*Worker, 0x80000009);
	TestTrue(TEXT("another item's placement cannot advance the swap"), Access::IsWaitingForStow(*Worker));
	Access::Acknowledge(*Worker, 0x80000001);
	TestTrue(TEXT("confirmed stow schedules replan without completing the original request"), Access::IsReadyToResume(*Worker));
	Access::Timeout(*Worker);
	TestTrue(TEXT("timeout cancels the continuation"), Access::IsCancelled(*Worker));
	Worker = Access::MakeWorker();
	Access::Acknowledge(*Worker, 0x80000001, 7);
	TestTrue(TEXT("server refusal cancels the continuation"), Access::IsCancelled(*Worker));
	Worker = Access::MakeWorker();
	Access::Acknowledge(*Worker, 0x80000001, 0u);
	TestTrue(TEXT("code zero still cancels the swap"), Access::IsCancelled(*Worker));
	TestTrue(TEXT("code zero publishes an action-specific screen notice"), Access::HasZeroCodeFailureNotice(*Worker));
	return true;
}

#endif
