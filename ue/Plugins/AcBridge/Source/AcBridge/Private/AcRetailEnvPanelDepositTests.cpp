#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcHudLayoutTestViewport.h"
#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryTestAccess.h"
#include "AcInventoryWidget.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailEnvPanelDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "Engine/GameViewportClient.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Styling/SlateBrush.h"

namespace
{
	class FAcLootDepositWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		void SetMeterValue(uint32, float) override {}
		void SetText(uint32, const FString&) override {}
		void SetState(uint32, uint32) override {}
		void SetVisible(uint32, bool) override {}
		const FSlateBrush& GetBrush() override { return Brush; }
		bool FindItemSlotAt(const FIntPoint& Pixel, uint32& OutListId, int32& OutIndex) const override
		{
			OutIndex = 0;
			OutListId = Pixel.X < 32 ? AcEnvPanelRetail::TopContainerList :
				Pixel.X < 64 ? AcEnvPanelRetail::ContainerList : AcEnvPanelRetail::ItemList;
			return true;
		}

	private:
		FSlateBrush Brush;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailEnvPanelLootDepositTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanelLootDeposit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailEnvPanelLootDepositTest::RunTest(const FString&)
{
	using namespace AcInventoryWidgetTests;
	FHudLayoutTestViewport Viewport(UGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* Bridge = Viewport.World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailEnvPanelDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailEnvPanelDomain>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
	UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	if (!TestNotNull(TEXT("The loot page exists"), Domain) || !TestNotNull(TEXT("and its inventory model"), Model))
	{
		return false;
	}
	UAcInventoryWidget* Widget = CreateWidget<UAcInventoryWidget>(Viewport.World, UAcInventoryWidget::StaticClass());
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	if (!TestNotNull(TEXT("The owned Inventory exists"), Widget))
	{
		return false;
	}
	Inventory->ConnectForTesting(*Manager, *Widget);
	Widget->SetInventoryDomain(Inventory);
	Manager->Present(Widget);
	TArray<FAcInventoryOperationRequest> Sent;
	FAcInventoryDomainTestAccess::ConnectSink(*Inventory, Sent);
	ON_SCOPE_EXIT
	{
		FAcInventoryDomainTestAccess::Disconnect(*Inventory);
		Widget->RemoveFromParent();
	};

	constexpr int64 RootIid = 0x80003201;
	constexpr int64 ExternalPackIid = 0x80003202;
	constexpr int64 SwordIid = 0x80003203;
	constexpr int64 DartsIid = 0x80003204;
	constexpr int64 RootCoinIid = 0x80003205;
	constexpr int64 PackedCoinIid = 0x80003206;
	constexpr int64 OwnedChildIid = 0x80003207;
	Publish(*Model, {MakeItem(SwordIid, TEXT("Sword"), PlayerIid, 0),
		MakeItem(DartsIid, TEXT("Dart"), PlayerIid, 1, 10), MakePack(PackIid, TEXT("Pack"), 0),
		MakeItem(OwnedChildIid, TEXT("Apple"), PackIid, 0)});
	FAcUiExternalContainer Container;
	Container.bValid = Container.bComplete = Container.bActive = true;
	Container.RootIid = RootIid;
	Container.Generation = 10;
	Container.SessionGeneration = 3;
	Container.ItemCapacity = 8;
	Container.ContainerCapacity = 2;
	FAcUiInventoryItem ExternalPack = MakePack(ExternalPackIid, TEXT("Sack"), 0, 4);
	ExternalPack.ParentIid = RootIid;
	Model->ReplaceExternalSnapshot(Container, {ExternalPack, MakeItem(RootCoinIid, TEXT("Coin"), RootIid, 0),
		MakeItem(PackedCoinIid, TEXT("Coin"), ExternalPackIid, 0)});
	Domain->ShownPage = UAcRetailEnvPanelDomain::EPage::Loot;
	Domain->Window = MakeShared<FAcLootDepositWindow>();
	Domain->SlotItems.Add(AcEnvPanelRetail::TopContainerList, {RootIid});
	Domain->SlotItems.Add(AcEnvPanelRetail::ContainerList, {ExternalPackIid});
	Domain->SlotItems.Add(AcEnvPanelRetail::ItemList, {RootCoinIid});
	UAcInventoryDragOperation* Drag = NewObject<UAcInventoryDragOperation>(Viewport.World);
	Drag->PrimaryIid = SwordIid;
	Drag->SourceIids = {SwordIid};
	const FIntPoint RootPoint(0, 0);
	const FIntPoint PackPoint(32, 0);
	const FIntPoint ItemsPoint(64, 0);
	TestTrue(TEXT("An eligible owned item marks the loot page as a destination"), Domain->HandleDragOver(*Drag, RootPoint));
	TestTrue(TEXT("Its drop belongs to the page"), Domain->HandleDrop(*Drag, RootPoint));
	if (!TestEqual(TEXT("One store request is sent"), Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("It names the root and its first free item ordinal"),
		Sent[0].Action == AC_INVENTORY_ACTION_STORE_EXACT && Sent[0].SourceIid == SwordIid &&
		Sent[0].TargetIid == RootIid && Sent[0].DestinationIid == RootIid && Sent[0].OrdinalOrWieldLocation == 1u);
	FAcUiInventoryItem Unchanged;
	TestTrue(TEXT("The item remains owned until the server says otherwise"),
		Model->FindItem(SwordIid, Unchanged) && Unchanged.ParentIid == PlayerIid);
	const auto RefuseLast = [&Sent, Inventory]()
	{
		FAcInventoryDomainTestAccess::Deliver(*Inventory, Answer(Sent.Last(), AC_INVENTORY_OPERATION_FAILED));
		Sent.Reset();
	};
	RefuseLast();

	Domain->ShownPackIid = ExternalPackIid;
	TestTrue(TEXT("Dropping on the item strip uses its open child pack"), Domain->HandleDrop(*Drag, ItemsPoint));
	if (!TestEqual(TEXT("One request to the child pack"), Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("The child pack has its own free ordinal"), Sent[0].DestinationIid == ExternalPackIid &&
		Sent[0].TargetIid == RootIid && Sent[0].OrdinalOrWieldLocation == 1u);
	RefuseLast();
	TestEqual(TEXT("The root icon overrides the open child"), Domain->FindLootDropDestination(RootPoint), RootIid);
	Domain->ShownPackIid = 0;
	TestEqual(TEXT("An occupied pack slot chooses that pack"), Domain->FindLootDropDestination(PackPoint), ExternalPackIid);

	Drag->PrimaryIid = DartsIid;
	Drag->SourceIids = {DartsIid};
	Inventory->SetStackSplit(DartsIid, 7);
	TestTrue(TEXT("The partial stack drop is handled"), Domain->HandleDrop(*Drag, RootPoint));
	if (!TestEqual(TEXT("Only one direct split is sent"), Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("Seven are split straight into the root, with its current session"),
		Sent[0].Action == AC_INVENTORY_ACTION_SPLIT && Sent[0].SourceIid == DartsIid &&
		Sent[0].DestinationIid == RootIid && Sent[0].Quantity == 7u && Sent[0].ExternalGeneration == 10u);
	TestTrue(TEXT("The source count stays authoritative"), Model->FindItem(DartsIid, Unchanged) && Unchanged.StackSize == 10);
	RefuseLast();

	UAcInventoryPackDragOperation* Pack = NewObject<UAcInventoryPackDragOperation>(Viewport.World);
	Pack->PackIid = PackIid;
	Pack->PrimaryIid = PackIid;
	Pack->SourceIids = {PackIid};
	TestTrue(TEXT("A portable container is submitted as one object"), Domain->HandleDrop(*Pack, RootPoint));
	if (!TestEqual(TEXT("Its contents are not separately deposited"), Sent.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The request names the pack"), Sent[0].SourceIid, static_cast<uint32>(PackIid));
	RefuseLast();
	TestTrue(TEXT("A refused pack still owns its child"),
		Model->FindItem(OwnedChildIid, Unchanged) && Unchanged.ParentIid == PackIid);

	Container.bActive = false;
	Model->ReplaceExternalSnapshot(Container, {});
	TestFalse(TEXT("A closed session does not admit an owned drag"), Domain->HandleDragOver(*Drag, RootPoint));
	TestTrue(TEXT("Its refused drop is consumed instead of falling through to the world"), Domain->HandleDrop(*Drag, RootPoint));
	TestTrue(TEXT("No request is sent after closing"), Sent.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailEnvPanelExamineTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanelExamine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailEnvPanelExamineTest::RunTest(const FString&)
{
	// #7127: a right press on an item slot of the env panel examines it, as the Inventory's does (#6643).
	FHudLayoutTestViewport Viewport(UGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* Bridge = Viewport.World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailEnvPanelDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailEnvPanelDomain>() : nullptr;
	const UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
	if (!TestNotNull(TEXT("The env panel exists"), Domain) || !TestNotNull(TEXT("and can send an examine"), Input))
	{
		return false;
	}
	constexpr int64 RootIid = 0x80003301;
	constexpr int64 CowlIid = 0x80003302;
	Domain->ShownPage = UAcRetailEnvPanelDomain::EPage::Loot;
	Domain->Window = MakeShared<FAcLootDepositWindow>();
	Domain->SlotItems.Add(AcEnvPanelRetail::TopContainerList, {RootIid});
	Domain->SlotItems.Add(AcEnvPanelRetail::ContainerList, {0});
	Domain->SlotItems.Add(AcEnvPanelRetail::ItemList, {CowlIid});
	const bool bWasShown = Domain->bShown;
	ON_SCOPE_EXIT
	{
		Domain->bShown = bWasShown;
		Domain->Window.Reset();
		Domain->SlotItems.Reset();
	};
	const uint32 Prior = Input->GetExamineRequestCount();
	Domain->bShown = false;
	TestFalse(TEXT("A hidden panel leaves the press alone"), Domain->HandleRightPressed(FIntPoint(64, 0)));
	Domain->bShown = true;
	TestTrue(TEXT("A right press on a loot item is the panel's"), Domain->HandleRightPressed(FIntPoint(64, 0)));
	TestEqual(TEXT("It sends one examine"), Input->GetExamineRequestCount(), Prior + 1u);
	TestEqual(TEXT("for the item in the slot"), Input->GetLastExamineIid(), static_cast<uint32>(CowlIid));
	TestTrue(TEXT("The container's own slot examines the container"), Domain->HandleRightPressed(FIntPoint(0, 0)));
	TestEqual(TEXT("naming it"), Input->GetLastExamineIid(), static_cast<uint32>(RootIid));
	TestTrue(TEXT("An empty slot still takes the press"), Domain->HandleRightPressed(FIntPoint(32, 0)));
	TestEqual(TEXT("but examines nothing"), Input->GetExamineRequestCount(), Prior + 2u);
	Domain->ShownPage = UAcRetailEnvPanelDomain::EPage::None;
	TestTrue(TEXT("With no page shown the press is taken"), Domain->HandleRightPressed(FIntPoint(64, 0)));
	TestEqual(TEXT("and examines nothing"), Input->GetExamineRequestCount(), Prior + 2u);
	return true;
}

#endif
