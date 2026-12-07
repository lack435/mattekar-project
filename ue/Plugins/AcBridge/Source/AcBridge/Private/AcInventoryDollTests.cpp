#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidgetParts.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiSection.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Slate/UMGDragDropOp.h"
#include "Widgets/SWidget.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// ADR 0046 P3-20c, the paper doll (ADR 0017 s12): a band above the grid with retail's places where retail's
// doll puts them, each holding what is worn there. A drop on a place equips the item there; what cannot go
// there is refused without asking the game; a sigil place shows only once it is unlocked. While an owned item's drag runs,
// the places that would take it show so. The window is presented on a game viewport overlay the test
// owns, with a domain that has no bridge: its requests go to a list.

namespace AcInventoryDollTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 ClubIid = 0x80000201;
	constexpr int64 CoatIid = 0x80000202;
	constexpr int64 ArrowsIid = 0x80000203;
	constexpr int64 RingIid = 0x80000204;
	constexpr int64 MaceIid = 0x80000210;
	constexpr int64 HelmIid = 0x80000211;
	constexpr int64 PauldronsIid = 0x80000212;
	constexpr int64 ScrollIid = 0x80000213;
	constexpr int64 BlueSigilIid = 0x80000214;
	constexpr int64 RedSigilIid = 0x80000215;
	constexpr int64 SecondRingIid = 0x80000216;
	constexpr int64 WeaponSlot = 0x03500000;
	constexpr int64 Shield = 0x00200000;
	constexpr int64 MeleeWeapon = 0x00100000;
	constexpr int64 CoatCovers = 0x00001A00; // chest, upper arms, lower arms
	constexpr uint32 Aluvian = 1u;
	constexpr uint32 GearKnight = 6u;

	FAcUiInventoryItem Worn(int64 Iid, const TCHAR* Name, int64 Valid, int64 At, int32 Stack = 1)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, PlayerIid, 0, Stack);
		Item.bWielded = true;
		Item.ValidWieldLocations = Valid;
		Item.CurrentWieldLocation = At;
		return Item;
	}

	FAcUiInventoryItem Carried(int64 Iid, const TCHAR* Name, int32 Ordinal, int64 Valid)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, PlayerIid, Ordinal);
		Item.ValidWieldLocations = Valid;
		return Item;
	}

	/**
	 * Worn: a club, a coat over the chest and both arms, 40 arrows and a ring on the left hand. In the main
	 * pack: a mace, a helm, pauldrons, a scroll, a blue and a red aetheria sigil, and a second ring.
	 */
	TArray<FAcUiInventoryItem> Kit()
	{
		return {Worn(ClubIid, TEXT("Club"), MeleeWeapon, MeleeWeapon), Worn(CoatIid, TEXT("Coat"), CoatCovers, CoatCovers),
			Worn(ArrowsIid, TEXT("Arrow"), 0x00800000, 0x00800000, 40), Worn(RingIid, TEXT("Ring"), 0x000C0000, 0x00040000),
			Carried(MaceIid, TEXT("Mace"), 0, MeleeWeapon), Carried(HelmIid, TEXT("Helm"), 1, 0x00000001),
			Carried(PauldronsIid, TEXT("Pauldrons"), 2, 0x00000800), Carried(ScrollIid, TEXT("Scroll"), 3, 0),
			Carried(BlueSigilIid, TEXT("Blue Sigil"), 4, 0x10000000), Carried(RedSigilIid, TEXT("Red Sigil"), 5, 0x40000000),
			Carried(SecondRingIid, TEXT("Second Ring"), 6, 0x000C0000)};
	}

	UAcInventoryItemWidget* Place(const UAcInventoryWidget& Inventory, const TCHAR* Name)
	{
		return Find<UAcInventoryItemWidget>(Inventory, *FString::Printf(TEXT("InventoryDoll%s"), Name));
	}

	int32 IndexOf(const TCHAR* Name)
	{
		return AcInventoryHelpers::DollSlots().IndexOfByPredicate([Name](const AcInventoryHelpers::FDollSlot& Slot)
		{
			return FCString::Strcmp(Slot.Name, Name) == 0;
		});
	}

	/** What a place shows by name (None, Accept, Reject, Legal, ...). */
	FString Shows(const UAcInventoryWidget& Inventory, const TCHAR* Name)
	{
		const UAcInventoryItemWidget* Widget = Place(Inventory, Name);
		const UAcUiItemSlot* Tile = Widget != nullptr ? Widget->GetTile() : nullptr;
		return Tile != nullptr ? StaticEnum<EAcUiItemSlotDrop>()->GetNameStringByValue(static_cast<int64>(Tile->GetDropFeedback()))
			: FString(TEXT("missing"));
	}

	/** A place's middle on screen. */
	FVector2D Middle(const UAcInventoryWidget& Inventory, const TCHAR* Name)
	{
		const UAcInventoryItemWidget* Widget = Place(Inventory, Name);
		if (Widget == nullptr)
		{
			return FVector2D(-1.0, -1.0);
		}
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		return Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5);
	}

	/** The doll's figure's middle on screen (#2914: it stands among the places, the armour places hidden). */
	FVector2D FigureMiddle(const UAcInventoryWidget& Inventory)
	{
		const UWidget* Figure = Find<UWidget>(Inventory, TEXT("InventoryDollFigure"));
		if (Figure == nullptr)
		{
			return FVector2D(-1.0, -1.0);
		}
		const FGeometry& Geometry = Figure->GetCachedGeometry();
		return Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5);
	}

	/** The band's header: on the band, neither a place nor the figure. */
	FVector2D BandGround(const UAcInventoryWidget& Inventory)
	{
		const UWidget* Band = Find<UWidget>(Inventory, TEXT("InventoryEquipment"));
		if (Band == nullptr)
		{
			return FVector2D(-1.0, -1.0);
		}
		const FGeometry& Geometry = Band->GetCachedGeometry();
		return Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize().X - 4.0, 4.0));
	}

	UDragDropOperation* DragOf(UAcInventoryWidget& Inventory, TArray<int64> Iids)
	{
		UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(&Inventory);
		Operation->PrimaryIid = Iids.IsEmpty() ? 0 : Iids[0];
		Operation->SourceIids = MoveTemp(Iids);
		return Operation;
	}

	bool IsEquip(const FAcInventoryOperationRequest& Request, int64 Iid, int64 Location)
	{
		return Request.Action == AC_INVENTORY_ACTION_EQUIP_SLOT && Request.SourceIid == static_cast<uint32>(Iid) &&
			Request.OrdinalOrWieldLocation == static_cast<uint32>(Location);
	}
}

// Retail's 24 places (gmPaperDollUI::SetUIItemIntoLocation), each a 36 cell inside the band where retail's
// doll puts it, no two overlapping: each worn location shows in a place (an item worn anywhere shows
// somewhere), a drop on a place asks for a location it shows (the weapon place: melee, missile, held and
// two-handed), and each place has an underlay to show while empty.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollPlacesTest,
	"Mattekar.Inventory.Doll.PlacesCoverEveryLocation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollPlacesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TArray<AcInventoryHelpers::FDollSlot>& Places = AcInventoryHelpers::DollSlots();
	if (!TestEqual(TEXT("24 places, all shown at once"), Places.Num(), 24))
	{
		return false;
	}
	const int32 Cell = AcInventoryWidgetParts::PackSlotSize;
	const FIntPoint Band = AcInventoryHelpers::DollBandSize();
	TSet<FString> Names;
	for (int32 Index = 0; Index < Places.Num(); ++Index)
	{
		const AcInventoryHelpers::FDollSlot& Place = Places[Index];
		TestTrue(FString::Printf(TEXT("%s's cell is inside the band"), Place.Name), Place.Cell.X >= 0 && Place.Cell.Y >= 0 &&
			Place.Cell.X + Cell <= Band.X && Place.Cell.Y + Cell <= Band.Y);
		for (int32 Other = Index + 1; Other < Places.Num(); ++Other)
		{
			const FIntPoint Gap = Places[Other].Cell - Place.Cell;
			TestTrue(FString::Printf(TEXT("%s and %s do not overlap"), Place.Name, Places[Other].Name),
				FMath::Abs(Gap.X) >= Cell || FMath::Abs(Gap.Y) >= Cell);
		}
		Names.Add(Place.Name);
		TestTrue(FString::Printf(TEXT("%s asks for a location it shows"), Place.Name),
			Place.Location != 0u && (Place.Location & Place.Shows) == Place.Location);
		TestTrue(FString::Printf(TEXT("%s has an icon underlay"), Place.Name), (Place.UnderlayDid >> 24) == 0x06u);
	}
	TestEqual(TEXT("each place has a name of its own"), Names.Num(), 24);
	TestTrue(TEXT("the band is no bigger than its places (retail's 220 x 200)"), Band == FIntPoint(220, 200));
	// Retail's clothing places show only chest wear and upper-leg wear (#2914); the rest of a shirt or a pair of
	// trousers (the abdomen, the arms, the lower legs) shows on the figure alone, as on retail's doll.
	constexpr uint32 FigureOnlyClothing = 0x0000009Cu;
	for (int32 Bit = 0; Bit < 31; ++Bit)
	{
		const uint32 Location = 1u << Bit;
		const bool bShown = Places.ContainsByPredicate([Location](const AcInventoryHelpers::FDollSlot& Place)
		{
			return (Place.Shows & Location) != 0u;
		});
		TestEqual(FString::Printf(TEXT("an item worn at 0x%08X shows on a place unless it is clothing the figure shows"),
			Location), bShown, (Location & FigureOnlyClothing) == 0u);
	}
	const auto Find = [&Places](const TCHAR* Name)
	{
		const AcInventoryHelpers::FDollSlot* Found = Places.FindByPredicate([Name](const AcInventoryHelpers::FDollSlot& Place)
		{
			return FCString::Strcmp(Place.Name, Name) == 0;
		});
		return Found != nullptr ? *Found : AcInventoryHelpers::FDollSlot();
	};
	const auto LocationOf = [&Find](const TCHAR* Name) { return Find(Name).Location; };
	// A character's layout: the head above the chest, the feet at the bottom, the jewellery at the sides.
	TestTrue(TEXT("the head is the body's top place"), Find(TEXT("Head")).Cell.Y < Find(TEXT("Chest")).Cell.Y &&
		Find(TEXT("Head")).Cell.X == Find(TEXT("Chest")).Cell.X);
	TestTrue(TEXT("the feet are at the bottom"), Find(TEXT("Feet")).Cell.Y + Cell == Band.Y);
	TestTrue(TEXT("the right hand's jewellery on the viewer's left, the left hand's on the right"),
		Find(TEXT("RightRing")).Cell.X == 0 && Find(TEXT("LeftRing")).Cell.X > Find(TEXT("Chest")).Cell.X);
	TestEqual(TEXT("one weapon place"), LocationOf(TEXT("Weapon")), 0x03500000u);
	TestEqual(TEXT("the shirt is retail's chest wear"), LocationOf(TEXT("Shirt")), 0x00000002u);
	TestEqual(TEXT("the pants retail's upper-leg wear"), LocationOf(TEXT("Pants")), 0x00000040u);
	TestEqual(TEXT("the neck"), LocationOf(TEXT("Neck")), 0x00008000u);
	TestEqual(TEXT("tooling's target reads slot=0x200"), AcInventoryHelpers::ParseDollTarget(TEXT("slot=0x200")), int64(0x200));
	TestEqual(TEXT("and slot=512"), AcInventoryHelpers::ParseDollTarget(TEXT("slot=512")), int64(0x200));
	TestEqual(TEXT("but not a value with junk after it"), AcInventoryHelpers::ParseDollTarget(TEXT("slot=0x200x")), int64(0));
	TestEqual(TEXT("nor an empty one"), AcInventoryHelpers::ParseDollTarget(TEXT("slot=")), int64(0));
	TestEqual(TEXT("a leading zero is still decimal (never octal)"), AcInventoryHelpers::ParseDollTarget(TEXT("slot=01000")),
		int64(1000));
	TestEqual(TEXT("and 0x with no digits is nothing"), AcInventoryHelpers::ParseDollTarget(TEXT("slot=0x")), int64(0));
	TestEqual(TEXT("nor a second prefix, a sign or a space"), AcInventoryHelpers::ParseDollTarget(TEXT("slot=0x0x200")) +
		AcInventoryHelpers::ParseDollTarget(TEXT("slot=-512")) + AcInventoryHelpers::ParseDollTarget(TEXT("slot= 512")), int64(0));
	return true;
}

// The band above the grid (it replaced the Equipment tab): every place, each worn item in the places it
// covers (a coat in the chest and both arms, selected together), a stack's count, empty places named by
// their tooltip; the grid's search never hides the doll; the band collapses and keeps the player's
// choice, and a view saved on the old Equipment tab opens the grid.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollBandTest,
	"Mattekar.UI.Inventory.DollBand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollBandTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDollTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	UAcInventoryWidget& Inventory = *Window.Inventory;
	const TArray<TObjectPtr<UAcInventoryItemWidget>>& Doll = FAcInventoryWidgetTestAccess::Doll(Inventory);
	if (!TestEqual(TEXT("24 places"), Doll.Num(), 24))
	{
		return false;
	}
	for (const TCHAR* Name : {TEXT("Chest"), TEXT("UpperArms"), TEXT("LowerArms")})
	{
		const UAcInventoryItemWidget* Widget = Place(Inventory, Name);
		TestTrue(FString::Printf(TEXT("the coat shows on the %s place"), Name), Widget != nullptr && Widget->GetItemIid() == CoatIid);
	}
	const UAcInventoryItemWidget* Abdomen = Place(Inventory, TEXT("Abdomen"));
	TestTrue(TEXT("the abdomen is an empty place"), Abdomen != nullptr && Abdomen->GetItemIid() == 0 &&
		Abdomen->GetTile() != nullptr && Abdomen->GetTile()->IsEmpty());
	TestEqual(TEXT("named by its tooltip"), FAcInventoryWidgetTestAccess::DollTooltip(Inventory, IndexOf(TEXT("Abdomen"))).ToString(),
		FString(TEXT("Abdomen")));
	TestTrue(TEXT("the club is on the weapon place"), Place(Inventory, TEXT("Weapon"))->GetItemIid() == ClubIid);
	TestTrue(TEXT("the ring on the left hand"), Place(Inventory, TEXT("LeftRing"))->GetItemIid() == RingIid &&
		Place(Inventory, TEXT("RightRing"))->GetItemIid() == 0);
	const UAcUiItemSlot* Arrows = Place(Inventory, TEXT("Ammunition"))->GetTile();
	TestTrue(TEXT("the arrows show their count"), Arrows != nullptr && Arrows->GetCountText().ToString() == TEXT("40"));
	TestTrue(TEXT("a place is a 36 cell holding 32 px art"), Arrows != nullptr &&
		Arrows->GetTileSize() == AcInventoryWidgetParts::PackSlotSize && Arrows->GetArtInset() == AcInventoryWidgetParts::PackArtInset);

	// Selected in every place it covers.
	UAcUiItemSlot* ChestTile = Place(Inventory, TEXT("Chest"))->GetTile();
	ChestTile->OnSlotClicked().Broadcast(*ChestTile, ChestTile->GetPayload());
	TestEqual(TEXT("a click on the coat's place selects the coat"), Inventory.GetSelectedItemIid(), CoatIid);
	TestTrue(TEXT("ringed in the chest and both arms"), ChestTile->IsSelected() &&
		Place(Inventory, TEXT("UpperArms"))->GetTile()->IsSelected() && Place(Inventory, TEXT("LowerArms"))->GetTile()->IsSelected());
	TestFalse(TEXT("not the club"), Place(Inventory, TEXT("Weapon"))->GetTile()->IsSelected());

	// The toolbar is the grid's, always shown; its search never hides the doll.
	const UWidget* Toolbar = Find<UWidget>(Inventory, TEXT("InventoryToolbar"));
	TestTrue(TEXT("the toolbar shows"), Toolbar != nullptr && Toolbar->IsVisible());
	FAcInventoryWidgetTestAccess::Search(Inventory, TEXT("Scroll"));
	TestEqual(TEXT("the grid shows what the search finds"), FAcInventoryWidgetTestAccess::Items(Inventory).Num(), 1);
	TestTrue(TEXT("and the doll still shows the club"), Place(Inventory, TEXT("Weapon"))->GetItemIid() == ClubIid);
	FAcInventoryWidgetTestAccess::Search(Inventory, TEXT(""));

	// The band collapses, as the player chooses, and keeps it.
	UAcUiSection* Band = Find<UAcUiSection>(Inventory, TEXT("InventoryEquipment"));
	if (!TestTrue(TEXT("the band is a kit section titled Equipment, open"), Band != nullptr &&
		Band->GetTitle().ToString() == TEXT("Equipment") && Band->IsExpanded()))
	{
		return false;
	}
	Band->Toggle();
	TestTrue(TEXT("its header collapses it"), !Band->IsContentShown() && !Inventory.IsEquipmentOpen());
	TestFalse(TEXT("and the player's choice is kept"), Window.Domain->IsEquipmentOpen());
	Band->Toggle();
	TestTrue(TEXT("and opens it"), Band->IsContentShown() && Window.Domain->IsEquipmentOpen());

	// A view saved on the old Equipment tab opens on the grid; the band keeps its own state.
	Window.Domain->SetSelectedView(EAcInventoryView::Equipment);
	Window.Domain->SetEquipmentOpen(false);
	Inventory.RefreshPresentationPreferences();
	const UScrollBox* Grid = Find<UScrollBox>(Inventory, TEXT("InventoryItemScroll"));
	TestTrue(TEXT("a saved Equipment view shows the grid"), Grid != nullptr && Grid->IsVisible() &&
		FAcInventoryWidgetTestAccess::Items(Inventory).Num() == 7);
	TestFalse(TEXT("and the band as the player left it"), Band->IsExpanded());
	TestTrue(TEXT("tooling opens it for the session"), Inventory.SetEquipmentOpenForTooling(true) && Band->IsExpanded());
	TestFalse(TEXT("never saving it"), Window.Domain->IsEquipmentOpen());
	TestFalse(TEXT("and hands back the player's"), Inventory.SetEquipmentOpenForTooling(TOptional<bool>()));
	return true;
}

// A drop on a place: one owned item it takes is one EQUIP_SLOT for the place's location (an occupied
// weapon place swaps; a melee weapon on the shield place is dual wielded). Refused without a request: a
// place it does not go, armour over a worn piece (the footer names it), several items, a loot item, a
// drop while a request runs; its own place leaves it. On the band's ground: armour or clothing is worn
// where it goes (retail's AutoWear), a worn item stays, anything else is refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollDropEquipsTest,
	"Mattekar.UI.Inventory.DollDropEquips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollDropEquipsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDollTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	UAcInventoryWidget& Inventory = *Window.Inventory;
	const auto DropOn = [&Inventory](const TCHAR* Name, TArray<int64> Iids)
	{
		return Inventory.DropOnDollSlot(IndexOf(Name), DragOf(Inventory, MoveTemp(Iids)));
	};
	TestTrue(TEXT("the mace on the club's place is the doll's"), DropOn(TEXT("Weapon"), {MaceIid}));
	if (!TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the mace into the weapon place (the club swaps out)"), IsEquip(Window.Sent[0], MaceIid, WeaponSlot));
	Window.Model().AppendOperationResult(Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));

	TestTrue(TEXT("the helm on the chest is the doll's"), DropOn(TEXT("Chest"), {HelmIid}));
	TestEqual(TEXT("and is not sent"), Window.Sent.Num(), 1);
	TestEqual(TEXT("the footer says so"), Window.Footer(), FString(TEXT("You can't put that item there.")));
	TestTrue(TEXT("the mace on the shield place"), DropOn(TEXT("Shield"), {MaceIid}) && Window.Sent.Num() == 2 &&
		IsEquip(Window.Sent[1], MaceIid, Shield));
	Window.Model().AppendOperationResult(Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	TestTrue(TEXT("the pauldrons on the arm the coat covers"), DropOn(TEXT("UpperArms"), {PauldronsIid}));
	TestEqual(TEXT("are not sent"), Window.Sent.Num(), 2);
	TestEqual(TEXT("and the footer names the coat"), Window.Footer(), FString(TEXT("Couldn't equip that: remove your Coat first.")));
	TestTrue(TEXT("two items on the head"), DropOn(TEXT("Head"), {HelmIid, MaceIid}));
	TestEqual(TEXT("are refused"), Window.Footer(), FString(TEXT("Equip one item at a time.")));
	UAcExternalInventoryDragOperation* Loot = NewObject<UAcExternalInventoryDragOperation>(&Inventory);
	Loot->SourceIid = 0x80009999;
	TestTrue(TEXT("a loot item on the head"), Inventory.DropOnDollSlot(IndexOf(TEXT("Head")), Loot));
	TestEqual(TEXT("is refused"), Window.Footer(), FString(TEXT("Take the item before you equip it.")));
	TestFalse(TEXT("a location past 32 bits names no place (never the chest it would narrow to)"),
		Inventory.DropOnDollLocation(DragOf(Inventory, {HelmIid}), 0x100000200ll));
	TestTrue(TEXT("the club on its own place"), DropOn(TEXT("Weapon"), {ClubIid}));
	TestEqual(TEXT("none of those is sent"), Window.Sent.Num(), 2);

	if (FApp::CanEverRender())
	{
		// On the doll's figure, laid out as in play (retail's drop on the figure).
		Window.Paint();
		const FVector2D Figure = FigureMiddle(Inventory);
		TestTrue(TEXT("the helm on the figure"), FAcInventoryWidgetTestAccess::DropAt(Inventory,
			DragOf(Inventory, {HelmIid}), Figure));
		if (TestEqual(TEXT("a third request"), Window.Sent.Num(), 3))
		{
			TestTrue(TEXT("worn where it goes (retail's drop on the figure)"),
				Window.Sent[2].Action == AC_INVENTORY_ACTION_EQUIP_AUTOMATIC && Window.Sent[2].SourceIid == static_cast<uint32>(HelmIid));
			Window.Model().AppendOperationResult(Answer(Window.Sent[2], AC_INVENTORY_OPERATION_SUCCEEDED));
		}
		TestTrue(TEXT("the scroll on the figure"), FAcInventoryWidgetTestAccess::DropAt(Inventory,
			DragOf(Inventory, {ScrollIid}), Figure));
		TestEqual(TEXT("is refused"), Window.Footer(), FString(TEXT("You can't put that item there.")));
		TestTrue(TEXT("the worn club on the figure"), FAcInventoryWidgetTestAccess::DropAt(Inventory,
			DragOf(Inventory, {ClubIid}), Figure));
		TestEqual(TEXT("stays worn: neither is sent"), Window.Sent.Num(), 3);
		// Off the figure, on the band's header: retail's doll takes nothing there, and the drag ends.
		TestTrue(TEXT("the helm on the band's header is the band's"), FAcInventoryWidgetTestAccess::DropAt(Inventory,
			DragOf(Inventory, {HelmIid}), BandGround(Inventory)));
		TestEqual(TEXT("and is not sent"), Window.Sent.Num(), 3);
		// With the Slots shown there is no figure: where it stood, clear of every place (beside the head), takes
		// nothing either.
		const UWidget* Canvas = Find<UWidget>(Inventory, TEXT("InventoryDollCanvas"));
		const FVector2D BesideHead = Canvas != nullptr ? Canvas->GetCachedGeometry().LocalToAbsolute(FVector2D(60.0, 10.0))
			: FVector2D(-1.0, -1.0);
		TestTrue(TEXT("beside the head is the figure"), Inventory.IsOverDollFigure(BesideHead));
		Inventory.SetDollSlotsShownForTooling(true);
		Window.Paint();
		TestFalse(TEXT("and not with the Slots shown"), Inventory.IsOverDollFigure(BesideHead));
		TestTrue(TEXT("the helm there, the Slots shown"), FAcInventoryWidgetTestAccess::DropAt(Inventory,
			DragOf(Inventory, {HelmIid}), BesideHead));
		TestEqual(TEXT("is not sent"), Window.Sent.Num(), 3);
		Inventory.SetDollSlotsShownForTooling(TOptional<bool>());
	}
	else
	{
		AddWarning(TEXT("No renderer: the figure's drops are skipped"));
	}

	const int32 Before = Window.Sent.Num();
	TestTrue(TEXT("the second ring on the empty right-hand place"), DropOn(TEXT("RightRing"), {SecondRingIid}) &&
		Window.Sent.Num() == Before + 1 && IsEquip(Window.Sent.Last(), SecondRingIid, 0x00080000));
	TestTrue(TEXT("while it runs, the helm on the head"), DropOn(TEXT("Head"), {HelmIid}));
	TestEqual(TEXT("waits: it is not sent"), Window.Sent.Num(), Before + 1);
	TestEqual(TEXT("and the footer says so"), Window.Footer(), FString(TEXT("That item can't be equipped right now.")));
	return true;
}

// #2914: retail refuses armour or clothing only where its coverage layers meet a worn piece's (AutoWearIsLegal), so
// trousers go on over a doublet whose abdomen they share, and a second shirt does not; the pants place shows the
// trousers alone (retail keys it on upper-leg wear). Where the layers are not known (an older bridge) any worn piece
// on its places is in the way, as before.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollClothingLayersTest,
	"Mattekar.UI.Inventory.DollClothingLayers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollClothingLayersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDollTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 DoubletIid = 0x80000231;
	constexpr int64 TrousersIid = 0x80000232;
	constexpr int64 ShirtIid = 0x80000233;
	const auto Layered = [](FAcUiInventoryItem Item, int64 Layers)
	{
		Item.MetadataFlags |= AC_INVENTORY_META_CLOTHING_PRIORITY;
		Item.ClothingPriority = Layers;
		return Item;
	};
	// A doublet worn over the chest, the abdomen and the upper arms; trousers (the abdomen and both legs) and a
	// shirt (the chest and both arms) in the pack. The doublet's layers meet the shirt's, not the trousers'.
	const FAcUiInventoryItem Doublet = Layered(Worn(DoubletIid, TEXT("Doublet"), 0x0000000E, 0x0000000E), 0x00000418);
	const FAcUiInventoryItem Trousers = Layered(Carried(TrousersIid, TEXT("Trousers"), 0, 0x000000C4), 0x00000006);
	const FAcUiInventoryItem Shirt = Layered(Carried(ShirtIid, TEXT("Shirt"), 1, 0x0000001A), 0x00000018);
	Publish(Window.Model(), {Doublet, Trousers, Shirt});
	UAcInventoryWidget& Inventory = *Window.Inventory;
	TestTrue(TEXT("nothing is in the trousers' way"), AcInventoryHelpers::EquipBlockerName(Window.Model(), TrousersIid).IsEmpty());
	TestEqual(TEXT("the doublet is in the shirt's"), AcInventoryHelpers::EquipBlockerName(Window.Model(), ShirtIid),
		FString(TEXT("Doublet")));
	const UAcInventoryItemWidget* PantsPlace = Place(Inventory, TEXT("Pants"));
	const UAcInventoryItemWidget* ShirtPlace = Place(Inventory, TEXT("Shirt"));
	TestTrue(TEXT("the doublet shows as the shirt"), ShirtPlace != nullptr && ShirtPlace->GetItemIid() == DoubletIid);
	TestTrue(TEXT("and not as the pants (retail keys them on upper-leg wear)"), PantsPlace != nullptr &&
		PantsPlace->GetItemIid() == 0);
	TestTrue(TEXT("the trousers on the pants place are the doll's"),
		Inventory.DropOnDollSlot(IndexOf(TEXT("Pants")), DragOf(Inventory, {TrousersIid})));
	if (TestEqual(TEXT("and are sent"), Window.Sent.Num(), 1))
	{
		TestTrue(TEXT("to the pants place"), IsEquip(Window.Sent[0], TrousersIid, 0x00000040));
		Window.Model().AppendOperationResult(Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	TestTrue(TEXT("the shirt on the shirt place is the doll's"),
		Inventory.DropOnDollSlot(IndexOf(TEXT("Shirt")), DragOf(Inventory, {ShirtIid})));
	TestEqual(TEXT("and is refused"), Window.Sent.Num(), 1);
	TestEqual(TEXT("naming the doublet"), Window.Footer(), FString(TEXT("Couldn't equip that: remove your Doublet first.")));

	// An older bridge says nothing of layers: the doublet on the abdomen is in the trousers' way.
	FAcUiInventoryItem Unlayered = Trousers;
	Unlayered.MetadataFlags &= ~static_cast<int64>(AC_INVENTORY_META_CLOTHING_PRIORITY);
	Publish(Window.Model(), {Doublet, Unlayered, Shirt});
	TestEqual(TEXT("unknown layers: any worn piece on its places"),
		AcInventoryHelpers::EquipBlockerName(Window.Model(), TrousersIid), FString(TEXT("Doublet")));
	return true;
}

// While an owned item's drag runs, every place that would take it shows Legal; the place under the
// pointer shows Accept or Reject (armour over a worn piece), and goes back when the
// pointer leaves; the drag's end clears them. The tooling paints the same without a drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollDragFeedbackTest,
	"Mattekar.UI.Inventory.DollDragFeedback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollDragFeedbackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDollTests;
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
	// An Aluvian with the blue sigil place open, the yellow and red ones locked. The armour places a drag shows on
	// are the Slots option's (#2914): shown.
	PublishTraits(Window.Model(), Kit(), Aluvian, 1u);
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Inventory.SetDollSlotsShownForTooling(true);
	Window.Paint();
	UDragDropOperation* Mace = Window.Drag(MaceIid);
	if (!TestNotNull(TEXT("the mace's slot starts a drag"), Mace))
	{
		return false;
	}
	TestEqual(TEXT("the weapon place would take it"), Shows(Inventory, TEXT("Weapon")), FString(TEXT("Legal")));
	TestEqual(TEXT("so would the shield place (dual wield)"), Shows(Inventory, TEXT("Shield")), FString(TEXT("Legal")));
	TestEqual(TEXT("the head would not"), Shows(Inventory, TEXT("Head")), FString(TEXT("None")));
	Window.Over(Mace, Middle(Inventory, TEXT("Weapon")));
	TestEqual(TEXT("over the weapon place: accept"), Shows(Inventory, TEXT("Weapon")), FString(TEXT("Accept")));
	TestEqual(TEXT("the shield place still legal"), Shows(Inventory, TEXT("Shield")), FString(TEXT("Legal")));
	Window.Over(Mace, Middle(Inventory, TEXT("Chest")));
	TestEqual(TEXT("over the chest: reject"), Shows(Inventory, TEXT("Chest")), FString(TEXT("Reject")));
	TestEqual(TEXT("the weapon place back to legal"), Shows(Inventory, TEXT("Weapon")), FString(TEXT("Legal")));
	Window.Over(Mace, Window.At(ScrollIid, 0.5, 0.5));
	TestEqual(TEXT("off the doll the chest shows nothing"), Shows(Inventory, TEXT("Chest")), FString(TEXT("None")));
	Mace->OnDragCancelled.Broadcast(Mace);
	TestEqual(TEXT("the drag's end clears the weapon place"), Shows(Inventory, TEXT("Weapon")), FString(TEXT("None")));
	TestEqual(TEXT("and the shield place"), Shows(Inventory, TEXT("Shield")), FString(TEXT("None")));

	UDragDropOperation* Pauldrons = Window.Drag(PauldronsIid);
	TestEqual(TEXT("the coat's arm takes no pauldrons"), Shows(Inventory, TEXT("UpperArms")), FString(TEXT("None")));
	Window.Over(Pauldrons, Middle(Inventory, TEXT("UpperArms")));
	TestEqual(TEXT("and refuses them under the pointer"), Shows(Inventory, TEXT("UpperArms")), FString(TEXT("Reject")));
	TArray<FAcUiInventoryItem> CoatOff = Kit();
	CoatOff.RemoveAll([](const FAcUiInventoryItem& Item) { return Item.Iid == CoatIid; });
	PublishTraits(Window.Model(), MoveTemp(CoatOff), Aluvian, 1u);
	TestEqual(TEXT("the coat taken off while the drag runs: the place under the pointer takes them now"),
		Shows(Inventory, TEXT("UpperArms")), FString(TEXT("Accept")));
	Pauldrons->OnDragCancelled.Broadcast(Pauldrons);
	PublishTraits(Window.Model(), Kit(), Aluvian, 1u);
	UAcExternalInventoryDragOperation* Loot = NewObject<UAcExternalInventoryDragOperation>(&Inventory);
	Loot->SourceIid = 0x80009999;
	Window.Over(Loot, Middle(Inventory, TEXT("Head")));
	TestEqual(TEXT("a loot item over a place is refused"), Shows(Inventory, TEXT("Head")), FString(TEXT("Reject")));
	PublishTraits(Window.Model(), Kit(), Aluvian, 1u);
	TestEqual(TEXT("and stays refused when the inventory changes under it"), Shows(Inventory, TEXT("Head")), FString(TEXT("Reject")));
	Inventory.ClearDropPreviewForTooling();

	UDragDropOperation* Blue = Window.Drag(BlueSigilIid);
	TestEqual(TEXT("the blue sigil's open place takes it"), Shows(Inventory, TEXT("BlueAetheria")), FString(TEXT("Legal")));
	Blue->OnDragCancelled.Broadcast(Blue);
	UDragDropOperation* Red = Window.Drag(RedSigilIid);
	TestFalse(TEXT("the red sigil's locked place is hidden"), Place(Inventory, TEXT("RedAetheria"))->IsVisible());
	TestEqual(TEXT("and shows nothing for it"), Shows(Inventory, TEXT("RedAetheria")), FString(TEXT("None")));
	TestTrue(TEXT("tooling's drop there is the doll's"), Inventory.DropOnDollSlot(IndexOf(TEXT("RedAetheria")), Red));
	TestEqual(TEXT("and never asks the game"), Window.Sent.Num(), 0);
	TestEqual(TEXT("the footer says the place is locked"), Window.Footer(), FString(TEXT("That sigil slot is locked.")));
	Red->OnDragCancelled.Broadcast(Red);

	TestEqual(TEXT("tooling paints the mace over the weapon place"),
		Inventory.PreviewDropForTooling(MaceIid, TEXT("slot=0x3500000"), false), FString(TEXT("accept")));
	TestEqual(TEXT("with the shield place legal"), Shows(Inventory, TEXT("Shield")), FString(TEXT("Legal")));
	Inventory.ClearDropPreviewForTooling();
	TestTrue(TEXT("and clears both"), Shows(Inventory, TEXT("Weapon")) == TEXT("None") && Shows(Inventory, TEXT("Shield")) == TEXT("None"));
	return true;
}

// A sigil place follows the player's aetheria unlocks (1 blue, 2 yellow, 4 red) as retail's doll does:
// hidden until its bit is known and set (unknown hides them all, and a drop there never asks the game); a
// locked place still holding a sigil stays shown with it, with a warning. A hidden place is never under
// the pointer. No place is hidden or locked by heritage; a Gear Knight's armour and clothing places say
// what the server asks of them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollSigilsHiddenTest,
	"Mattekar.UI.Inventory.DollSigilsHidden",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollSigilsHiddenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDollTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	// With the Slots shown (#2914) every place but a locked sigil's is the doll's to show.
	Inventory.SetDollSlotsShownForTooling(true);
	const auto Shown = [&Inventory](const TCHAR* Name)
	{
		const UAcInventoryItemWidget* Widget = Place(Inventory, Name);
		return Widget != nullptr && Widget->IsVisible();
	};
	const auto AnyOtherHiddenOrLocked = [&Inventory]()
	{
		for (const AcInventoryHelpers::FDollSlot& Slot : AcInventoryHelpers::DollSlots())
		{
			const UAcInventoryItemWidget* Widget = Place(Inventory, Slot.Name);
			if (Slot.AetheriaBit == 0u && (Widget == nullptr || !Widget->IsVisible() || Widget->GetTile() == nullptr ||
				Widget->GetTile()->IsLocked()))
			{
				return true;
			}
		}
		return false;
	};
	for (uint32 Bits = 0u; Bits < 8u; ++Bits)
	{
		PublishTraits(Window.Model(), Kit(), Aluvian, Bits);
		TestEqual(FString::Printf(TEXT("unlocks %u: blue"), Bits), Shown(TEXT("BlueAetheria")), (Bits & 1u) != 0u);
		TestEqual(FString::Printf(TEXT("unlocks %u: yellow"), Bits), Shown(TEXT("YellowAetheria")), (Bits & 2u) != 0u);
		TestEqual(FString::Printf(TEXT("unlocks %u: red"), Bits), Shown(TEXT("RedAetheria")), (Bits & 4u) != 0u);
		TestFalse(FString::Printf(TEXT("unlocks %u: every other place shows, open"), Bits), AnyOtherHiddenOrLocked());
	}
	TestTrue(TEXT("an open sigil place says what goes there"), FAcInventoryWidgetTestAccess::DollTooltip(Inventory,
		IndexOf(TEXT("BlueAetheria"))).ToString().Contains(TEXT("Drag a blue aetheria sigil here")));

	PublishTraits(Window.Model(), Kit(), 0u, 0u, false);
	TestTrue(TEXT("unknown unlocks hide every sigil place"), !Shown(TEXT("BlueAetheria")) && !Shown(TEXT("YellowAetheria")) &&
		!Shown(TEXT("RedAetheria")));
	TestFalse(TEXT("and no other place"), AnyOtherHiddenOrLocked());
	TestTrue(TEXT("tooling's drop on the red place is the doll's"), Inventory.DropOnDollLocation(DragOf(Inventory, {RedSigilIid}),
		0x40000000));
	TestEqual(TEXT("and never asks the game"), Window.Sent.Num(), 0);
	TestEqual(TEXT("the footer says the place is locked"), Window.Footer(), FString(TEXT("That sigil slot is locked.")));

	PublishTraits(Window.Model(), Kit(), Aluvian, 3u);
	TestFalse(TEXT("the domain's own slot equip never asks for a locked sigil slot either"),
		Window.Domain->EquipItemToSlot(RedSigilIid, 0x40000000));
	TestEqual(TEXT("nothing is sent"), Window.Sent.Num(), 0);

	if (FApp::CanEverRender())
	{
		// A place hidden after it was laid out keeps its last geometry: it is not under the pointer.
		PublishTraits(Window.Model(), Kit(), Aluvian, 7u);
		Window.Paint();
		const FVector2D RedMiddle = Middle(Inventory, TEXT("RedAetheria"));
		TestEqual(TEXT("the shown red place is under the pointer"), FAcInventoryWidgetTestAccess::DollSlotAt(Inventory, RedMiddle),
			IndexOf(TEXT("RedAetheria")));
		PublishTraits(Window.Model(), Kit(), Aluvian, 3u);
		TestEqual(TEXT("hidden, it is not (before a paint)"), FAcInventoryWidgetTestAccess::DollSlotAt(Inventory, RedMiddle),
			static_cast<int32>(INDEX_NONE));
		Window.Paint();
		TestEqual(TEXT("nor after one"), FAcInventoryWidgetTestAccess::DollSlotAt(Inventory, RedMiddle), static_cast<int32>(INDEX_NONE));
	}
	else
	{
		AddWarning(TEXT("No renderer: the hidden place's hit test is skipped"));
	}

	const int32 RedIndex = IndexOf(TEXT("RedAetheria"));
	TArray<FAcUiInventoryItem> Enlightened = Kit();
	Enlightened.Add(Worn(0x80000220, TEXT("Worn Red Sigil"), 0x40000000, 0x40000000));
	PublishTraits(Window.Model(), MoveTemp(Enlightened), Aluvian, 3u);
	const UAcInventoryItemWidget* RedPlace = Place(Inventory, TEXT("RedAetheria"));
	TestTrue(TEXT("a locked place still holding a sigil shows it"), RedPlace != nullptr && RedPlace->IsVisible() &&
		RedPlace->GetItemIid() == 0x80000220 && !RedPlace->GetTile()->IsEmpty() && RedPlace->GetTile()->IsLocked());
	const FAcUiRichTooltipContent Warning = Inventory.BuildDollTooltip(RedIndex, 0x80000220);
	TestTrue(TEXT("and its tooltip warns"), Warning.Lines.ContainsByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("This sigil slot is locked.") && Line.Tone == EAcUiTone::Warning;
	}));

	PublishTraits(Window.Model(), Kit(), GearKnight, 7u);
	TestFalse(TEXT("a Gear Knight's places all show, open"), AnyOtherHiddenOrLocked());
	TestTrue(TEXT("its empty armour places say they take core-plated pieces"), FAcInventoryWidgetTestAccess::DollTooltip(
		Inventory, IndexOf(TEXT("Abdomen"))).ToString().Contains(TEXT("core-plated")));
	TestEqual(TEXT("its neck says only its name"), FAcInventoryWidgetTestAccess::DollTooltip(Inventory,
		IndexOf(TEXT("Neck"))).ToString(), FString(TEXT("Neck")));
	PublishTraits(Window.Model(), Kit(), Aluvian, 7u);
	TestEqual(TEXT("an Aluvian's abdomen says only its name"), FAcInventoryWidgetTestAccess::DollTooltip(Inventory,
		IndexOf(TEXT("Abdomen"))).ToString(), FString(TEXT("Abdomen")));
	return true;
}

// A drag from a place carries its worn item alone, whatever the selection: on the grid it leaves the doll
// by an exact move to the pack's end; on the band it stays worn.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollSlotDragUnequipsTest,
	"Mattekar.UI.Inventory.DollSlotDragUnequips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollSlotDragUnequipsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDollTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Inventory.SelectItemForTooling(MaceIid, true);
	Inventory.SelectItemForTooling(HelmIid, true);
	UAcInventoryItemWidget* WeaponPlace = Place(Inventory, TEXT("Weapon"));
	const UAcInventoryDragOperation* Club = WeaponPlace != nullptr
		? Cast<UAcInventoryDragOperation>(WeaponPlace->CreateOwnedDragOperation()) : nullptr;
	if (!TestTrue(TEXT("the club's place starts a drag of the club alone"), Club != nullptr &&
		Club->SourceIids == TArray<int64>{ClubIid}))
	{
		return false;
	}
	TestTrue(TEXT("the selection stays as it was"), FAcInventoryWidgetTestAccess::IsSelectionMode(Inventory));
	if (FApp::CanEverRender() && Club->DefaultDragVisual != nullptr)
	{
		// Its picture is the size of the place it came from (a doll place's 36), not the grid's icon size.
		const TSharedRef<SWidget> Picture = Club->DefaultDragVisual->TakeWidget();
		Picture->SlatePrepass(1.0f);
		const float Place = static_cast<float>(AcInventoryWidgetParts::PackSlotSize);
		TestTrue(TEXT("the club's picture is its place's size, not the grid's icon size"),
			FVector2D(Picture->GetDesiredSize()).Equals(FVector2D(Place, Place), 0.01) &&
			AcInventoryWidgetParts::PackSlotSize != FAcInventoryWidgetTestAccess::IconSize(Inventory));
	}
	TestTrue(TEXT("on the grid's empty slots it is taken"), Inventory.DropOnEmptyCell(const_cast<UAcInventoryDragOperation*>(Club)));
	if (TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Move = Window.Sent[0];
		TestTrue(TEXT("an exact move out of the doll to the main pack's end, after its seven items"),
			Move.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Move.SourceIid == static_cast<uint32>(ClubIid) &&
			Move.DestinationIid == PlayerIid && Move.OrdinalOrWieldLocation == 7u);
		Window.Model().AppendOperationResult(Answer(Move, AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	if (FApp::CanEverRender())
	{
		Window.Paint();
		UAcInventoryItemWidget* ChestPlace = Place(Inventory, TEXT("Chest"));
		TestTrue(TEXT("the coat's place, dropped on the band"), ChestPlace != nullptr &&
			FAcInventoryWidgetTestAccess::DropAt(Inventory, ChestPlace->CreateOwnedDragOperation(), BandGround(Inventory)));
		TestEqual(TEXT("stays worn: nothing is sent"), Window.Sent.Num(), 1);
	}
	return true;
}

// #2613: a worn item's place is dragged with the pointer as a grid slot is. The places are built empty and
// filled by the snapshot that follows, so the press on a filled place must still ask Slate to detect a drag,
// and the drag it starts, dropped on a pack item's slot, unequips the item there by an exact move.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollPlacePointerDragTest,
	"Mattekar.UI.Inventory.DollPlacePointerDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollPlacePointerDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryDollTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the pointer drag checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	// Laid out with nothing worn, as the window is before the first snapshot; then the snapshot fills the places.
	Window.Paint();
	Publish(Window.Model(), Kit());
	Window.Paint();
	UAcInventoryWidget& Inventory = *Window.Inventory;
	const auto PressOn = [](UAcUiItemSlot& Tile, FReply& OutReply)
	{
		const TSharedPtr<SWidget> Button = Tile.GetCachedWidget();
		if (!Button.IsValid())
		{
			return false;
		}
		const FGeometry& Geometry = Tile.GetCachedGeometry();
		const FVector2D At = Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5);
		const FPointerEvent Press(0, At, At, TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.0f,
			FModifierKeysState());
		OutReply = Button->OnMouseButtonDown(Geometry, Press);
		// Let go without a click: the press was only to read the reply.
		Button->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
		return true;
	};
	UAcInventoryItemWidget* MaceSlot = Window.Slot(MaceIid);
	FReply GridReply = FReply::Unhandled();
	TestTrue(TEXT("a press on the mace's grid slot asks for a drag"), MaceSlot != nullptr && MaceSlot->GetTile() != nullptr &&
		PressOn(*MaceSlot->GetTile(), GridReply) && GridReply.GetDetectDragRequest().IsValid());
	UAcInventoryItemWidget* WeaponPlace = Place(Inventory, TEXT("Weapon"));
	UAcUiItemSlot* WeaponTile = WeaponPlace != nullptr ? WeaponPlace->GetTile() : nullptr;
	if (!TestTrue(TEXT("the club's place on the doll"), WeaponTile != nullptr && WeaponPlace->GetItemIid() == ClubIid))
	{
		return false;
	}
	FReply DollReply = FReply::Unhandled();
	TestTrue(TEXT("a press on the club's place asks for a drag too"), PressOn(*WeaponTile, DollReply) &&
		DollReply.GetDetectDragRequest().IsValid());

	// Slate's drag detection, then the release over the helm's grid slot, as Slate delivers each.
	const TSharedPtr<SWidget> WeaponButton = WeaponTile->GetCachedWidget();
	const FGeometry& WeaponGeometry = WeaponTile->GetCachedGeometry();
	const FVector2D From = WeaponGeometry.LocalToAbsolute(WeaponGeometry.GetLocalSize() * 0.5);
	const FPointerEvent Detected(0, From, From, TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.0f,
		FModifierKeysState());
	const FReply DragReply = WeaponButton.IsValid() ? WeaponButton->OnDragDetected(WeaponGeometry, Detected) : FReply::Unhandled();
	const TSharedPtr<FDragDropOperation> Content = DragReply.GetDragDropContent();
	if (!TestTrue(TEXT("the club's place starts a drag"), Content.IsValid()))
	{
		return false;
	}
	UAcInventoryItemWidget* HelmSlot = Window.Slot(HelmIid);
	UAcUiItemSlot* HelmTile = HelmSlot != nullptr ? HelmSlot->GetTile() : nullptr;
	const TSharedPtr<SWidget> HelmButton = HelmTile != nullptr ? HelmTile->GetCachedWidget() : nullptr;
	if (!TestTrue(TEXT("the helm's grid slot"), HelmButton.IsValid()))
	{
		Content->OnDrop(false, FPointerEvent());
		return false;
	}
	const FGeometry& HelmGeometry = HelmTile->GetCachedGeometry();
	const FVector2D To = HelmGeometry.LocalToAbsolute(FVector2D(HelmGeometry.GetLocalSize().X * 0.75,
		HelmGeometry.GetLocalSize().Y * 0.5));
	const FPointerEvent Release(0, To, From, TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	const FDragDropEvent Drop(Release, Content);
	if (const TSharedPtr<FUMGDragDropOp> Umg = StaticCastSharedPtr<FUMGDragDropOp>(Content))
	{
		Window.Over(Umg->GetOperation(), To);
	}
	const bool bTaken = HelmButton->OnDrop(HelmGeometry, Drop).IsEventHandled();
	Content->OnDrop(bTaken, Release);
	TestTrue(TEXT("the helm's slot takes the drop"), bTaken);
	if (TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Move = Window.Sent[0];
		TestTrue(TEXT("the club leaves the doll for the main pack by an exact move"),
			Move.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Move.SourceIid == static_cast<uint32>(ClubIid) &&
			Move.DestinationIid == PlayerIid);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
