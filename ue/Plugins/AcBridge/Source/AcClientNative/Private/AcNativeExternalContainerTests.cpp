#include "AcNativeExternalContainer.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcShadowState.h"
#include "AcNativeDecalSessionTestAccess.h"
#include "AcNativeInventory.h"
#include "Misc/AutomationTest.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeExternalContainerTest,
	"Mattekar.NativeCore.Gameplay.ExternalContainer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeExternalContainerTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Root = 0x80002000;
	constexpr uint32 OtherRoot = 0x80002001;
	constexpr uint32 Pack = 0x80002002;
	constexpr uint32 Stored = 0x80002003;
	constexpr uint32 First = 0x80002006;
	constexpr uint32 Second = 0x80002004;
	constexpr uint32 Nested = 0x80002005;
	constexpr uint32 StorageClassId = 143;
	AcCore::FShadowState World;
	FAcNativeExternalContainer Session;
	Session.SetHouseStorageClassId(StorageClassId);
	AcCore::FInboundMessage Message{};
	uint32 InventoryRevision = 0;
	uint32 Revision = 0;
	uint32 LeftId = 0;
	const TUniquePtr<AcExternalContainerSnapshot> Snapshot = MakeUnique<AcExternalContainerSnapshot>();
	const AcExternalContainerSnapshotHeader& Header = Snapshot->header;
	const auto Apply = [this, &World, &Session, &Message, &InventoryRevision](std::initializer_list<uint32> Words)
	{
		if (TestTrue(TEXT("the fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.begin()),
			Words.size() * sizeof(uint32), Message) == AcCore::EInboundDecode::Decoded))
		{
			Session.Observe(World, Message);
			++InventoryRevision;
		}
	};
	const auto Copy = [&]() { return Session.Copy(World, InventoryRevision, Revision, *Snapshot); };
	const auto CreateItem = [&](uint32 Id)
	{
		Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10000001, 0x100, 0});
	};
	Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x16, 0, 0, 0x10, 8, 0x00010178, 0});
	for (const uint32 Id : {Root, OtherRoot})
	{
		const uint32 ClassId = Id == Root ? StorageClassId : StorageClassId + 1;
		Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0x10220000u | ClassId, 0x200, 5, 0xFFFF});
	}
	Apply({0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 10});
	Apply({0xF7B0, Player, 2, 0x22, Pack, Player, 0, 1});
	Session.BeginUse(World, Pack, false, 5.0, LeftId);
	Apply({0xF7B0, Player, 3, 0x196, Pack, 0});
	TestTrue(TEXT("an owned pack stays in the player inventory"), Copy() && !Header.external_flags);

	Session.BeginUse(World, Root, false, 5.0, LeftId);
	TestTrue(TEXT("the sent ground use exposes only an approach"), Copy() &&
		Header.external_flags == AC_EXTERNAL_CONTAINER_OPENING && Header.requested_iid == Root && !Header.flags);
	const uint32 OpenGeneration = Header.session_generation;
	Apply({0xF7B0, Player + 1, 4, 0x196, Root, 0});
	Apply({0xF7B0, Player, 5, 0x196, OtherRoot, 0});
	Apply({0xF7B0, Player, 6, 0x1C7, 0});
	TestFalse(TEXT("foreign lists and successful UseDone leave the approach pending"), Copy());
	Apply({0xF7B0, Player, 7, 0x196, Root, 3, First, 0, Pack, 1, Second, 0});
	Apply({0xF7B0, Player, 8, 0x196, Pack, 1, Nested, 0});
	TestTrue(TEXT("ViewContents opens but missing descriptions leave the graph incomplete"), Copy() &&
		Header.flags == (AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE) &&
		Header.session_generation == OpenGeneration && Header.node_count == 4);
	CreateItem(First);
	CreateItem(Second);
	CreateItem(Nested);
	if (TestTrue(TEXT("late descriptions complete the same session"), Copy() && Header.node_count == 4))
	{
		TestEqual(TEXT("unlimited item capacity"), Header.item_capacity, MAX_uint32);
		TestEqual(TEXT("unlimited pack capacity"), Header.container_capacity, MAX_uint32);
		TestEqual(TEXT("root icon data id"), Header.base_icon_did, 0x06001022u);
		TestEqual(TEXT("root weenie class"), Header.wcid, StorageClassId);
		TestEqual(TEXT("the resolved class marks house storage"), Header.external_flags,
			static_cast<uint32>(AC_EXTERNAL_CONTAINER_ACTIVE | AC_EXTERNAL_CONTAINER_HOUSE_STORAGE));
		TestEqual(TEXT("direct slots in the two namespaces"), Header.direct_count, 3u);
		TestEqual(TEXT("recursive slot count"), Header.recursive_count, 1u);
		TestTrue(TEXT("wire order wins over iid order"), Snapshot->nodes[0].iid == First &&
			Snapshot->nodes[1].iid == Second && Snapshot->nodes[1].ordinal == 1);
		TestTrue(TEXT("packs have their own ordinals and children"), Snapshot->nodes[2].iid == Pack &&
			Snapshot->nodes[2].slot_kind == AC_INVENTORY_SLOT_CONTAINER && Snapshot->nodes[2].ordinal == 0 &&
			Snapshot->nodes[3].iid == Nested && Snapshot->nodes[3].parent_iid == Pack &&
			Snapshot->nodes[3].parent_kind == AC_INVENTORY_PARENT_CONTAINER && Snapshot->nodes[3].depth == 1);
		TestTrue(TEXT("the first complete snapshot keeps its root and session"),
			(Header.flags & AC_INVENTORY_SNAPSHOT_COMPLETE) && Header.root_iid == Root &&
			Header.session_generation == OpenGeneration);
	}
	CreateItem(0x80003000);
	TestFalse(TEXT("an unrelated world update does not republish the pane"), Copy());
	const auto Take = AcCore::PlanInventoryAction(World, {AcCore::EInventoryIntent::PickUp, First}, Session.GetOpenId());
	TestTrue(TEXT("preferred Take routes the external item to the player"), Take.Type == AcCore::EInventoryActionType::PutInContainer);
	Apply({0xF7B0, Player, 9, 0x22, First, Player, 0, 0});
	TestTrue(TEXT("the Take shrinks the same session and closes the ordinal gap"), Copy() &&
		Header.session_generation == OpenGeneration && Header.node_count == 3 &&
		Snapshot->nodes[0].iid == Second && Snapshot->nodes[0].ordinal == 0);
	CreateItem(Stored);
	Apply({0xF7B0, Player, 10, 0x22, Stored, Root, 1, 0});
	TestTrue(TEXT("Store reuses the last item ordinal without reordering the prior item or pack"), Copy() &&
		Header.node_count == 4 && Snapshot->nodes[0].iid == Second && Snapshot->nodes[1].iid == Stored &&
		Snapshot->nodes[1].ordinal == 1 && Snapshot->nodes[2].iid == Pack && Snapshot->nodes[2].ordinal == 0);

	const auto Close = AcCore::PlanInventoryAction(World, {AcCore::EInventoryIntent::CloseContainer, Root}, Session.GetOpenId());
	TestTrue(TEXT("Close uses the same root again"), Close.Type == AcCore::EInventoryActionType::Use);
	Session.BeginUse(World, Root, true, 7.0, LeftId);
	Apply({0xF7B0, Player, 11, 0x1C7, 0});
	TestFalse(TEXT("successful UseDone does not confirm a close"),
		AcMatchNativeInventoryResponse(Message, Player, Root, Close, true).bComplete);
	Apply({0xF7B0, Player, 12, 0x52, Root});
	TestTrue(TEXT("only a matching close notice confirms Close"),
		AcMatchNativeInventoryResponse(Message, Player, Root, Close, true).bComplete);
	TestTrue(TEXT("the user close is terminal for its session"), Copy() &&
		Header.close_reason == AC_EXTERNAL_CLOSE_USER && Header.root_iid == Root && !Header.node_count &&
		Header.session_generation == OpenGeneration);

	Session.BeginUse(World, Root, false, 6.0, LeftId);
	Apply({0xF7B0, Player, 13, 0x196, Root, 0});
	Session.BeginUse(World, OtherRoot, false, 7.0, LeftId);
	TestTrue(TEXT("using another container closes the open one, and the server hears of it"),
		!Session.GetOpenId() && Session.IsOpening() && LeftId == Root);
	Session.BeginUse(World, OtherRoot, false, 7.0, LeftId);
	TestEqual(TEXT("using the one being walked to again ends nothing"), LeftId, 0u);
	Apply({0xF7B0, Player, 14, 0x196, OtherRoot, 0});
	TestTrue(TEXT("an unrelated error keeps it"), !Session.IsEndedBy(World, Message) &&
		(Apply({0xF7B0, Player, 14, 0x1C7, 0x1D}), !Session.IsEndedBy(World, Message)));
	Apply({0xF7B0, Player + 1, 14, 0x028A, 0x39});
	TestFalse(TEXT("another object's error keeps it"), Session.IsEndedBy(World, Message));
	Apply({0xF7B0, Player, 14, 0x028A, 0x39});
	TestTrue(TEXT("a failed walk ends it"), Session.IsEndedBy(World, Message));
	Apply({0xF7B0, Player, 15, 0x52, Root});
	TestTrue(TEXT("the old close cannot clear the new empty root"), Copy() && Header.root_iid == OtherRoot &&
		Header.session_generation > OpenGeneration && Header.external_flags == AC_EXTERNAL_CONTAINER_ACTIVE &&
		(Header.flags & AC_INVENTORY_SNAPSHOT_COMPLETE) && !Header.node_count);
	Apply({0xF7B0, Player, 16, 0x52, OtherRoot});
	TestTrue(TEXT("a server close ends its own session"), Copy() && Header.close_reason == AC_EXTERNAL_CLOSE_SERVER);
	Session.BeginUse(World, Root, false, 8.0, LeftId);
	Session.ExpireOpen(8.0);
	Apply({0xF7B0, Player, 17, 0x196, Root, 0});
	TestTrue(TEXT("an expired approach cannot reopen from an old list"), Copy() && !Header.external_flags);

	// #6481: walking out of range closes the window and owes the server the end of the viewing, unless the player's
	// own close already sent it.
	Session.BeginUse(World, OtherRoot, false, 9.0, LeftId);
	Apply({0xF7B0, Player, 18, 0x196, OtherRoot, 0});
	TestTrue(TEXT("a range close tells the server"), Session.CloseForRange());
	TestTrue(TEXT("and ends the session for range"), Copy() && Header.close_reason == AC_EXTERNAL_CLOSE_RANGE);
	Session.BeginUse(World, OtherRoot, false, 10.0, LeftId);
	Apply({0xF7B0, Player, 19, 0x196, OtherRoot, 0});
	Session.BeginUse(World, OtherRoot, true, 11.0, LeftId);
	TestFalse(TEXT("a range close during the player's own close sends nothing more"), Session.CloseForRange());
	TestTrue(TEXT("but still closes"), Copy() && !Session.GetOpenId() && Header.close_reason == AC_EXTERNAL_CLOSE_RANGE);
	return true;
}

class FAcNativeContainerRangeCloseTest;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeContainerRangeCloseTest>
{
	static bool Run(FAutomationTestBase& Test);
};

// #9569: the player used an NPC, a door or another corpse and is being walked there when the open corpse goes out of
// range. A second Use would cancel that walk on the server; the end of the viewing must not be one.
bool TAcNativeSessionWorkerTestAccess<FAcNativeContainerRangeCloseTest>::Run(FAutomationTestBase& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	constexpr uint32 Root = 0x80002000;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("the loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	const double Now = FPlatformTime::Seconds();
	const auto Inbound = [&](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, Now);
	};
	Inbound({AcCore::CreatePlayerMessageType, Fixture::Player});
	Inbound({0xF745, Root, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0x1022008Fu, 0x200, 5, 0xFFFF});
	uint32 LeftId = 0;
	Worker.ExternalContainer.BeginUse(Worker.WorldState, Root, false, Now + 15.0, LeftId);
	Inbound({0xF7B0, Fixture::Player, 1, 0x196, Root, 0});
	Test.TestEqual(TEXT("the container is open"), Worker.ExternalContainer.GetOpenId(), Root);
	Worker.TickApproachRanges(Now);
	Worker.TickApproachRanges(Now + 1.5);
	Test.TestEqual(TEXT("out of range, the window closes"), Worker.ExternalContainer.GetOpenId(), 0u);
	const uint32 Expected[] = {0xF7B1, Worker.LastActionSequence.load(), 0x0195, Root};
	uint8 Datagram[512]{};
	int32 Read = 0;
	return Test.TestTrue(TEXT("and the server hears only that the viewing ended"),
		Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
		&& Session.Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
		&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeContainerRangeCloseTest,
	"Mattekar.NativeCore.Gameplay.ContainerRangeClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeContainerRangeCloseTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeContainerRangeCloseTest>::Run(*this);
}

class FAcNativeContainerVendorTest;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeContainerVendorTest>
{
	static bool Run(FAutomationTestBase& Test);
};

// #9637: retail shows a vendor or a container outside the pack, never both. Using the container closes the vendor;
// a vendor's list closes the container and tells the server.
bool TAcNativeSessionWorkerTestAccess<FAcNativeContainerVendorTest>::Run(FAutomationTestBase& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	constexpr uint32 Root = 0x80002000;
	constexpr uint32 Pack = 0x80002002;
	constexpr uint32 NextRoot = 0x80002003;
	constexpr uint32 Locked = 0x80002004;
	constexpr uint32 VendorId = 0x70001234;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("the loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	const double Now = FPlatformTime::Seconds();
	const auto Inbound = [&](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, Now);
	};
	const auto OpenVendor = [&](uint32 Sequence)
	{
		Inbound({0xF7B0, Fixture::Player, Sequence, 0x62, VendorId, 1, 0, 25000, 1, 0x3F800000, 0x3F800000, 0, 0, 0, 0});
	};
	const auto Use = [&](uint32 ItemId)
	{
		Worker.PendingInventory = {AcCore::EInventoryRefusal::None, AcCore::EInventoryActionType::Use, ItemId};
		return Worker.SendInventoryDecision(ItemId, Now, true);
	};
	const auto LastSent = [&](std::initializer_list<uint32> Words)
	{
		uint8 Datagram[512]{};
		int32 Read = 0;
		int32 Last = 0;
		uint8 Kept[512]{};
		while (Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(200)) &&
			Session.Peer->Recv(Datagram, sizeof(Datagram), Read))
		{
			Last = Read;
			FMemory::Memcpy(Kept, Datagram, Read);
		}
		const int32 Size = static_cast<int32>(Words.size() * sizeof(uint32));
		return Last >= Size && FMemory::Memcmp(Kept + Last - Size, Words.begin(), Size) == 0;
	};
	Inbound({AcCore::CreatePlayerMessageType, Fixture::Player});
	Inbound({0xF745, Root, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0x1022008Fu, 0x200, 5, 0xFFFF});
	Inbound({0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 10});
	Inbound({0xF7B0, Fixture::Player, 1, 0x22, Pack, Fixture::Player, 0, 1});
	OpenVendor(2);
	Test.TestEqual(TEXT("the vendor is open"), Worker.Vendor.Id, VendorId);
	Use(Pack);
	Test.TestEqual(TEXT("the player's own pack keeps the vendor"), Worker.Vendor.Id, VendorId);
	Test.TestTrue(TEXT("a use of a container outside is sent"), Use(Root));
	Test.TestTrue(TEXT("and closes the vendor"), !Worker.Vendor.Id && !Worker.WorldState.GetVendor()
		&& Worker.Vendor.CloseReason == AC_VENDOR_CLOSE_USER);
	Inbound({0xF7B0, Fixture::Player, 3, 0x196, Root, 0});
	Test.TestEqual(TEXT("the container opens"), Worker.ExternalContainer.GetOpenId(), Root);
	OpenVendor(4);
	Test.TestTrue(TEXT("a vendor's list closes the container"),
		!Worker.ExternalContainer.GetOpenId() && Worker.Vendor.Id == VendorId);
	Test.TestTrue(TEXT("and the server hears that the viewing ended"),
		LastSent({0xF7B1, Worker.LastActionSequence.load(), 0x0195, Root}));
	const uint32 Sequence = Worker.LastActionSequence.load();
	OpenVendor(5);
	Test.TestEqual(TEXT("a vendor's next list has nothing left to close"), Worker.LastActionSequence.load(), Sequence);
	Use(Root);
	OpenVendor(6);
	Inbound({0xF7B0, Fixture::Player, 7, 0x196, Root, 0});
	Test.TestTrue(TEXT("a vendor's list ends the walk to a container too"),
		!Worker.ExternalContainer.GetOpenId() && !Worker.ExternalContainer.IsOpening() && Worker.Vendor.Id == VendorId);

	// Another container used while one is open: the first closes at the use and the server hears of it
	// after the Use, as in retail (UseEvent 0x589B90, then UsingItem 0x589BAE).
	Inbound({0xF745, NextRoot, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0x1022008Fu, 0x200, 5, 0xFFFF});
	Use(Root);
	Inbound({0xF7B0, Fixture::Player, 8, 0x196, Root, 0});
	Use(NextRoot);
	Test.TestTrue(TEXT("the first closes and the next is opening"),
		!Worker.ExternalContainer.GetOpenId() && Worker.ExternalContainer.IsOpening());
	Test.TestTrue(TEXT("the server hears that the first is left"),
		LastSent({0xF7B1, Worker.LastActionSequence.load(), 0x0195, Root}));
	OpenVendor(9);
	Test.TestTrue(TEXT("a vendor ends the one still opening"),
		LastSent({0xF7B1, Worker.LastActionSequence.load(), 0x0195, NextRoot}));
	Use(Root);
	Inbound({0xF7B0, Fixture::Player, 10, 0x196, Root, 0});
	Inbound({0xF745, Locked, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0x1022008Fu, 0x200, 4, 0xFFFF});
	Use(Locked);
	Test.TestTrue(TEXT("a locked container sends its Use and leaves the open one open"),
		LastSent({0xF7B1, Worker.LastActionSequence.load(), 0x0036, Locked}) &&
		Worker.ExternalContainer.GetOpenId() == Root);
	uint32 LeftId = 0;
	Worker.ExternalContainer.BeginUse(Worker.WorldState, Root, true, Now, LeftId);
	const uint32 BeforeClose = Worker.LastActionSequence.load();
	OpenVendor(11);
	Test.TestEqual(TEXT("a close already sent is not sent again"), Worker.LastActionSequence.load(), BeforeClose);
	Use(Root);
	Inbound({0xF7B0, Fixture::Player, 12, 0x196, Root, 0});
	Inbound({0xF7B0, Fixture::Player, 13, 0x22, Root, Fixture::Player, 0, 1});
	Test.TestTrue(TEXT("the container itself moved: it closes and the server hears of it"),
		!Worker.ExternalContainer.GetOpenId() &&
		LastSent({0xF7B1, Worker.LastActionSequence.load(), 0x0195, Root}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeContainerVendorTest,
	"Mattekar.NativeCore.Gameplay.ContainerVendor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeContainerVendorTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeContainerVendorTest>::Run(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHouseHookPlacementTest,
	"Mattekar.NativeCore.Gameplay.HouseHookPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeHouseHookPlacementTest::RunTest(const FString& Parameters)
{
	using namespace AcCore;
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Hook = 0x80002000;
	constexpr uint32 Furnishing = 0x80002001;
	constexpr uint32 WrongHookType = 0x80002002;
	constexpr uint32 WrongItemType = 0x80002003;
	constexpr uint32 SecondFurnishing = 0x80002004;
	constexpr uint32 HookFields = (1u << 1) | (1u << 25) | (1u << 28) | (1u << 29);
	constexpr uint32 FurnishingType = 0x80u;
	constexpr uint32 FloorHookType = 0x1u;
	AcCore::FShadowState World;
	FAcNativeExternalContainer External;
	uint32 LeftId = 0;
	FInboundMessage Message{};
	const auto Apply = [this, &World, &External, &Message](std::initializer_list<uint32> Words)
	{
		if (TestTrue(TEXT("the hook fixture decodes"), World.Consume(
			reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message) == EInboundDecode::Decoded))
		{
			External.Observe(World, Message);
		}
	};
	Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x16, 0, 0, 0x10, 8, 0x00010178, 0});
	// The one-byte item capacity precedes the owner, item-type mask, and u16 hook type.
	Apply({0xF745, Hook, 0x11, 0, 0, 0, 0, 0, 0, 0, HookFields, 0, 0, 0x200, 1,
		1u | (Player << 8), (Player >> 24) | (FurnishingType << 8), FloorHookType << 8});
	const auto CreateItem = [&](uint32 Id, uint32 ItemType, uint32 HookType)
	{
		Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 28, 0, 0, ItemType, 0, HookType});
		Apply({0xF7B0, Player, 2, 0x22, Id, Player, Id - Furnishing, 0});
	};
	CreateItem(Furnishing, FurnishingType, FloorHookType);
	CreateItem(WrongHookType, FurnishingType, 0x2);
	CreateItem(WrongItemType, 0x1000, FloorHookType);
	CreateItem(SecondFurnishing, FurnishingType, FloorHookType);
	const auto Plan = [&](uint32 Item)
	{
		return PlanInventoryAction(World, {EInventoryIntent::PlaceOnHook, Item, Hook, Hook}, External.GetOpenId());
	};
	TestTrue(TEXT("placing requires an open hook"), Plan(Furnishing).Refusal == EInventoryRefusal::InvalidDestination);
	External.BeginUse(World, Hook, false, 5.0, LeftId);
	Apply({0xF7B0, Player, 3, 0x196, Hook, 0});
	uint32 Revision = 0;
	const TUniquePtr<AcExternalContainerSnapshot> Snapshot = MakeUnique<AcExternalContainerSnapshot>();
	TestTrue(TEXT("public hook fields identify an open hook without a storage mapping"),
		External.Copy(World, 0, Revision, *Snapshot) &&
		Snapshot->header.external_flags == (AC_EXTERNAL_CONTAINER_ACTIVE | AC_EXTERNAL_CONTAINER_HOUSE_HOOK));
	TestTrue(TEXT("ordinary Move cannot bypass the hook-only placement path"),
		PlanInventoryAction(World, {EInventoryIntent::Move, Furnishing, Hook, Hook}, External.GetOpenId()).Refusal ==
			EInventoryRefusal::Unsupported);
	TestTrue(TEXT("a furnishing must match both hook masks"),
		Plan(WrongHookType).Refusal == EInventoryRefusal::HookIncompatible &&
		Plan(WrongItemType).Refusal == EInventoryRefusal::HookIncompatible);
	const FInventoryDecision Place = Plan(Furnishing);
	const FPutInContainer* Placement = std::get_if<FPutInContainer>(&Place.Payload);
	TestTrue(TEXT("Place selects the open hook and item slot zero"), Place.Type == EInventoryActionType::PutInContainer &&
		Placement && Placement->ItemId == Furnishing && Placement->ContainerId == Hook && Placement->Slot == 0);
	TestTrue(TEXT("planning Place leaves the item owned"), World.IsItemOwned(Furnishing));
	Apply({0xF7B0, Player, 4, 0x22, Furnishing, Hook, 0, 0});
	TestTrue(TEXT("the matching server move confirms Place"), AcMatchNativeInventoryResponse(
		Message, Player, Furnishing, Place, false).bComplete && !World.IsItemOwned(Furnishing));
	TestTrue(TEXT("a second Place cannot overwrite the occupied hook"),
		Plan(SecondFurnishing).Refusal == EInventoryRefusal::ContainerFull);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeInventoryFailureTest,
	"Mattekar.NativeCore.Gameplay.InventoryFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeInventoryFailureTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Item = 0x80002000;
	constexpr uint32 Container = 0x80002001;
	const AcCore::FInventoryDecision Move{AcCore::EInventoryRefusal::None,
		AcCore::EInventoryActionType::PutInContainer, AcCore::FPutInContainer{Item, Container, 0}};
	AcCore::FShadowState World;
	AcCore::FInboundMessage Message{};
	const auto Match = [&](std::initializer_list<uint32> Words)
	{
		TestTrue(TEXT("the server response decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.begin()),
			Words.size() * sizeof(uint32), Message) == AcCore::EInboundDecode::Decoded);
		return AcMatchNativeInventoryResponse(Message, Player, Item, Move, false);
	};
	const FAcNativeInventoryCompletion ZeroFailure = Match({0xF7B0, Player, 1, 0xA0, Item, 0});
	TestTrue(TEXT("InventoryFailure with no numeric detail still fails"),
		ZeroFailure.bComplete && ZeroFailure.HasFailed());
	TestEqual(TEXT("the raw zero server code is preserved"), ZeroFailure.Error, 0u);
	const FAcNativeInventoryCompletion NamedFailure = Match({0xF7B0, Player, 2, 0xA0, Item, 123});
	TestTrue(TEXT("a detailed refusal fails and preserves its code"),
		NamedFailure.bComplete && NamedFailure.HasFailed() && NamedFailure.Error == 123);
	TestFalse(TEXT("another item's refusal does not finish this move"),
		Match({0xF7B0, Player, 3, 0xA0, Item + 1, 0}).bComplete);
	TestTrue(TEXT("a request-wide refusal with no item still fails"),
		Match({0xF7B0, Player, 4, 0xA0, 0, 0}).HasFailed());
	const AcCore::FInventoryDecision Merge{AcCore::EInventoryRefusal::None,
		AcCore::EInventoryActionType::MergeStacks, AcCore::FStackMerge{Item, Item + 2, 1}};
	Match({0xF7B0, Player, 6, 0xA0, Item + 2, 0});
	TestTrue(TEXT("a refusal naming the stack merged into ends the merge"),
		AcMatchNativeInventoryResponse(Message, Player, Item, Merge, false).HasFailed());
	const FAcNativeInventoryCompletion Success = Match({0xF7B0, Player, 5, 0x22, Item, Container, 0, 0});
	TestTrue(TEXT("a matching Put completes successfully"), Success.bComplete && !Success.HasFailed());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeEquippedGiveTest,
	"Mattekar.NativeCore.Gameplay.EquippedGive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7049: ACE answers the give of a whole equipped item with its dequip and then the item's placement in the
// recipient's inventory, never an inventory removal, so the placement must finish the give.
bool FAcNativeEquippedGiveTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Recipient = 0x50005678;
	constexpr uint32 Item = 0x80002000;
	const AcCore::FInventoryDecision Give{AcCore::EInventoryRefusal::None,
		AcCore::EInventoryActionType::Give, AcCore::FGiveItem{Recipient, Item, 2}};
	AcCore::FShadowState World;
	AcCore::FInboundMessage Message{};
	const auto Match = [&](std::initializer_list<uint32> Words)
	{
		TestTrue(TEXT("the server response decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.begin()),
			Words.size() * sizeof(uint32), Message) == AcCore::EInboundDecode::Decoded);
		return AcMatchNativeInventoryResponse(Message, Player, Item, Give, false);
	};
	TestFalse(TEXT("the item placed in another container does not finish the give"),
		Match({0xF7B0, Player, 1, 0x22, Item, Recipient + 1, 0, 0}).bComplete);
	TestFalse(TEXT("another item placed with the recipient does not finish the give"),
		Match({0xF7B0, Player, 2, 0x22, Item + 1, Recipient, 0, 0}).bComplete);
	const FAcNativeInventoryCompletion Placed = Match({0xF7B0, Player, 3, 0x22, Item, Recipient, 0, 0});
	TestTrue(TEXT("the item placed with the recipient finishes the give successfully"),
		Placed.bComplete && !Placed.HasFailed());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUseRefusalTextTest,
	"Mattekar.NativeCore.Gameplay.UseRefusalText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #9712: a use that cannot go says what retail says, naming the object.
bool FAcNativeUseRefusalTextTest::RunTest(const FString& Parameters)
{
	using namespace AcCore;
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Object = 0x80002000;
	constexpr uint32 Useable = 1u << 4;
	constexpr uint32 Capacity = 1u << 1;
	constexpr uint32 CannotPickUp = 0x04;
	constexpr uint32 AttackableFlag = 0x10;
	FShadowState World;
	const auto Apply = [this, &World](std::initializer_list<uint32> Words)
	{
		FInboundMessage Message{};
		TestTrue(TEXT("the fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.begin()),
			Words.size() * sizeof(uint32), Message) == EInboundDecode::Decoded);
	};
	// Named "Orb".
	const auto Describe = [&](uint32 Fields, uint32 ItemType, uint32 Flags, uint32 Field)
	{
		if (World.GetObjects().count(Object))
		{
			Apply({0xF747, Object, 0});
		}
		Apply({0xF745, Object, 0x11, 0, 0, 0, 0, 0, 0, 0, Fields, 0x724F0003, 0x62, 0, ItemType, Flags, Field});
	};
	const auto UseText = [&]()
	{
		return AcNativeInventoryRefusalText(PlanInventoryAction(World, {EInventoryIntent::Use, Object}, 0), World, Object);
	};
	Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x16, 0, 0, 0x10, 8, 0x00010178, 0});
	Describe(Useable, 0x80, CannotPickUp, 1);
	TestEqual(TEXT("a thing with no use"), UseText(), FString(TEXT("The Orb cannot be used")));
	Describe(Useable, 0x80, CannotPickUp, 4);
	TestEqual(TEXT("a thing used only when wielded"), UseText(), FString(TEXT("You must wield the Orb to use it")));
	Describe(Useable, 0x10, AttackableFlag, 1);
	TestEqual(TEXT("a monster, in peace"), UseText(), FString(TEXT("To attack Orb, enter combat mode first")));
	const uint8 Melee[] = {0xCD, 0x02, 0, 0, 1, 0x28, 0, 0, 0, 2, 0, 0, 0};
	FInboundMessage Message{};
	World.Consume(Melee, sizeof(Melee), Message);
	TestTrue(TEXT("a monster, in combat, says nothing"), UseText().IsEmpty());
	Describe(Capacity, 0x200, 0, 5);
	TestTrue(TEXT("a chest that does not open is locked"), IsLockedContainer(World, Object));
	Describe(Capacity, 0x200, 1, 5);
	TestFalse(TEXT("one that opens is not"), IsLockedContainer(World, Object));
	return true;
}

#endif
