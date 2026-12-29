#include "AcNativeSessionWorker.h"

#include "AcNativeCraftingState.h"
#include "Misc/AutomationTest.h"
#include "Sockets.h"

#include <initializer_list>
#include <vector>

#if WITH_DEV_AUTOMATION_TESTS

// #10227: Classic GDL never answers a salvage with its result, and says nothing about a bag it will not apply.
using FAcNativeClassicSalvageTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeClassicSalvageTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeClassicSalvageTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Copper = 59;
	static constexpr uint32 Steel = 64;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker(bool bClassic)
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		if (bClassic)
		{
			Worker->ApplyClassicGdlRules();
		}
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		Inbound(*Worker, {AcCore::CreatePlayerMessageType, Player});
		return Worker;
	}

	static void Inbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	/** The order Classic GDL sends a new item in: its place, then the item. Type is its item type. */
	static void Receive(FAcNativeSessionWorker& Worker, uint32 Id, uint32 Units, uint32 Material, uint32 Type = 0x40000000)
	{
		Inbound(Worker, {0xF7B0, Player, 1, 0x0022, Id, Player, 0, 0});
		Inbound(Worker, {AcCore::CreateObjectMessageType, Id, 0x11, 0, 0, 0, 0, 0, 0, 0,
			0x81000C00, 0, 0, Type, 0, (100u << 16) | Units, 0x40A00000, Material});
	}

	static void Take(FAcNativeSessionWorker& Worker, uint32 Id) { Inbound(Worker, {0x0024, Id}); }
	static void Error(FAcNativeSessionWorker& Worker, uint32 Code) { Inbound(Worker, {0xF7B0, Player, 1, 0x028A, Code}); }

	/** The player's salvage as SendSalvageRequest leaves it once sent. */
	static void Salvage(FAcNativeSessionWorker& Worker, uint64 Request, const std::vector<uint32>& Items)
	{
		Worker.SalvageRequest = Request;
		Worker.SalvageWatch.Emplace(AcCore::FCreateTinkeringTool{0x80000001, Items}, Worker.WorldState);
		Worker.bAwaitingSalvageResult = true;
		Worker.SalvageDeadline = 25.0;
	}

	static bool Settle(FAcNativeSessionWorker& Worker, double Now, AcCraftingOperationResult& Result)
	{
		Worker.ExpireSalvage(Now);
		return Worker.TakeSalvageResult(Result);
	}

	static bool IsHeld(const FAcNativeSessionWorker& Worker)
	{
		return Worker.IsSalvageHeldLocked(false) || Worker.SalvageWatch.IsSet() || Worker.bAwaitingSalvageResult ||
			Worker.SalvageDeadline != 0.0;
	}

	static bool IsPluginHeld(const FAcNativeSessionWorker& Worker) { return Worker.IsSalvageHeldLocked(true); }

	/** Uses the bag on the target, then the server ends the use with Code. The screen lines go to OutLines. */
	static FAcNativeInventoryResult UseBag(FAcNativeSessionWorker& Worker, uint32 Bag, uint32 Target, uint32 Code,
		bool bTakeBag, TArray<FString>& OutLines)
	{
		uint32 LastSequence = ~0u;
		uint32 Dropped = 0;
		TArray<FAcNativeUiEvent> Events;
		Worker.ReadUiEvents(LastSequence, Events, Dropped);
		Events.Reset();
		Worker.PendingInventory.Type = AcCore::EInventoryActionType::UseWithTarget;
		Worker.PendingInventory.Payload = AcCore::FUseWithTarget{Bag, Target};
		Worker.PendingInventoryItem = Bag;
		Worker.PendingInventoryRequestId = 9;
		if (bTakeBag)
		{
			Take(Worker, Bag);
		}
		Inbound(Worker, {0xF7B0, Player, 1, 0x01C7, Code});
		Worker.ReadUiEvents(LastSequence, Events, Dropped);
		OutLines.Reset();
		for (const FAcNativeUiEvent& Event : Events)
		{
			if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload))
			{
				OutLines.Add(Text->Text);
			}
		}
		return Worker.InventoryResult;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeClassicSalvageTest,
	"Mattekar.NativeCore.Gameplay.SalvageClassicGdl", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeClassicSalvageTest::RunTest(const FString&)
{
	using Access = FAcNativeClassicSalvageTestAccess;
	constexpr uint32 First = 0x80001230;
	constexpr uint32 Second = 0x80001231;
	constexpr uint32 Third = 0x80001232;
	constexpr uint32 OldBag = 0x80001233;
	constexpr uint32 CopperBag = 0x80001240;
	constexpr uint32 SteelBag = 0x80001241;
	constexpr uint32 Weapon = 1;
	AcCraftingOperationResult Result{};
	const auto MakeWorker = []()
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(true);
		Access::Receive(*Worker, First, 0, Access::Copper, Weapon);
		Access::Receive(*Worker, Second, 0, Access::Steel, Weapon);
		Access::Receive(*Worker, Third, 0, Access::Copper, Weapon);
		Access::Receive(*Worker, OldBag, 40, Access::Copper);
		return Worker;
	};

	// Two materials: both bags are told, and the slot is free again at once.
	TUniquePtr<FAcNativeSessionWorker> Worker = MakeWorker();
	Access::Salvage(*Worker, 7, {First, Second});
	TestFalse(TEXT("nothing has happened yet"), Access::Settle(*Worker, 10.0, Result));
	Access::Take(*Worker, First);
	Access::Take(*Worker, Second);
	Access::Receive(*Worker, CopperBag, 7, Access::Copper);
	TestFalse(TEXT("the second bag is still to come"), Access::Settle(*Worker, 10.1, Result));
	TestFalse(TEXT("and is waited for"), Access::Settle(*Worker, 11.0, Result));
	Access::Receive(*Worker, SteelBag, 5, Access::Steel);
	TestFalse(TEXT("one more bag of a material could follow"), Access::Settle(*Worker, 11.1, Result));
	TestTrue(TEXT("then the salvage is over"), Access::Settle(*Worker, 11.7, Result));
	TestTrue(TEXT("it succeeded, for the player's request"), Result.request_id_lo == 7u &&
		Result.terminal_state == AC_CRAFTING_TERMINAL_SUCCEEDED);
	TestTrue(TEXT("with both bags and not the old one"), Result.material_count == 2u &&
		Result.materials[0].units + Result.materials[1].units == 12u);
	TestEqual(TEXT("nothing was left over"), Result.unsuitable_count, 0u);
	TestFalse(TEXT("the next salvage can go out"), Access::IsHeld(*Worker));

	// Bags together, and a weapon the server will not take.
	Access::Salvage(*Worker, 8, {OldBag, CopperBag, Third});
	Access::Error(*Worker, 0x04BF);
	Access::Take(*Worker, OldBag);
	Access::Take(*Worker, CopperBag);
	Access::Receive(*Worker, 0x80001250, 47, Access::Copper);
	Access::Settle(*Worker, 20.0, Result);
	TestTrue(TEXT("bags combine, and the refused item is named"), Access::Settle(*Worker, 20.6, Result) &&
		Result.request_id_lo == 8u && Result.material_count == 1u && Result.materials[0].units == 47u &&
		Result.unsuitable_count == 1u && Result.unsuitable_iids[0] == Third);

	// A refusal takes nothing.
	Worker = MakeWorker();
	Access::Salvage(*Worker, 9, {First});
	Access::Error(*Worker, 0x04C2);
	Access::Settle(*Worker, 10.0, Result);
	TestTrue(TEXT("a refused salvage didn't go through"), Access::Settle(*Worker, 10.6, Result) &&
		Result.request_id_lo == 9u && Result.terminal_state == AC_CRAFTING_TERMINAL_REJECTED);
	TestFalse(TEXT("a refusal frees the slot"), Access::IsHeld(*Worker));

	// A full pack: the item goes and no bag comes. The world's other traffic does not keep it waiting.
	Access::Salvage(*Worker, 10, {First});
	Access::Take(*Worker, First);
	Access::Settle(*Worker, 10.0, Result);
	Access::Receive(*Worker, 0x80001260, 1, 0, Weapon);
	TestFalse(TEXT("a missing bag gets a moment"), Access::Settle(*Worker, 12.0, Result));
	TestTrue(TEXT("then the salvage is unconfirmed"), Access::Settle(*Worker, 13.1, Result) &&
		Result.terminal_state == AC_CRAFTING_TERMINAL_INDETERMINATE &&
		Result.error_code == AC_CRAFTING_ERROR_LATE_RESULT_EXPIRED);
	TestFalse(TEXT("and the slot is free"), Access::IsHeld(*Worker));

	// Silence: the timeout frees it too.
	Access::Salvage(*Worker, 11, {Second});
	TestFalse(TEXT("silence waits"), Access::Settle(*Worker, 24.0, Result));
	TestTrue(TEXT("until the timeout"), Access::Settle(*Worker, 25.0, Result) &&
		Result.request_id_lo == 11u && Result.error_code == AC_CRAFTING_ERROR_LATE_RESULT_EXPIRED);
	TestFalse(TEXT("which frees the slot"), Access::IsHeld(*Worker));

	// A plugin's salvage: the next one's inventory changes would look like this one's, so it waits.
	Access::Salvage(*Worker, 0, {Third});
	TestTrue(TEXT("a plugin's next salvage waits for this one"), Access::IsPluginHeld(*Worker));
	Access::Take(*Worker, Third);
	Access::Receive(*Worker, 0x80001270, 4, Access::Copper);
	Access::Settle(*Worker, 30.0, Result);
	Access::Settle(*Worker, 30.6, Result);
	TestFalse(TEXT("and goes out once it is over"), Access::IsPluginHeld(*Worker) || Access::IsHeld(*Worker));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeClassicSalvageBagUseTest,
	"Mattekar.NativeCore.Gameplay.SalvageBagUseClassicGdl", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeClassicSalvageBagUseTest::RunTest(const FString&)
{
	using Access = FAcNativeClassicSalvageTestAccess;
	constexpr uint32 Bag = 0x80001230;
	constexpr uint32 Target = 0x80001231;
	constexpr uint32 CombatStance = 0x0042;
	TArray<FString> Lines;
	for (const bool bClassic : {true, false})
	{
		const auto Use = [&](uint32 Code, bool bTakeBag)
		{
			TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(bClassic);
			Access::Receive(*Worker, Bag, 100, Access::Steel);
			Access::Receive(*Worker, Target, 0, Access::Steel, 1);
			return Access::UseBag(*Worker, Bag, Target, Code, bTakeBag, Lines);
		};
		TestTrue(TEXT("an applied bag succeeds without a word of ours"),
			Use(0, true).State == AC_INVENTORY_OPERATION_SUCCEEDED && Lines.IsEmpty());
		const FAcNativeInventoryResult Dropped = Use(0, false);
		TestEqual(TEXT("a bag that stays was not applied, on Classic GDL alone"), Dropped.State,
			static_cast<uint32>(bClassic ? AC_INVENTORY_OPERATION_FAILED : AC_INVENTORY_OPERATION_SUCCEEDED));
		TestEqual(TEXT("and only there the player hears it"), FString::Join(Lines, TEXT("|")),
			FString(bClassic ? TEXT("That target is incompatible with the item.") : TEXT("")));
		Use(CombatStance, false);
		TestEqual(TEXT("a combat stance is named on Classic GDL"), FString::Join(Lines, TEXT("|")),
			FString(bClassic ? TEXT("You must be at rest in peace mode to do trade skills.") : TEXT("")));
	}
	return true;
}

#endif
