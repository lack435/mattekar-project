#include "AcNativeDecalSessionTestAccess.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

// #9346: the server refuses a vendor order with an InventoryServerSaveFailed that names the player, and no VendorInfo.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeVendorRefusalTest,
	"Mattekar.NativeCore.Gameplay.VendorOrderRefused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeVendorRefusalTest>
{
	static bool Run(FAcNativeVendorRefusalTest& Test);
};

bool FAcNativeVendorRefusalTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeVendorRefusalTest>::Run(*this);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeVendorRefusalTest>::Run(FAcNativeVendorRefusalTest& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	constexpr uint32 Player = Fixture::Player;
	constexpr uint32 OtherPlayer = 0x50004321;
	constexpr uint32 Merchant = 0x70001234;
	constexpr uint32 Arrows = 0x80000001;
	constexpr uint32 Pyreals = 0x80000003;
	constexpr uint32 Apple = 0x80000004;
	constexpr uint32 Lever = 0x70001235;
	constexpr uint32 InventoryFailure = 0x00A0;
	constexpr uint32 UseDone = 0x01C7;
	constexpr uint32 NoObject = 0x0004;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("The loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	const auto Inbound = [&](std::initializer_list<uint32> Words) { Fixture::SalvageInbound(Worker, Words); };
	Inbound({AcCore::CreatePlayerMessageType, Player});
	Inbound({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 1, 6, 0x784F0002, 0x0031000A, 0x10, 8, 0xFFFF});
	Inbound({0xF745, Merchant, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0});
	Inbound({0xF745, Lever, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x10, 0, 0x03450321, 128, 4, 0x20});
	Inbound({0xF745, Arrows, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 258, 1, 0, 42, 0x00640006});
	Inbound({0xF7B0, Player, 1, 0x0022, Arrows, Player, 0, 0});
	Inbound({0xF745, Pyreals, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 273, 1, 0, 100, 0x00640064});
	Inbound({0xF7B0, Player, 1, 0x0022, Pyreals, Player, 0, 0});
	Inbound({0xF7B0, Player, 6, 0x62, Merchant, 1, 0, 25000, 1, 0x3F800000, 0x3F800000, 0, 0, 0, 1,
		0xFFFFFFFF, Apple, 0x3008, 0x784F0002, 0x0031000A, 1, 0, 7, 0x00640001});

	uint64 RequestId = 0;
	const auto IsBusy = [&]
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		return Worker.IsInventoryBusyLocked();
	};
	const auto Order = [&](bool bSell, uint32 Item, int32 Quantity)
	{
		FAcNativeVendorCommand Command;
		Command.bSell = bSell;
		Command.RequestId = ++RequestId;
		{
			FScopeLock Lock(&Worker.UpdateMutex);
			Command.Order.VendorId = Worker.Vendor.Id;
			Command.SessionGeneration = Worker.Vendor.Generation;
			if (!bSell)
			{
				Command.Order.CurrencyDataId = 0; // Pyreals.
			}
			FAcNativeVendorStageLine Line;
			Line.ItemId = Item;
			Line.Quantity = Quantity;
			if (!Worker.FillVendorOrderLocked({Line}, Command))
			{
				return false;
			}
			Worker.HoldInventoryLocked();
		}
		Worker.SendVendor(Command, FPlatformTime::Seconds());
		return IsBusy();
	};
	const auto WasRefused = [&]
	{
		FAcNativeInventoryResult Result;
		return !IsBusy() && Worker.TakeInventoryResult(Result) && Result.RequestId == RequestId &&
			Result.State == AC_INVENTORY_OPERATION_FAILED && Result.Error == AC_INVENTORY_ERROR_SERVER_REFUSED;
	};
	const auto Lines = [&] { return Fixture::ServerLines(Worker).Num(); };

	// A full pack: the server's own line, then the failure and an UseDone with no error.
	Test.TestTrue(TEXT("A buy waits for the server"), Order(false, Apple, 1));
	Inbound({0xF7B0, OtherPlayer, 2, InventoryFailure, OtherPlayer, 0});
	Test.TestTrue(TEXT("Someone else's failure is not its answer"), IsBusy());
	const int32 Before = Lines();
	Inbound({0xF7B0, Player, 2, InventoryFailure, Player, 0});
	Test.TestTrue(TEXT("The refused buy ends"), WasRefused());
	Inbound({0xF7B0, Player, 3, UseDone, 0});
	Test.TestEqual(TEXT("with no words but the server's"), Lines(), Before);

	Test.TestTrue(TEXT("The next buy goes at once"), Order(false, Apple, 1));
	// The vendor is gone: the UseDone that follows says so.
	Inbound({0xF7B0, Player, 4, InventoryFailure, Player, 0});
	Inbound({0xF7B0, Player, 5, UseDone, NoObject});
	Test.TestTrue(TEXT("It ends too"), WasRefused());

	Test.TestTrue(TEXT("A sale waits for the server"), Order(true, Arrows, 6));
	Inbound({0xF7B0, Player, 6, InventoryFailure, Player, 0});
	Test.TestTrue(TEXT("The refused sale ends"), WasRefused());
	Inbound({0xF7B0, Player, 7, UseDone, 0});

	// The UseDone behind a refused order is that order's: it does not answer a use the player makes before it comes.
	const auto Use = [&]
	{
		{
			FScopeLock Lock(&Worker.UpdateMutex);
			Worker.HoldInventoryLocked();
		}
		AcCore::FInventoryIntent Intent;
		Intent.Kind = AcCore::EInventoryIntent::Use;
		Intent.ItemId = Lever;
		Worker.SendInventory({Intent, ++RequestId}, FPlatformTime::Seconds());
		return Worker.PendingInventory.Type == AcCore::EInventoryActionType::Use;
	};
	const auto TakeState = [&]
	{
		FAcNativeInventoryResult Result;
		return Worker.TakeInventoryResult(Result) && Result.RequestId == RequestId ? Result.State : AC_INVENTORY_OPERATION_NONE;
	};
	Test.TestTrue(TEXT("Another buy waits"), Order(false, Apple, 1));
	Inbound({0xF7B0, Player, 8, InventoryFailure, Player, 0});
	Test.TestTrue(TEXT("and is refused"), WasRefused());
	Test.TestFalse(TEXT("A use before the order's UseDone is not sent"), Use());
	Test.TestEqual(TEXT("and fails"), TakeState(), AC_INVENTORY_OPERATION_FAILED);
	Inbound({0xF7B0, Player, 9, UseDone, 0});
	Test.TestTrue(TEXT("A use after it waits for its own"), Use());
	Inbound({0xF7B0, Player, 10, UseDone, 0});
	Test.TestEqual(TEXT("which ends it"), TakeState(), AC_INVENTORY_OPERATION_SUCCEEDED);

	// A server that sends no UseDone holds uses up only for a moment.
	Test.TestTrue(TEXT("One more buy waits"), Order(false, Apple, 1));
	Inbound({0xF7B0, Player, 11, InventoryFailure, Player, 0});
	Test.TestTrue(TEXT("and is refused too"), WasRefused());
	Worker.ExpireSpellCast(FPlatformTime::Seconds() + Worker.RefusedOrderUseDoneSeconds);
	Worker.LastItemUse = 0.0;
	Test.TestTrue(TEXT("A use goes out again"), Use());
	Inbound({0xF7B0, Player, 12, UseDone, 0});
	Test.TestEqual(TEXT("and is done"), TakeState(), AC_INVENTORY_OPERATION_SUCCEEDED);

	// Another item action does not end on it: its failure names its item.
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.HoldInventoryLocked();
	}
	AcCore::FInventoryIntent Drop;
	Drop.Kind = AcCore::EInventoryIntent::Drop;
	Drop.ItemId = Arrows;
	Drop.Quantity = 6;
	Worker.SendInventory({Drop, ++RequestId}, FPlatformTime::Seconds());
	Test.TestTrue(TEXT("A drop waits for the server"), IsBusy());
	Inbound({0xF7B0, Player, 8, InventoryFailure, Player, 0});
	Test.TestTrue(TEXT("and still does"), IsBusy());
	Inbound({0xF7B0, Player, 9, InventoryFailure, Arrows, 0});
	Test.TestTrue(TEXT("until the failure of its item"), WasRefused());

	// Classic GDL sends the stock again whether it took the order or not, then a UseDone that says which.
	Worker.ClientRules.store(&AcCore::ClassicGdlClientRules);
	const auto SendStock = [&](uint32 EventSequence)
	{
		Inbound({0xF7B0, Player, EventSequence, 0x62, Merchant, 1, 0, 25000, 1, 0x3F800000, 0x3F800000, 0, 0, 0, 1,
			0xFFFFFFFF, Apple, 0x3008, 0x784F0002, 0x0031000A, 1, 0, 7, 0x00640001});
	};
	Test.TestTrue(TEXT("A buy from a classic server waits"), Order(false, Apple, 1));
	SendStock(13);
	Test.TestTrue(TEXT("The stock alone does not end it"), IsBusy());
	Inbound({0xF7B0, Player, 14, UseDone, NoObject});
	Test.TestTrue(TEXT("The refused buy is a refusal"), WasRefused());
	Test.TestTrue(TEXT("Another classic buy waits"), Order(false, Apple, 1));
	SendStock(15);
	Inbound({0xF7B0, Player, 16, UseDone, 0});
	Test.TestEqual(TEXT("and an accepted one is done"), TakeState(), AC_INVENTORY_OPERATION_SUCCEEDED);

	// An order may replace a use that still waits. That use's UseDone comes before the order's stock.
	Worker.LastItemUse = 0.0;
	Test.TestTrue(TEXT("A use on a classic server waits"), Use());
	Test.TestTrue(TEXT("A buy replaces it"), Order(false, Apple, 1));
	FAcNativeInventoryResult Released;
	Test.TestTrue(TEXT("The replaced use is settled"), Worker.TakeInventoryResult(Released) && Released.RequestId == RequestId - 1);
	Inbound({0xF7B0, Player, 17, UseDone, 0});
	Test.TestTrue(TEXT("and its UseDone does not end the buy"), IsBusy());
	SendStock(18);
	Inbound({0xF7B0, Player, 19, UseDone, NoObject});
	Test.TestTrue(TEXT("whose own says that it was refused"), WasRefused());
	Worker.LastItemUse = 0.0;
	Test.TestTrue(TEXT("Another use waits"), Use());
	Test.TestTrue(TEXT("and is replaced"), Order(false, Apple, 1) && Worker.TakeInventoryResult(Released));
	SendStock(20);
	Inbound({0xF7B0, Player, 21, UseDone, 0});
	Test.TestEqual(TEXT("A use that never got its UseDone does not hold the buy up"), TakeState(),
		AC_INVENTORY_OPERATION_SUCCEEDED);
	Test.TestTrue(TEXT("A buy right after a use refused as busy waits"), Order(false, Apple, 1));
	Worker.bUseDoneUncertain = true;
	Worker.UseDoneUncertainDeadline = FPlatformTime::Seconds() + Worker.RefusedOrderUseDoneSeconds;
	SendStock(22);
	Inbound({0xF7B0, Player, 23, UseDone, 0});
	Test.TestEqual(TEXT("and still gets its own answer"), TakeState(), AC_INVENTORY_OPERATION_SUCCEEDED);
	return true;
}

#endif
