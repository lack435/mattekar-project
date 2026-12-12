#include "AcNativeSessionWorker.h"

#include "AcCore/AcRynthLink.h"
#include "AcNativeCraftingState.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sockets.h"

#include <initializer_list>
#include <vector>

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

	static bool AwaitSalvageCombination(FAcNativeSessionWorker& Worker, uint64 Request, const std::vector<uint32>& Items)
	{
		if (Worker.SalvageRequest.IsSet() || Worker.bAwaitingSalvageResult)
		{
			return false;
		}
		Worker.TrackSalvageCombinationLocked({0x80000001, Items});
		Worker.SalvageRequest = Request;
		Worker.bAwaitingSalvageResult = true;
		return Worker.SalvageCombination.IsSet();
	}

	static bool ConnectTransport(FAcNativeSessionWorker& Worker, FInternetAddr& Destination, uint16 Port)
	{
		Worker.Socket = Worker.Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Rynth salvage client"), FNetworkProtocolTypes::IPv4);
		Worker.SendAddress = &Destination;
		if (!Worker.Socket)
		{
			return false;
		}
		// Establish the native connection state with a synthetic challenge and confirmation.
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Peer{{127, 0, 0, 1}, Port};
		const double Now = FPlatformTime::Seconds();
		return Worker.Connection.BeginLogin(Peer, {}, Now).State == AcCore::ETransportState::AwaitingConnect
			&& Worker.Connection.Receive(Peer, Challenge, sizeof(Challenge), Now).State == AcCore::ETransportState::AwaitingConfirmation
			&& Worker.Connection.Receive(Peer, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected;
	}

	static void DescribeTool(FAcNativeSessionWorker& Worker, uint32 Id)
	{
		Inbound(Worker, {AcCore::CreateObjectMessageType, Id, 0x11, 0, 0, 0, 0, 0, 0, 0,
			0, 0, 0, 0x20000000, 0});
	}

	static AcCore::RynthLink::EActionStatus RynthSalvage(FAcNativeSessionWorker& Worker, uint32 Tool,
		std::initializer_list<uint32> Items)
	{
		AcCore::RynthLink::FAction Action{};
		Action.Type = AcCore::RynthLink::ActionType::Salvage;
		Action.Object = Tool;
		Action.Items = Items;
		return Worker.RunRynthAction(Action, FPlatformTime::Seconds());
	}

	static void OpenPanel(FAcNativeSessionWorker& Worker, uint32 Tool) { Worker.OpenSalvage(Tool); }
	static void SetInventoryBusy(FAcNativeSessionWorker& Worker, bool bBusy) { Worker.bInventoryQueued = bBusy; }
	static bool IsOwned(const FAcNativeSessionWorker& Worker, uint32 Id) { return Worker.WorldState.IsItemOwned(Id); }
	static bool IsPending(const FAcNativeSessionWorker& Worker)
	{
		return Worker.SalvageRequest.IsSet() || Worker.bAwaitingSalvageResult || Worker.SalvageCombination.IsSet() ||
			Worker.SalvageDeadline != 0.0;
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
	TestTrue(TEXT("two owned partial bags arm combination tracking"), Access::AwaitSalvageCombination(*Worker, 7, {First, Second}));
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
	TestTrue(TEXT("another pair can reuse the released slot"), Access::AwaitSalvageCombination(*Worker, 8, {Combined, Existing}));
	Access::DescribeSalvageBag(*Worker, Next, 10);
	Access::Inbound(*Worker, {0x0024, Combined});
	Access::Inbound(*Worker, {0x0024, Existing});
	TestFalse(TEXT("an unowned output cannot settle the combine"), Worker->TakeSalvageResult(Result));
	Access::PlaceSalvageBag(*Worker, Next);
	TestTrue(TEXT("creation followed by placement also settles"), Worker->TakeSalvageResult(Result));
	TestEqual(TEXT("the second completion has its own request"), Result.request_id_lo, 8u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSalvageLargeCombinationTest,
	"Mattekar.NativeCore.Gameplay.SalvageCombinationLarge", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSalvageLargeCombinationTest::RunTest(const FString&)
{
	using Access = FAcNativeSalvageCombinationTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	constexpr uint32 BagCount = 65;
	constexpr uint32 FirstInput = 0x80002000;
	constexpr uint32 FirstOutput = 0x80003000;
	std::vector<uint32> Inputs;
	for (uint32 Index = 0; Index < BagCount; ++Index)
	{
		const uint32 Id = FirstInput + Index;
		Access::DescribeSalvageBag(*Worker, Id, 99);
		Access::PlaceSalvageBag(*Worker, Id);
		Inputs.push_back(Id);
	}
	TestTrue(TEXT("65 partial bags arm inventory-only combination tracking"),
		Access::AwaitSalvageCombination(*Worker, 9, Inputs));
	for (const uint32 Id : Inputs)
	{
		Access::Inbound(*Worker, {0x0024, Id});
	}
	for (uint32 Index = 0; Index < BagCount - 1; ++Index)
	{
		const uint32 Id = FirstOutput + Index;
		Access::DescribeSalvageBag(*Worker, Id, 100);
		Access::PlaceSalvageBag(*Worker, Id);
	}
	AcCraftingOperationResult Result{};
	TestFalse(TEXT("64 output bags leave 35 units unaccounted for"), Worker->TakeSalvageResult(Result));
	constexpr uint32 LastOutput = FirstOutput + BagCount - 1;
	Access::DescribeSalvageBag(*Worker, LastOutput, 35);
	Access::PlaceSalvageBag(*Worker, LastOutput);
	TestTrue(TEXT("the 65th bag completes the request"), Worker->TakeSalvageResult(Result));
	TestFalse(TEXT("the completed batch releases the salvage reservation"), Access::IsPending(*Worker));
	TestEqual(TEXT("the UI result stays within its row limit"), Result.material_count,
		FMath::Min(BagCount, AC_CRAFTING_MAX_RESULT_ROWS));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthSalvageTest,
	"Mattekar.NativeCore.Gameplay.SalvageRynth", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRynthSalvageTest::RunTest(const FString&)
{
	using Access = FAcNativeSalvageCombinationTestAccess;
	using AcCore::RynthLink::EActionStatus;
	constexpr uint32 Tool = 0x80001230;
	constexpr uint32 OtherTool = 0x80001231;
	constexpr uint32 UnownedTool = 0x80001232;
	constexpr uint32 First = 0x80001233;
	constexpr uint32 Second = 0x80001234;
	constexpr uint32 FullBag = 0x80001235;
	constexpr uint32 Combined = 0x80001236;
	const auto MakeInventory = [=]()
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		for (uint32 Id : {Tool, OtherTool, UnownedTool})
		{
			Access::DescribeTool(*Worker, Id);
		}
		Access::DescribeSalvageBag(*Worker, First, 2);
		Access::DescribeSalvageBag(*Worker, Second, 3);
		Access::DescribeSalvageBag(*Worker, FullBag, 100);
		for (uint32 Id : {Tool, OtherTool, First, Second, FullBag})
		{
			Access::PlaceSalvageBag(*Worker, Id);
		}
		return Worker;
	};

	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Rynth salvage peer"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker = MakeInventory();
	if (!TestTrue(TEXT("native transport connects"),
		Access::ConnectTransport(*Worker, *Destination, static_cast<uint16>(Address->GetPort()))))
	{
		return false;
	}
	const auto Send = [&](uint32 ToolId, std::initializer_list<uint32> Items)
	{
		return Access::RynthSalvage(*Worker, ToolId, Items);
	};
	const auto ReceivedBatch = [&](uint32 Sequence, uint32 ToolId, uint32 FirstItem, uint32 SecondItem)
	{
		const uint32 Expected[] = {0xF7B1, Sequence, 0x027D, ToolId, 2, FirstItem, SecondItem};
		uint8 Datagram[512]{};
		int32 Read = 0;
		return Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
			&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
			&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0;
	};

	TestTrue(TEXT("unowned UST refused"), Send(UnownedTool, {First, Second}) == EActionStatus::Refused);
	TestTrue(TEXT("owned item that is not a UST refused"), Send(First, {Second}) == EActionStatus::Refused);
	TestTrue(TEXT("unowned input refused"), Send(Tool, {First, Combined}) == EActionStatus::Refused);
	TestTrue(TEXT("unsalvageable input refused"), Send(Tool, {First, FullBag}) == EActionStatus::Refused);
	TestTrue(TEXT("duplicate input refused"), Send(Tool, {First, First}) == EActionStatus::Refused);
	Access::SetInventoryBusy(*Worker, true);
	TestTrue(TEXT("busy inventory blocks salvage"), Send(Tool, {First, Second}) == EActionStatus::Busy);
	Access::SetInventoryBusy(*Worker, false);
	TestTrue(TEXT("closed panel accepts salvage"), Send(Tool, {First, Second}) == EActionStatus::Accepted);
	TestTrue(TEXT("direct wire order"), ReceivedBatch(1, Tool, First, Second));
	TestEqual(TEXT("the panel stays closed"), Worker->CopySalvagePanel().ToolId, 0u);
	TestTrue(TEXT("a second salvage is busy"), Send(Tool, {First, Second}) == EActionStatus::Busy);

	Access::Inbound(*Worker, {0x0024, First});
	Access::Inbound(*Worker, {0x0024, Second});
	Access::DescribeSalvageBag(*Worker, Combined, 5);
	TestTrue(TEXT("the combine waits for the output placement"), Access::IsPending(*Worker));
	Access::PlaceSalvageBag(*Worker, Combined);
	TestFalse(TEXT("the owned output releases the request"), Access::IsPending(*Worker));
	TestTrue(TEXT("inventory reflects the server's merge"), Access::IsOwned(*Worker, Combined) &&
		!Access::IsOwned(*Worker, First) && !Access::IsOwned(*Worker, Second));
	AcCraftingOperationResult Result{};
	TestFalse(TEXT("Rynth does not publish a UI request result"), Worker->TakeSalvageResult(Result));

	Access::DescribeSalvageBag(*Worker, First, 2);
	Access::PlaceSalvageBag(*Worker, First);
	Access::OpenPanel(*Worker, OtherTool);
	const uint32 Generation = Worker->CopySalvagePanel().Generation;
	FString Reason;
	TestTrue(TEXT("player stages a bag"), Worker->EditSalvage(Generation, Combined, true, false, Reason));
	TestTrue(TEXT("staging blocks even a different tool"), Send(Tool, {First, Combined}) == EActionStatus::Refused);
	TestTrue(TEXT("staging blocks the matching tool"), Send(OtherTool, {First, Combined}) == EActionStatus::Refused);
	const FAcNativeSalvagePanel StagedPanel = Worker->CopySalvagePanel();
	TestTrue(TEXT("the player's bag stays staged"), StagedPanel.StagedItems.Num() == 1 &&
		StagedPanel.StagedItems.Contains(Combined));
	TestTrue(TEXT("player can remove the bag"), Worker->EditSalvage(Generation, Combined, false, false, Reason));
	TestTrue(TEXT("empty panel for another tool accepts salvage"), Send(Tool, {First, Combined}) == EActionStatus::Accepted);
	TestTrue(TEXT("a different panel keeps direct wire order"), ReceivedBatch(2, Tool, First, Combined));
	TestEqual(TEXT("the player's tool is still open"), Worker->CopySalvagePanel().ToolId, OtherTool);
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 2, 0x02B4, 18, 0, 0, 0});
	TestFalse(TEXT("an explicit result also releases the request"), Access::IsPending(*Worker));
	TestTrue(TEXT("matching empty panel accepts salvage"), Send(OtherTool, {First, Combined}) == EActionStatus::Accepted);
	TestTrue(TEXT("matching panel preserves reverse slot order"), ReceivedBatch(3, OtherTool, Combined, First));
	TestTrue(TEXT("matching panel remains empty"), Worker->CopySalvagePanel().StagedItems.IsEmpty());

	TUniquePtr<FAcNativeSessionWorker> Disconnected = MakeInventory();
	TestTrue(TEXT("a failed send is refused"),
		Access::RynthSalvage(*Disconnected, Tool, {First, Second}) == EActionStatus::Refused);
	TestFalse(TEXT("failed send releases the request"), Access::IsPending(*Disconnected));
	return true;
}

#endif
