#include "AcUiInventoryTestListener.h"

#include "AcUiInventory.h"

void UAcUiInventoryTestListener::OnOpened(const FAcUiOpenContainer& Container)
{
	Opened.Add(Container);
}

void UAcUiInventoryTestListener::OnChanged(const FAcUiOpenContainer& Container)
{
	Changed.Add(Container);
}

void UAcUiInventoryTestListener::OnClosed(const FAcUiContainerClosedEvent& Event)
{
	Closed.Add(Event);
}

void UAcUiInventoryTestListener::OnFinished(const FAcUiItemActionResult& Result)
{
	Finished.Add(Result);
}

void UAcUiInventoryTestListener::Bind(UAcUiInventory& Inventory)
{
	Inventory.OnContainerOpened.AddDynamic(this, &UAcUiInventoryTestListener::OnOpened);
	Inventory.OnContainerContentsChanged.AddDynamic(this, &UAcUiInventoryTestListener::OnChanged);
	Inventory.OnContainerClosed.AddDynamic(this, &UAcUiInventoryTestListener::OnClosed);
	Inventory.OnActionFinished.AddDynamic(this, &UAcUiInventoryTestListener::OnFinished);
}

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryTestAccess.h"
#include "AcSettingsModel.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
	struct FUiInventoryTestHarness
	{
		static constexpr uint32 PlayerIid = 0x50000001u;
		static constexpr int64 SidePackIid = 0x70000100ll;
		static constexpr int64 CorpseAIid = 0x80001000ll;
		static constexpr int64 CorpseBIid = 0x80002000ll;
		static constexpr int64 SwordIid = 0x80001001ll;
		static constexpr int64 SubPackIid = 0x80001002ll;
		static constexpr int64 GemInSubPackIid = 0x80001003ll;
		static constexpr int64 PyrealsIid = 0x80001004ll;

		UAcInventoryDomain* Domain = nullptr;
		UAcUiInventoryModel* Model = nullptr;
		UAcUiInventory* ModInventory = nullptr;
		TArray<FAcInventoryOperationRequest> Sent;
		uint64 InvGeneration = 1u;
		int64 ExtGeneration = 1;
		int32 ExtSession = 1;

		FUiInventoryTestHarness()
		{
			Domain = NewObject<UAcInventoryDomain>(GetTransientPackage());
			Model = &FAcInventoryDomainTestAccess::EnsureModel(*Domain);
			FAcInventoryDomainTestAccess::ConnectSink(*Domain, Sent);
			ModInventory = FAcUiModelTestAccess::MakeUiInventory(Domain, Model);
			FAcUiModelTestAccess::SetUiInventoryTestTransport(*ModInventory, true,
				[](uint32 ObjectId, FString& OutReason)
				{
					if (ObjectId == static_cast<uint32>(CorpseAIid) || ObjectId == static_cast<uint32>(CorpseBIid))
					{
						OutReason.Reset();
						return EAcNativeOpenContainerCheck::Ok;
					}
					if (ObjectId == 0x80009999u)
					{
						OutReason = TEXT("That container is locked.");
						return EAcNativeOpenContainerCheck::Refused;
					}
					OutReason = TEXT("That container is no longer nearby.");
					return EAcNativeOpenContainerCheck::Gone;
				});
		}

		~FUiInventoryTestHarness()
		{
			if (ModInventory)
			{
				ModInventory->Deinitialize();
			}
			if (Domain)
			{
				FAcInventoryDomainTestAccess::Disconnect(*Domain);
			}
		}

		void PublishOwnedInventory(TArray<FAcUiInventoryItem> Items, int32 MainCapacity = 24, int32 PackCapacity = 7)
		{
			++InvGeneration;
			int32 DirectCount = 0;
			int32 MainItems = 0;
			int32 MainPacks = 0;
			for (const FAcUiInventoryItem& Item : Items)
			{
				if (Item.ParentIid == static_cast<int64>(PlayerIid) && !Item.bWielded)
				{
					++DirectCount;
					if (Item.bContainerSlot) { ++MainPacks; }
					else { ++MainItems; }
				}
			}
			Model->ReplaceSnapshot(true, true, AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE,
				1u, 1u, PlayerIid, InvGeneration, 100, 1000, 0,
				FMath::Max(0, MainCapacity - MainItems), FMath::Max(0, PackCapacity - MainPacks),
				MainCapacity, PackCapacity, DirectCount, 0, Items.Num(), MoveTemp(Items));
		}

		void PublishExternalOpening(int64 RootIid, int32 Session)
		{
			FAcUiExternalContainer Ext;
			Ext.bValid = false;
			Ext.bComplete = false;
			Ext.bActive = false;
			Ext.bOpening = true;
			Ext.Generation = ++ExtGeneration;
			Ext.RootIid = RootIid;
			Ext.RequestedIid = RootIid;
			Ext.SessionGeneration = Session;
			Model->ReplaceExternalSnapshot(Ext, {});
		}

		void PublishExternalActive(int64 RootIid, int32 Session, bool bComplete, const FString& Name,
			TArray<FAcUiInventoryItem> Items)
		{
			FAcUiExternalContainer Ext;
			Ext.bValid = true;
			Ext.bComplete = bComplete;
			Ext.bActive = true;
			Ext.bOpening = false;
			Ext.Generation = ++ExtGeneration;
			Ext.RootIid = RootIid;
			Ext.RequestedIid = RootIid;
			Ext.SessionGeneration = Session;
			Ext.Wcid = 21;
			Ext.ItemType = 0x200;
			Ext.ItemCapacity = static_cast<int64>(MAX_uint32);
			Ext.ContainerCapacity = static_cast<int64>(MAX_uint32);
			Ext.Name = Name;
			int32 Direct = 0;
			for (const FAcUiInventoryItem& Item : Items)
			{
				if (Item.Depth == 0) { ++Direct; }
			}
			Ext.DirectCount = Direct;
			Ext.RecursiveCount = Items.Num() - Direct;
			Model->ReplaceExternalSnapshot(Ext, MoveTemp(Items));
		}

		void PublishExternalClosed(int64 RootIid, int32 Session, int32 CloseReason)
		{
			FAcUiExternalContainer Ext;
			Ext.bValid = false;
			Ext.bComplete = false;
			Ext.bActive = false;
			Ext.bOpening = false;
			Ext.Generation = ++ExtGeneration;
			Ext.RootIid = RootIid;
			Ext.SessionGeneration = Session;
			Ext.CloseReason = CloseReason;
			Model->ReplaceExternalSnapshot(Ext, {});
		}

		void DeliverResult(uint64 RequestId, uint32 Action, uint32 State, uint32 Error = AC_INVENTORY_ERROR_NONE,
			int32 NativeError = 0, const FString& Reason = FString())
		{
			FAcUiInventoryOperationResult Res;
			Res.RequestId = static_cast<int64>(RequestId);
			Res.Action = static_cast<int32>(Action);
			Res.State = static_cast<int32>(State);
			Res.Error = static_cast<int32>(Error);
			Res.NativeError = NativeError;
			Res.Reason = Reason;
			FAcInventoryDomainTestAccess::Deliver(*Domain, Res);
		}

		void Step(double Now, bool bInWorld = true, bool bHaveTeleport = false, bool bTeleportActive = false,
			uint32 TeleportSeq = 0u)
		{
			FAcUiModelTestAccess::StepUiInventory(*ModInventory, Now, bInWorld, 1u, static_cast<int64>(PlayerIid),
				bHaveTeleport, bTeleportActive, TeleportSeq, 0u);
		}

		static FAcUiInventoryItem MakeSidePack(int64 Iid, int32 Ordinal, int32 Capacity = 24)
		{
			FAcUiInventoryItem Pack;
			Pack.Iid = Iid;
			Pack.Wcid = 100;
			Pack.ParentIid = static_cast<int64>(PlayerIid);
			Pack.bContainerSlot = true;
			Pack.Ordinal = Ordinal;
			Pack.ItemType = 0x200;
			Pack.ItemCapacity = Capacity;
			Pack.StackSize = 1;
			Pack.MaxStackSize = 1;
			Pack.Name = TEXT("Pack");
			return Pack;
		}

		static FAcUiInventoryItem MakeOwnedItem(int64 Iid, int64 Wcid, int64 ParentIid, int32 Ordinal,
			int32 StackSize = 1, int32 MaxStackSize = 1, const FString& Name = TEXT("Item"))
		{
			FAcUiInventoryItem Item;
			Item.Iid = Iid;
			Item.Wcid = Wcid;
			Item.ParentIid = ParentIid;
			Item.Ordinal = Ordinal;
			Item.StackSize = StackSize;
			Item.MaxStackSize = MaxStackSize;
			Item.Name = Name;
			return Item;
		}

		static FAcUiInventoryItem MakeExternalItem(int64 Iid, int64 Wcid, int64 ParentIid, int32 Ordinal, int32 Depth,
			bool bContainer, int32 StackSize, int32 MaxStackSize, const FString& Name, int32 ItemCapacity = 0)
		{
			FAcUiInventoryItem Item;
			Item.Iid = Iid;
			Item.Wcid = Wcid;
			Item.ParentIid = ParentIid;
			Item.bContainerSlot = bContainer;
			Item.Ordinal = Ordinal;
			Item.Depth = Depth;
			Item.StackSize = StackSize;
			Item.MaxStackSize = MaxStackSize;
			Item.ItemCapacity = ItemCapacity;
			Item.Name = Name;
			return Item;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiInventoryOpenLateContentsTest,
	"Mattekar.UI.ModInventory.OpenAndLateContents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiInventoryOpenLateContentsTest::RunTest(const FString& Parameters)
{
	FUiInventoryTestHarness H;
	UAcUiInventoryTestListener* Listener = NewObject<UAcUiInventoryTestListener>(GetTransientPackage());
	Listener->Bind(*H.ModInventory);

	// Out of world: getters return false, requests refused.
	FAcUiOpenContainer Container;
	TArray<FAcUiContainerItem> Contents;
	FAcUiContainerItem FoundItem;
	int64 ReqId = 99;
	TestFalse(TEXT("unloaded before world entry"), H.ModInventory->IsLoaded());
	TestFalse(TEXT("GetOpenContainer false when unloaded"), H.ModInventory->GetOpenContainer(Container));
	TestFalse(TEXT("GetContainerContents false when unloaded"), H.ModInventory->GetContainerContents(Contents));
	TestFalse(TEXT("OpenContainer false out of world"), H.ModInventory->OpenContainer(H.CorpseAIid, ReqId, Listener));
	TestEqual(TEXT("OutRequestId zero on rejection"), ReqId, 0ll);

	H.PublishOwnedInventory({});
	H.Step(10.0, true);
	TestTrue(TEXT("loaded once in world with complete inventory"), H.ModInventory->IsLoaded());

	// Queue OpenContainer for Corpse A.
	TestTrue(TEXT("OpenContainer accepted"), H.ModInventory->OpenContainer(H.CorpseAIid, ReqId, Listener));
	TestTrue(TEXT("RequestId positive"), ReqId > 0);
	TestEqual(TEXT("queue count is 1"), H.ModInventory->GetQueueCount(), 1);

	// Dispatch sends AC_INVENTORY_ACTION_USE for Corpse A.
	H.Step(10.0, true);
	TestEqual(TEXT("one operation sent"), H.Sent.Num(), 1);
	TestEqual(TEXT("action is USE"), H.Sent[0].Action, static_cast<uint32>(AC_INVENTORY_ACTION_USE));
	TestEqual(TEXT("source is CorpseA"), H.Sent[0].SourceIid, static_cast<uint32>(H.CorpseAIid));

	// Approach begins (bOpening) and UseDone(0) arrives BEFORE ViewContents completes.
	H.PublishExternalOpening(H.CorpseAIid, 1);
	H.DeliverResult(H.Sent[0].RequestId, AC_INVENTORY_ACTION_USE, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(10.1, true);
	TestEqual(TEXT("OnContainerOpened fired once while loading"), Listener->Opened.Num(), 1);
	TestTrue(TEXT("opened snapshot marked bLoading"), Listener->Opened[0].bLoading);
	TestTrue(TEXT("GetOpenContainer true while loading"), H.ModInventory->GetOpenContainer(Container));
	TestTrue(TEXT("Container.bLoading true"), Container.bLoading);
	TestFalse(TEXT("GetContainerContents false while opening"), H.ModInventory->GetContainerContents(Contents));
	TestEqual(TEXT("OpenContainer waits for late contents"), Listener->Finished.Num(), 0);

	// ViewContents arrives, but missing item descriptions leave bComplete = false.
	TArray<FAcUiInventoryItem> CorpseItems = {
		H.MakeExternalItem(H.SwordIid, 501, H.CorpseAIid, 0, 0, false, 1, 1, TEXT("Sword")),
		H.MakeExternalItem(H.SubPackIid, 502, H.CorpseAIid, 0, 0, true, 1, 1, TEXT("Small Pack"), 24),
		H.MakeExternalItem(H.GemInSubPackIid, 503, H.SubPackIid, 0, 1, false, 1, 1, TEXT("Mana Stone")),
	};
	H.PublishExternalActive(H.CorpseAIid, 1, /*bComplete=*/false, TEXT("Corpse of Drudge"), CorpseItems);
	H.Step(10.2, true);
	TestFalse(TEXT("GetContainerContents still false while incomplete"), H.ModInventory->GetContainerContents(Contents));
	TestEqual(TEXT("OpenContainer still waits for late descriptions"), Listener->Finished.Num(), 0);

	// Late item descriptions arrive -> bComplete = true.
	H.PublishExternalActive(H.CorpseAIid, 1, /*bComplete=*/true, TEXT("Corpse of Drudge"), CorpseItems);
	H.Step(10.3, true);
	TestEqual(TEXT("OnContainerContentsChanged fired once"), Listener->Changed.Num(), 1);
	TestFalse(TEXT("container no longer loading"), Listener->Changed[0].bLoading);
	TestEqual(TEXT("DirectCount is 2"), Listener->Changed[0].DirectCount, 2);
	TestEqual(TEXT("TotalCount is 3 (includes nested item)"), Listener->Changed[0].TotalCount, 3);
	TestEqual(TEXT("unlimited capacity maps to -1"), Listener->Changed[0].ItemCapacity, -1);
	TestTrue(TEXT("GetContainerContents returns true"), H.ModInventory->GetContainerContents(Contents));
	TestEqual(TEXT("3 entries including sub-pack and nested item"), Contents.Num(), 3);
	TestTrue(TEXT("FindContainerItem finds nested item in sub-pack"),
		H.ModInventory->FindContainerItem(H.GemInSubPackIid, FoundItem));
	TestEqual(TEXT("nested item parent is SubPack"), FoundItem.ParentIid, H.SubPackIid);
	TestEqual(TEXT("nested item depth is 1"), FoundItem.Depth, 1);

	TestEqual(TEXT("OpenContainer finished once"), Listener->Finished.Num(), 1);
	TestEqual(TEXT("OpenContainer status Done"), Listener->Finished[0].Status, EAcUiItemActionStatus::Done);
	TestEqual(TEXT("OpenContainer matches RequestId"), Listener->Finished[0].RequestId, ReqId);

	// Opening the already-open container completes Done without sending a second Use (which would close it).
	int64 ReopenId = 0;
	TestTrue(TEXT("re-open accepted"), H.ModInventory->OpenContainer(H.CorpseAIid, ReopenId, Listener));
	H.Step(10.5, true);
	TestEqual(TEXT("no second USE sent for already-open container"), H.Sent.Num(), 1);
	TestEqual(TEXT("re-open finished Done"), Listener->Finished.Num(), 2);
	TestEqual(TEXT("re-open status Done"), Listener->Finished[1].Status, EAcUiItemActionStatus::Done);

	// Opening a second container B while A is still open must wait for B rather than falsely interrupting on A.
	int64 OpenBId = 0;
	TestTrue(TEXT("OpenContainer(B) accepted while A is open"),
		H.ModInventory->OpenContainer(H.CorpseBIid, OpenBId, Listener));
	H.Step(10.8, true);
	TestEqual(TEXT("OpenContainer(B) sent"), H.Sent.Num(), 2);
	TestEqual(TEXT("source is CorpseB"), H.Sent[1].SourceIid, static_cast<uint32>(H.CorpseBIid));
	// Next tick while A is still cached: must NOT interrupt B.
	H.Step(10.85, true);
	TestEqual(TEXT("OpenContainer(B) stays pending while A is still cached"), Listener->Finished.Num(), 2);
	// Even if UseDone arrives while A is still cached, wait for B to switch over.
	H.DeliverResult(H.Sent[1].RequestId, AC_INVENTORY_ACTION_USE, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(10.9, true);
	TestEqual(TEXT("OpenContainer(B) waits for B switchover after early UseDone"), Listener->Finished.Num(), 2);
	// Server replaces A with B.
	H.PublishExternalActive(H.CorpseBIid, 2, true, TEXT("Corpse of Bandits"), {
		H.MakeExternalItem(H.PyrealsIid, 273, H.CorpseBIid, 0, 0, false, 50, 25000, TEXT("Pyreals")),
	});
	H.Step(10.95, true);
	TestEqual(TEXT("A closed with Replaced"), Listener->Closed.Num(), 1);
	TestEqual(TEXT("A close reason Replaced"), Listener->Closed[0].Reason, EAcUiContainerCloseReason::Replaced);
	TestEqual(TEXT("OpenContainer(B) finished Done"), Listener->Finished.Num(), 3);
	TestEqual(TEXT("OpenContainer(B) status Done"), Listener->Finished[2].Status, EAcUiItemActionStatus::Done);
	TestEqual(TEXT("OpenContainer(B) matches RequestId"), Listener->Finished[2].RequestId, OpenBId);

	// Locked container refused cleanly; missing container reports Gone.
	int64 LockedId = 0;
	int64 MissingId = 0;
	TestTrue(TEXT("locked open accepted"), H.ModInventory->OpenContainer(0x80009999ll, LockedId, Listener));
	TestTrue(TEXT("missing open accepted"), H.ModInventory->OpenContainer(0x80008888ll, MissingId, Listener));
	H.Step(11.2, true);
	TestEqual(TEXT("both resolved locally without sending"), H.Sent.Num(), 2);
	TestEqual(TEXT("5 finished total"), Listener->Finished.Num(), 5);
	TestEqual(TEXT("locked container Refused"), Listener->Finished[3].Status, EAcUiItemActionStatus::Refused);
	TestTrue(TEXT("locked reason mentions locked"), Listener->Finished[3].Reason.Contains(TEXT("locked")));
	TestEqual(TEXT("missing container Gone"), Listener->Finished[4].Status, EAcUiItemActionStatus::Gone);

	// CloseContainer closes the open container.
	int64 CloseId = 0;
	TestTrue(TEXT("CloseContainer accepted"), H.ModInventory->CloseContainer(CloseId, Listener));
	H.Step(11.5, true);
	TestEqual(TEXT("close operation sent"), H.Sent.Num(), 3);
	TestEqual(TEXT("close action is CLOSE_EXTERNAL"), H.Sent[2].Action,
		static_cast<uint32>(AC_INVENTORY_ACTION_CLOSE_EXTERNAL));
	H.PublishExternalClosed(H.CorpseBIid, 2, AC_EXTERNAL_CLOSE_USER);
	H.DeliverResult(H.Sent[2].RequestId, AC_INVENTORY_ACTION_CLOSE_EXTERNAL, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(11.6, true);
	TestEqual(TEXT("OnContainerClosed fired again"), Listener->Closed.Num(), 2);
	TestEqual(TEXT("close reason Closed"), Listener->Closed[1].Reason, EAcUiContainerCloseReason::Closed);
	TestEqual(TEXT("CloseContainer finished Done"), Listener->Finished.Last().Status, EAcUiItemActionStatus::Done);
	TestFalse(TEXT("GetOpenContainer false after close"), H.ModInventory->GetOpenContainer(Container));

	// Retail backend (cannot open without selecting) returns false from OpenContainer.
	FAcUiModelTestAccess::SetUiInventoryTestTransport(*H.ModInventory, /*bCanOpenWorldContainer=*/false);
	int64 RetailId = 7;
	TestFalse(TEXT("OpenContainer returns false when backend cannot open without select"),
		H.ModInventory->OpenContainer(H.CorpseAIid, RetailId, Listener));
	TestEqual(TEXT("RetailId zeroed"), RetailId, 0ll);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiInventoryTakeFullPackPartialBurdenTest,
	"Mattekar.UI.ModInventory.TakePartialFullPackAndBurden",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiInventoryTakeFullPackPartialBurdenTest::RunTest(const FString& Parameters)
{
	FUiInventoryTestHarness H;
	UAcUiInventoryTestListener* Listener = NewObject<UAcUiInventoryTestListener>(GetTransientPackage());
	Listener->Bind(*H.ModInventory);

	// Main pack capacity 1 (1 item fills it), side pack capacity 1 (empty).
	TArray<FAcUiInventoryItem> Owned = {
		H.MakeSidePack(H.SidePackIid, 0, /*Capacity=*/1),
		H.MakeOwnedItem(0x70000201ll, 901, H.PlayerIid, 0, 1, 1, TEXT("Filler")),
	};
	H.PublishOwnedInventory(Owned, /*MainCapacity=*/1);
	TArray<FAcUiInventoryItem> CorpseItems = {
		H.MakeExternalItem(H.SwordIid, 501, H.CorpseAIid, 0, 0, false, 1, 1, TEXT("Sword")),
		H.MakeExternalItem(H.PyrealsIid, 273, H.CorpseAIid, 1, 0, false, 100, 25000, TEXT("Pyreals")),
	};
	H.PublishExternalActive(H.CorpseAIid, 1, true, TEXT("Corpse"), CorpseItems);
	H.Step(20.0, true);

	// 1. Partial stack take (25 of 100 Pyreals) into named side pack -> SPLIT_FROM_WORLD.
	int64 PartialId = 0;
	TestTrue(TEXT("partial take accepted"), H.ModInventory->TakeItem(H.PyrealsIid, H.SidePackIid, 25, PartialId, Listener));
	H.Step(20.0, true);
	TestEqual(TEXT("split-from-world sent"), H.Sent.Num(), 1);
	TestEqual(TEXT("action is SPLIT_FROM_WORLD"), H.Sent[0].Action,
		static_cast<uint32>(AC_INVENTORY_ACTION_SPLIT_FROM_WORLD));
	TestEqual(TEXT("destination is SidePack"), H.Sent[0].DestinationIid, static_cast<uint32>(H.SidePackIid));
	TestEqual(TEXT("quantity is 25"), H.Sent[0].Quantity, 25u);
	H.DeliverResult(H.Sent[0].RequestId, AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(20.1, true);
	TestEqual(TEXT("partial take finished Done"), Listener->Finished.Num(), 1);
	TestEqual(TEXT("partial take Done"), Listener->Finished[0].Status, EAcUiItemActionStatus::Done);

	// 2. Fill the side pack too -> both main pack and side pack are full!
	Owned.Add(H.MakeOwnedItem(0x70000202ll, 273, H.SidePackIid, 0, 25, 25000, TEXT("Pyreals")));
	H.PublishOwnedInventory(Owned, /*MainCapacity=*/1);

	// Sword does not stack -> full pack refuses cleanly (both preferred and exact pack).
	int64 FullPrefId = 0;
	int64 FullExactId = 0;
	TestTrue(TEXT("full preferred take queued"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, FullPrefId, Listener));
	TestTrue(TEXT("full exact take queued"), H.ModInventory->TakeItem(H.SwordIid, H.SidePackIid, 0, FullExactId, Listener));
	H.Step(20.3, true);
	TestEqual(TEXT("neither sent when full"), H.Sent.Num(), 1);
	TestEqual(TEXT("3 finished"), Listener->Finished.Num(), 3);
	TestEqual(TEXT("full preferred Refused"), Listener->Finished[1].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("full exact Refused"), Listener->Finished[2].Status, EAcUiItemActionStatus::Refused);
	TestTrue(TEXT("full pack reason non-empty"), !Listener->Finished[2].Reason.IsEmpty());

	// Pyreals CAN still auto-merge into the partial Pyreals stack in the full side pack!
	int64 MergeTakeId = 0;
	TestTrue(TEXT("auto-merge take queued"), H.ModInventory->TakeItem(H.PyrealsIid, H.SidePackIid, 0, MergeTakeId, Listener));
	H.Step(20.3, true);
	TestEqual(TEXT("auto-merge take sent"), H.Sent.Num(), 2);
	TestEqual(TEXT("action is TAKE_EXACT"), H.Sent[1].Action, static_cast<uint32>(AC_INVENTORY_ACTION_TAKE_EXACT));

	// 3. Server refuses due to burden (WeenieError 0x0024) -> Refused with ServerError and exact reason.
	H.DeliverResult(H.Sent[1].RequestId, AC_INVENTORY_ACTION_TAKE_EXACT, AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_SERVER_REFUSED, 0x0024, TEXT("You are too encumbered to carry that!"));
	H.Step(20.4, true);
	TestEqual(TEXT("burden refusal finished"), Listener->Finished.Num(), 4);
	TestEqual(TEXT("burden status Refused"), Listener->Finished[3].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("burden ServerError preserved"), Listener->Finished[3].ServerError, 0x0024);
	TestTrue(TEXT("burden Reason preserved"), Listener->Finished[3].Reason.Contains(TEXT("encumbered")));

	// 4. Container closes while a TakeItem is IN FLIGHT -> Gone immediately, late duplicate result ignored.
	Owned.RemoveAt(Owned.Num() - 1); // Free side pack slot so TakeItem dispatches.
	H.PublishOwnedInventory(Owned, /*MainCapacity=*/1);
	int64 InFlightTakeId = 0;
	TestTrue(TEXT("take queued to go in flight"), H.ModInventory->TakeItem(H.SwordIid, H.SidePackIid, 0, InFlightTakeId, Listener));
	H.Step(20.6, true);
	TestEqual(TEXT("in-flight take sent"), H.Sent.Num(), 3);
	H.PublishExternalClosed(H.CorpseAIid, 1, AC_EXTERNAL_CLOSE_SERVER);
	H.Step(20.7, true);
	TestEqual(TEXT("container close event fired with Server"), Listener->Closed.Num(), 1);
	TestEqual(TEXT("close reason Server"), Listener->Closed[0].Reason, EAcUiContainerCloseReason::Server);
	TestEqual(TEXT("in-flight take finished Gone immediately on container close"), Listener->Finished.Num(), 5);
	TestEqual(TEXT("in-flight take status Gone"), Listener->Finished[4].Status, EAcUiItemActionStatus::Gone);
	// Late server result for that take must not produce a second completion.
	H.DeliverResult(H.Sent[2].RequestId, AC_INVENTORY_ACTION_TAKE_EXACT, AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_SERVER_REFUSED);
	H.Step(20.8, true);
	TestEqual(TEXT("no duplicate result for closed-container take"), Listener->Finished.Num(), 5);

	// 5. Player opens another container while a TakeItem is IN FLIGHT -> Interrupted immediately, late result ignored.
	H.PublishExternalActive(H.CorpseAIid, 2, true, TEXT("Corpse"), CorpseItems);
	H.Step(21.0, true);
	int64 PreemptedTakeId = 0;
	TestTrue(TEXT("take queued before player opens CorpseB"),
		H.ModInventory->TakeItem(H.SwordIid, H.SidePackIid, 0, PreemptedTakeId, Listener));
	H.Step(21.0, true);
	TestEqual(TEXT("preempted take sent"), H.Sent.Num(), 4);
	FAcUiModelTestAccess::NotifyUiInventoryPlayerObjectUse(*H.ModInventory, static_cast<uint32>(H.CorpseBIid), 21.05);
	TestEqual(TEXT("in-flight take interrupted immediately on player container use"), Listener->Finished.Num(), 6);
	TestEqual(TEXT("preempted take status Interrupted"), Listener->Finished[5].Status, EAcUiItemActionStatus::Interrupted);
	H.DeliverResult(H.Sent[3].RequestId, AC_INVENTORY_ACTION_TAKE_EXACT, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(21.1, true);
	TestEqual(TEXT("no duplicate result for preempted take"), Listener->Finished.Num(), 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiInventoryPlayerPriorityAndPacingTest,
	"Mattekar.UI.ModInventory.PlayerPreemptionAndPacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiInventoryPlayerPriorityAndPacingTest::RunTest(const FString& Parameters)
{
	FUiInventoryTestHarness H;
	UAcUiInventoryTestListener* Listener = NewObject<UAcUiInventoryTestListener>(GetTransientPackage());
	Listener->Bind(*H.ModInventory);

	H.PublishOwnedInventory({});
	H.Step(30.0, true);

	// 1. Player opens CorpseB while mod waits for CorpseA (and has a TakeItem queued behind it).
	int64 OpenAId = 0;
	int64 TakeAId = 0;
	TestTrue(TEXT("OpenA queued"), H.ModInventory->OpenContainer(H.CorpseAIid, OpenAId, Listener));
	TestTrue(TEXT("TakeA queued"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, TakeAId, Listener));
	H.Step(30.0, true);
	TestEqual(TEXT("OpenA dispatched"), H.Sent.Num(), 1);

	// Player clicks CorpseB -> player wins, mod gets Interrupted (not Gone!).
	FAcUiModelTestAccess::NotifyUiInventoryPlayerObjectUse(*H.ModInventory, static_cast<uint32>(H.CorpseBIid), 30.1);
	H.PublishExternalActive(H.CorpseBIid, 2, true, TEXT("Player Corpse"), {
		H.MakeExternalItem(H.SwordIid, 501, H.CorpseBIid, 0, 0, false, 1, 1, TEXT("Sword")),
		H.MakeExternalItem(H.GemInSubPackIid, 503, H.CorpseBIid, 1, 0, false, 1, 1, TEXT("Gem")),
		H.MakeExternalItem(H.PyrealsIid, 273, H.CorpseBIid, 2, 0, false, 50, 25000, TEXT("Pyreals")),
	});
	H.Step(30.1, true);
	TestEqual(TEXT("both waiting mod requests interrupted"), Listener->Finished.Num(), 2);
	TestEqual(TEXT("OpenA status Interrupted"), Listener->Finished[0].Status, EAcUiItemActionStatus::Interrupted);
	TestEqual(TEXT("TakeA status Interrupted"), Listener->Finished[1].Status, EAcUiItemActionStatus::Interrupted);
	TestEqual(TEXT("queue now empty"), H.ModInventory->GetQueueCount(), 0);

	// 2. Player's own inventory operation goes ahead of the mod's queue.
	H.Model->MarkOperationSubmitted(999u, AC_INVENTORY_ACTION_MOVE_EXACT, 0x70000201u);
	int64 Take1 = 0;
	int64 Take2 = 0;
	int64 Take3 = 0;
	TestTrue(TEXT("Take1 queued"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, Take1, Listener));
	TestTrue(TEXT("Take2 queued"), H.ModInventory->TakeItem(H.GemInSubPackIid, 0, 0, Take2, Listener));
	TestTrue(TEXT("Take3 queued"), H.ModInventory->TakeItem(H.PyrealsIid, 0, 0, Take3, Listener));
	H.Step(31.0, true);
	TestEqual(TEXT("mod waits while player operation is pending"), H.Sent.Num(), 1);

	// Player's operation finishes -> Take1 dispatches at t = 31.0.
	H.DeliverResult(999u, AC_INVENTORY_ACTION_MOVE_EXACT, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(31.0, true);
	TestEqual(TEXT("Take1 dispatched once player is idle"), H.Sent.Num(), 2);

	// 3. Pacing is send-to-send (0.25 s), NOT added on top of server reply latency.
	// Fast reply at t = 31.05: Take2 must wait until t = 31.25.
	H.DeliverResult(H.Sent[1].RequestId, AC_INVENTORY_ACTION_TAKE_PREFERRED, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(31.05, true);
	TestEqual(TEXT("Take1 Done"), Listener->Finished.Num(), 3);
	TestEqual(TEXT("Take2 waits for 0.25s send-to-send spacing"), H.Sent.Num(), 2);
	H.Step(31.24, true);
	TestEqual(TEXT("Take2 still waits at 0.24s"), H.Sent.Num(), 2);
	H.Step(31.25, true);
	TestEqual(TEXT("Take2 sends right at 0.25s"), H.Sent.Num(), 3);

	// Slow reply at t = 31.60 (> 0.25s after Take2 sent at 31.25): Take3 sends IMMEDIATELY at t = 31.60!
	H.DeliverResult(H.Sent[2].RequestId, AC_INVENTORY_ACTION_TAKE_PREFERRED, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(31.60, true);
	TestEqual(TEXT("Take2 Done"), Listener->Finished.Num(), 4);
	TestEqual(TEXT("Take3 sends immediately without adding 0.25s after slow server reply"), H.Sent.Num(), 4);
	H.DeliverResult(H.Sent[3].RequestId, AC_INVENTORY_ACTION_TAKE_PREFERRED, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(31.65, true);
	TestEqual(TEXT("Take3 Done"), Listener->Finished.Num(), 5);

	// 4. Queue limit (MaxQueueSize = 64).
	H.Model->MarkOperationSubmitted(1000u, AC_INVENTORY_ACTION_MOVE_EXACT, 0x70000201u);
	for (int32 Index = 0; Index < UAcUiInventory::MaxQueueSize; ++Index)
	{
		int64 Id = 0;
		TestTrue(TEXT("within queue limit"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, Id, Listener));
	}
	int64 OverflowId = 42;
	TestFalse(TEXT("65th request refused by queue limit"),
		H.ModInventory->TakeItem(H.SwordIid, 0, 0, OverflowId, Listener));
	TestEqual(TEXT("OverflowId zeroed"), OverflowId, 0ll);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiInventoryCancelPortalLogoffTest,
	"Mattekar.UI.ModInventory.CancelPortalLogoffAndOwnerCleanup",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiInventoryCancelPortalLogoffTest::RunTest(const FString& Parameters)
{
	FUiInventoryTestHarness H;
	UAcUiInventoryTestListener* OwnerA = NewObject<UAcUiInventoryTestListener>(GetTransientPackage());
	UAcUiInventoryTestListener* OwnerB = NewObject<UAcUiInventoryTestListener>(GetTransientPackage());
	OwnerA->Bind(*H.ModInventory);
	OwnerB->Bind(*H.ModInventory);

	H.PublishOwnedInventory({});
	H.PublishExternalActive(H.CorpseAIid, 1, true, TEXT("Corpse"), {
		H.MakeExternalItem(H.SwordIid, 501, H.CorpseAIid, 0, 0, false, 1, 1, TEXT("Sword")),
	});
	H.Step(40.0, true, /*bHaveTeleport=*/true, /*bTeleportActive=*/false, /*TeleportSeq=*/1u);

	int64 ReqA1 = 0;
	int64 ReqA2 = 0;
	int64 ReqB1 = 0;
	TestTrue(TEXT("A1 queued"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, ReqA1, OwnerA));
	TestTrue(TEXT("A2 queued"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, ReqA2, OwnerA));
	TestTrue(TEXT("B1 queued"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, ReqB1, OwnerB));
	H.Step(40.0, true, true, false, 1u); // Dispatches A1.
	TestEqual(TEXT("A1 sent"), H.Sent.Num(), 1);

	// OwnerB cannot cancel OwnerA's request.
	H.ModInventory->CancelRequest(ReqA2, OwnerB);
	TestEqual(TEXT("OwnerB cancel ignored"), H.ModInventory->GetQueueCount(), 3);

	// OwnerA cancels all (both in-flight A1 and queued A2) -> Interrupted once each.
	H.ModInventory->CancelAll(OwnerA);
	TestEqual(TEXT("OwnerA got 2 Interrupted results"), OwnerA->Finished.Num(), 2);
	TestEqual(TEXT("A1 Interrupted"), OwnerA->Finished[0].Status, EAcUiItemActionStatus::Interrupted);
	TestEqual(TEXT("A2 Interrupted"), OwnerA->Finished[1].Status, EAcUiItemActionStatus::Interrupted);
	TestEqual(TEXT("only B1 remains"), H.ModInventory->GetQueueCount(), 1);

	// Late server result for cancelled A1 must NOT fire a duplicate completion!
	H.DeliverResult(H.Sent[0].RequestId, AC_INVENTORY_ACTION_TAKE_PREFERRED, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(40.1, true, true, false, 1u);
	TestEqual(TEXT("no duplicate result for cancelled A1"), OwnerA->Finished.Num(), 2);

	// Portal transition clears container (LeftWorld) and ends B1 as Gone.
	H.Step(40.2, true, /*bHaveTeleport=*/true, /*bTeleportActive=*/true, /*TeleportSeq=*/2u);
	TestEqual(TEXT("container closed LeftWorld on portal"), OwnerB->Closed.Num(), 1);
	TestEqual(TEXT("portal close reason LeftWorld"), OwnerB->Closed[0].Reason, EAcUiContainerCloseReason::LeftWorld);
	TestEqual(TEXT("B1 ended Gone on portal"), OwnerB->Finished.Last().Status, EAcUiItemActionStatus::Gone);
	TestEqual(TEXT("queue empty after portal"), H.ModInventory->GetQueueCount(), 0);

	// After portal clears, logoff (OnBridgeLost) clears open container and pending requests as Gone.
	H.PublishExternalActive(H.CorpseAIid, 2, true, TEXT("Corpse 2"), {
		H.MakeExternalItem(H.SwordIid, 501, H.CorpseAIid, 0, 0, false, 1, 1, TEXT("Sword")),
	});
	H.Step(41.0, true, true, false, 2u);
	int64 ReqB2 = 0;
	TestTrue(TEXT("B2 queued after portal"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, ReqB2, OwnerB));
	H.ModInventory->OnBridgeLost();
	TestEqual(TEXT("B2 ended Gone on logoff"), OwnerB->Finished.Last().Status, EAcUiItemActionStatus::Gone);
	TestFalse(TEXT("unloaded after logoff"), H.ModInventory->IsLoaded());

	// Panel teardown UnbindObject removes bindings and silently drops requests.
	H.Step(42.0, true, true, false, 2u);
	int64 ReqA3 = 0;
	TestTrue(TEXT("A3 queued"), H.ModInventory->TakeItem(H.SwordIid, 0, 0, ReqA3, OwnerA));
	const int32 FinishedBeforeUnbind = OwnerA->Finished.Num();
	H.ModInventory->UnbindObject(OwnerA);
	TestEqual(TEXT("queue emptied by UnbindObject"), H.ModInventory->GetQueueCount(), 0);
	TestEqual(TEXT("UnbindObject did not broadcast to destroyed panel"), OwnerA->Finished.Num(), FinishedBeforeUnbind);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiInventoryReflectionContractTest,
	"Mattekar.UI.ModInventory.ReflectionAndVersionContract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiInventoryReflectionContractTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("UiModelVersion bumped to at least 22"), UAcUiModel::UiModelVersion >= 22);

	// Verify none of the published Blueprint structs use reserved pin names like "Self".
	const UScriptStruct* Structs[] = {
		FAcUiOpenContainer::StaticStruct(),
		FAcUiContainerItem::StaticStruct(),
		FAcUiContainerClosedEvent::StaticStruct(),
		FAcUiItemActionResult::StaticStruct(),
	};
	for (const UScriptStruct* Struct : Structs)
	{
		TestNotNull(TEXT("struct reflected"), Struct);
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			TestFalse(FString::Printf(TEXT("%s.%s is not reserved pin name Self"), *Struct->GetName(), *It->GetName()),
				It->GetName().Equals(TEXT("Self"), ESearchCase::IgnoreCase));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiInventoryMoveSplitMergeTest,
	"Mattekar.UI.ModInventory.MoveSplitAndMerge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiInventoryMoveSplitMergeTest::RunTest(const FString& Parameters)
{
	FUiInventoryTestHarness H;
	UAcUiInventoryTestListener* Listener = NewObject<UAcUiInventoryTestListener>(GetTransientPackage());
	Listener->Bind(*H.ModInventory);

	constexpr int64 DaggerIid = 0x70000301ll;
	constexpr int64 ArrowsAIid = 0x70000302ll;
	constexpr int64 ArrowsBIid = 0x70000303ll;
	constexpr int64 WieldedWandIid = 0x70000304ll;
	constexpr int64 FullSidePackIid = 0x70000305ll;

	FAcUiInventoryItem WieldedWand = H.MakeOwnedItem(WieldedWandIid, 2472, H.PlayerIid, 0, 1, 1, TEXT("Wand"));
	WieldedWand.bWielded = true;
	TArray<FAcUiInventoryItem> Owned = {
		H.MakeSidePack(H.SidePackIid, 0, /*Capacity=*/24),
		H.MakeSidePack(FullSidePackIid, 1, /*Capacity=*/1),
		H.MakeOwnedItem(DaggerIid, 501, H.PlayerIid, 0, 1, 1, TEXT("Dagger")),
		H.MakeOwnedItem(ArrowsAIid, 777, H.PlayerIid, 1, 100, 250, TEXT("Arrow")),
		H.MakeOwnedItem(ArrowsBIid, 777, H.SidePackIid, 0, 200, 250, TEXT("Arrow")),
		H.MakeOwnedItem(0x70000399ll, 999, FullSidePackIid, 0, 1, 1, TEXT("FullPackFiller")),
		WieldedWand,
	};
	H.PublishOwnedInventory(Owned, /*MainCapacity=*/24);
	H.Step(50.0, true);

	// 1. MoveItem into named side pack (SlotIndex < 0 -> first free ordinal = 1).
	int64 MoveId = 0;
	TestTrue(TEXT("MoveItem queued"), H.ModInventory->MoveItem(DaggerIid, H.SidePackIid, -1, MoveId, Listener));
	H.Step(50.0, true);
	TestEqual(TEXT("move sent"), H.Sent.Num(), 1);
	TestEqual(TEXT("action is MOVE_EXACT"), H.Sent[0].Action, static_cast<uint32>(AC_INVENTORY_ACTION_MOVE_EXACT));
	TestEqual(TEXT("dest is SidePack"), H.Sent[0].DestinationIid, static_cast<uint32>(H.SidePackIid));
	TestEqual(TEXT("ordinal is first free slot 1"), H.Sent[0].OrdinalOrWieldLocation, 1u);
	H.DeliverResult(H.Sent[0].RequestId, AC_INVENTORY_ACTION_MOVE_EXACT, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(50.1, true);
	TestEqual(TEXT("MoveItem finished Done"), Listener->Finished.Num(), 1);
	TestEqual(TEXT("MoveItem kind"), Listener->Finished[0].Kind, EAcUiItemActionKind::MoveItem);
	TestEqual(TEXT("MoveItem status Done"), Listener->Finished[0].Status, EAcUiItemActionStatus::Done);

	// 2. MoveItem refusals: full destination pack, wielded item, pack into side pack, vanished item.
	int64 FullMoveId = 0;
	int64 WieldMoveId = 0;
	int64 PackMoveId = 0;
	int64 MissingMoveId = 0;
	TestTrue(TEXT("full pack move queued"), H.ModInventory->MoveItem(DaggerIid, FullSidePackIid, -1, FullMoveId, Listener));
	TestTrue(TEXT("wielded move queued"), H.ModInventory->MoveItem(WieldedWandIid, H.SidePackIid, -1, WieldMoveId, Listener));
	TestTrue(TEXT("pack-into-pack queued"), H.ModInventory->MoveItem(H.SidePackIid, FullSidePackIid, -1, PackMoveId, Listener));
	TestTrue(TEXT("missing item move queued"), H.ModInventory->MoveItem(0x70009999ll, 0, -1, MissingMoveId, Listener));
	H.Step(50.3, true);
	TestEqual(TEXT("none of the invalid moves sent"), H.Sent.Num(), 1);
	TestEqual(TEXT("5 results total"), Listener->Finished.Num(), 5);
	TestEqual(TEXT("full pack Refused"), Listener->Finished[1].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("wielded Refused"), Listener->Finished[2].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("pack-into-pack Refused"), Listener->Finished[3].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("missing item Gone"), Listener->Finished[4].Status, EAcUiItemActionStatus::Gone);

	// 3. SplitStack into same pack (DestinationPackIid = 0) and refused when quantity >= StackSize or pack full.
	int64 SplitId = 0;
	int64 BadSplitQtyId = 0;
	int64 FullSplitId = 0;
	TestTrue(TEXT("SplitStack queued"), H.ModInventory->SplitStack(ArrowsAIid, 30, 0, -1, SplitId, Listener));
	TestTrue(TEXT("bad split qty queued"), H.ModInventory->SplitStack(ArrowsAIid, 100, 0, -1, BadSplitQtyId, Listener));
	TestTrue(TEXT("full pack split queued"), H.ModInventory->SplitStack(ArrowsAIid, 10, FullSidePackIid, -1, FullSplitId, Listener));
	H.Step(50.3, true);
	TestEqual(TEXT("split sent"), H.Sent.Num(), 2);
	TestEqual(TEXT("action is SPLIT"), H.Sent[1].Action, static_cast<uint32>(AC_INVENTORY_ACTION_SPLIT));
	TestEqual(TEXT("split dest is main pack"), H.Sent[1].DestinationIid, H.PlayerIid);
	TestEqual(TEXT("split qty is 30"), H.Sent[1].Quantity, 30u);
	H.DeliverResult(H.Sent[1].RequestId, AC_INVENTORY_ACTION_SPLIT, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(50.6, true);
	TestEqual(TEXT("SplitStack Done"), Listener->Finished[5].Status, EAcUiItemActionStatus::Done);
	TestEqual(TEXT("bad split qty Refused"), Listener->Finished[6].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("full pack split Refused"), Listener->Finished[7].Status, EAcUiItemActionStatus::Refused);

	// 4. MergeStacks with Quantity=0 auto-clamps to room (250 - 200 = 50 from 100-stack), and refuses mismatched Wcid.
	int64 MergeId = 0;
	int64 BadMergeId = 0;
	TestTrue(TEXT("MergeStacks queued"), H.ModInventory->MergeStacks(ArrowsAIid, ArrowsBIid, 0, MergeId, Listener));
	TestTrue(TEXT("mismatched merge queued"), H.ModInventory->MergeStacks(ArrowsAIid, DaggerIid, 0, BadMergeId, Listener));
	H.Step(50.6, true);
	TestEqual(TEXT("merge sent"), H.Sent.Num(), 3);
	TestEqual(TEXT("action is MERGE"), H.Sent[2].Action, static_cast<uint32>(AC_INVENTORY_ACTION_MERGE));
	TestEqual(TEXT("merge qty clamped to room 50"), H.Sent[2].Quantity, 50u);
	H.DeliverResult(H.Sent[2].RequestId, AC_INVENTORY_ACTION_MERGE, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(50.9, true);
	TestEqual(TEXT("MergeStacks Done"), Listener->Finished[8].Status, EAcUiItemActionStatus::Done);
	TestEqual(TEXT("MergeStacks kind"), Listener->Finished[8].Kind, EAcUiItemActionKind::MergeStacks);
	TestEqual(TEXT("mismatched merge Refused"), Listener->Finished[9].Status, EAcUiItemActionStatus::Refused);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiInventoryUseDropGiveProtectionTest,
	"Mattekar.UI.ModInventory.UseDropGiveAndProtection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiInventoryUseDropGiveProtectionTest::RunTest(const FString& Parameters)
{
	FUiInventoryTestHarness H;
	UAcUiInventoryTestListener* Listener = NewObject<UAcUiInventoryTestListener>(GetTransientPackage());
	Listener->Bind(*H.ModInventory);

	// Wire a real UAcSettingsModel so CanActOnProtectedItems exercises the committed settings path.
	UAcSettingsModel* SettingsModel = NewObject<UAcSettingsModel>(GetTransientPackage());
	FAcInventoryDomainTestAccess::ConnectSettings(*H.Domain, SettingsModel, {});

	constexpr int64 PotionIid = 0x70000401ll;
	constexpr int64 KitIid = 0x70000402ll;
	constexpr int64 ProtectedGemIid = 0x70000403ll;
	constexpr int64 StackableIid = 0x70000404ll;
	constexpr int64 WieldedTargetedIid = 0x70000405ll;
	constexpr int64 HighValueIid = 0x70000406ll;
	constexpr int64 RareItemIid = 0x70000407ll;
	constexpr int64 LateProtectedIid = 0x70000408ll;
	constexpr int64 FriendlyNpcIid = 0x80005555ll;
	constexpr int64 RockIid = 0x80006666ll;

	FAcUiModelTestAccess::SetUiInventoryTestTransport(*H.ModInventory, true, {},
		[](uint32 RecipientId) { return RecipientId == static_cast<uint32>(FriendlyNpcIid); });

	FAcUiInventoryItem Potion = H.MakeOwnedItem(PotionIid, 601, H.PlayerIid, 0, 5, 25, TEXT("Health Potion"));
	FAcUiInventoryItem Kit = H.MakeOwnedItem(KitIid, 602, H.PlayerIid, 1, 1, 1, TEXT("Healing Kit"));
	Kit.Useability = 0x00200008; // Targeted use bit set.
	FAcUiInventoryItem ProtectedGem = H.MakeOwnedItem(ProtectedGemIid, 603, H.PlayerIid, 2, 1, 1, TEXT("Protected Gem"));
	FAcUiInventoryItem Pyreals = H.MakeOwnedItem(StackableIid, 273, H.PlayerIid, 3, 100, 25000, TEXT("Pyreal"));
	FAcUiInventoryItem WieldedWand = H.MakeOwnedItem(WieldedTargetedIid, 604, H.PlayerIid, 4, 1, 1, TEXT("Wielded Targeted Wand"));
	WieldedWand.bWielded = true;
	WieldedWand.ValidWieldLocations = 0x01000000;
	WieldedWand.Useability = 0x00200008; // Targeted use bit set while wielded.
	FAcUiInventoryItem HighValueRelic = H.MakeOwnedItem(HighValueIid, 605, H.PlayerIid, 5, 1, 1, TEXT("High-Value Relic"));
	HighValueRelic.BaseValue = 500000;
	HighValueRelic.MetadataFlags = AC_INVENTORY_META_BURDEN_VALUE;
	FAcUiInventoryItem RareToken = H.MakeOwnedItem(RareItemIid, 606, H.PlayerIid, 6, 1, 1, TEXT("Rare Token"));
	RareToken.RareId = 1;
	RareToken.MetadataFlags = AC_INVENTORY_META_RARITY;
	FAcUiInventoryItem LateProtected = H.MakeOwnedItem(LateProtectedIid, 607, H.PlayerIid, 7, 1, 1, TEXT("Late Protected Item"));

	H.PublishOwnedInventory({Potion, Kit, ProtectedGem, Pyreals, WieldedWand, HighValueRelic, RareToken, LateProtected});
	TestTrue(TEXT("mark ProtectedGem protected via model"), H.Model->SetProtected(ProtectedGemIid, true));
	H.Step(60.0, true);

	// 1. Default protection setting is off -> CanActOnProtectedItems() is false.
	TestFalse(TEXT("protected items disallowed by default"), H.ModInventory->CanActOnProtectedItems());

	// 2. UseItem succeeds on consumable, refuses both unwielded and wielded target-requiring items without sending.
	int64 UsePotionId = 0;
	int64 UseKitId = 0;
	int64 UseWieldedTargetedId = 0;
	TestTrue(TEXT("UseItem potion queued"), H.ModInventory->UseItem(PotionIid, UsePotionId, Listener));
	TestTrue(TEXT("UseItem kit queued"), H.ModInventory->UseItem(KitIid, UseKitId, Listener));
	TestTrue(TEXT("UseItem wielded targeted item queued"),
		H.ModInventory->UseItem(WieldedTargetedIid, UseWieldedTargetedId, Listener));
	H.Step(60.0, true);
	TestEqual(TEXT("UseItem potion sent"), H.Sent.Num(), 1);
	TestEqual(TEXT("action is USE"), H.Sent[0].Action, static_cast<uint32>(AC_INVENTORY_ACTION_USE));
	H.DeliverResult(H.Sent[0].RequestId, AC_INVENTORY_ACTION_USE, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(60.3, true);
	if (!TestEqual(TEXT("3 UseItem results finished"), Listener->Finished.Num(), 3)) { return false; }
	TestEqual(TEXT("UseItem potion Done"), Listener->Finished[0].Status, EAcUiItemActionStatus::Done);
	TestEqual(TEXT("UseItem kit Refused without arming target mode"), Listener->Finished[1].Status,
		EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("UseItem wielded targeted Refused without arming target mode"), Listener->Finished[2].Status,
		EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("neither targeted item was sent as plain USE"), H.Sent.Num(), 1);

	// 3. UseItemOnTarget sends USE_SOURCE_ON_TARGET without changing selection.
	int64 UseOnSelfId = 0;
	TestTrue(TEXT("UseItemOnTarget queued"), H.ModInventory->UseItemOnTarget(KitIid, H.PlayerIid, UseOnSelfId, Listener));
	H.Step(60.3, true);
	TestEqual(TEXT("UseItemOnTarget sent"), H.Sent.Num(), 2);
	TestEqual(TEXT("action is USE_SOURCE_ON_TARGET"), H.Sent[1].Action,
		static_cast<uint32>(AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET));
	TestEqual(TEXT("target is PlayerIid"), H.Sent[1].TargetIid, H.PlayerIid);
	H.DeliverResult(H.Sent[1].RequestId, AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(60.4, true);
	TestEqual(TEXT("UseItemOnTarget Done"), Listener->Finished[3].Status, EAcUiItemActionStatus::Done);

	// 4a. Protected item refused at enqueue on DropItem and GiveItem while setting is off.
	int64 DropProtId = -1;
	int64 GiveProtId = -1;
	TestFalse(TEXT("protected drop refused at enqueue while setting off"),
		H.ModInventory->DropItem(ProtectedGemIid, 0, DropProtId, Listener));
	TestEqual(TEXT("refused drop yields request id 0"), DropProtId, 0ll);
	TestFalse(TEXT("protected give refused at enqueue while setting off"),
		H.ModInventory->GiveItem(ProtectedGemIid, FriendlyNpcIid, 0, GiveProtId, Listener));
	TestEqual(TEXT("refused give yields request id 0"), GiveProtId, 0ll);
	TestEqual(TEXT("no events fired for enqueue refusals"), Listener->Finished.Num(), 4);

	// 4b. Item marked protected AFTER enqueue is still refused at dispatch.
	int64 LateDropId = 0;
	int64 LateGiveId = 0;
	TestTrue(TEXT("unprotected drop queued"), H.ModInventory->DropItem(LateProtectedIid, 0, LateDropId, Listener));
	TestTrue(TEXT("unprotected give queued"),
		H.ModInventory->GiveItem(LateProtectedIid, FriendlyNpcIid, 0, LateGiveId, Listener));
	TestTrue(TEXT("mark LateProtected protected before dispatch"), H.Model->SetProtected(LateProtectedIid, true));
	H.Step(60.7, true);
	TestEqual(TEXT("neither late-protected transfer sent while setting off"), H.Sent.Num(), 2);
	if (!TestEqual(TEXT("6 finished after dispatch-time protected refusals"), Listener->Finished.Num(), 6)) { return false; }
	TestEqual(TEXT("late-protected drop Refused"), Listener->Finished[4].Status, EAcUiItemActionStatus::Refused);
	TestTrue(TEXT("late-protected drop reason mentions protected"), Listener->Finished[4].Reason.Contains(TEXT("protected")));
	TestEqual(TEXT("late-protected give Refused"), Listener->Finished[5].Status, EAcUiItemActionStatus::Refused);

	// 4c. First-party confirmation policy still refuses high-value, rare, and equipped transfers.
	int64 DropHighValueId = 0;
	int64 GiveHighValueId = 0;
	int64 DropRareId = 0;
	int64 DropEquippedId = 0;
	TestTrue(TEXT("high-value drop queued"), H.ModInventory->DropItem(HighValueIid, 0, DropHighValueId, Listener));
	TestTrue(TEXT("high-value give queued"),
		H.ModInventory->GiveItem(HighValueIid, FriendlyNpcIid, 0, GiveHighValueId, Listener));
	TestTrue(TEXT("rare drop queued"), H.ModInventory->DropItem(RareItemIid, 0, DropRareId, Listener));
	TestTrue(TEXT("equipped drop queued"), H.ModInventory->DropItem(WieldedTargetedIid, 0, DropEquippedId, Listener));
	H.Step(60.8, true);
	TestEqual(TEXT("no risky transfers sent without confirmation"), H.Sent.Num(), 2);
	if (!TestEqual(TEXT("10 finished after risky policy refusals"), Listener->Finished.Num(), 10)) { return false; }
	TestEqual(TEXT("high-value drop Refused"), Listener->Finished[6].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("high-value give Refused"), Listener->Finished[7].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("rare drop Refused"), Listener->Finished[8].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("equipped drop Refused"), Listener->Finished[9].Status, EAcUiItemActionStatus::Refused);

	// 5. GiveItem refuses self and non-offerable target; non-protected DropItem & GiveItem succeed (with partial stack).
	int64 GiveSelfId = 0;
	int64 GiveRockId = 0;
	int64 DropPartialId = 0;
	int64 GivePartialId = 0;
	TestTrue(TEXT("give self queued"), H.ModInventory->GiveItem(StackableIid, H.PlayerIid, 10, GiveSelfId, Listener));
	TestTrue(TEXT("give rock queued"), H.ModInventory->GiveItem(StackableIid, RockIid, 10, GiveRockId, Listener));
	TestTrue(TEXT("drop partial queued"), H.ModInventory->DropItem(StackableIid, 25, DropPartialId, Listener));
	TestTrue(TEXT("give partial queued"), H.ModInventory->GiveItem(StackableIid, FriendlyNpcIid, 15, GivePartialId, Listener));
	H.Step(60.8, true);
	TestEqual(TEXT("give self Refused"), Listener->Finished[10].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("give rock Refused"), Listener->Finished[11].Status, EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("drop partial sent"), H.Sent.Num(), 3);
	TestEqual(TEXT("action is DROP"), H.Sent[2].Action, static_cast<uint32>(AC_INVENTORY_ACTION_DROP));
	TestEqual(TEXT("drop qty is 25"), H.Sent[2].Quantity, 25u);
	H.DeliverResult(H.Sent[2].RequestId, AC_INVENTORY_ACTION_DROP, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(61.1, true);
	TestEqual(TEXT("drop partial Done"), Listener->Finished[12].Status, EAcUiItemActionStatus::Done);
	TestEqual(TEXT("give partial sent"), H.Sent.Num(), 4);
	TestEqual(TEXT("action is GIVE"), H.Sent[3].Action, static_cast<uint32>(AC_INVENTORY_ACTION_GIVE));
	TestEqual(TEXT("give target is FriendlyNpc"), H.Sent[3].TargetIid, static_cast<uint32>(FriendlyNpcIid));
	TestEqual(TEXT("give qty is 15"), H.Sent[3].Quantity, 15u);
	H.DeliverResult(H.Sent[3].RequestId, AC_INVENTORY_ACTION_GIVE, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(61.2, true);
	TestEqual(TEXT("give partial Done"), Listener->Finished[13].Status, EAcUiItemActionStatus::Done);

	// 6. Player enables "Allow Mods to Act on Protected Items" -> DropItem and GiveItem on protected ordinary item
	//    now succeed, while protected + high-value is STILL refused by confirmation policy.
	FMattekarLocalSettingsValues Committed = SettingsModel->GetCommitted();
	Committed.bAllowModsProtectedItems = true;
	SettingsModel->SetCommitted(Committed);
	TestTrue(TEXT("CanActOnProtectedItems true once enabled"), H.ModInventory->CanActOnProtectedItems());
	TestTrue(TEXT("mark HighValueRelic also protected"), H.Model->SetProtected(HighValueIid, true));

	int64 DropProtHighValueId = 0;
	int64 DropProtAllowedId = 0;
	int64 GiveProtAllowedId = 0;
	TestTrue(TEXT("protected high-value drop queued after opt-in"),
		H.ModInventory->DropItem(HighValueIid, 0, DropProtHighValueId, Listener));
	TestTrue(TEXT("protected drop queued after opt-in"),
		H.ModInventory->DropItem(ProtectedGemIid, 0, DropProtAllowedId, Listener));
	TestTrue(TEXT("protected give queued after opt-in"),
		H.ModInventory->GiveItem(ProtectedGemIid, FriendlyNpcIid, 0, GiveProtAllowedId, Listener));
	H.Step(61.5, true);
	TestEqual(TEXT("protected high-value drop still Refused"), Listener->Finished[14].Status,
		EAcUiItemActionStatus::Refused);
	TestEqual(TEXT("protected drop sent after opt-in"), H.Sent.Num(), 5);
	TestEqual(TEXT("protected drop action is DROP"), H.Sent[4].Action, static_cast<uint32>(AC_INVENTORY_ACTION_DROP));
	H.DeliverResult(H.Sent[4].RequestId, AC_INVENTORY_ACTION_DROP, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(61.8, true);
	TestEqual(TEXT("protected drop Done"), Listener->Finished[15].Status, EAcUiItemActionStatus::Done);
	TestEqual(TEXT("protected give sent after opt-in"), H.Sent.Num(), 6);
	TestEqual(TEXT("protected give action is GIVE"), H.Sent[5].Action, static_cast<uint32>(AC_INVENTORY_ACTION_GIVE));
	H.DeliverResult(H.Sent[5].RequestId, AC_INVENTORY_ACTION_GIVE, AC_INVENTORY_OPERATION_SUCCEEDED);
	H.Step(61.9, true);
	TestEqual(TEXT("protected give Done"), Listener->Finished[16].Status, EAcUiItemActionStatus::Done);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
