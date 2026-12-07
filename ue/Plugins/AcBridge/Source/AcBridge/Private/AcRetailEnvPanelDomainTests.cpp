#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDomain.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryTestAccess.h"
#include "AcNotificationsDomain.h"
#include "AcRetailBackendTestScope.h"
#include "AcRetailEnvPanelDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcUiInventoryModel.h"
#include "AcVendorWidgetTestFixture.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #6725: an item or a pack in an open corpse or chest drags out of the loot page, carrying the container session the
// Inventory window and the toolbar's pack button check before they take it; the container's own slot stays put.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailEnvPanelLootDragTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanelLootDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailEnvPanelLootDragTest::RunTest(const FString&)
{
	UWorld* World = CreateRetailBackendTestWorld();
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailEnvPanelDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailEnvPanelDomain>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
	UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	if (!TestNotNull(TEXT("A game world has the Env panel"), Domain) ||
		!TestNotNull(TEXT("and the inventory model it reads"), Model))
	{
		return false;
	}

	constexpr int64 CorpseIid = 0x80000301;
	constexpr int64 SwordIid = 0x80000302;
	constexpr int64 SackIid = 0x80000303;
	constexpr int32 Session = 4;
	FAcUiExternalContainer Corpse;
	Corpse.bActive = Corpse.bValid = Corpse.bComplete = true;
	Corpse.RootIid = CorpseIid;
	Corpse.Generation = 1;
	Corpse.SessionGeneration = Session;
	FAcUiInventoryItem Sword;
	Sword.Iid = SwordIid;
	Sword.ParentIid = CorpseIid;
	Sword.Name = TEXT("Sword");
	FAcUiInventoryItem Sack;
	Sack.Iid = SackIid;
	Sack.ParentIid = CorpseIid;
	Sack.Name = TEXT("Sack");
	Sack.bContainerSlot = true;
	Model->ReplaceExternalSnapshot(Corpse, {Sword, Sack});

	UAcRetailWindowSurface* PreviousSurface = Domain->Surface;
	Domain->Surface = NewObject<UAcRetailWindowSurface>(World);
	const UAcRetailEnvPanelDomain::EPage PreviousPage = Domain->ShownPage;
	Domain->ShownPage = UAcRetailEnvPanelDomain::EPage::Loot;
	ON_SCOPE_EXIT
	{
		Domain->Surface = PreviousSurface;
		Domain->ShownPage = PreviousPage;
		Domain->SlotItems.Reset();
	};
	Domain->SlotItems.Add(AcEnvPanelRetail::TopContainerList, {CorpseIid});
	Domain->SlotItems.Add(AcEnvPanelRetail::ContainerList, {SackIid});
	Domain->SlotItems.Add(AcEnvPanelRetail::ItemList, {SwordIid, 0});

	const UAcExternalInventoryDragOperation* Item =
		Cast<UAcExternalInventoryDragOperation>(Domain->BeginSlotDrag(AcEnvPanelRetail::ItemList, 0));
	if (TestNotNull(TEXT("A loot item drags out of the container"), Item))
	{
		TestEqual(TEXT("It carries the item"), Item->SourceIid, SwordIid);
		TestEqual(TEXT("and the container it came from"), Item->SourceRootIid, CorpseIid);
		TestEqual(TEXT("and that container's session"), Item->SourceSessionGeneration, static_cast<int64>(Session));
	}
	const UAcExternalInventoryDragOperation* Pack =
		Cast<UAcExternalInventoryDragOperation>(Domain->BeginSlotDrag(AcEnvPanelRetail::ContainerList, 0));
	TestTrue(TEXT("A pack in the container drags out too"), Pack && Pack->SourceIid == SackIid);
	TestNull(TEXT("The container's own slot does not drag"), Domain->BeginSlotDrag(AcEnvPanelRetail::TopContainerList, 0));
	TestNull(TEXT("An empty place does not drag"), Domain->BeginSlotDrag(AcEnvPanelRetail::ItemList, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailEnvPanelLootDoubleClickTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanelLootDoubleClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailEnvPanelLootDoubleClickTest::RunTest(const FString&)
{
	UWorld* World = CreateRetailBackendTestWorld();
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailEnvPanelDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailEnvPanelDomain>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
	UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	if (!TestNotNull(TEXT("A game world has the Env panel"), Domain) ||
		!TestNotNull(TEXT("and the inventory model it reads"), Model))
	{
		return false;
	}

	using namespace AcVendorWidgetTests;
	Publish(*Model, {});
	constexpr int64 ChestIid = 0x80000304;
	constexpr int64 AppleIid = 0x80000305;
	constexpr int64 ArrowIid = 0x80000306;
	FAcUiExternalContainer Chest;
	Chest.bActive = Chest.bValid = Chest.bComplete = true;
	Chest.RootIid = ChestIid;
	Chest.Wcid = 143;
	Chest.ItemType = 0x00000200;
	Chest.Generation = 1;
	Chest.SessionGeneration = 1;
	FAcUiInventoryItem Apples = MakeItem(AppleIid, TEXT("Tart Apple"), ChestIid, 0);
	Apples.ItemType = 0x00000020;
	Apples.StackSize = 3;
	FAcUiInventoryItem Arrows = MakeItem(ArrowIid, TEXT("Arrow"), ChestIid, 1);
	Arrows.ItemType = 0x00000100;
	Arrows.StackSize = 7;
	Model->ReplaceExternalSnapshot(Chest, {Apples, Arrows});
	Domain->ShownPage = UAcRetailEnvPanelDomain::EPage::Loot;
	Domain->SlotItems.Add(AcEnvPanelRetail::ItemList, {AppleIid, ArrowIid});
	TArray<FAcInventoryOperationRequest> Requests;
	FAcInventoryDomainTestAccess::ConnectSink(*Inventory, Requests);
	ON_SCOPE_EXIT { FAcInventoryDomainTestAccess::Disconnect(*Inventory); };

	Domain->HandleSlotDoubleClicked(AcEnvPanelRetail::ItemList, 0);
	TestEqual(TEXT("Double-click on chest food submits no take"), Requests.Num(), 0);
	TestFalse(TEXT("The food has no pending inventory move"), Model->IsOperationPending());
	Domain->HandleSlotDoubleClicked(AcEnvPanelRetail::ItemList, 1);
	if (!TestEqual(TEXT("Double-click on chest ammunition still submits one take"), Requests.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("It is a preferred pickup"), Requests[0].Action, uint32{AC_INVENTORY_ACTION_TAKE_PREFERRED});
	TestEqual(TEXT("The request names the exact arrow stack"), Requests[0].SourceIid, static_cast<uint32>(ArrowIid));
	FAcUiInventoryOperationResult ArrowPickup;
	ArrowPickup.RequestId = static_cast<int64>(Requests[0].RequestId);
	ArrowPickup.Action = static_cast<int32>(Requests[0].Action);
	ArrowPickup.State = AC_INVENTORY_OPERATION_SUCCEEDED;
	Model->AppendOperationResult(ArrowPickup);

	FAcUiExternalContainer GroundSack = Chest;
	GroundSack.RootIid = 0x80000307;
	GroundSack.Wcid = 166;
	++GroundSack.Generation;
	++GroundSack.SessionGeneration;
	Apples.ParentIid = GroundSack.RootIid;
	Model->ReplaceExternalSnapshot(GroundSack, {Apples});
	Domain->SlotItems.Add(AcEnvPanelRetail::ItemList, {AppleIid});
	Domain->HandleSlotDoubleClicked(AcEnvPanelRetail::ItemList, 0);
	if (TestEqual(TEXT("Food in a ground Sack still submits a take"), Requests.Num(), 2))
	{
		TestEqual(TEXT("It is a preferred pickup"), Requests[1].Action, uint32{AC_INVENTORY_ACTION_TAKE_PREFERRED});
		TestEqual(TEXT("It names the food"), Requests[1].SourceIid, static_cast<uint32>(AppleIid));
		TestEqual(TEXT("It names the ground Sack"), Requests[1].TargetIid, static_cast<uint32>(GroundSack.RootIid));
	}
	return true;
}

// #6726: a drop on the vendor's page stages what the vendor takes and shows retail's notice for each dropped item it
// refuses (DragItemAcceptable's texts); a pack's contents are checked quietly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailEnvPanelVendorRefusalTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanelVendorRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailEnvPanelVendorRefusalTest::RunTest(const FString&)
{
	using namespace AcVendorWidgetTests;
	UWorld* World = CreateRetailBackendTestWorld();
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailEnvPanelDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailEnvPanelDomain>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
	const UAcNotificationsDomain* Notifications = Bridge ? Bridge->GetDomain<UAcNotificationsDomain>() : nullptr;
	UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	if (!TestNotNull(TEXT("A game world has the Env panel"), Domain) ||
		!TestNotNull(TEXT("and the inventory model it reads"), Model) ||
		!TestNotNull(TEXT("and the notice line"), Notifications))
	{
		return false;
	}

	constexpr int64 SwordIid = 0x80002101;
	constexpr int64 TaperIid = 0x80002102;
	constexpr int64 StoneIid = 0x80002103;
	constexpr int64 GemIid = 0x80002104;
	constexpr int64 PackedTaperIid = 0x80002105;
	Publish(*Model, {MakePack(SackIid, TEXT("Sack"), 0), MakeItem(SwordIid, TEXT("Sword"), PlayerIid, 0),
		MakeItem(TaperIid, TEXT("Taper"), PlayerIid, 1), MakeItem(StoneIid, TEXT("Stone"), PlayerIid, 2),
		MakeItem(GemIid, TEXT("Gem"), PlayerIid, 3), MakeItem(PackedTaperIid, TEXT("Taper"), SackIid, 0)});
	const auto Refused = [](int64 Iid, const TCHAR* Name, int64 Reason)
	{
		FAcUiVendorItem Item = MakeSellCandidate(Iid, 2000, Name, 0, 1, 0);
		Item.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | Reason;
		return Item;
	};
	Model->ReplaceVendorSnapshot(MakeVendor(7, true, false, 100000), MakeVendorItems({
		MakeSellCandidate(SwordIid, 30, TEXT("Sword"), 100, 1, 100),
		Refused(TaperIid, TEXT("Taper"), AC_VENDOR_ITEM_REJECTED_TYPE),
		Refused(StoneIid, TEXT("Stone"), AC_VENDOR_ITEM_REJECTED_BELOW_MIN),
		Refused(GemIid, TEXT("Gem"), AC_VENDOR_ITEM_REJECTED_MAGIC),
		Refused(PackedTaperIid, TEXT("Taper"), AC_VENDOR_ITEM_REJECTED_TYPE)}));

	const UAcRetailEnvPanelDomain::EPage PreviousPage = Domain->ShownPage;
	Domain->ShownPage = UAcRetailEnvPanelDomain::EPage::Vendor;
	ON_SCOPE_EXIT { Domain->ShownPage = PreviousPage; };
	const auto Notices = [Notifications]()
	{
		TArray<FString> Texts;
		for (const FAcNotificationLine& Line : Notifications->GetStack().GetLines())
		{
			Texts.Add(Line.Text.ToString());
		}
		return Texts;
	};

	UAcInventoryDragOperation* Items = NewObject<UAcInventoryDragOperation>(World);
	Items->SourceIids = {TaperIid, SwordIid, StoneIid, GemIid};
	TestTrue(TEXT("The page takes the drop"), Domain->HandleDrop(*Items, FIntPoint::ZeroValue));
	TestTrue(TEXT("The sword goes on the sell list"), Model->IsStagedForSale(SwordIid));
	TestFalse(TEXT("The taper does not"), Model->IsStagedForSale(TaperIid));
	const TArray<FString> Shown = Notices();
	TestEqual(TEXT("One notice for each refused item"), Shown.Num(), 3);
	TestTrue(TEXT("A type the vendor does not buy"), Shown.Contains(TEXT("That item cannot be sold here")));
	TestTrue(TEXT("Below the vendor's minimum"), Shown.Contains(TEXT("That item is too cheap to sell here")));
	TestTrue(TEXT("A magic item: retail's last case"), Shown.Contains(TEXT("You cannot sell that here")));

	UAcInventoryPackDragOperation* Pack = NewObject<UAcInventoryPackDragOperation>(World);
	Pack->PackIid = SackIid;
	Pack->PrimaryIid = SackIid;
	Pack->SourceIids = {SackIid};
	TestTrue(TEXT("A pack's drop is taken too"), Domain->HandleDrop(*Pack, FIntPoint::ZeroValue));
	TestTrue(TEXT("and its refused contents add no notice"), Notices() == Shown);
	return true;
}

// A stack dropped on the vendor with the toolbar's split below its size is split on the server first, saying so, and
// the part's new stack is listed when it shows (VendorSellUI_AcceptDragObject); a split that cannot go, at once or
// later, stages nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailEnvPanelVendorSplitSellTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanelVendorSplitSell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailEnvPanelVendorSplitSellTest::RunTest(const FString&)
{
	using namespace AcVendorWidgetTests;
	UWorld* World = CreateRetailBackendTestWorld();
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailEnvPanelDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailEnvPanelDomain>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
	const UAcNotificationsDomain* Notifications = Bridge ? Bridge->GetDomain<UAcNotificationsDomain>() : nullptr;
	UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	if (!TestNotNull(TEXT("A game world has the Env panel"), Domain) ||
		!TestNotNull(TEXT("and the inventory model it reads"), Model) ||
		!TestNotNull(TEXT("and the notice line"), Notifications))
	{
		return false;
	}
	TArray<FAcInventoryOperationRequest> Sent;
	FAcInventoryDomainTestAccess::ConnectSink(*Inventory, Sent);
	ON_SCOPE_EXIT { FAcInventoryDomainTestAccess::Disconnect(*Inventory); };

	constexpr int64 ApplesIid = 0x80002111;
	constexpr int64 SplitApplesIid = 0x80002112;
	constexpr int64 TapersIid = 0x80002113;
	constexpr int64 AppleWcid = 258;
	constexpr int64 SecondSplitIid = 0x80002114;
	const auto PublishItems = [Model](int32 Apples, int32 SplitApples, int32 SecondSplit = 0)
	{
		TArray<FAcUiInventoryItem> Items = {MakePack(SackIid, TEXT("Sack"), 0),
			MakeItem(ApplesIid, TEXT("Apple"), PlayerIid, 0, Apples), MakeItem(TapersIid, TEXT("Taper"), PlayerIid, 1, 5)};
		// A candidate with no weenie cannot be matched once split: BeginVendorSplitSale refuses it.
		TArray<FAcUiVendorItem> Candidates = {MakeSellCandidate(ApplesIid, AppleWcid, TEXT("Apple"), 6, Apples, 6 * Apples),
			MakeSellCandidate(TapersIid, 0, TEXT("Taper"), 1, 5, 5)};
		if (SplitApples > 0)
		{
			Items.Add(MakeItem(SplitApplesIid, TEXT("Apple"), PlayerIid, 2, SplitApples));
			Candidates.Add(MakeSellCandidate(SplitApplesIid, AppleWcid, TEXT("Apple"), 6, SplitApples, 6 * SplitApples));
		}
		if (SecondSplit > 0)
		{
			Items.Add(MakeItem(SecondSplitIid, TEXT("Apple"), PlayerIid, 3, SecondSplit));
			Candidates.Add(MakeSellCandidate(SecondSplitIid, AppleWcid, TEXT("Apple"), 6, SecondSplit, 6 * SecondSplit));
		}
		Publish(*Model, MoveTemp(Items));
		Model->ReplaceVendorSnapshot(MakeVendor(7, true, false, 100000), MakeVendorItems(MoveTemp(Candidates)));
	};
	PublishItems(10, 0);

	const UAcRetailEnvPanelDomain::EPage PreviousPage = Domain->ShownPage;
	Domain->ShownPage = UAcRetailEnvPanelDomain::EPage::Vendor;
	ON_SCOPE_EXIT { Domain->ShownPage = PreviousPage; };
	const auto Notices = [Notifications]()
	{
		TArray<FString> Texts;
		for (const FAcNotificationLine& Line : Notifications->GetStack().GetLines())
		{
			Texts.Add(Line.Text.ToString());
		}
		return Texts;
	};
	const auto Drop = [this, World, Domain](int64 Iid)
	{
		UAcInventoryDragOperation* Items = NewObject<UAcInventoryDragOperation>(World);
		Items->SourceIids = {Iid};
		TestTrue(TEXT("The page takes the drop"), Domain->HandleDrop(*Items, FIntPoint::ZeroValue));
	};

	Inventory->SetStackSplit(TapersIid, 2);
	Drop(TapersIid);
	TestFalse(TEXT("A split that cannot go stages nothing"), Model->IsStagedForSale(TapersIid));
	TestTrue(TEXT("and says so"), Notices().Contains(TEXT("Cannot split the stack to sell it")));
	TestEqual(TEXT("with nothing sent"), Sent.Num(), 0);

	Inventory->SetStackSplit(ApplesIid, 1);
	Drop(ApplesIid);
	if (!TestEqual(TEXT("A stack dropped with a split of 1 sends one request"), Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("a split of 1"), Sent[0].Action == AC_INVENTORY_ACTION_SPLIT &&
		Sent[0].SourceIid == static_cast<uint32>(ApplesIid) && Sent[0].Quantity == 1u);
	TestFalse(TEXT("The whole stack is not listed meanwhile"), Model->IsStagedForSale(ApplesIid));
	TestTrue(TEXT("and the notice says it splits"), Notices().Contains(TEXT("Splitting the Apple before selling them")));

	// A split the server refuses after the drop leaves nothing on the list to sell.
	FAcInventoryDomainTestAccess::Deliver(*Inventory,
		Answer(Sent[0], AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED));
	FAcInventoryDomainTestAccess::Tick(*Inventory);
	TestTrue(TEXT("A split that fails later stages nothing"), Model->GetVendorStage().Num() == 0 &&
		!Inventory->IsVendorSplitSalePending());

	Drop(ApplesIid);
	if (!TestEqual(TEXT("A second drop splits again"), Sent.Num(), 2))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Deliver(*Inventory, Answer(Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	PublishItems(9, 1);
	FAcInventoryDomainTestAccess::Tick(*Inventory);
	TestTrue(TEXT("The part's new stack goes on the list alone"), Model->IsStagedForSale(SplitApplesIid) &&
		!Model->IsStagedForSale(ApplesIid) && Model->GetVendorStage().Num() == 1);

	// A stack already on the list, dropped again with a split, has its line taken by the part.
	Inventory->UnstageVendorItem(SplitApplesIid, true);
	Inventory->ClearStackSplit();
	Drop(ApplesIid);
	TestTrue(TEXT("Dropped whole, the stack goes on the list"), Model->IsStagedForSale(ApplesIid));
	Inventory->SetStackSplit(ApplesIid, 2);
	Drop(ApplesIid);
	if (!TestEqual(TEXT("Dropped again with a split of 2, it splits"), Sent.Num(), 3))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Deliver(*Inventory, Answer(Sent[2], AC_INVENTORY_OPERATION_SUCCEEDED));
	PublishItems(7, 1, 2);
	FAcInventoryDomainTestAccess::Tick(*Inventory);
	TestTrue(TEXT("and the part's stack takes the whole stack's line"), Model->IsStagedForSale(SecondSplitIid) &&
		!Model->IsStagedForSale(ApplesIid) && Model->GetVendorStage().Num() == 1);
	return true;
}

#endif
