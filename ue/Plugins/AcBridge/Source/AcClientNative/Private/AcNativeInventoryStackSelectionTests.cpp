#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sockets.h"

#include <bit>
#include <initializer_list>

using FAcNativeInventoryPresentationFixture = TAcNativeSessionWorkerTestAccess<struct FAcNativeInventoryPresentationFixtureTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeInventoryPresentationFixtureTag>
{
	static bool Verify(FAutomationTestBase& Test, FAcNativeSessionWorker& Worker,
		uint32 Player, uint32& Sequence, uint64& InventoryRequestId);
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeInventoryStackSelectionTest,
	"Mattekar.NativeCore.Gameplay.InventoryStackSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeInventoryStackSelectionTest>
{
	static bool Run(FAcNativeInventoryStackSelectionTest& Test, const FString& Parameters);
	static void ApplyCount(FAcNativeSessionWorker& Worker, uint32 ItemId, uint8 Stamp, uint32 Count);
	static bool VerifyExternalPartialWithdrawal(FAutomationTestBase& Test, FAcNativeSessionWorker& Worker,
		uint32 Player, uint32& Sequence, uint64& InventoryRequestId, uint32 UnrelatedStack);
	static void DeleteObject(FAcNativeSessionWorker& Worker, uint32 ItemId);
	/** The pending request's state after the next pump: 0 while it waits. */
	static uint32 PumpResult(FAcNativeSessionWorker& Worker, uint64 RequestId);
	static bool VerifyUnconfirmedMerges(FAutomationTestBase& Test, FAcNativeSessionWorker& Worker,
		uint32 Player, uint32& Sequence, uint64& InventoryRequestId);
};

bool FAcNativeInventoryStackSelectionTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeInventoryStackSelectionTest>::Run(*this, Parameters);
}

void TAcNativeSessionWorkerTestAccess<FAcNativeInventoryStackSelectionTest>::ApplyCount(
	FAcNativeSessionWorker& Worker, uint32 ItemId, uint8 Stamp, uint32 Count)
{
	const uint32 Opcode = 0x0197;
	const uint32 Words[] = {ItemId, Count, Count};
	uint8 Bytes[sizeof(Opcode) + 1 + sizeof(Words)]{};
	FMemory::Memcpy(Bytes, &Opcode, sizeof(Opcode));
	Bytes[sizeof(Opcode)] = Stamp;
	FMemory::Memcpy(Bytes + sizeof(Opcode) + 1, Words, sizeof(Words));
	Worker.HandleMessage(Bytes, sizeof(Bytes), 0, 5.0);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeInventoryStackSelectionTest>::Run(FAcNativeInventoryStackSelectionTest& Test, const FString& Parameters)
{
	using AcCore::EInventoryActionType;
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Source = 0x80001001;
	constexpr uint32 Fragment = 0x80001002;
	constexpr uint32 UnrelatedStack = 0x80001003;
	constexpr uint32 RefusedFragment = 0x80001004;
	constexpr uint32 LateFragment = 0x80001005;
	constexpr uint32 LateMatchingStack = 0x80001006;
	constexpr uint32 TaperClass = 20631;

	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	FString EmptyPassword;
	FAcNativeSessionWorker Worker(Sockets, TEXT("127.0.0.1"), 9000, TEXT("fixture"), EmptyPassword, FString());
	Worker.PlayerId = Player;
	Worker.Publish(EAcNativeSessionPhase::InWorld);
	const auto Inbound = [&](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	};
	const auto Describe = [&](uint32 ItemId, uint32 Class, uint32 Count)
	{
		// Public weenie description with value, stack count, and a maximum count of 50.
		Inbound({AcCore::CreateObjectMessageType, ItemId, 0x11, 0, 0, 0, 0, 0, 0, 1,
			0x3008, 0, Class, 0, 0, Count, (50u << 16) | Count});
	};
	uint32 Sequence = 0;
	const auto Place = [&](uint32 ItemId, uint32 Container)
	{
		Inbound({0xF7B0, Player, ++Sequence, 0x0022, ItemId, Container, 0, 0});
	};
	const auto HasCount = [&](uint32 ItemId, uint32 Count)
	{
		const auto Item = Worker.WorldState.GetItems().find(ItemId);
		return Item != Worker.WorldState.GetItems().end() && Item->second.StackSize == Count;
	};
	const auto SetCount = [&](uint32 ItemId, uint8 Stamp, uint32 Count)
	{
		ApplyCount(Worker, ItemId, Stamp, Count);
	};
	const auto SetSourceCount = [&](uint8 Stamp, uint32 Count) { SetCount(Source, Stamp, Count); };
	uint64 InventoryRequestId = 0;
	const auto FindSplitPlacement = [&](uint64 RequestId)
	{
		const FAcNativeInventorySplitPlacement* Placement = Worker.Update.InventorySplitPlacements.FindByPredicate(
			[RequestId](const FAcNativeInventorySplitPlacement& Entry) { return Entry.RequestId == RequestId; });
		return Placement ? Placement->ItemId : 0u;
	};
	const auto BeginDecalAction = [&](AcDecal::EAction Action, uint32 ItemId, uint32 Target,
		EInventoryActionType Expected)
	{
		AcDecal::FRequest Request{};
		Request.Action = Action;
		Request.First = ItemId;
		Request.Second = Target;
		Request.Quantity = 2;
		AcCore::FInventoryIntent Intent{};
		if (!Test.TestTrue(TEXT("stock-shaped Decal request decodes"), Worker.MakeDecalInventoryIntent(Request, Intent)
			== AcDecal::EResult::Succeeded))
		{
			return false;
		}
		Worker.PendingInventory = AcCore::PlanInventoryAction(Worker.WorldState, Intent, 0);
		if (!Test.TestTrue(TEXT("the common inventory planner admits the stack action"), Worker.PendingInventory.Type == Expected))
		{
			return false;
		}
		Worker.PendingInventoryItem = ItemId;
		Worker.PendingInventoryRequestId = ++InventoryRequestId;
		Worker.TrackStackSelectionLocked(ItemId, 8.0);
		Worker.TrackSplitPlacementLocked(ItemId, 8.0);
		return true;
	};
	Inbound({AcCore::CreatePlayerMessageType, Player});
	// The local backpack has enough item slots for the fixture placements.
	Inbound({AcCore::CreateObjectMessageType, Player, 0x11, 0, 0, 0, 0, 0, 0, 1,
		0x0002, 0, 0, 0, 0, 0x10});
	Place(Source, Player);
	Describe(Source, TaperClass, 50);
	Worker.SetSelection(Source);
	if (!BeginDecalAction(AcDecal::EAction::MoveItem, Source, Player, EInventoryActionType::SplitToContainer))
	{
		return false;
	}

	Place(UnrelatedStack, Player);
	Place(Fragment, Player);
	SetSourceCount(1, 48);
	Test.TestEqual(TEXT("split operation is already complete"), Worker.InventoryResult.State,
		static_cast<uint32>(AC_INVENTORY_OPERATION_SUCCEEDED));
	Describe(UnrelatedStack, TaperClass + 1, 2);
	Test.TestEqual(TEXT("an unrelated new stack at the same slot cannot take selection"), Worker.SelectedObjectId, Source);
	Place(LateMatchingStack, Player);
	Describe(LateMatchingStack, TaperClass, 2);
	Test.TestEqual(TEXT("a matching stack placed after the source acknowledgement cannot take selection"),
		Worker.SelectedObjectId, Source);
	Describe(Fragment, TaperClass, 2);
	Test.TestEqual(TEXT("the confirmed split selects its new stack"), Worker.SelectedObjectId, Fragment);
	Test.TestEqual(TEXT("two placements before the acknowledgement do not confirm a fragment for Trade"),
		FindSplitPlacement(InventoryRequestId), 0u);
	Test.TestEqual(TEXT("the split source becomes previous"), Worker.PreviousSelectedObjectId, Source);
	Test.TestTrue(TEXT("the selected fragment has its authoritative two-item count"), HasCount(Fragment, 2));

	if (!BeginDecalAction(AcDecal::EAction::MergeStack, Fragment, Source, EInventoryActionType::MergeStacks))
	{
		return false;
	}
	Inbound({0x0024, UnrelatedStack});
	Test.TestEqual(TEXT("an unrelated removal cannot retarget the merge"), Worker.SelectedObjectId, Fragment);
	Inbound({0x0024, Fragment});
	SetSourceCount(2, 50);
	Test.TestEqual(TEXT("a consumed source hands selection to the surviving target"), Worker.SelectedObjectId, Source);
	Test.TestEqual(TEXT("the consumed source becomes previous"), Worker.PreviousSelectedObjectId, Fragment);
	Test.TestTrue(TEXT("the selected survivor has its restored count"), HasCount(Source, 50));

	if (!BeginDecalAction(AcDecal::EAction::MoveItem, Source, Player, EInventoryActionType::SplitToContainer))
	{
		return false;
	}
	Place(RefusedFragment, Player);
	Inbound({0xF7B0, Player, ++Sequence, 0x00A0, Source, 7});
	SetSourceCount(3, 48);
	Describe(RefusedFragment, TaperClass, 2);
	Test.TestEqual(TEXT("a refused split cannot change selection"), Worker.SelectedObjectId, Source);
	Test.TestEqual(TEXT("a refused split does not publish an item for Trade"), FindSplitPlacement(InventoryRequestId), 0u);

	SetSourceCount(4, 50);
	if (!BeginDecalAction(AcDecal::EAction::MoveItem, Source, Player, EInventoryActionType::SplitToContainer))
	{
		return false;
	}
	Place(LateFragment, Player);
	SetSourceCount(5, 48);
	Worker.SetSelection(RefusedFragment);
	Describe(LateFragment, TaperClass, 2);
	Test.TestEqual(TEXT("a newer user selection wins over a delayed fragment"), Worker.SelectedObjectId, RefusedFragment);

	constexpr uint32 ConfirmedFragment = 0x80001007;
	constexpr uint32 ConcurrentStack = 0x80001008;
	constexpr uint32 SecondSource = 0x80001009;
	constexpr uint32 SecondFragment = 0x8000100A;
	Place(SecondSource, Player);
	Describe(SecondSource, TaperClass, 50);
	SetSourceCount(6, 50);
	Worker.SetSelection(Source);
	if (!BeginDecalAction(AcDecal::EAction::MoveItem, Source, Player, EInventoryActionType::SplitToContainer))
	{
		return false;
	}
	const uint64 FirstRequestId = InventoryRequestId;
	Place(ConfirmedFragment, Player);
	SetSourceCount(7, 48);
	Test.TestEqual(TEXT("the source acknowledgement records the exact request and item"),
		FindSplitPlacement(FirstRequestId), ConfirmedFragment);
	Test.TestTrue(TEXT("the fragment's description has not arrived"),
		Worker.WorldState.GetObjects().count(ConfirmedFragment) == 0);
	Place(ConcurrentStack, Player);
	Describe(ConcurrentStack, TaperClass, 2);
	Worker.SetSelection(SecondSource);
	if (!BeginDecalAction(AcDecal::EAction::MoveItem, SecondSource, Player, EInventoryActionType::SplitToContainer))
	{
		return false;
	}
	const uint64 SecondRequestId = InventoryRequestId;
	Place(SecondFragment, Player);
	SetCount(SecondSource, 8, 48);
	Test.TestEqual(TEXT("another acknowledged split retains its own fragment"),
		FindSplitPlacement(SecondRequestId), SecondFragment);
	Describe(ConfirmedFragment, TaperClass, 2);
	Test.TestEqual(TEXT("the first split keeps its exact fragment through the second operation and a later matching arrival"),
		FindSplitPlacement(FirstRequestId), ConfirmedFragment);
	Test.TestEqual(TEXT("the first fragment cannot steal selection from the later action"), Worker.SelectedObjectId, SecondSource);
	Describe(SecondFragment, TaperClass, 2);
	Test.TestEqual(TEXT("the later action can still select its own result"), Worker.SelectedObjectId, SecondFragment);

	// A physics frame that holds the description handles it before the placement that came with it.
	constexpr uint32 ThirdSource = 0x80001022;
	constexpr uint32 DescribedFirst = 0x80001023;
	Place(ThirdSource, Player);
	Describe(ThirdSource, TaperClass, 50);
	Worker.SetSelection(ThirdSource);
	if (!BeginDecalAction(AcDecal::EAction::MoveItem, ThirdSource, Player, EInventoryActionType::SplitToContainer))
	{
		return false;
	}
	Describe(DescribedFirst, TaperClass, 2);
	Place(ConcurrentStack, Player); // An old stack that moves is not the new one.
	Place(DescribedFirst, Player);
	SetCount(ThirdSource, 1, 48);
	Test.TestEqual(TEXT("a split whose stack was described first records it"),
		FindSplitPlacement(InventoryRequestId), DescribedFirst);
	Test.TestEqual(TEXT("a split whose stack was described first selects it"), Worker.SelectedObjectId, DescribedFirst);

	constexpr uint32 GroundFragment = 0x8000100B;
	constexpr uint32 RemoteGroundStack = 0x8000100C;
	constexpr uint32 GroundCell = 0x12340100;
	const auto DescribeAt = [&](uint32 ItemId, uint32 Class, uint32 Count, float East, float North = 0.0f,
		const AcCore::FQuaternion& Rotation = AcCore::FQuaternion{1.0f, 0.0f, 0.0f, 0.0f})
	{
		Inbound({AcCore::CreateObjectMessageType, ItemId, 0x11, AcCore::PhysicsDescFlags::HasPosition, 0,
			GroundCell, std::bit_cast<uint32>(East), std::bit_cast<uint32>(North), 0,
			std::bit_cast<uint32>(Rotation.W), std::bit_cast<uint32>(Rotation.X),
			std::bit_cast<uint32>(Rotation.Y), std::bit_cast<uint32>(Rotation.Z),
			0, 0, 0, 0, 1, 0x3008, 0, Class, 0, 0, Count, (50u << 16) | Count});
	};
	DescribeAt(Player, 1, 0, 0.0f);
	SetSourceCount(9, 50);
	Worker.SetSelection(Source);
	if (!BeginDecalAction(AcDecal::EAction::DropItem, Source, 0, EInventoryActionType::SplitToGround))
	{
		return false;
	}
	DescribeAt(RemoteGroundStack, TaperClass, 2, 8.0f);
	SetSourceCount(10, 48);
	Test.TestEqual(TEXT("the source change and a distant stack do not change selection"), Worker.SelectedObjectId, Source);
	DescribeAt(GroundFragment, TaperClass, 2, 0.0f);
	Test.TestEqual(TEXT("the confirmed ground split selects its newly placed stack"), Worker.SelectedObjectId, GroundFragment);
	Test.TestFalse(TEXT("the ground fragment remains outside inventory"), Worker.WorldState.IsItemOwned(GroundFragment));

	AcDecal::FRequest Repeat{};
	Repeat.Action = AcDecal::EAction::DropItem;
	Repeat.First = GroundFragment;
	Repeat.Quantity = 2;
	AcCore::FInventoryIntent UnusedIntent{};
	Test.TestTrue(TEXT("an already grounded stack cannot queue another Drop"),
		Worker.MakeDecalInventoryIntent(Repeat, UnusedIntent) == AcDecal::EResult::Refused);

	// The ordinary UI request uses the real send path with a private loopback peer.
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Ground split peer"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> PeerAddress = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	PeerAddress->SetIp(0x7F000001u);
	PeerAddress->SetPort(0);
	Worker.Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Ground split client"), FNetworkProtocolTypes::IPv4);
	Worker.SendAddress = &Destination.Get();
	if (!Test.TestTrue(TEXT("the private sockets open"), Peer && Peer->Bind(*PeerAddress) && Worker.Socket))
	{
		return false;
	}
	Peer->GetAddress(*PeerAddress);
	constexpr uint8 Challenge[] = {
		0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
		0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
		0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
	};
	constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
	const AcCore::FTransportEndpoint Endpoint{{127, 0, 0, 1}, static_cast<uint16>(PeerAddress->GetPort())};
	const double TransportTime = FPlatformTime::Seconds();
	Worker.Connection.BeginLogin(Endpoint, {}, TransportTime);
	Worker.Connection.Receive(Endpoint, Challenge, sizeof(Challenge), TransportTime);
	if (!Test.TestTrue(TEXT("the transport connects to the fixture"),
		Worker.Connection.Receive(Endpoint, Confirm, sizeof(Confirm), TransportTime).State == AcCore::ETransportState::Connected))
	{
		return false;
	}
	constexpr uint32 SideStack = 0x8000100D;
	constexpr uint32 ForwardFragment = 0x8000100E;
	constexpr float EastRotation = 0.70710678f;
	DescribeAt(Player, 1, 0, 0.0f, 0.0f, {EastRotation, 0.0f, 0.0f, -EastRotation});
	SetSourceCount(11, 50);
	Worker.SetSelection(Source);
	AcCore::FInventoryIntent Drop{};
	Drop.Kind = AcCore::EInventoryIntent::Drop;
	Drop.ItemId = Source;
	Drop.Quantity = 2;
	Worker.SendInventory(FAcNativeInventoryCommand{Drop, ++InventoryRequestId}, 5.0);
	Test.TestEqual(TEXT("the ordinary split reaches the transport"), Worker.LastActionSequence.load(), 1u);
	DescribeAt(SideStack, TaperClass, 2, 0.0f, 1.1f);
	SetSourceCount(12, 48);
	Test.TestEqual(TEXT("a nearby stack to the side cannot take selection"), Worker.SelectedObjectId, Source);
	DescribeAt(ForwardFragment, TaperClass, 2, 1.1f, 0.0f);
	Test.TestEqual(TEXT("the normal drop selects the server fragment ahead of the player"), Worker.SelectedObjectId, ForwardFragment);

	constexpr uint32 RetriedFragment = 0x80001011;
	SetSourceCount(13, 50);
	Worker.SetSelection(Source);
	AcDecal::FRequest DecalDrop{};
	DecalDrop.Action = AcDecal::EAction::DropItem;
	DecalDrop.First = Source;
	DecalDrop.Quantity = 2;
	AcCore::FInventoryIntent DecalDropIntent{};
	if (!Test.TestTrue(TEXT("the Decal drop decodes"), Worker.MakeDecalInventoryIntent(DecalDrop, DecalDropIntent)
		== AcDecal::EResult::Succeeded))
	{
		return false;
	}
	// The Decal adapter sends this command without a UI request ID.
	Worker.SendInventory(FAcNativeInventoryCommand{DecalDropIntent, 0}, 5.0);
	Worker.SetSelection(SideStack);
	Inbound({0xF7B0, Player, ++Sequence, 0x00A0, Source, 7});
	Test.TestEqual(TEXT("Decal refusal keeps the user's new selection"), Worker.SelectedObjectId, SideStack);
	Worker.SetSelection(Source);
	Worker.SendInventory(FAcNativeInventoryCommand{Drop, ++InventoryRequestId}, 5.0);
	SetSourceCount(14, 48);
	DescribeAt(RetriedFragment, TaperClass, 2, 1.1f, 0.0f);
	Test.TestEqual(TEXT("the next split selects its fragment after a refused Decal split"), Worker.SelectedObjectId, RetriedFragment);

	constexpr uint32 DelayedDrop = 0x8000100F;
	constexpr uint32 SecondDrop = 0x80001010;
	SetSourceCount(15, 50);
	Worker.SetSelection(Source);
	Worker.SendInventory(FAcNativeInventoryCommand{Drop, ++InventoryRequestId}, 5.0);
	SetSourceCount(16, 48);
	Worker.SetSelection(SideStack);
	Worker.SetSelection(Source);
	Worker.SendInventory(FAcNativeInventoryCommand{Drop, ++InventoryRequestId}, 5.0);
	Test.TestEqual(TEXT("both rapid drops reach the transport"), Worker.LastActionSequence.load(), 5u);
	DescribeAt(DelayedDrop, TaperClass, 2, 1.1f, 0.0f);
	SetSourceCount(17, 46);
	Test.TestEqual(TEXT("the older fragment cannot take selection after the second acknowledgement"), Worker.SelectedObjectId, Source);
	DescribeAt(SecondDrop, TaperClass, 2, 1.1f, 0.0f);
	Test.TestEqual(TEXT("ambiguous drops leave selection alone"), Worker.SelectedObjectId, Source);

	constexpr uint32 GroundMergeSource = 0x80001012;
	constexpr uint32 GroundMergeTarget = 0x80001013;
	Place(GroundMergeTarget, Player);
	Describe(GroundMergeTarget, TaperClass, 7);
	DescribeAt(GroundMergeSource, TaperClass, 7, 1.1f, 0.0f);
	Worker.SetSelection(GroundMergeSource);
	AcCore::FInventoryIntent MergeGround{};
	MergeGround.Kind = AcCore::EInventoryIntent::MergeFromGround;
	MergeGround.ItemId = GroundMergeSource;
	MergeGround.TargetId = GroundMergeTarget;
	MergeGround.Quantity = 3;
	Worker.SendInventory(FAcNativeInventoryCommand{MergeGround, ++InventoryRequestId}, 5.0);
	Test.TestEqual(TEXT("the ground merge reaches the transport"), Worker.LastActionSequence.load(), 6u);
	Test.TestEqual(TEXT("a submitted ground merge selects the chosen stack"), Worker.SelectedObjectId, GroundMergeTarget);
	SetCount(GroundMergeSource, 1, 4);
	SetCount(Source, 18, 49);
	Test.TestEqual(TEXT("the ground decrement and another stack's increase leave the merge pending"),
		Worker.PendingInventoryRequestId, InventoryRequestId);
	SetCount(GroundMergeTarget, 1, 10);
	Test.TestEqual(TEXT("the exact target's count completes the request"),
		Worker.InventoryResult.RequestId, InventoryRequestId);
	Test.TestEqual(TEXT("both authoritative counts mark success"), Worker.InventoryResult.State,
		static_cast<uint32>(AC_INVENTORY_OPERATION_SUCCEEDED));

	MergeGround.Quantity = 4;
	Worker.SendInventory(FAcNativeInventoryCommand{MergeGround, ++InventoryRequestId}, 5.0);
	SetCount(GroundMergeTarget, 2, 14);
	Test.TestEqual(TEXT("the merge stays pending if the target update arrives first"),
		Worker.PendingInventoryRequestId, InventoryRequestId);
	const uint32 GroundMergeInstance =
		Worker.WorldState.GetObjects().at(GroundMergeSource).Description.Physics.Timestamps[8];
	Inbound({AcCore::DeleteObjectMessageType, GroundMergeSource, GroundMergeInstance});
	Test.TestEqual(TEXT("the exact ground source removal completes a full merge"),
		Worker.InventoryResult.RequestId, InventoryRequestId);
	Test.TestEqual(TEXT("the full merge succeeds"), Worker.InventoryResult.State,
		static_cast<uint32>(AC_INVENTORY_OPERATION_SUCCEEDED));

	return VerifyExternalPartialWithdrawal(Test, Worker, Player, Sequence, InventoryRequestId, GroundMergeTarget) &&
		VerifyUnconfirmedMerges(Test, Worker, Player, Sequence, InventoryRequestId) &&
		FAcNativeInventoryPresentationFixture::Verify(Test, Worker, Player, Sequence, InventoryRequestId);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeInventoryStackSelectionTest>::VerifyExternalPartialWithdrawal(
	FAutomationTestBase& Test, FAcNativeSessionWorker& Worker, uint32 Player, uint32& Sequence,
	uint64& InventoryRequestId, uint32 UnrelatedStack)
{
	constexpr uint32 Chest = 0x80001020;
	constexpr uint32 ExternalStack = 0x80001021;
	constexpr uint32 CarriedStack = 0x80001022;
	constexpr uint32 ArrowClass = 300;
	const auto Inbound = [&](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	};
	const auto DescribeArrow = [&](uint32 ItemId, uint32 Count)
	{
		Inbound({AcCore::CreateObjectMessageType, ItemId, 0x11, 0, 0, 0, 0, 0, 0, 1,
			0x3008, 0, ArrowClass, 0, 0, Count, (50u << 16) | Count});
	};
	const auto SetCount = [&](uint32 ItemId, uint8 Stamp, uint32 Count)
	{
		ApplyCount(Worker, ItemId, Stamp, Count);
	};
	Inbound({AcCore::CreateObjectMessageType, Chest, 0x11, 0, 0, 0, 0, 0, 0, 0,
		6, 0, 0x10220000u | 143u, 0x200, 5, 0xFFFF});
	uint32 LeftId = 0;
	Worker.ExternalContainer.BeginUse(Worker.WorldState, Chest, false, 8.0, LeftId);
	Inbound({0xF7B0, Player, ++Sequence, 0x0196, Chest, 1, ExternalStack, 0});
	DescribeArrow(ExternalStack, 7);
	Inbound({0xF7B0, Player, ++Sequence, 0x0022, CarriedStack, Player, 0, 0});
	DescribeArrow(CarriedStack, 10);
	Test.TestEqual(TEXT("the exact external source is in the open chest"), Worker.ExternalContainer.GetOpenId(), Chest);
	const auto StartPartialWithdrawal = [&](uint32 Amount)
	{
		Worker.SetSelection(ExternalStack);
		AcCore::FInventoryIntent Take{};
		Take.Kind = AcCore::EInventoryIntent::SplitToContainer;
		Take.ItemId = ExternalStack;
		Take.DestinationId = Player;
		Take.Quantity = Amount;
		Worker.SendInventory({Take, ++InventoryRequestId}, 5.0);
		const auto* Merge = std::get_if<AcCore::FStackMerge>(&Worker.PendingInventory.Payload);
		return Test.TestTrue(TEXT("the partial withdrawal names the existing carried stack"),
			Merge && Merge->SourceId == ExternalStack && Merge->DestinationId == CarriedStack);
	};
	if (!StartPartialWithdrawal(3))
	{
		return false;
	}
	SetCount(ExternalStack, 1, 4);
	SetCount(UnrelatedStack, 3, 17);
	Test.TestEqual(TEXT("the external decrement and another stack's increase leave the source selected"),
		Worker.SelectedObjectId, ExternalStack);
	SetCount(CarriedStack, 1, 13);
	Test.TestEqual(TEXT("the exact target increase selects the carried survivor"), Worker.SelectedObjectId, CarriedStack);
	Test.TestEqual(TEXT("the external remainder becomes previous"), Worker.PreviousSelectedObjectId, ExternalStack);

	if (!StartPartialWithdrawal(1))
	{
		return false;
	}
	SetCount(CarriedStack, 2, 14);
	Test.TestEqual(TEXT("a target-first acknowledgement waits for the source"), Worker.SelectedObjectId, ExternalStack);
	SetCount(ExternalStack, 2, 3);
	Test.TestEqual(TEXT("the source decrement completes a target-first merge"), Worker.SelectedObjectId, CarriedStack);

	if (!StartPartialWithdrawal(1))
	{
		return false;
	}
	SetCount(ExternalStack, 3, 2);
	Worker.SetSelection(UnrelatedStack);
	SetCount(CarriedStack, 3, 15);
	Test.TestEqual(TEXT("a newer explicit selection survives the delayed target update"), Worker.SelectedObjectId, UnrelatedStack);

	if (!StartPartialWithdrawal(1))
	{
		return false;
	}
	Inbound({0xF7B0, Player, ++Sequence, 0x00A0, ExternalStack, 7});
	SetCount(ExternalStack, 4, 1);
	SetCount(CarriedStack, 4, 16);
	Test.TestEqual(TEXT("a refused external merge cannot select the target"), Worker.SelectedObjectId, ExternalStack);

	Inbound({0xF7B0, Player, ++Sequence, 0x0052, Chest});

	return true;
}

void TAcNativeSessionWorkerTestAccess<FAcNativeInventoryStackSelectionTest>::DeleteObject(
	FAcNativeSessionWorker& Worker, uint32 ItemId)
{
	const uint32 Words[] = {AcCore::DeleteObjectMessageType, ItemId,
		Worker.WorldState.GetObjects().at(ItemId).Description.Physics.Timestamps[8]};
	Worker.HandleMessage(reinterpret_cast<const uint8*>(Words), sizeof(Words), 0, 5.0);
}

uint32 TAcNativeSessionWorkerTestAccess<FAcNativeInventoryStackSelectionTest>::PumpResult(
	FAcNativeSessionWorker& Worker, uint64 RequestId)
{
	Worker.ExpireInventory(5.0);
	FAcNativeInventoryResult Result{};
	return Worker.TakeInventoryResult(Result) && Result.RequestId == RequestId ? Result.State : 0;
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeInventoryStackSelectionTest>::VerifyUnconfirmedMerges(
	FAutomationTestBase& Test, FAcNativeSessionWorker& Worker, uint32 Player, uint32& Sequence, uint64& InventoryRequestId)
{
	// #10238: a Classic Dereth server changes the count and deletes the ground stack, and confirms nothing.
	constexpr uint32 LeadClass = 690;
	constexpr uint32 Carried = 0x80001030;
	constexpr uint32 Succeeded = AC_INVENTORY_OPERATION_SUCCEEDED;
	const auto Inbound = [&](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	};
	const auto Describe = [&](uint32 ItemId, uint32 Count)
	{
		Inbound({AcCore::CreateObjectMessageType, ItemId, 0x11, 0, 0, 0, 0, 0, 0, 1,
			0x3008, 0, LeadClass, 0, 0, Count, (50u << 16) | Count});
	};
	const auto PickUp = [&](uint32 ItemId, uint32 Count)
	{
		Describe(ItemId, Count);
		Worker.SetSelection(ItemId);
		Worker.SendInventory({{AcCore::EInventoryIntent::PickUp, ItemId}, ++InventoryRequestId}, 5.0);
		return Test.TestTrue(TEXT("a stack that fits is picked up as a merge"),
			Worker.PendingInventory.Type == AcCore::EInventoryActionType::MergeStacks);
	};
	const auto Pump = [&]() { return PumpResult(Worker, InventoryRequestId); };
	Pump(); // Drain what the earlier cases left.
	Inbound({0xF7B0, Player, ++Sequence, 0x0022, Carried, Player, 0, 0});
	Describe(Carried, 10);

	constexpr uint32 Merged = 0x80001032;
	if (!PickUp(Merged, 5))
	{
		return false;
	}
	ApplyCount(Worker, Carried, 1, 15);
	Test.TestEqual(TEXT("a grown stack alone does not finish the pick-up"), Pump(), 0u);
	DeleteObject(Worker, Merged);
	Test.TestEqual(TEXT("the merged stack's deletion finishes it"), Pump(), Succeeded);
	Test.TestEqual(TEXT("and selects the carried stack"), Worker.SelectedObjectId, Carried);

	constexpr uint32 DeletedFirst = 0x80001033;
	if (!PickUp(DeletedFirst, 5))
	{
		return false;
	}
	DeleteObject(Worker, DeletedFirst);
	Test.TestEqual(TEXT("a deletion alone does not finish the pick-up"), Pump(), 0u);
	Test.TestEqual(TEXT("and leaves nothing selected yet"), Worker.SelectedObjectId, 0u);
	ApplyCount(Worker, Carried, 2, 20);
	Test.TestEqual(TEXT("the carried stack's count finishes it"), Pump(), Succeeded);
	Test.TestEqual(TEXT("and selects the carried stack then"), Worker.SelectedObjectId, Carried);

	constexpr uint32 ChosenMeanwhile = 0x80001036;
	constexpr uint32 Other = 0x80001037;
	Describe(Other, 1);
	if (!PickUp(ChosenMeanwhile, 5))
	{
		return false;
	}
	DeleteObject(Worker, ChosenMeanwhile);
	Worker.SetSelection(Other);
	ApplyCount(Worker, Carried, 3, 25);
	Test.TestEqual(TEXT("the count finishes a pick-up the player has moved on from"), Pump(), Succeeded);
	Test.TestEqual(TEXT("and keeps the newer selection"), Worker.SelectedObjectId, Other);

	constexpr uint32 Stolen = 0x80001034;
	if (!PickUp(Stolen, 5))
	{
		return false;
	}
	DeleteObject(Worker, Stolen);
	Inbound({0xF7B0, Player, ++Sequence, 0x00A0, Stolen, 7});
	Test.TestEqual(TEXT("a stack someone else took fails on the server's refusal"), Pump(),
		static_cast<uint32>(AC_INVENTORY_OPERATION_FAILED));
	Test.TestEqual(TEXT("and leaves nothing selected"), Worker.SelectedObjectId, 0u);

	constexpr uint32 Confirmed = 0x80001035;
	if (!PickUp(Confirmed, 5))
	{
		return false;
	}
	ApplyCount(Worker, Carried, 4, 30);
	Inbound({0x0024, Confirmed});
	Test.TestEqual(TEXT("a server that confirms finishes the pick-up"), Pump(), Succeeded);
	Test.TestEqual(TEXT("and only once"), Pump(), 0u);
	Test.TestEqual(TEXT("and selects the carried stack"), Worker.SelectedObjectId, Carried);
	return true;
}

bool FAcNativeInventoryPresentationFixture::Verify(FAutomationTestBase& Test, FAcNativeSessionWorker& Worker,
	uint32 Player, uint32& Sequence, uint64& InventoryRequestId)
{
	const auto Inbound = [&Worker](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 10.0);
	};
	const auto Place = [&](uint32 ItemId, uint32 Container)
	{
		Inbound({0xF7B0, Player, ++Sequence, 0x0022, ItemId, Container, 0, 0});
	};
	const auto DescribeSingle = [&](uint32 ItemId)
	{
		Inbound({AcCore::CreateObjectMessageType, ItemId, 0x11, 0, 0, 0, 0, 0, 0, 1,
			0x3008, 0, 365, 0, 0, 1, 0x10001});
	};
	constexpr uint32 CarriedSack = 0x8000101A;
	Inbound({AcCore::CreateObjectMessageType, CarriedSack, 0x11, 0, 0, 0, 0, 0, 0, 1,
		2, 0, 166, 0x200, 1, 8});
	Inbound({0xF7B0, Player, ++Sequence, 0x0022, CarriedSack, Player, 0, 1});
	using AcCore::EInventoryIntent;
	using AcCore::EInventoryPresentation;
	Worker.GameplayCommands.Open();
	const auto QueueUse = [&](uint32 ItemId, EInventoryPresentation Presentation)
	{
		Worker.SetSelection(ItemId);
		AcCore::FInventoryIntent Intent{EInventoryIntent::Use, ItemId};
		Intent.Presentation = Presentation;
		Intent.OpenPackId = CarriedSack;
		return Test.TestTrue(TEXT("the selected item use queues"),
			Worker.RequestInventory(Intent, ++InventoryRequestId) == EAcNativeGameplayResult::Queued);
	};
	const auto SendNextInventory = [&](double Now)
	{
		FAcNativeGameplayCommand Queued;
		if (!Test.TestTrue(TEXT("the queued inventory command is available"), Worker.GameplayCommands.Dequeue(Queued)))
		{
			return false;
		}
		const FAcNativeInventoryCommand* Inventory = std::get_if<FAcNativeInventoryCommand>(&Queued);
		if (!Test.TestNotNull(TEXT("the queued command is an inventory request"), Inventory))
		{
			return false;
		}
		Worker.SendInventory(*Inventory, Now);
		return true;
	};

	constexpr uint32 ToolbarItem = 0x80001014;
	constexpr uint32 ShortcutItem = 0x80001015;
	constexpr uint32 ReselectedItem = 0x80001016;
	constexpr uint32 RefusedItem = 0x80001017;
	DescribeSingle(ToolbarItem);
	DescribeSingle(ShortcutItem);
	DescribeSingle(ReselectedItem);
	DescribeSingle(RefusedItem);
	if (!QueueUse(ToolbarItem, EInventoryPresentation::OriginalViewToolbarUse) || !SendNextInventory(6.0))
	{
		return false;
	}
	const AcCore::FPutInContainer* ToolbarPickup = std::get_if<AcCore::FPutInContainer>(&Worker.PendingInventory.Payload);
	Test.TestTrue(TEXT("the toolbar Use sends the pickup to the open carried Sack"),
		ToolbarPickup && ToolbarPickup->ItemId == ToolbarItem && ToolbarPickup->ContainerId == CarriedSack);
	const uint32 ToolbarRevision = Worker.SelectionIdentityRevision;
	Test.TestTrue(TEXT("the pickup tracks the selected item's input revision"),
		Worker.PendingToolbarSelectionRevision && *Worker.PendingToolbarSelectionRevision == ToolbarRevision);
	Place(0x80001019, CarriedSack);
	Test.TestEqual(TEXT("an unrelated placement leaves the toolbar pickup selected"), Worker.SelectedObjectId, ToolbarItem);
	Test.TestEqual(TEXT("the unrelated placement preserves the selection identity"),
		Worker.SelectionIdentityRevision, ToolbarRevision);
	Place(ToolbarItem, CarriedSack);
	Test.TestTrue(TEXT("the exact pickup completes the pending request"), Worker.InventoryResult.RequestId == InventoryRequestId &&
		Worker.InventoryResult.State == AC_INVENTORY_OPERATION_SUCCEEDED);
	Test.TestEqual(TEXT("a confirmed toolbar ground pickup clears selection"), Worker.SelectedObjectId, 0u);

	if (!QueueUse(ShortcutItem, EInventoryPresentation::Default) || !SendNextInventory(7.0))
	{
		return false;
	}
	Place(ShortcutItem, CarriedSack);
	Test.TestEqual(TEXT("ordinary Use keeps the placed item selected"), Worker.SelectedObjectId, ShortcutItem);

	if (!QueueUse(ReselectedItem, EInventoryPresentation::OriginalViewToolbarUse))
	{
		return false;
	}
	Worker.SetSelection(ShortcutItem);
	Worker.SetSelection(ReselectedItem);
	if (!SendNextInventory(8.0))
	{
		return false;
	}
	Place(ReselectedItem, CarriedSack);
	Test.TestEqual(TEXT("the placement respects a newer selection of the same item"), Worker.SelectedObjectId, ReselectedItem);

	if (!QueueUse(RefusedItem, EInventoryPresentation::OriginalViewToolbarUse) || !SendNextInventory(9.0))
	{
		return false;
	}
	Inbound({0xF7B0, Player, ++Sequence, 0x00A0, RefusedItem, 7});
	Test.TestEqual(TEXT("refused pickup keeps the ground item selected"), Worker.SelectedObjectId, RefusedItem);

	constexpr uint32 Sack = 0x80001018;
	// Capacity (8) followed by direct world use (0x20).
	Inbound({AcCore::CreateObjectMessageType, Sack, 0x11, 0, 0, 0, 0, 0, 0, 1,
		0x12, 0x61530004, 0x00006B63, 166, 0x200, 1, 0x2008, 0});
	const auto CountSackUseNotices = [&Worker]()
	{
		int32 Count = 0;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			const FAcNativeGameplayText* Notice = std::get_if<FAcNativeGameplayText>(&Event.Payload);
			if (Notice && Notice->Text == TEXT("Using the Sack") && Notice->ChatType == 26)
			{
				++Count;
			}
		}
		return Count;
	};
	if (!QueueUse(Sack, EInventoryPresentation::Default) || !SendNextInventory(10.0))
	{
		return false;
	}
	Inbound({0xF7B0, Player, ++Sequence, 0x196, Sack, 0});
	Test.TestEqual(TEXT("the ordinary ground Sack use opens it and announces once"), CountSackUseNotices(), 1);
	Test.TestEqual(TEXT("the exact Sack is open"), Worker.ExternalContainer.GetOpenId(), Sack);

	AcCore::FInventoryIntent Close{EInventoryIntent::CloseContainer, Sack};
	Close.Presentation = EInventoryPresentation::OriginalViewExternalClose;
	Worker.SendInventory({Close, ++InventoryRequestId}, 11.0);
	Test.TestEqual(TEXT("the accepted Original View close announces one more use"), CountSackUseNotices(), 2);
	Inbound({0xF7B0, Player, ++Sequence, 0x52, Sack});
	Test.TestEqual(TEXT("the close reply cannot duplicate the notice"), CountSackUseNotices(), 2);
	Test.TestEqual(TEXT("the close reply clears the active container"), Worker.ExternalContainer.GetOpenId(), 0u);
	Worker.SendInventory({Close, ++InventoryRequestId}, 12.0);
	Test.TestEqual(TEXT("a refused close cannot announce another use"), CountSackUseNotices(), 2);
	return true;
}

#endif
