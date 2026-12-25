#include "AcNativeDecalSessionTestAccess.h"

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
	static bool RunTetheredSwap(FAutomationTestBase& Test);
	static bool RunSwapIntoFullPack(FAutomationTestBase& Test);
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

// #9547: using a tethered weapon with the off hand full stows that item, then wields in the off hand, not the main hand.
bool TAcNativeSessionWorkerTestAccess<FAcNativeWeaponSwapTestAccessTag>::RunTetheredSwap(FAutomationTestBase& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	constexpr uint32 Player = Fixture::Player;
	constexpr uint32 Sword = 0x80000021;
	constexpr uint32 Held = 0x80000022;
	constexpr uint32 Used = 0x80000023;
	constexpr uint32 MainHand = 0x00100000;
	constexpr uint32 OffHand = 0x00200000;
	constexpr uint32 WieldLeft = 0x40000000;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("the loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	const double Now = FPlatformTime::Seconds();
	uint32 Sequence = 100;
	const auto Inbound = [&](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, Now);
	};
	Inbound({AcCore::CreatePlayerMessageType, Player});
	Inbound({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 1, 6, 0x784F0002, 0x0031000A, 0x10, 8, 0xFFFF});
	for (const uint32 Id : {Sword, Held, Used})
	{
		Inbound({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x14000, 0x784F0002, 0x0031000A,
			1, Id == Sword ? 0u : WieldLeft, Player, MainHand});
		Inbound({0xF7B0, Player, ++Sequence, 0x22, Id, Player, 0, 0});
	}
	Inbound({0xF7B0, Player, ++Sequence, 0x23, Sword, MainHand});
	Inbound({0xF7B0, Player, ++Sequence, 0x23, Held, OffHand});

	Worker.bInventoryQueued = true;
	Worker.SendInventory(FAcNativeInventoryCommand{{AcCore::EInventoryIntent::Use, Used}, 42}, Now);
	const AcCore::FPutInContainer* Stow = std::get_if<AcCore::FPutInContainer>(&Worker.PendingInventory.Payload);
	Test.TestTrue(TEXT("the off-hand weapon is stowed first"), Stow && Stow->ItemId == Held && Worker.PendingInventoryItem == Held);
	Inbound({0xF7B0, Player, ++Sequence, 0x22, Held, Player, 0, 0});
	Worker.ResumeInventoryWield(Now);
	const AcCore::FWieldItem* Wield = std::get_if<AcCore::FWieldItem>(&Worker.PendingInventory.Payload);
	return Test.TestTrue(TEXT("the used weapon then goes to the off hand"),
		Wield && Wield->ItemId == Used && Wield->LocationMask == OffHand && Worker.PendingInventoryItem == Used);
}

// #9569: a two-handed weapon needs both hands empty; with room for only one of the two items the swap says why it stopped.
bool TAcNativeSessionWorkerTestAccess<FAcNativeWeaponSwapTestAccessTag>::RunSwapIntoFullPack(FAutomationTestBase& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	constexpr uint32 Player = Fixture::Player;
	constexpr uint32 Sword = 0x80000021;
	constexpr uint32 Dagger = 0x80000022;
	constexpr uint32 Greataxe = 0x80000023;
	constexpr uint32 MainHand = 0x00100000;
	constexpr uint32 OffHand = 0x00200000;
	constexpr uint32 BothHands = 0x02000000;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("the loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	const double Now = FPlatformTime::Seconds();
	uint32 Sequence = 100;
	const auto Inbound = [&](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, Now);
	};
	Inbound({AcCore::CreatePlayerMessageType, Player});
	// Two item slots: the carried greataxe takes one of them.
	Inbound({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 1, 6, 0x784F0002, 0x0031000A, 0x10, 8, 0xFF02});
	for (const uint32 Id : {Sword, Dagger, Greataxe})
	{
		Inbound({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x14000, 0x784F0002, 0x0031000A,
			1, 0, Player, Id == Greataxe ? BothHands : MainHand});
		Inbound({0xF7B0, Player, ++Sequence, 0x22, Id, Player, 0, 0});
		if (Id != Greataxe)
		{
			Inbound({0xF7B0, Player, ++Sequence, 0x23, Id, Id == Sword ? MainHand : OffHand});
		}
	}

	Worker.bInventoryQueued = true;
	Worker.SendInventory(FAcNativeInventoryCommand{{AcCore::EInventoryIntent::Use, Greataxe}, 42}, Now);
	const uint32 Stowed = Worker.PendingInventoryItem;
	Test.TestTrue(TEXT("one hand is emptied first"), Stowed == Sword || Stowed == Dagger);
	Inbound({0xF7B0, Player, ++Sequence, 0x22, Stowed, Player, 0, 0});
	Worker.ResumeInventoryWield(Now);
	const auto* Notice = Worker.UiEvents.IsEmpty() ? nullptr :
		std::get_if<FAcNativeGameplayText>(&Worker.UiEvents.Last().Payload);
	return Test.TestTrue(TEXT("the swap stops for want of room, and says so"), IsCancelled(Worker) && Notice &&
		Notice->Text == TEXT("There is no room for that item."));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeFullPackWeaponSwapTest,
	"Mattekar.NativeCore.Gameplay.FullPackWeaponSwap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeFullPackWeaponSwapTest::RunTest(const FString& Parameters)
{
	return FAcNativeWeaponSwapTestAccess::RunSwapIntoFullPack(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTetheredWeaponSwapTest,
	"Mattekar.NativeCore.Gameplay.TetheredWeaponSwap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTetheredWeaponSwapTest::RunTest(const FString& Parameters)
{
	return FAcNativeWeaponSwapTestAccess::RunTetheredSwap(*this);
}

#endif
