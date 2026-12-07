#include "AcNativeSessionWorker.h"

#include "Misc/AutomationTest.h"
#include "Sockets.h"

#include <initializer_list>

#if WITH_DEV_AUTOMATION_TESTS

using FAcNativeSalvageCombinationTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeSalvageCombinationTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeSalvageCombinationTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		Inbound(*Worker, {AcCore::CreatePlayerMessageType, Player});
		return Worker;
	}

	static void Inbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	static void DescribeSalvageBag(FAcNativeSessionWorker& Worker, uint32 Id, uint32 Units, uint32 Material = 63)
	{
		// Public description has structure, max structure, workmanship and material.
		Inbound(Worker, {AcCore::CreateObjectMessageType, Id, 0x11, 0, 0, 0, 0, 0, 0, 0,
			0x81000C00, 0, 0, 0x40000000, 0, (100u << 16) | Units, 0x40A00000, Material});
	}

	static void PlaceSalvageBag(FAcNativeSessionWorker& Worker, uint32 Id)
	{
		Inbound(Worker, {0xF7B0, Player, 1, 0x0022, Id, Player, 0, 0});
	}

	static bool AwaitSalvageCombination(FAcNativeSessionWorker& Worker, uint64 Request, uint32 First, uint32 Second)
	{
		if (Worker.SalvageRequest.IsSet() || Worker.bAwaitingSalvageResult)
		{
			return false;
		}
		Worker.TrackSalvageCombinationLocked({0x80000001, {First, Second}});
		Worker.SalvageRequest = Request;
		Worker.bAwaitingSalvageResult = true;
		return Worker.SalvageCombination.IsSet();
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSalvageCombineTest,
	"Mattekar.NativeCore.Gameplay.SalvageCombination", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSalvageCombineTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSalvageCombinationTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	constexpr uint32 First = 0x80001230;
	constexpr uint32 Second = 0x80001231;
	constexpr uint32 Existing = 0x80001232;
	constexpr uint32 Combined = 0x80001233;
	constexpr uint32 Unrelated = 0x80001234;
	constexpr uint32 Next = 0x80001235;
	const auto OwnBag = [&](uint32 Id, uint32 Units)
	{
		Access::PlaceSalvageBag(*Worker, Id);
		Access::DescribeSalvageBag(*Worker, Id, Units);
	};
	OwnBag(First, 2);
	OwnBag(Second, 3);
	OwnBag(Existing, 5);
	TestTrue(TEXT("two owned partial bags arm combination tracking"), Access::AwaitSalvageCombination(*Worker, 7, First, Second));
	AcCraftingOperationResult Result{};
	Access::Inbound(*Worker, {0x0024, First});
	Access::Inbound(*Worker, {0x0024, Second});
	Access::DescribeSalvageBag(*Worker, Existing, 5);
	TestFalse(TEXT("an existing equal-sized bag cannot settle the combine"), Worker->TakeSalvageResult(Result));
	Access::DescribeSalvageBag(*Worker, Unrelated, 5, 61);
	Access::PlaceSalvageBag(*Worker, Unrelated);
	TestFalse(TEXT("an unrelated bag cannot settle the combine"), Worker->TakeSalvageResult(Result));
	Access::PlaceSalvageBag(*Worker, Combined);
	TestFalse(TEXT("placement without the bag description cannot settle the combine"), Worker->TakeSalvageResult(Result));
	Access::DescribeSalvageBag(*Worker, Combined, 5);
	TestTrue(TEXT("the owned combined bag settles without an explicit result"), Worker->TakeSalvageResult(Result));
	TestEqual(TEXT("the completion belongs to the submitted request"), Result.request_id_lo, 7u);
	TestEqual(TEXT("it publishes one silver output"), Result.material_count, 1u);
	TestEqual(TEXT("it publishes the observed units"), Result.materials[0].units, 5u);
	TestEqual(TEXT("it publishes the observed workmanship"), Result.materials[0].workmanship, 5.0);
	TestTrue(TEXT("another pair can reuse the released slot"), Access::AwaitSalvageCombination(*Worker, 8, Combined, Existing));
	Access::DescribeSalvageBag(*Worker, Next, 10);
	Access::Inbound(*Worker, {0x0024, Combined});
	Access::Inbound(*Worker, {0x0024, Existing});
	TestFalse(TEXT("an unowned output cannot settle the combine"), Worker->TakeSalvageResult(Result));
	Access::PlaceSalvageBag(*Worker, Next);
	TestTrue(TEXT("creation followed by placement also settles"), Worker->TakeSalvageResult(Result));
	TestEqual(TEXT("the second completion has its own request"), Result.request_id_lo, 8u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSalvageYieldChatTest,
	"Mattekar.NativeCore.Gameplay.SalvageYieldChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSalvageYieldChatTest::RunTest(const FString&)
{
	using Access = FAcNativeSalvageCombinationTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	uint32 LastSequence = ~0u;
	uint32 Dropped = 0;
	TArray<FAcNativeUiEvent> Events;
	Worker->ReadUiEvents(LastSequence, Events, Dropped);
	Events.Reset();

	// The material rows are Gold (6.00, one unit) and Silver (6.25, two units).
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 1, 0x02B4, 18, 0, 2,
		60, 0, 0x40180000, 1, 63, 0, 0x40190000, 2, 0});
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 2, 0x02B4, 28, 0, 1,
		60, 0, 0x40180000, 6, 0});
	Access::Inbound(*Worker, {0xF7B0, Access::Player + 1, 1, 0x02B4, 18, 0, 1,
		60, 0, 0x40180000, 1, 0});
	Worker->ReadUiEvents(LastSequence, Events, Dropped);

	TArray<FString> Lines;
	for (const FAcNativeUiEvent& Event : Events)
	{
		if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload))
		{
			TestTrue(TEXT("The yield is ordinary chat"), Text->ChatType == 0 && !Text->bScreen);
			Lines.Add(Text->Text);
		}
	}
	TestEqual(TEXT("One yield line per local material row, in wire order"), FString::Join(Lines, TEXT("\n")),
		FString(TEXT("You obtain 1 Gold (ws 6.00) using your knowledge of Item Tinkering.\n")
			TEXT("You obtain 2 Silver (ws 6.25) using your knowledge of Item Tinkering.\n")
			TEXT("You obtain 6 Gold (ws 6.00) using your knowledge of Weapon Tinkering.")));
	return true;
}

#endif
