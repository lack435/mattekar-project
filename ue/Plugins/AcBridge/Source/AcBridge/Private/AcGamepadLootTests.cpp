#include "AcGamepadLoot.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalContainerTestFixture.h"
#include "AcUiDockingTestFixture.h"

#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #9506: looting with a gamepad, on the loot window's fixture: requests go to a list, and the test answers them.

namespace AcGamepadLootTests
{
	using namespace AcExternalContainerWidgetTests;

	constexpr int64 SilverIid = CoinIid + 1;
	constexpr int64 CopperIid = CoinIid + 2;

	/** The three coins in an open container, taken and answered one at a time. */
	struct FPile
	{
		FLootWindow Window;
		TArray<FAcUiInventoryItem> Pack;
		TArray<FAcUiInventoryItem> Left = ThreeCoins();
		FContainerShape Shape;
		int64 Generation = 10;

		bool Open(FAutomationTestBase& Test)
		{
			if (!Window.Open(Test))
			{
				return false;
			}
			Publish();
			return true;
		}
		FAcGamepadLoot& Loot() const { return Window.Domain->GetGamepadLoot(); }
		bool Take(int64 Iid) const { return Loot().Take(*Window.Domain, Iid); }
		void Publish()
		{
			++Generation;
			PublishInventory(Window.Model(), Generation, Pack);
			PublishContainer(Window.Model(), Generation, Left, Shape);
			Tick();
		}
		void Tick() const { FAcInventoryDomainTestAccess::Tick(*Window.Domain); }
		void Refuse(int32 Error) const
		{
			FAcUiInventoryOperationResult Result = Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_FAILED);
			Result.Error = Error;
			FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Result);
			Tick();
		}
		/** The game gives what was asked for last, and its snapshots follow. */
		void Give()
		{
			const FAcInventoryOperationRequest Asked = Window.Sent.Last();
			FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
				Answer(Asked, AC_INVENTORY_OPERATION_SUCCEEDED, Generation + 1, Generation + 1));
			Left.RemoveAll([&Asked](const FAcUiInventoryItem& Each) { return Each.Iid == Asked.SourceIid; });
			Pack.Add(MakeItem(Asked.SourceIid, TEXT("Coin"), PlayerIid, Pack.Num()));
			Publish();
		}
		/** The items the window shows, by what follows the first coin's id. */
		FString Shown() const
		{
			FString Out;
			for (const UAcInventoryItemWidget* Slot : FAcExternalContainerWidgetTestAccess::Slots(*Window.Container))
			{
				Out += FString::Printf(TEXT("%lld"), Slot->GetTile()->GetPayload().Id - CoinIid);
			}
			return Out;
		}
		/** What was sent: a take by its item as Shown has it, c for the close. */
		FString Sent() const
		{
			FString Out;
			for (const FAcInventoryOperationRequest& Each : Window.Sent)
			{
				Out += Each.Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL ? FString(TEXT("c"))
					: FString::Printf(TEXT("%lld"), static_cast<int64>(Each.SourceIid) - CoinIid);
			}
			return Out;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLootPicksTest, "Mattekar.UI.ExternalContainer.GamepadPicks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLootPicksTest::RunTest(const FString&)
{
	using namespace AcGamepadLootTests;
	{
		FPile Pile;
		if (!Pile.Open(*this))
		{
			return false;
		}
		TestTrue(TEXT("quick presses are all taken"), Pile.Take(CoinIid) && Pile.Take(SilverIid));
		TestEqual(TEXT("and leave the list at once"), Pile.Shown(), FString(TEXT("2")));
		TestEqual(TEXT("with one request at a time"), Pile.Sent(), FString(TEXT("0")));
		TestFalse(TEXT("no item is taken twice"), Pile.Take(CoinIid));
		Pile.Give();
		TestEqual(TEXT("the answer sends the next"), Pile.Sent(), FString(TEXT("01")));
		Pile.Give();
		TestEqual(TEXT("what is left keeps it open"), Pile.Sent(), FString(TEXT("01")));
		Pile.Take(CopperIid);
		Pile.Refuse(AC_INVENTORY_ERROR_SERVER_REFUSED);
		TestEqual(TEXT("one refused is back in its place"), Pile.Shown(), FString(TEXT("2")));
		TestTrue(TEXT("with the reason"), Pile.Window.Footer().StartsWith(TEXT("Couldn't")));
		TestEqual(TEXT("and the container stays open"), Pile.Sent(), FString(TEXT("012")));
		Pile.Take(CopperIid);
		Pile.Give();
		TestEqual(TEXT("taking the last closes it"), Pile.Sent(), FString(TEXT("0122c")));
	}
	{
		FPile Pile;
		Pile.Open(*this);
		Pile.Take(CoinIid);
		Pile.Take(SilverIid);
		Pile.Refuse(AC_INVENTORY_ERROR_SERVER_REFUSED);
		TestEqual(TEXT("a refusal drops what waited"), Pile.Shown() + TEXT(" ") + Pile.Sent(), FString(TEXT("012 0")));
		Pile.Take(CoinIid);
		Pile.Take(SilverIid);
		Pile.Loot().DropWaiting(*Pile.Window.Domain);
		TestEqual(TEXT("and so does going on to something else"), Pile.Shown(), FString(TEXT("12")));
		Pile.Give();
		TestEqual(TEXT("which is not sent later"), Pile.Sent(), FString(TEXT("00")));
	}
	{
		FPile Pile;
		Pile.Shape.bHouseHook = true;
		Pile.Left.SetNum(1);
		Pile.Open(*this);
		Pile.Take(CoinIid);
		Pile.Give();
		TestEqual(TEXT("a house hook emptied stays open"), Pile.Sent(), FString(TEXT("0")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLootClosesTest, "Mattekar.UI.ExternalContainer.GamepadCloses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLootClosesTest::RunTest(const FString&)
{
	using namespace AcGamepadLootTests;
	{
		FPile Pile;
		if (!Pile.Open(*this))
		{
			return false;
		}
		Pile.Take(CoinIid);
		Pile.Take(SilverIid);
		TestTrue(TEXT("B with a take under way"), Pile.Loot().Close(*Pile.Window.Domain));
		TestFalse(TEXT("takes nothing more"), Pile.Take(CopperIid));
		Pile.Give();
		TestEqual(TEXT("and closes after it"), Pile.Sent(), FString(TEXT("0c")));
		TestTrue(TEXT("a second B is still the container's"), Pile.Loot().Close(*Pile.Window.Domain));
		TestEqual(TEXT("and asks once"), Pile.Sent(), FString(TEXT("0c")));
	}
	const auto LootAll = [this](FPile& Pile)
	{
		FAcGamepadWindow Offer;
		Pile.Window.Container->DescribeForGamepad(Offer);
		if (TestTrue(TEXT("Y is Loot All"), static_cast<bool>(Offer.Main)))
		{
			Offer.Main();
		}
	};
	{
		FPile Pile;
		Pile.Left.SetNum(1);
		Pile.Open(*this);
		LootAll(Pile);
		TestEqual(TEXT("Loot All waits for the game"), Pile.Sent(), FString(TEXT("0")));
		Pile.Give();
		Pile.Tick();
		TestEqual(TEXT("and closes what it emptied"), Pile.Sent(), FString(TEXT("0c")));

		Pile.Left = ThreeCoins();
		Pile.Left.RemoveAt(0, 2);
		Pile.Shape.SessionGeneration = Session + 1;
		FAcInventoryDomainTestAccess::Deliver(*Pile.Window.Domain,
			Answer(Pile.Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
		Pile.Publish();
		LootAll(Pile);
		Pile.Give();
		Pile.Tick();
		TestEqual(TEXT("and the next corpse too"), Pile.Sent(), FString(TEXT("0c2c")));
	}
	{
		FPile Pile;
		Pile.Left.SetNum(1);
		Pile.Open(*this);
		LootAll(Pile);
		Pile.Refuse(AC_INVENTORY_ERROR_SERVER_REFUSED);
		Pile.Tick();
		TestEqual(TEXT("something left behind keeps it open"), Pile.Sent(), FString(TEXT("0")));
	}
	{
		FPile Pile;
		Pile.Left.SetNum(1);
		Pile.Open(*this);
		Pile.Window.Find<UAcUiButton>(TEXT("ContainerLootAll"))->OnClicked.Broadcast();
		Pile.Give();
		Pile.Tick();
		TestEqual(TEXT("the mouse's Loot All leaves the window open, as before"), Pile.Sent(), FString(TEXT("0")));
	}
	return true;
}

// The user's report: one press closed only the Inventory that had opened with the corpse, a second the corpse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLootOnePressTest, "Mattekar.UI.ExternalContainer.GamepadClosesBoth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLootOnePressTest::RunTest(const FString&)
{
	using namespace AcUiDockingRuntimeTests;
	const auto IsFirstStepTheLoots = [](const FDockFixture& Fixture)
	{
		FAcUiEscapeInputs Inputs;
		Fixture.WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		// A window with nothing to dismiss passes that step on to its close.
		const FAcUiEscapeStep* First = Steps.FindByPredicate([&Fixture](const FAcUiEscapeStep& Step)
		{
			return Step.Kind == EAcUiEscapeStepKind::WindowClose || AcGamepadLoot::IsLootStep(*Fixture.WindowManager, Step);
		});
		return First && AcGamepadLoot::IsLootStep(*Fixture.WindowManager, *First);
	};
	for (const bool bDocking : {true, false})
	{
		const FString Label = bDocking ? TEXT("docking on: ") : TEXT("docking off: ");
		FDockFixture Fixture;
		if (!Fixture.Open(*this, true))
		{
			return false;
		}
		Fixture.WindowManager->SetDockingEnabledForTesting(bDocking);
		// The corpse's window moved away by the player: it and the Inventory are two windows then.
		const FVector2D Size(760.0, 190.0);
		Fixture.WindowManager->GetLayoutProfiles().SetPanelPlacement(GTray, (FVector2D(100.0, 800.0) + Size * 0.5) / GView,
			&Size, 0.0, true);
		Fixture.WindowManager->PushLayoutProfile();
		Fixture.OpenChest();
		Fixture.Settle();
		TestTrue(Label + TEXT("the Inventory opened with it"), Fixture.Inventory->IsVisible());
		for (const FName Top : {GInventory, GTray})
		{
			Fixture.WindowManager->Activate(Top);
			Fixture.Settle();
			TestTrue(Label + TEXT("B is the corpse's whichever is on top"), IsFirstStepTheLoots(Fixture));
		}
		TestTrue(Label + TEXT("one B asks for the close"), Fixture.Domain->GetGamepadLoot().Close(*Fixture.Domain) &&
			Fixture.Sent.Num() == 1 && Fixture.Sent[0].Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL);
		Fixture.CloseChest();
		Fixture.Settle();
		TestTrue(Label + TEXT("and both are gone"), !Fixture.Inventory->IsVisible() && !Fixture.Tray->IsEffectivelyShown());

		// One the player had open is theirs.
		Fixture.Inventory->SetInventoryOpen(true);
		Fixture.Settle();
		Fixture.OpenChest();
		Fixture.Settle();
		Fixture.WindowManager->Activate(GInventory);
		Fixture.Settle();
		TestFalse(Label + TEXT("the player's own Inventory on top closes as ever"), IsFirstStepTheLoots(Fixture));
		Fixture.WindowManager->Activate(GTray);
		Fixture.Settle();
		TestTrue(Label + TEXT("the corpse on top is what closes"), IsFirstStepTheLoots(Fixture));
		Fixture.CloseChest();
		Fixture.Settle();
		TestTrue(Label + TEXT("and leaves the Inventory open"), Fixture.Inventory->IsVisible());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLootSightTest, "Mattekar.Input.Gamepad.LootBehindWalls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLootSightTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("a world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const auto AddBox = [World](const FVector& At, const FVector& Extent)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
		Actor->SetRootComponent(Box);
		Box->SetBoxExtent(Extent);
		Box->SetWorldLocation(At);
		Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Box->SetCollisionResponseToAllChannels(ECR_Ignore);
		Box->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Box->RegisterComponent();
		return Actor;
	};
	const FVector Body(20.0, 20.0, 10.0);
	const AActor* Player = AddBox(FVector::ZeroVector, Body);
	TMap<uint32, TWeakObjectPtr<AActor>> Corpses;
	Corpses.Add(1, AddBox(FVector(400.0, 0.0, 0.0), Body));
	Corpses.Add(2, AddBox(FVector(-400.0, 0.0, 0.0), Body));
	Corpses.Add(3, AddBox(FVector(0.0, 400.0, 0.0), Body));
	Corpses.Add(4, AddBox(FVector(-2000.0, 0.0, 0.0), Body));
	AddBox(FVector(-200.0, 0.0, 150.0), FVector(10.0, 200.0, 150.0));
	AddBox(FVector(0.0, 200.0, 30.0), FVector(200.0, 10.0, 30.0));
	const TArray<uint32> Hidden = AcGamepadLoot::FindBehindWalls(*World, *Player, Corpses);
	TestTrue(TEXT("only the near one behind the wall is hidden, not one behind a low ledge"),
		Hidden.Num() == 1 && Hidden[0] == 2);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
