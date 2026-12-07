#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryHelpers.h"
#include "AcInventoryWidgetParts.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#include "AcInventoryDragOperation.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcCraftingDomain.h"
#include "AcCraftingWidget.h"
#include "AcInventoryTestAccess.h"
#include "AcJournalWidget.h"
#include "AcUiModelTestAccess.h"
#include "AcVendorWidgetTestFixture.h"

// ADR 0046 P3, the Inventory's fix-ups from play. The footer reports only the window's own requests
// (the game's notice about something no request asked for once read "Couldn't do that that"), and
// names what was refused in the player's words. Dragging rearranges: in Pack order an item dropped
// on another goes before or after it by the pointer's side, between the slots it goes where the
// pointer is (a gap, a row's end; the end only from below the last row), onto a stack of its kind it
// combines (as retail merges first), and a sorted view only combines. The window is presented on a
// game viewport overlay the test owns with a domain that has no bridge: its requests go to a list,
// and the test delivers the answers; the drag tests lay it out and point at its slots.

namespace AcInventoryDropTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 AxeIid = 0x80000101;
	constexpr int64 BowIid = 0x80000102;
	constexpr int64 CapIid = 0x80000103;
	constexpr int64 DirkIid = 0x80000104;
	constexpr int32 PyrealWcid = 273;

	FAcUiInventoryItem Stack(int64 Iid, const TCHAR* Name, int32 Ordinal, int32 Count, int32 Wcid = PyrealWcid)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, PlayerIid, Ordinal, Count);
		Item.Wcid = Wcid;
		return Item;
	}

	/** The main pack in its order: an axe, a bow, a cap and a dirk. */
	TArray<FAcUiInventoryItem> FourItems()
	{
		return {MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0), MakeItem(BowIid, TEXT("Bow"), PlayerIid, 1),
			MakeItem(CapIid, TEXT("Cap"), PlayerIid, 2), MakeItem(DirkIid, TEXT("Dirk"), PlayerIid, 3)};
	}

	/** Every widget in the picture rooted at Root, Root first. */
	void CollectPicture(UWidget* Root, TArray<UWidget*>& OutWidgets)
	{
		if (Root == nullptr)
		{
			return;
		}
		OutWidgets.Add(Root);
		if (const UPanelWidget* Panel = Cast<UPanelWidget>(Root))
		{
			for (int32 Index = 0; Index < Panel->GetChildrenCount(); ++Index)
			{
				CollectPicture(Panel->GetChildAt(Index), OutWidgets);
			}
		}
	}

	/** The drag's picture laid out as Slate would draw it at the pointer: its desired size. */
	FVector2D PictureSize(UDragDropOperation& Operation)
	{
		const TSharedRef<SWidget> Built = Operation.DefaultDragVisual->TakeWidget();
		Built->SlatePrepass(1.0f);
		return FVector2D(Built->GetDesiredSize());
	}
}

// The footer says what the game refused of the window's own requests, and nothing else: not the
// game's own notices (no request, flagged foreign), not another window's actions; and a foreign
// success never clears a refusal the player has not seen answered.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryFooterIgnoresForeignResultsTest,
	"Mattekar.UI.Inventory.FooterIgnoresForeignResults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryFooterIgnoresForeignResultsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), FourItems());
	const int32 Foreign = AC_INVENTORY_RESULT_TERMINAL | AC_INVENTORY_RESULT_FOREIGN_NATIVE;
	Window.Model().AppendOperationResult(Result(0, AC_INVENTORY_ACTION_NONE, AC_INVENTORY_OPERATION_FAILED, 0, Foreign));
	TestTrue(TEXT("the game refusing something no request asked for says nothing"), Window.Footer().IsEmpty());
	Window.Model().AppendOperationResult(Result(0, AC_INVENTORY_ACTION_DROP, AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_NATIVE_REJECTED, Foreign));
	TestTrue(TEXT("nor does a foreign notice that names an action"), Window.Footer().IsEmpty());
	Window.Model().AppendOperationResult(Result(41, AC_INVENTORY_ACTION_TAKE_EXACT, AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_NATIVE_REJECTED));
	TestTrue(TEXT("nor the loot window's take (its own footer says it)"), Window.Footer().IsEmpty());
	Window.Model().AppendOperationResult(Result(42, AC_INVENTORY_ACTION_DROP, AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_NATIVE_REJECTED));
	TestEqual(TEXT("the window's own refused drop says so"), Window.Footer(),
		FString(TEXT("Couldn't drop that: the game wouldn't allow it.")));
	TestTrue(TEXT("as a warning"), Window.FooterTone() == EAcUiTone::Warning);
	Window.Model().AppendOperationResult(Result(0, AC_INVENTORY_ACTION_NONE, AC_INVENTORY_OPERATION_SUCCEEDED, 0, Foreign));
	TestEqual(TEXT("a foreign success does not clear it"), Window.Footer(),
		FString(TEXT("Couldn't drop that: the game wouldn't allow it.")));
	Window.Model().AppendOperationResult(Result(43, AC_INVENTORY_ACTION_MOVE_EXACT, AC_INVENTORY_OPERATION_SUCCEEDED));
	TestTrue(TEXT("the window's next success does"), Window.Footer().IsEmpty());
	return true;
}

// A drop as the player makes it: the request goes out, the game accepts it, sends a notice about
// something else meanwhile, and the drop succeeds. No warning appears at any point.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDropIgnoresForeignNoticeTest,
	"Mattekar.UI.Inventory.DropIgnoresForeignNotice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDropIgnoresForeignNoticeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), FourItems());
	if (!TestTrue(TEXT("the drop is sent"), Window.Domain->DropItem(AxeIid, 1, true, true) && Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == AC_INVENTORY_ACTION_DROP))
	{
		return false;
	}
	const FAcInventoryOperationRequest Drop = Window.Sent[0];
	Window.Model().AppendOperationResult(Answer(Drop, AC_INVENTORY_OPERATION_ACCEPTED));
	Window.Model().AppendOperationResult(Result(0, AC_INVENTORY_ACTION_NONE, AC_INVENTORY_OPERATION_FAILED, 0,
		AC_INVENTORY_RESULT_TERMINAL | AC_INVENTORY_RESULT_FOREIGN_NATIVE));
	TestTrue(TEXT("the game's notice about something else shows nothing"), Window.Footer().IsEmpty() &&
		Window.FooterTone() != EAcUiTone::Warning);
	Window.Model().AppendOperationResult(Answer(Drop, AC_INVENTORY_OPERATION_SUCCEEDED));
	TestTrue(TEXT("nor does the drop's success"), Window.Footer().IsEmpty());
	TestTrue(TEXT("a second drop is sent"), Window.Domain->DropItem(BowIid, 1, true, true) && Window.Sent.Num() == 2);
	Window.Model().AppendOperationResult(Answer(Window.Sent[1], AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_TIMEOUT));
	TestEqual(TEXT("a drop the game did not confirm says so"), Window.Footer(),
		FString(TEXT("Couldn't drop that: the game didn't say whether it worked.")));
	return true;
}

// Every refusal the window can show names the action ("Couldn't combine those stacks: ..."), never
// "do that" or "that that", and says "something went wrong" only for Mattekar's own mistakes (no
// error, a malformed request, an action the bridge lacks). Other windows' actions have no line here,
// and using an item says its result centre-screen, not in the footer (F6b), in the same words.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryRefusalCopyTest,
	"Mattekar.UI.Inventory.RefusalCopyEveryAction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryRefusalCopyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const int32 WindowActions[] = {AC_INVENTORY_ACTION_USE, AC_INVENTORY_ACTION_EQUIP_EXACT,
		AC_INVENTORY_ACTION_EQUIP_AUTOMATIC, AC_INVENTORY_ACTION_STOW, AC_INVENTORY_ACTION_MOVE_EXACT,
		AC_INVENTORY_ACTION_MERGE, AC_INVENTORY_ACTION_SPLIT, AC_INVENTORY_ACTION_GIVE, AC_INVENTORY_ACTION_DROP,
		AC_INVENTORY_ACTION_EQUIP_SLOT, AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET};
	for (const int32 Action : WindowActions)
	{
		const bool bUse = Action == AC_INVENTORY_ACTION_USE || Action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET;
		TestEqual(FString::Printf(TEXT("action %d is the footer's unless it uses an item"), Action),
			AcInventoryHelpers::IsInventoryWindowAction(Action), !bUse);
		for (int32 Error = AC_INVENTORY_ERROR_NONE; Error <= AC_INVENTORY_ERROR_SERVER_REFUSED; ++Error)
		{
			const FString Line = AcInventoryHelpers::InventoryRefusalText(Action, Error).ToString();
			const bool bMattekarMistake = Error == AC_INVENTORY_ERROR_NONE || Error == AC_INVENTORY_ERROR_INVALID_REQUEST ||
				Error == AC_INVENTORY_ERROR_NOT_IMPLEMENTED;
			TestTrue(FString::Printf(TEXT("'%s' names what was refused"), *Line), Line.StartsWith(TEXT("Couldn't ")) &&
				!Line.Contains(TEXT("that that")) && !Line.Contains(TEXT("do that")));
			TestEqual(FString::Printf(TEXT("'%s' blames Mattekar only for its own mistakes"), *Line),
				Line.Contains(TEXT("something went wrong")), bMattekarMistake);
		}
	}
	TestEqual(TEXT("combining reads as the player says it"),
		AcInventoryHelpers::InventoryRefusalText(AC_INVENTORY_ACTION_MERGE, AC_INVENTORY_ERROR_NATIVE_REJECTED).ToString(),
		FString(TEXT("Couldn't combine those stacks: the game wouldn't allow it.")));
	const int32 OtherActions[] = {AC_INVENTORY_ACTION_NONE, AC_INVENTORY_ACTION_INSPECT, AC_INVENTORY_ACTION_TAKE_PREFERRED,
		AC_INVENTORY_ACTION_TAKE_EXACT, AC_INVENTORY_ACTION_VENDOR_COMMIT, AC_INVENTORY_ACTION_CLOSE_EXTERNAL,
		AC_INVENTORY_ACTION_STORE_EXACT, AC_INVENTORY_ACTION_PLACE_HOOK_EXACT};
	for (const int32 Action : OtherActions)
	{
		TestTrue(FString::Printf(TEXT("action %d has no line in the Inventory"), Action),
			!AcInventoryHelpers::IsInventoryWindowAction(Action) &&
			AcInventoryHelpers::InventoryRefusalText(Action, AC_INVENTORY_ERROR_NATIVE_REJECTED).IsEmpty());
	}
	return true;
}

// Where an item dropped on another lands in a pack (the server takes it out, then puts it in at the
// index), which half of a slot is its trailing half, and a full pack refusing an item from another.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackOrderInsertOrdinalTest,
	"Mattekar.Inventory.PackOrder.InsertOrdinal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackOrderInsertOrdinalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcInventoryWidgetParts::FPackDrop;
	using AcInventoryWidgetParts::PlanPackDrop;
	const TArray<int64> Order = {1, 2, 3, 4}; // A, B, C, D
	const auto Lands = [&Order](int64 Source, int64 Target, bool bAfter)
	{
		const FPackDrop Drop = PlanPackDrop(Order, Source, Target, bAfter, 24);
		return Drop.bMove ? Drop.Index : -1;
	};
	TestEqual(TEXT("A before C lands between B and C"), Lands(1, 3, false), 1);
	TestEqual(TEXT("A after C lands between C and D"), Lands(1, 3, true), 2);
	TestEqual(TEXT("D before B lands between A and B"), Lands(4, 2, false), 1);
	TestEqual(TEXT("D after B lands between B and C"), Lands(4, 2, true), 2);
	TestEqual(TEXT("A before B is where it is"), Lands(1, 2, false), -1);
	TestEqual(TEXT("C after B is where it is"), Lands(3, 2, true), -1);
	TestEqual(TEXT("an item on itself stays"), Lands(2, 2, true), -1);
	TestEqual(TEXT("from another pack, before B is B's place"), Lands(9, 2, false), 1);
	const FPackDrop Full = PlanPackDrop(Order, 9, 2, false, 4);
	TestTrue(TEXT("a full pack takes nothing more"), !Full.bMove && Full.bFull);
	TestTrue(TEXT("a pack of unknown size is never full"), PlanPackDrop(Order, 9, 2, true, 0).bMove);
	using AcInventoryWidgetParts::IsTrailingHalf;
	TestTrue(TEXT("left to right, the right half trails"), !IsTrailingHalf(10.0f, 48.0f, false) &&
		IsTrailingHalf(30.0f, 48.0f, false) && IsTrailingHalf(24.0f, 48.0f, false));
	TestTrue(TEXT("right to left, the left half trails"), IsTrailingHalf(10.0f, 48.0f, true) &&
		!IsTrailingHalf(30.0f, 48.0f, true));
	return true;
}

// Where a point on the grid falls between its items: in the gap between two neighbours it is
// between them, in the room past a row's last item it is after that item (a short row in My order
// too), below the last row it is after everything; a gap between rows goes with the cell it
// borders; right to left the columns run from the right; a list reads down.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryGridDropPlaceTest,
	"Mattekar.Inventory.PackOrder.GridDropPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryGridDropPlaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcInventoryWidgetParts::GridDropPlace;
	// Ten items, seven to a row of 52-unit cells: row 0 full, row 1 holding three.
	const FVector2D Pitch(52.0, 52.0);
	TArray<int32> Dense;
	for (int32 Slot = 0; Slot < 10; ++Slot)
	{
		Dense.Add(Slot);
	}
	const auto At = [&Pitch, &Dense](double X, double Y, bool bRightToLeft = false)
	{
		return GridDropPlace(FVector2D(X, Y), Pitch, 7, Dense, bRightToLeft, false);
	};
	TestEqual(TEXT("the gap between the first two items falls between them"), At(52.0, 26.0).Place, 1);
	TestEqual(TEXT("a slot's leading half falls before it"), At(10.0, 26.0).Place, 0);
	TestEqual(TEXT("its trailing half after it"), At(40.0, 26.0).Place, 1);
	TestEqual(TEXT("the room past a full row's end: after its last item"), At(7.0 * 52.0 + 30.0, 26.0).Place, 7);
	TestEqual(TEXT("the room past row 1's last item: after it"), At(5.0 * 52.0, 52.0 + 26.0).Place, 10);
	TestEqual(TEXT("below the last row: after everything"), At(26.0, 3.0 * 52.0).Place, 10);
	TestEqual(TEXT("the row a point is on"), At(26.0, 52.0 + 10.0).Row, 1);
	TestEqual(TEXT("the gap under a cell goes with that cell's row"), At(2.3 * 52.0, 51.0).Place, 2);
	TestEqual(TEXT("the gap over a cell goes with its row"), At(1.2 * 52.0, 53.0).Place, 8);
	TestEqual(TEXT("right to left, the gap between the first two is near the right edge"), At(6.0 * 52.0, 26.0, true).Place, 1);
	TestEqual(TEXT("and the room past the row's end is at the left"), At(5.0, 26.0, true).Place, 7);
	const TArray<int32> Sparse = {0, 1, 2, 7, 8};
	TestEqual(TEXT("My order with a short row: the room past it falls before the next row"),
		GridDropPlace(FVector2D(5.0 * 52.0, 26.0), Pitch, 7, Sparse, false, false).Place, 3);
	const TArray<int32> List = {0, 1, 2, 3};
	const FVector2D Row(334.0, 52.0);
	TestEqual(TEXT("a list: a row's lower half falls after it"),
		GridDropPlace(FVector2D(100.0, 52.0 + 40.0), Row, 1, List, false, true).Place, 2);
	TestEqual(TEXT("its upper half before it"), GridDropPlace(FVector2D(100.0, 52.0 + 10.0), Row, 1, List, false, true).Place, 1);
	TestEqual(TEXT("not laid out yet: after everything"),
		GridDropPlace(FVector2D(10.0, 10.0), FVector2D::ZeroVector, 7, Dense, false, false).Place, 10);
	return true;
}

// Reviews F5 and F5b: a drag's picture is the item's art at the size of the tile picked up (the grid's
// icon size), the pointer's hotspot 75% across and down it (review S6: 25% of the icon in from its
// bottom-right; UMG puts the decorator at the pointer less its size times the pivot, plus its size times
// the offset) and no padding, plate, frame, arrow or caption: the target
// slot's mark says where a drop goes. A selection's picture shows two more arts behind, each 40% of the
// icon size further up-left, and "x3"; over the world, where one item is dropped, they go and the front
// art stays where it was.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDragPictureOffThePointerTest,
	"Mattekar.UI.Inventory.DragPictureOffThePointer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDragPictureOffThePointerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out drag checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), FourItems());
	Window.Paint();
	ON_SCOPE_EXIT
	{
		Window.Inventory->SetIconSizeForTooling(-1);
	};
	// Where UMG draws a part of the picture for a pointer at Hotspot: the decorator's top-left is the
	// pointer less its size times the pivot (BottomRight: all of it, checked below), plus its size times
	// the offset.
	const FVector2D Hotspot(500.0, 300.0);
	const auto ArtRect = [&Hotspot](const UDragDropOperation& Operation, const FVector2D& Size, const UWidget& Part,
		FVector2D& OutTopLeft, FVector2D& OutBottomRight)
	{
		const FVector2D PictureTopLeft = Hotspot - Size + Size * Operation.Offset;
		const UCanvasPanelSlot* PartSlot = Cast<UCanvasPanelSlot>(Part.Slot);
		OutTopLeft = PictureTopLeft + (PartSlot != nullptr ? PartSlot->GetPosition() : FVector2D(-1.0e4, -1.0e4));
		OutBottomRight = OutTopLeft + (PartSlot != nullptr ? PartSlot->GetSize() : FVector2D::ZeroVector);
	};
	const auto Arts = [](UDragDropOperation& Operation)
	{
		TArray<UWidget*> Parts;
		CollectPicture(Operation.DefaultDragVisual, Parts);
		return Parts;
	};

	for (int32 Step = 0; Step < 3; ++Step)
	{
		const int32 Icon = Window.Inventory->SetIconSizeForTooling(Step);
		Window.Paint();
		UAcInventoryDragOperation* One = Cast<UAcInventoryDragOperation>(Window.Drag(AxeIid));
		if (!TestTrue(FString::Printf(TEXT("at %d: the axe's drag starts with a picture"), Icon),
			One != nullptr && One->DefaultDragVisual != nullptr))
		{
			return false;
		}
		const int32 Inset = AcInventoryHelpers::DragPicturePointerInset(Icon);
		TestEqual(FString::Printf(TEXT("at %d: the pointer sits 25%% of the icon in from its bottom-right"), Icon), Inset,
			FMath::RoundToInt(Icon * 0.25f));
		TestTrue(TEXT("pivoted on its bottom-right"), One->Pivot == EDragPivot::BottomRight);
		const FVector2D OneSize = PictureSize(*One);
		TestTrue(FString::Printf(TEXT("one item at %d: the art's size, no more (%.1f x %.1f)"), Icon, OneSize.X, OneSize.Y),
			OneSize.Equals(FVector2D(Icon, Icon), 0.01));
		int32 ArtCount = 0;
		int32 Texts = 0;
		bool bPlate = false;
		UAcUiItemSlot* Front = nullptr;
		for (UWidget* Part : Arts(*One))
		{
			UAcUiItemSlot* Art = Cast<UAcUiItemSlot>(Part);
			ArtCount += Art != nullptr ? 1 : 0;
			Front = Art != nullptr ? Art : Front;
			Texts += Cast<UTextBlock>(Part) != nullptr ? 1 : 0;
			bPlate |= Cast<UBorder>(Part) != nullptr || Cast<UImage>(Part) != nullptr;
		}
		TestTrue(TEXT("one art on no plate, border or arrow, and no caption"), ArtCount == 1 && !bPlate && Texts == 0);
		if (TestNotNull(TEXT("the art"), Front))
		{
			TestTrue(TEXT("the art is the icon size, with no type backdrop or effect"), Front->GetTileSize() == Icon &&
				Front->GetArt().Backdrop == nullptr && Front->GetArt().Effect == nullptr &&
				Front->GetArt().EffectMaterial == nullptr);
			FVector2D TopLeft;
			FVector2D BottomRight;
			ArtRect(*One, OneSize, *Front, TopLeft, BottomRight);
			TestTrue(FString::Printf(TEXT("the hotspot is %d up-left of the art's bottom-right (%.1f, %.1f)-(%.1f, %.1f)"),
				Inset, TopLeft.X, TopLeft.Y, BottomRight.X, BottomRight.Y),
				BottomRight.Equals(Hotspot + FVector2D(Inset, Inset), 0.01) &&
				TopLeft.Equals(Hotspot - FVector2D(Icon - Inset, Icon - Inset), 0.01));
		}
		One->DefaultDragVisual->ReleaseSlateResources(true);
	}

	const int32 Icon = Window.Inventory->SetIconSizeForTooling(1);
	Window.Paint();
	const int32 Behind = AcInventoryHelpers::DragPictureStep(Icon);
	TestEqual(TEXT("each art behind sits 40% of the icon further up-left"), Behind, FMath::RoundToInt(Icon * 0.4f));
	for (const int64 Iid : {AxeIid, BowIid, CapIid})
	{
		Window.Inventory->SelectItemForTooling(Iid, true);
	}
	UAcInventoryDragOperation* Three = Cast<UAcInventoryDragOperation>(Window.Drag(AxeIid));
	if (!TestTrue(TEXT("a selection's drag carries three"), Three != nullptr && Three->SourceIids.Num() == 3))
	{
		return false;
	}
	const FVector2D ThreeSize = PictureSize(*Three);
	TestTrue(FString::Printf(TEXT("three: two more arts behind, up and to the left (%.1f x %.1f)"), ThreeSize.X, ThreeSize.Y),
		ThreeSize.Equals(FVector2D(Icon + 2 * Behind, Icon + 2 * Behind), 0.01));
	// The arts are laid back to front: every one but the last is behind the front one.
	TArray<UWidget*> ArtsBackToFront;
	TArray<UWidget*> Extras;
	int32 Texts = 0;
	for (UWidget* Part : Arts(*Three))
	{
		const UTextBlock* Text = Cast<UTextBlock>(Part);
		Texts += Text != nullptr ? 1 : 0;
		if (Cast<UAcUiItemSlot>(Part) != nullptr)
		{
			ArtsBackToFront.Add(Part);
			Extras.Add(Part);
		}
		else if (Text != nullptr && Text->GetText().ToString() == TEXT("x3"))
		{
			Extras.Add(Part);
		}
	}
	TestEqual(TEXT("the x3 badge is the only text: no caption"), Texts, 1);
	if (!TestEqual(TEXT("three arts"), ArtsBackToFront.Num(), 3))
	{
		return false;
	}
	UWidget* FrontArt = ArtsBackToFront.Last();
	Extras.Remove(FrontArt);
	FVector2D Corners[3][2];
	for (int32 Index = 0; Index < 3; ++Index)
	{
		ArtRect(*Three, ThreeSize, *ArtsBackToFront[Index], Corners[Index][0], Corners[Index][1]);
	}
	const int32 Inset = AcInventoryHelpers::DragPicturePointerInset(Icon);
	TestTrue(FString::Printf(TEXT("three: the hotspot is still %d up-left of the front art's bottom-right (%.1f, %.1f)"),
		Inset, Corners[2][1].X, Corners[2][1].Y), Corners[2][1].Equals(Hotspot + FVector2D(Inset, Inset), 0.01) &&
		Corners[2][0].Equals(Hotspot - FVector2D(Icon - Inset, Icon - Inset), 0.01));
	TestTrue(FString::Printf(TEXT("each art behind is %d up and %d left of the one in front"), Behind, Behind),
		(Corners[2][0] - Corners[1][0]).Equals(FVector2D(Behind, Behind), 0.01) &&
		(Corners[1][0] - Corners[0][0]).Equals(FVector2D(Behind, Behind), 0.01));
	const auto Shown = [&Extras]()
	{
		int32 Count = 0;
		for (const UWidget* Extra : Extras)
		{
			Count += Extra->GetVisibility() != ESlateVisibility::Collapsed ? 1 : 0;
		}
		return Count;
	};
	TestEqual(TEXT("over the Inventory: the extra arts and the x3 badge show"), Shown(), 3);
	Three->SetWorldTargetPreview(true);
	TestTrue(TEXT("over the world one item goes: they hide, the front art stays"), Shown() == 0 &&
		FrontArt->GetVisibility() != ESlateVisibility::Collapsed);
	Three->SetWorldTargetPreview(false);
	TestEqual(TEXT("and come back over the Inventory"), Shown(), 3);
	Three->DefaultDragVisual->ReleaseSlateResources(true);
	return true;
}

// #1952: every window that keeps a whole selection on a drop says so for itself, so a drag of several
// items shows all of them over the Vendor (which puts them all on the sell list), not only over the
// Inventory and the loot window; over the world, where one item is dropped, the picture shows one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDragPictureOverVendorTest,
	"Mattekar.UI.Inventory.DragPictureOverVendor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDragPictureOverVendorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out drag checks are skipped"));
		return true;
	}
	AcVendorWidgetTests::FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), FourItems());
	AcVendorWidgetTests::PublishVendor(Window.Model(), 3);
	for (int32 Pass = 0; Pass < 5; ++Pass)
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	for (const int64 Iid : {AxeIid, BowIid, CapIid})
	{
		Window.Inventory->SelectItemForTooling(Iid, true);
	}
	UAcInventoryDragOperation* Three = nullptr;
	for (const TObjectPtr<UAcInventoryItemWidget>& Widget : FAcInventoryWidgetTestAccess::Items(*Window.Inventory))
	{
		if (Widget != nullptr && Widget->GetItemIid() == AxeIid)
		{
			Three = Cast<UAcInventoryDragOperation>(Widget->CreateOwnedDragOperation());
		}
	}
	if (!TestTrue(TEXT("a selection's drag carries three"), Three != nullptr && Three->SourceIids.Num() == 3))
	{
		return false;
	}
	TArray<UWidget*> Extras;
	TArray<UWidget*> Parts;
	CollectPicture(Three->DefaultDragVisual, Parts);
	for (UWidget* Part : Parts)
	{
		const UTextBlock* Text = Cast<UTextBlock>(Part);
		if (Cast<UAcUiItemSlot>(Part) != nullptr || (Text != nullptr && Text->GetText().ToString() == TEXT("x3")))
		{
			Extras.Add(Part);
		}
	}
	const auto Shown = [&Extras]()
	{
		int32 Count = 0;
		for (const UWidget* Extra : Extras)
		{
			Count += Extra->GetVisibility() != ESlateVisibility::Collapsed ? 1 : 0;
		}
		return Count;
	};
	// Only the Vendor counts from here: the Inventory closes (the drag it started carries on).
	Window.Inventory->SetInventoryOpen(false);
	PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	const UWidget* VendorFrame = Window.Find<UWidget>(TEXT("VendorFrame"));
	if (!TestTrue(TEXT("the Vendor is open"), VendorFrame != nullptr && Window.Vendor->IsEffectivelyShown()))
	{
		return false;
	}
	const FGeometry& Geometry = VendorFrame->GetCachedGeometry();
	const FVector2D OverVendor = FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5));
	const FVector2D OverWorld(4.0, 4.0);
	TestTrue(TEXT("the Vendor keeps a dropped selection whole"), Window.Vendor->TakesDroppedSelectionAt(OverVendor) &&
		Window.Inventory->IsPointerOverMultiItemDropTarget(OverVendor));
	TestFalse(TEXT("the world does not"), Window.Inventory->IsPointerOverMultiItemDropTarget(OverWorld));
	const auto DragAt = [Three](const FVector2D& Point)
	{
		Three->Dragged(FPointerEvent(0, Point, Point, TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
	};
	DragAt(OverVendor);
	TestEqual(TEXT("over the Vendor: all three arts and the x3 badge show"), Shown(), 4);
	DragAt(OverWorld);
	TestEqual(TEXT("over the world: only the front art"), Shown(), 1);
	DragAt(OverVendor);
	TestEqual(TEXT("and all of them again over the Vendor"), Shown(), 4);

	// The topmost window under the pointer decides: a Journal opened over the Vendor takes the drop there,
	// and it keeps no selection.
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Window.Viewport.World, UAcJournalWidget::StaticClass());
	UAcCraftingWidget* Crafting = CreateWidget<UAcCraftingWidget>(Window.Viewport.World, UAcCraftingWidget::StaticClass());
	if (!TestTrue(TEXT("the Journal and Crafting windows are created"), Journal != nullptr && Crafting != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Journal->RemoveFromParent();
		Crafting->RemoveFromParent();
	};
	Window.WindowManager->Present(Journal);
	Journal->SetJournalOpen(true);
	PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	const UWidget* JournalFrame = Journal->WidgetTree->FindWidget(TEXT("JournalFrame"));
	const auto Rect = [](const UWidget& Widget)
	{
		const FGeometry& Frame = Widget.GetCachedGeometry();
		const FVector2D TopLeft = FVector2D(Frame.LocalToAbsolute(FVector2D::ZeroVector));
		return FBox2D(TopLeft, FVector2D(Frame.LocalToAbsolute(FVector2D(Frame.GetLocalSize()))));
	};
	const FBox2D Both = JournalFrame != nullptr ? Rect(*VendorFrame).Overlap(Rect(*JournalFrame)) : FBox2D(ForceInit);
	if (TestTrue(TEXT("the Journal opens over part of the Vendor"), Both.bIsValid && Both.GetArea() > 1.0))
	{
		const FVector2D UnderJournal = Both.GetCenter();
		TestTrue(TEXT("where the Journal covers the Vendor, one item is dropped"),
			Window.Vendor->TakesDroppedSelectionAt(UnderJournal) &&
			!Window.Inventory->IsPointerOverMultiItemDropTarget(UnderJournal));
		Journal->SetJournalOpen(false);
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		TestTrue(TEXT("with the Journal closed, the Vendor keeps the selection there again"),
			Window.Inventory->IsPointerOverMultiItemDropTarget(UnderJournal));
	}

	// Crafting stages every dragged item.
	UAcCraftingDomain* CraftingDomain = FAcUiModelTestAccess::MakeCraftingDomain();
	Crafting->SetCraftingDomain(CraftingDomain);
	Window.WindowManager->Present(Crafting);
	FAcUiModelTestAccess::SetCraftingSession(*CraftingDomain->GetModel());
	PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	const UWidget* CraftingFrame = Crafting->WidgetTree->FindWidget(TEXT("CraftingFrame"));
	if (TestTrue(TEXT("an open salvage session shows Crafting"), CraftingFrame != nullptr && Crafting->IsEffectivelyShown()))
	{
		const FVector2D OverCrafting = Rect(*CraftingFrame).GetCenter();
		TestTrue(TEXT("over Crafting a drag keeps the whole selection"),
			Crafting->TakesDroppedSelectionAt(OverCrafting) && Window.Inventory->IsPointerOverMultiItemDropTarget(OverCrafting));
	}
	Three->DefaultDragVisual->ReleaseSlateResources(true);
	return true;
}

// Pack order: one item dragged onto another goes before it (the pointer on its leading half) or after
// it (the trailing half) by a real move, which the slot shows as a bar on that edge while the drag is
// over it; a drop that leaves it where it is sends nothing. Dragging one item starts no selection
// mode. My order (every pack as one) takes the same place in the player's own order.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDragRearrangesPackOrderTest,
	"Mattekar.UI.Inventory.DragRearrangesPackOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDragRearrangesPackOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out drag checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), FourItems());
	Window.Paint();
	UDragDropOperation* Axe = Window.Drag(AxeIid);
	UAcInventoryItemWidget* Cap = Window.Slot(CapIid);
	if (!TestTrue(TEXT("the axe's drag starts and the cap has a slot"), Axe != nullptr && Cap != nullptr))
	{
		return false;
	}
	TestFalse(TEXT("dragging one item starts no selection mode"), FAcInventoryWidgetTestAccess::IsSelectionMode(*Window.Inventory));

	Window.Over(Axe, Window.At(CapIid, 0.25, 0.5));
	TestTrue(TEXT("over the cap's leading half: a bar on its leading edge"), Cap->GetDropPreview() == EAcInventoryItemDrop::InsertBefore &&
		FSinkWindow::Shows(*Cap, TEXT("InsertBefore")) && !FSinkWindow::Shows(*Cap, TEXT("InsertAfter")));
	const FVector2D Trailing = Window.At(CapIid, 0.75, 0.5);
	Window.Over(Axe, Trailing);
	TestTrue(TEXT("over its trailing half: on its trailing edge"), Cap->GetDropPreview() == EAcInventoryItemDrop::InsertAfter &&
		FSinkWindow::Shows(*Cap, TEXT("InsertAfter")) && !FSinkWindow::Shows(*Cap, TEXT("InsertBefore")));
	TestTrue(TEXT("the drop is the cap's"), Cap->HandleItemDropAt(Axe, Cap->GetCachedGeometry(), Trailing));
	if (TestEqual(TEXT("one move is sent"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Move = Window.Sent[0];
		TestTrue(TEXT("the axe, after the cap: index 2 of the main pack once it has left index 0"),
			Move.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Move.SourceIid == static_cast<uint32>(AxeIid) &&
			Move.DestinationIid == PlayerIid && Move.OrdinalOrWieldLocation == 2u);
		Window.Model().AppendOperationResult(Answer(Move, AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	TestTrue(TEXT("the bar goes with the drop"), Cap->GetDropPreview() == EAcInventoryItemDrop::None &&
		!FSinkWindow::Shows(*Cap, TEXT("InsertAfter")));
	TestFalse(TEXT("and no selection bar is left behind"), FAcInventoryWidgetTestAccess::IsSelectionMode(*Window.Inventory));

	UDragDropOperation* Bow = Window.Drag(BowIid);
	const FVector2D Leading = Window.At(CapIid, 0.25, 0.5);
	Window.Over(Bow, Leading);
	TestTrue(TEXT("the bow before the cap is where it is: nothing shows"), Window.Marked() == 0);
	TestTrue(TEXT("its drop is taken"), Cap->HandleItemDropAt(Bow, Cap->GetCachedGeometry(), Leading));
	TestEqual(TEXT("and sends nothing"), Window.Sent.Num(), 1);

	// My order: every pack as one, in the player's own order.
	Window.Domain->SetOneBag(true);
	Window.Inventory->RefreshPresentationPreferences();
	Window.Paint();
	UAcInventoryItemWidget* AxeSlot = Window.Slot(AxeIid);
	if (TestNotNull(TEXT("the axe has a slot in My order"), AxeSlot))
	{
		const FVector2D BeforeAxe = Window.At(AxeIid, 0.25, 0.5);
		Window.Over(Window.Drag(DirkIid), BeforeAxe);
		TestTrue(TEXT("the dirk over the axe's leading half: before it"), AxeSlot->GetDropPreview() == EAcInventoryItemDrop::InsertBefore);
		TestTrue(TEXT("its drop is taken"), AxeSlot->HandleItemDropAt(Window.Drag(DirkIid), AxeSlot->GetCachedGeometry(), BeforeAxe));
		TestEqual(TEXT("the dirk now leads, the rest in their order"), Window.ManualOrder(),
			TArray<int64>({DirkIid, AxeIid, BowIid, CapIid}));
		TestEqual(TEXT("a client-local order sends nothing"), Window.Sent.Num(), 1);
	}
	return true;
}

// Between the slots an item lands where the pointer is, and the slot beside that place shows the
// bar while the drag is over it: on the seam between two items it goes between them, in the room past
// a row's last item it goes after that item, and only below the last row, on the empty slots that
// follow the items (P3-20b), does it go to the pack's end, the empty slot showing it. The same holds
// in My order. (The player dropped between the slots and the item went to the end.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDropBetweenSlotsTest,
	"Mattekar.UI.Inventory.DropBetweenSlotsLandsThere",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDropBetweenSlotsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out drag checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	// Ten items at the default width and Medium icons: eight on the first row, two on the second.
	constexpr int64 First = 0x80000300;
	TArray<FAcUiInventoryItem> Items;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		Items.Add(MakeItem(First + Index, *FString::Printf(TEXT("Item %d"), Index), PlayerIid, Index));
	}
	Publish(Window.Model(), MoveTemp(Items));
	Window.Paint();
	if (!TestEqual(TEXT("eight to a row"), FAcInventoryWidgetTestAccess::GridColumns(*Window.Inventory), 8))
	{
		return false;
	}
	const auto MovedTo = [&Window](int64 Source, uint32 Ordinal)
	{
		const bool bMoved = Window.Sent.Num() > 0 && Window.Sent.Last().Action == AC_INVENTORY_ACTION_MOVE_EXACT &&
			Window.Sent.Last().SourceIid == static_cast<uint32>(Source) && Window.Sent.Last().OrdinalOrWieldLocation == Ordinal;
		if (Window.Sent.Num() > 0)
		{
			Window.Model().AppendOperationResult(Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
		}
		return bMoved;
	};

	const FVector2D Gap = (Window.At(First, 1.0, 0.5) + Window.At(First + 1, 0.0, 0.5)) * 0.5;
	UDragDropOperation* Ninth = Window.Drag(First + 8);
	Window.Over(Ninth, Gap);
	TestTrue(TEXT("over the gap between the first two: the bar on the first's trailing edge"),
		Window.Marked() == First && Window.Slot(First)->GetDropPreview() == EAcInventoryItemDrop::InsertAfter);
	TestTrue(TEXT("dropped there, it is taken"), FAcInventoryWidgetTestAccess::DropAt(*Window.Inventory, Ninth, Gap));
	TestTrue(TEXT("the ninth item moves between the first two (index 1), not to the end"), MovedTo(First + 8, 1u));
	TestEqual(TEXT("the bar goes with the drop"), Window.Marked(), int64(0));

	const UScrollBox* Scroll = Find<UScrollBox>(*Window.Inventory, TEXT("InventoryItemScroll"));
	const FVector2D RowEnd = Window.At(First + 7, 1.0, 0.5);
	const double ScrollRight = Scroll != nullptr
		? Scroll->GetCachedGeometry().LocalToAbsolute(Scroll->GetCachedGeometry().GetLocalSize()).X : 0.0;
	if (TestTrue(TEXT("the grid leaves room past its rows"), ScrollRight > RowEnd.X + 4.0))
	{
		const FVector2D PastRow(RowEnd.X + (ScrollRight - RowEnd.X) * 0.5, RowEnd.Y);
		UDragDropOperation* Tenth = Window.Drag(First + 9);
		Window.Over(Tenth, PastRow);
		TestTrue(TEXT("past the first row's end: the bar after its last item"),
			Window.Marked() == First + 7 && Window.Slot(First + 7)->GetDropPreview() == EAcInventoryItemDrop::InsertAfter);
		TestTrue(TEXT("dropped there, it is taken"), FAcInventoryWidgetTestAccess::DropAt(*Window.Inventory, Tenth, PastRow));
		TestTrue(TEXT("the tenth item moves after the row's last (index 8)"), MovedTo(First + 9, 8u));
	}

	const FVector2D Below = Window.At(First + 9, 0.5, 1.0) + FVector2D(0.0, 30.0);
	UDragDropOperation* Firstling = Window.Drag(First);
	Window.Over(Firstling, Below);
	const UAcUiItemSlot* Cell = nullptr;
	for (const UAcUiItemSlot* Empty : FAcInventoryWidgetTestAccess::EmptyCells(*Window.Inventory))
	{
		Cell = Empty->GetCachedGeometry().IsUnderLocation(Below) ? Empty : Cell;
	}
	TestTrue(TEXT("below the last row, on an empty slot: the slot takes it, no bar shows"), Window.Marked() == 0 &&
		Cell != nullptr && Cell->GetDropFeedback() == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("dropped there, it is taken"), FAcInventoryWidgetTestAccess::DropAt(*Window.Inventory, Firstling, Below));
	TestTrue(TEXT("and only there does it go to the end (index 9)"), MovedTo(First, 9u));

	// My order maps the same way, in the player's own order.
	Window.Domain->SetOneBag(true);
	Window.Inventory->RefreshPresentationPreferences();
	Window.Paint();
	const FVector2D ManualGap = (Window.At(First, 1.0, 0.5) + Window.At(First + 1, 0.0, 0.5)) * 0.5;
	TestTrue(TEXT("in My order the gap takes the drop"),
		FAcInventoryWidgetTestAccess::DropAt(*Window.Inventory, Window.Drag(First + 5), ManualGap));
	const TArray<int64> Order = Window.ManualOrder();
	TestTrue(TEXT("and the sixth item is second in the player's order"), Order.Num() == 10 && Order[0] == First &&
		Order[1] == First + 5 && Order[2] == First + 1);
	return true;
}

// Onto a stack of its kind with room, a stack combines (retail merges before it places): as many as
// fit join it, and the slot shows an outline while the drag is over it. A full stack takes none, so
// in Pack order the drop places the item beside it instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDragOntoMatchingStackMergesTest,
	"Mattekar.UI.Inventory.DragOntoMatchingStackMerges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDragOntoMatchingStackMergesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out drag checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 SmallIid = 0x80000201;
	constexpr int64 BigIid = 0x80000202;
	constexpr int64 FullIid = 0x80000203;
	constexpr int64 ArrowsIid = 0x80000204;
	Publish(Window.Model(), {Stack(SmallIid, TEXT("Pyreal"), 0, 40), Stack(BigIid, TEXT("Pyreal"), 1, 90),
		Stack(FullIid, TEXT("Pyreal"), 2, 100), Stack(ArrowsIid, TEXT("Arrow"), 3, 50, 300)});
	Window.Paint();
	UAcInventoryItemWidget* Big = Window.Slot(BigIid);
	UDragDropOperation* Small = Window.Drag(SmallIid);
	if (!TestTrue(TEXT("the stacks have slots"), Big != nullptr && Small != nullptr))
	{
		return false;
	}
	const FVector2D OnBig = Window.At(BigIid, 0.75, 0.5);
	Window.Over(Small, OnBig);
	TestTrue(TEXT("over a stack of its kind: the merge outline, on either half"), Big->GetDropPreview() == EAcInventoryItemDrop::Merge &&
		FSinkWindow::Shows(*Big, TEXT("Accept")) && !FSinkWindow::Shows(*Big, TEXT("InsertAfter")));
	TestTrue(TEXT("the drop is taken"), Big->HandleItemDropAt(Small, Big->GetCachedGeometry(), OnBig));
	if (TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		TestTrue(TEXT("a merge of the 10 that fit into the 90"), Window.Sent[0].Action == AC_INVENTORY_ACTION_MERGE &&
			Window.Sent[0].SourceIid == static_cast<uint32>(SmallIid) && Window.Sent[0].TargetIid == static_cast<uint32>(BigIid) &&
			Window.Sent[0].Quantity == 10u);
		Window.Model().AppendOperationResult(Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	Window.Over(Window.Drag(SmallIid), Window.At(FullIid, 0.25, 0.5));
	TestTrue(TEXT("a full stack takes none: before it instead"),
		Window.Marked() == FullIid && Window.Slot(FullIid)->GetDropPreview() == EAcInventoryItemDrop::InsertBefore);
	Window.Over(Window.Drag(SmallIid), Window.At(ArrowsIid, 0.25, 0.5));
	TestTrue(TEXT("another kind's stack is no merge"),
		Window.Marked() == ArrowsIid && Window.Slot(ArrowsIid)->GetDropPreview() == EAcInventoryItemDrop::InsertBefore);
	// While a request is running nothing combines or moves, and the footer says why.
	TestTrue(TEXT("a move is sent"), Window.Domain->MoveItemExact(ArrowsIid, PlayerIid, 0) && Window.Sent.Num() == 2);
	const FVector2D OnBigLeading = Window.At(BigIid, 0.25, 0.5);
	Window.Over(Window.Drag(SmallIid), OnBigLeading);
	TestEqual(TEXT("a merge must wait: nothing shows"), Window.Marked(), int64(0));
	TestTrue(TEXT("its drop is taken"), Big->HandleItemDropAt(Window.Drag(SmallIid), Big->GetCachedGeometry(), OnBigLeading));
	TestEqual(TEXT("sends nothing"), Window.Sent.Num(), 2);
	TestEqual(TEXT("and says it can't yet"), Window.Footer(), FString(TEXT("Those stacks can't be combined right now.")));
	return true;
}

// #5403: the retail toolbar's split is what a drag of that stack carries, within [1, its size]; any other
// stack, and every stack once the split is gone, goes whole.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryStackSplitDragQuantityTest,
	"Mattekar.UI.Inventory.StackSplitDragQuantity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryStackSplitDragQuantityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcInventoryDomain* Domain = NewObject<UAcInventoryDomain>();
	constexpr int64 StackIid = 0x80000201;
	TestEqual(TEXT("with no split a drag carries the whole stack"), Domain->GetDragQuantity(StackIid, 40), 40);
	Domain->SetStackSplit(StackIid, 5);
	TestEqual(TEXT("the split stack carries its split"), Domain->GetDragQuantity(StackIid, 40), 5);
	TestEqual(TEXT("another stack carries all of it"), Domain->GetDragQuantity(0x80000202, 30), 30);
	TestEqual(TEXT("a split past a stack that shrank is all of it"), Domain->GetDragQuantity(StackIid, 3), 3);
	Domain->SetStackSplit(StackIid, 0);
	TestEqual(TEXT("a split below 1 carries 1"), Domain->GetDragQuantity(StackIid, 40), 1);
	Domain->ClearStackSplit();
	TestEqual(TEXT("cleared, it goes whole again"), Domain->GetDragQuantity(StackIid, 40), 40);
	return true;
}

// #5403: a split stack's drag merges its split into a stack of its kind, and a drop that would move it splits
// that many off into the place (or a pack's end), leaving the stack where it is; without the split the whole stack
// moves.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDragCarriesStackSplitTest,
	"Mattekar.UI.Inventory.DragCarriesStackSplit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDragCarriesStackSplitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 SmallIid = 0x80000201;
	constexpr int64 BigIid = 0x80000202;
	constexpr int64 ArrowsIid = 0x80000204;
	Publish(Window.Model(), {Stack(SmallIid, TEXT("Pyreal"), 0, 40), Stack(BigIid, TEXT("Pyreal"), 1, 90),
		Stack(ArrowsIid, TEXT("Arrow"), 2, 50, 300)});
	const auto DragSmall = [&Window]()
	{
		UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(Window.Inventory);
		Operation->PrimaryIid = SmallIid;
		Operation->SourceIids = {SmallIid};
		return Operation;
	};
	const auto Answered = [&Window]()
	{
		Window.Model().AppendOperationResult(Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
		return true;
	};
	Window.Domain->SetStackSplit(SmallIid, 5);
	TestTrue(TEXT("onto a stack of its kind the drop is taken"), Window.Inventory->DropOntoItem(DragSmall(), BigIid, true));
	if (TestEqual(TEXT("one request"), Window.Sent.Num(), 1) && Answered())
	{
		TestTrue(TEXT("a merge of the split's 5, not the 10 that fit"), Window.Sent[0].Action == AC_INVENTORY_ACTION_MERGE &&
			Window.Sent[0].SourceIid == static_cast<uint32>(SmallIid) && Window.Sent[0].Quantity == 5u);
	}
	TestTrue(TEXT("after the arrows the drop is taken"), Window.Inventory->DropOntoItem(DragSmall(), ArrowsIid, true));
	if (TestEqual(TEXT("a second request"), Window.Sent.Num(), 2) && Answered())
	{
		const FAcInventoryOperationRequest& Split = Window.Sent[1];
		TestTrue(TEXT("a split of 5 into the main pack after the arrows (index 3: the stack stays at 0)"),
			Split.Action == AC_INVENTORY_ACTION_SPLIT && Split.SourceIid == static_cast<uint32>(SmallIid) &&
			Split.DestinationIid == PlayerIid && Split.OrdinalOrWieldLocation == 3u && Split.Quantity == 5u);
	}
	TestTrue(TEXT("on the pack's empty slots the drop is taken"), Window.Inventory->DropOnEmptyCell(DragSmall()));
	if (TestEqual(TEXT("a third request"), Window.Sent.Num(), 3) && Answered())
	{
		TestTrue(TEXT("a split of 5 at the pack's end"), Window.Sent[2].Action == AC_INVENTORY_ACTION_SPLIT &&
			Window.Sent[2].OrdinalOrWieldLocation == 3u && Window.Sent[2].Quantity == 5u);
	}
	Window.Domain->ClearStackSplit();
	TestTrue(TEXT("without the split the drop is taken"), Window.Inventory->DropOntoItem(DragSmall(), ArrowsIid, true));
	if (TestEqual(TEXT("a fourth request"), Window.Sent.Num(), 4))
	{
		TestTrue(TEXT("the whole stack moves after the arrows (index 2 once it has left index 0)"),
			Window.Sent[3].Action == AC_INVENTORY_ACTION_MOVE_EXACT && Window.Sent[3].OrdinalOrWieldLocation == 2u);
	}
	return true;
}

// A sorted view's order is not the pack's: an item dropped on another, between the slots or on an
// empty slot (it is in the open pack already) does nothing there and shows nothing; a stack still
// combines.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventorySortedViewDragOnlyMergesTest,
	"Mattekar.UI.Inventory.SortedViewDragOnlyMerges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventorySortedViewDragOnlyMergesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDropTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out drag checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Items = FourItems();
	Items.Add(Stack(0x80000201, TEXT("Pyreal"), 4, 40));
	Items.Add(Stack(0x80000202, TEXT("Pyreal"), 5, 90));
	Publish(Window.Model(), MoveTemp(Items));
	Window.Domain->SetViewPreferences(EAcInventoryView::PhysicalBags, EAcInventorySort::Name, EAcInventoryFilter::All,
		false, AcInventoryWidgetParts::DefaultIconSize);
	Window.Inventory->RefreshPresentationPreferences();
	Window.Paint();
	UAcInventoryItemWidget* Cap = Window.Slot(CapIid);
	if (!TestNotNull(TEXT("the cap has a slot"), Cap))
	{
		return false;
	}
	UDragDropOperation* Axe = Window.Drag(AxeIid);
	const FVector2D OnCap = Window.At(CapIid, 0.25, 0.5);
	Window.Over(Axe, OnCap);
	TestTrue(TEXT("sorted by name, the axe over the cap shows nothing"), Window.Marked() == 0 &&
		!FSinkWindow::Shows(*Cap, TEXT("InsertBefore")));
	TestTrue(TEXT("its drop is taken"), Cap->HandleItemDropAt(Axe, Cap->GetCachedGeometry(), OnCap));
	const FVector2D Gap = Window.At(CapIid, 1.0, 0.5) + FVector2D(2.0, 0.0);
	Window.Over(Window.Drag(AxeIid), Gap);
	TestEqual(TEXT("nor between the slots"), Window.Marked(), int64(0));
	TestTrue(TEXT("where the drop is taken too"), FAcInventoryWidgetTestAccess::DropAt(*Window.Inventory, Window.Drag(AxeIid), Gap));
	TestEqual(TEXT("and nothing is sent"), Window.Sent.Num(), 0);
	const TArray<UAcUiItemSlot*> Cells = FAcInventoryWidgetTestAccess::EmptyCells(*Window.Inventory);
	if (TestTrue(TEXT("the sorted grid has empty slots"), Cells.Num() > 0))
	{
		const FGeometry& CellGeometry = Cells[0]->GetCachedGeometry();
		Window.Over(Window.Drag(AxeIid), CellGeometry.LocalToAbsolute(CellGeometry.GetLocalSize() * 0.5));
		TestEqual(TEXT("nor on an empty slot"), Cells[0]->GetDropFeedback(), EAcUiItemSlotDrop::None);
		TestTrue(TEXT("whose drop is taken"), Window.Inventory->DropOnEmptyCell(Window.Drag(AxeIid)));
		TestEqual(TEXT("sending nothing"), Window.Sent.Num(), 0);
	}
	UAcInventoryItemWidget* Big = Window.Slot(0x80000202);
	if (TestNotNull(TEXT("the larger stack has a slot"), Big))
	{
		const FVector2D OnBig = Window.At(0x80000202, 0.25, 0.5);
		TestTrue(TEXT("a stack still combines"), Big->HandleItemDropAt(Window.Drag(0x80000201), Big->GetCachedGeometry(), OnBig) &&
			Window.Sent.Num() == 1 && Window.Sent[0].Action == AC_INVENTORY_ACTION_MERGE);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
