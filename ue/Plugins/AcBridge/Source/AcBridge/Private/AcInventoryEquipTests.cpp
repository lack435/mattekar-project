#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryHelpers.h"
#include "Kit/AcUiItemSlot.h"
#include "AcInventoryWidgetParts.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// ADR 0046 P3-20a, the Inventory's equip mechanics (ADR 0017 s12). A worn item dropped on the
// Inventory leaves the paper doll for a pack by an exact move (the server unequips it there); the
// doll's drop onto a slot is one request the bridge answers as retail's doll does (a swap, or a
// refusal naming what is in the way); a double-click is the client's Use. The window is presented on
// a game viewport overlay the test owns, with a domain that has no bridge: its requests go to a list.

namespace AcInventoryEquipTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 AxeIid = 0x80000101;
	constexpr int64 BowIid = 0x80000102;
	constexpr int64 CapIid = 0x80000103;
	constexpr int64 ClubIid = 0x80000110;
	constexpr int64 MaceIid = 0x80000111;
	constexpr int64 CoatIid = 0x80000112;
	constexpr int64 PauldronsIid = 0x80000113;
	constexpr int64 ArrowsIid = 0x80000114;
	constexpr int64 QuiverIid = 0x80000115;
	constexpr int64 FullIid = 0x80000020;
	constexpr int64 MeleeWeapon = 0x00100000;
	constexpr int64 Shield = 0x00200000;
	constexpr int64 WeaponSlot = 0x03500000;
	constexpr int64 MissileAmmo = 0x00800000;

	FAcUiInventoryItem Worn(int64 Iid, const TCHAR* Name, int64 Valid, int64 At)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, PlayerIid, 0);
		Item.bWielded = true;
		Item.ValidWieldLocations = Valid;
		Item.CurrentWieldLocation = At;
		return Item;
	}

	FAcUiInventoryItem Wieldable(int64 Iid, const TCHAR* Name, int64 ParentIid, int32 Ordinal, int64 Valid)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, ParentIid, Ordinal);
		Item.ValidWieldLocations = Valid;
		return Item;
	}

	/**
	 * Worn: a club, pauldrons and 40 arrows. The main pack: an axe, a bow, a cap, a mace, a coat and 60
	 * arrows (room for 40 more). A sack holding two items, and a one-slot pouch that is full.
	 */
	TArray<FAcUiInventoryItem> Kit()
	{
		FAcUiInventoryItem Arrows = Worn(ArrowsIid, TEXT("Arrow"), MissileAmmo, MissileAmmo);
		Arrows.Wcid = 300;
		Arrows.StackSize = 40;
		Arrows.MaxStackSize = 100;
		FAcUiInventoryItem Quiver = MakeItem(QuiverIid, TEXT("Arrow"), PlayerIid, 5, 60);
		Quiver.Wcid = 300;
		Quiver.ValidWieldLocations = MissileAmmo;
		return {Worn(ClubIid, TEXT("Club"), MeleeWeapon, MeleeWeapon),
			Worn(PauldronsIid, TEXT("Pauldrons"), 0x00000800, 0x00000800), Arrows,
			MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0), MakeItem(BowIid, TEXT("Bow"), PlayerIid, 1),
			MakeItem(CapIid, TEXT("Cap"), PlayerIid, 2),
			Wieldable(MaceIid, TEXT("Mace"), PlayerIid, 3, MeleeWeapon),
			Wieldable(CoatIid, TEXT("Coat"), PlayerIid, 4, 0x00001E00), Quiver,
			MakePack(PackIid, TEXT("Sack"), 0, 24), MakeItem(0x80000030, TEXT("Rope"), PackIid, 0),
			MakeItem(0x80000031, TEXT("Lamp"), PackIid, 1),
			MakePack(FullIid, TEXT("Pouch"), 1, 1), MakeItem(0x80000032, TEXT("Gem"), FullIid, 0)};
	}

	UDragDropOperation* DragOf(UAcInventoryWidget& Inventory, int64 Iid)
	{
		UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(&Inventory);
		Operation->PrimaryIid = Iid;
		Operation->SourceIids = {Iid};
		return Operation;
	}

	bool IsMove(const FAcInventoryOperationRequest& Request, int64 Iid, int64 Destination, uint32 Ordinal)
	{
		return Request.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Request.SourceIid == static_cast<uint32>(Iid) &&
			Request.DestinationIid == static_cast<uint32>(Destination) && Request.OrdinalOrWieldLocation == Ordinal;
	}
}

// Which doll slots take an item: its own locations, the weapon slot for any weapon it can wield there,
// and the shield slot for a melee weapon (dual wield). Never a pack, never several slots at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryEquipSlotRuleTest,
	"Mattekar.Inventory.Equip.SlotRule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryEquipSlotRuleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryEquipTests;
	const FAcUiInventoryItem Mace = Wieldable(MaceIid, TEXT("Mace"), PlayerIid, 0, MeleeWeapon);
	const FAcUiInventoryItem Bow = Wieldable(BowIid, TEXT("Bow"), PlayerIid, 0, 0x00400000);
	const FAcUiInventoryItem Coat = Wieldable(CoatIid, TEXT("Coat"), PlayerIid, 0, 0x00001E00);
	TestTrue(TEXT("a mace goes in the weapon slot"), UAcInventoryDomain::CanEquipToSlot(Mace, WeaponSlot));
	TestTrue(TEXT("and on the shield slot: dual wield"), UAcInventoryDomain::CanEquipToSlot(Mace, Shield));
	TestTrue(TEXT("a bow goes in the weapon slot"), UAcInventoryDomain::CanEquipToSlot(Bow, WeaponSlot));
	TestFalse(TEXT("but not on the shield slot"), UAcInventoryDomain::CanEquipToSlot(Bow, Shield));
	TestTrue(TEXT("a coat goes on each place it covers"), UAcInventoryDomain::CanEquipToSlot(Coat, 0x00000800) &&
		UAcInventoryDomain::CanEquipToSlot(Coat, 0x00000200));
	TestFalse(TEXT("not on the head"), UAcInventoryDomain::CanEquipToSlot(Coat, 0x00000001));
	TestFalse(TEXT("not on two slots at once"), UAcInventoryDomain::CanEquipToSlot(Coat, 0x00000600));
	FAcUiInventoryItem Pack = MakePack(PackIid, TEXT("Sack"), 0);
	Pack.ValidWieldLocations = 0x00000800;
	TestFalse(TEXT("a pack goes on no slot"), UAcInventoryDomain::CanEquipToSlot(Pack, 0x00000800));
	return true;
}

// The doll's drop onto a slot is one request: the item and the slot, nothing else. It is not sent for a
// slot that cannot take the item, for the slot the item is already in, or while a request runs. A refusal
// names the armour in the way, as retail's does; a weapon's refusal does not guess at one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryEquipSlotRequestTest,
	"Mattekar.UI.Inventory.EquipSlotRequest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryEquipSlotRequestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryEquipTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	TestFalse(TEXT("the coat is not a weapon"), Window.Domain->EquipItemToSlot(CoatIid, WeaponSlot));
	TestFalse(TEXT("the club is already in the weapon slot"), Window.Domain->EquipItemToSlot(ClubIid, WeaponSlot));
	TestEqual(TEXT("neither is sent"), Window.Sent.Num(), 0);
	if (!TestTrue(TEXT("the mace onto the occupied weapon slot is sent"), Window.Domain->EquipItemToSlot(MaceIid, WeaponSlot)) ||
		!TestEqual(TEXT("as one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	const FAcInventoryOperationRequest Swap = Window.Sent[0];
	TestTrue(TEXT("the doll's slot drop: the mace and the weapon slot, nothing else"),
		Swap.Action == AC_INVENTORY_ACTION_EQUIP_SLOT && Swap.SourceIid == static_cast<uint32>(MaceIid) &&
		Swap.OrdinalOrWieldLocation == static_cast<uint32>(WeaponSlot) && Swap.TargetIid == 0u &&
		Swap.DestinationIid == 0u && Swap.Quantity == 0u);
	TestFalse(TEXT("nothing else goes while it runs"), Window.Domain->EquipItemToSlot(ClubIid, Shield));
	Window.Model().AppendOperationResult(Answer(Swap, AC_INVENTORY_OPERATION_SUCCEEDED));
	TestTrue(TEXT("the worn club onto the shield slot: dual wield"), Window.Domain->EquipItemToSlot(ClubIid, Shield) &&
		Window.Sent.Num() == 2 && Window.Sent[1].OrdinalOrWieldLocation == static_cast<uint32>(Shield));
	FAcUiInventoryOperationResult Refused = Answer(Window.Sent[1], AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED);
	Refused.SourceIid = ClubIid;
	Window.Model().AppendOperationResult(Refused);
	TestEqual(TEXT("a weapon's refusal names nothing"), Window.Footer(),
		FString(TEXT("Couldn't equip that: the game wouldn't allow it.")));

	if (TestTrue(TEXT("the coat onto the chest slot is sent"), Window.Domain->EquipItemToSlot(CoatIid, 0x00000200) &&
		Window.Sent.Num() == 3))
	{
		Refused = Answer(Window.Sent[2], AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED);
		Refused.SourceIid = CoatIid;
		Window.Model().AppendOperationResult(Refused);
		TestEqual(TEXT("the game refused it for the pauldrons on its arms, and the footer names them"), Window.Footer(),
			FString(TEXT("Couldn't equip that: remove your Pauldrons first.")));
		TestTrue(TEXT("as a warning"), Window.FooterTone() == EAcUiTone::Warning);
	}
	// #1896: the server's heritage refusals (InventoryServerSaveFailed, its code in native_error) read as
	// retail's own sentence in the footer (an equip is the Inventory's), ahead of any blocker guess.
	struct FHeritageCase
	{
		int32 Code;
		const TCHAR* Line;
	};
	const FHeritageCase HeritageCases[] = {
		{0x0585, TEXT("You are restricted to clothes and armor created for your race.")},
		{0x0586, TEXT("That item was specifically created for another race.")},
	};
	for (const FHeritageCase& Case : HeritageCases)
	{
		if (!TestTrue(TEXT("the coat goes to the chest again"), Window.Domain->EquipItemToSlot(CoatIid, 0x00000200)))
		{
			break;
		}
		Refused = Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED);
		Refused.SourceIid = CoatIid;
		Refused.NativeError = Case.Code;
		Window.Model().AppendOperationResult(Refused);
		TestEqual(FString::Printf(TEXT("code 0x%04X reads as retail's sentence"), Case.Code), Window.Footer(),
			FString(Case.Line));
	}
	// A use of the player's own going through clears the old refusal, though a use's own result is never
	// the footer's (F6b).
	const int32 SentBeforeUse = Window.Sent.Num();
	if (TestTrue(TEXT("a use is sent"), Window.Domain->UseItem(MaceIid) && Window.Sent.Num() == SentBeforeUse + 1))
	{
		Window.Model().AppendOperationResult(Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
		TestTrue(TEXT("and its success clears the old refusal"), Window.Footer().IsEmpty());
	}
	FAcUiInventoryOperationResult OtherCode;
	OtherCode.Action = AC_INVENTORY_ACTION_EQUIP_EXACT;
	OtherCode.State = AC_INVENTORY_OPERATION_FAILED;
	OtherCode.Error = AC_INVENTORY_ERROR_NATIVE_REJECTED;
	OtherCode.NativeError = 0x0468;
	TestEqual(TEXT("another code keeps the plain line"),
		AcInventoryHelpers::InventoryResultRefusalText(Window.Model(), OtherCode).ToString(),
		FString(TEXT("Couldn't equip that: the game wouldn't allow it.")));
	OtherCode.Action = AC_INVENTORY_ACTION_DROP;
	OtherCode.NativeError = 0x0586;
	TestEqual(TEXT("and a heritage code on something other than an equip names nothing of heritage"),
		AcInventoryHelpers::InventoryResultRefusalText(Window.Model(), OtherCode).ToString(),
		FString(TEXT("Couldn't drop that: the game wouldn't allow it.")));
	FAcUiInventoryOperationResult Gift;
	Gift.Action = AC_INVENTORY_ACTION_GIVE;
	Gift.State = AC_INVENTORY_OPERATION_FAILED;
	Gift.Error = AC_INVENTORY_ERROR_SERVER_REFUSED;
	const auto GiftLine = [&Window, &Gift](bool bToPlayer)
	{
		return AcInventoryHelpers::InventoryResultRefusalText(Window.Model(), Gift, bToPlayer).ToString();
	};
	TestEqual(TEXT("a gift a player's server refused without a reason hints at their burden (#9757)"), GiftLine(true),
		FString(TEXT("Couldn't give that. They may be carrying too much.")));
	TestEqual(TEXT("never for someone who is no player"), GiftLine(false),
		FString(TEXT("Couldn't give that: the game said no.")));
	Gift.NativeError = 0x03EF;
	const FString WontTake = TEXT("Couldn't give that: they won't take it.");
	TestEqual(TEXT("nor when the server gave its reason"), GiftLine(true), WontTake);
	TestEqual(TEXT("an NPC with no use for the item won't take it"), GiftLine(false), WontTake);
	Gift.NativeError = 0x003D;
	TestEqual(TEXT("a gift from too far away says so"), GiftLine(false),
		FString(TEXT("Couldn't give that: you're too far away.")));
	Gift.NativeError = 0x001D;
	TestEqual(TEXT("and one while the player is busy"), GiftLine(false),
		FString(TEXT("Couldn't give that: you're too busy. Try again.")));
	Gift.NativeError = 0x7FFF;
	TestEqual(TEXT("a code with no reason for the player keeps the plain line"), GiftLine(false),
		FString(TEXT("Couldn't give that: the game said no.")));
	Gift.NativeError = 0;
	Gift.Error = AC_INVENTORY_ERROR_TIMEOUT;
	TestEqual(TEXT("nor when no answer came"), GiftLine(true),
		FString(TEXT("Couldn't give that: the game didn't say whether it worked.")));
	// #9801: an NPC that only looks at the item (ACE's 0x04CD) hands it back; nothing failed.
	const auto AnswerGift = [&Window](int32 Code)
	{
		FAcUiInventoryOperationResult Given = Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_FAILED,
			AC_INVENTORY_ERROR_SERVER_REFUSED);
		Given.Action = AC_INVENTORY_ACTION_GIVE;
		Given.NativeError = Code;
		Window.Model().AppendOperationResult(Given);
		return Window.Footer();
	};
	TestEqual(TEXT("an NPC that doesn't want the item says so"), AnswerGift(0x046A), WontTake);
	TestEqual(TEXT("one that only looks at it leaves no line, the old one included"), AnswerGift(0x04CD), FString());
	AnswerGift(0x046A);
	Window.Inventory->SetInventoryOpen(false);
	TestTrue(TEXT("and a refusal goes with the window"), Window.Footer().IsEmpty());
	TestEqual(TEXT("the slot drop reads as an equip in every refusal"),
		AcInventoryHelpers::InventoryRefusalText(AC_INVENTORY_ACTION_EQUIP_SLOT, AC_INVENTORY_ERROR_TIMEOUT).ToString(),
		FString(TEXT("Couldn't equip that: the game didn't say whether it worked.")));
	return true;
}

// A worn item dropped on the Inventory leaves the doll for a pack by an exact move: on a pack's button,
// to that pack's end; on the window's ground, to the open pack's end; on an item in Pack order, before
// or after it by the pointer's side; in a view whose order is not the pack's, to the end of the item's
// pack; onto a stack of its kind with room, it combines. A full pack says so and sends nothing; the
// paper doll's band keeps it worn.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryWornItemDropsIntoPackTest,
	"Mattekar.UI.Inventory.WornItemDropsIntoPack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryWornItemDropsIntoPackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryEquipTests;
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
	Publish(Window.Model(), Kit());
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Window.Paint();
	UAcInventoryItemWidget* WeaponPlace = Find<UAcInventoryItemWidget>(Inventory, TEXT("InventoryDollWeapon"));
	TestTrue(TEXT("the club's place on the doll starts a drag"), WeaponPlace != nullptr &&
		WeaponPlace->GetItemIid() == ClubIid && WeaponPlace->CreateOwnedDragOperation() != nullptr);
	TestTrue(TEXT("Move here takes a worn item to the open pack"),
		Inventory.IsItemActionEnabled(ClubIid, EAcInventoryItemAction::Move));

	const UWidget* Band = Find<UWidget>(Inventory, TEXT("InventoryEquipment"));
	if (!TestNotNull(TEXT("the paper doll's band"), Band))
	{
		return false;
	}
	// The band's header: its ground, not a place.
	const FGeometry& BandGeometry = Band->GetCachedGeometry();
	TestTrue(TEXT("on the doll's band it is taken"), FAcInventoryWidgetTestAccess::DropAt(Inventory,
		DragOf(Inventory, ClubIid), BandGeometry.LocalToAbsolute(FVector2D(BandGeometry.GetLocalSize().X - 4.0, 4.0))));
	TestEqual(TEXT("and stays worn: nothing is sent"), Window.Sent.Num(), 0);

	TestTrue(TEXT("on the sack's button it is taken"), Inventory.DropInventoryOperation(DragOf(Inventory, ClubIid), PackIid));
	if (TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		TestTrue(TEXT("an exact move to the sack's end, after its two items"), IsMove(Window.Sent[0], ClubIid, PackIid, 2u));
		Window.Model().AppendOperationResult(Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	TestTrue(TEXT("on the full pouch's button it is taken"), Inventory.DropInventoryOperation(DragOf(Inventory, ClubIid), FullIid));
	TestEqual(TEXT("sends nothing"), Window.Sent.Num(), 1);
	TestEqual(TEXT("and says why"), Window.Footer(), FString(TEXT("That pack has no room for it.")));
	// Off the band, on the window's ground (the grid's caption): the open pack (the main pack), at its end.
	const UWidget* Caption = Find<UWidget>(Inventory, TEXT("InventoryPackCaption"));
	const FGeometry& CaptionGeometry = Caption->GetCachedGeometry();
	TestTrue(TEXT("on the window's ground, it is taken"), FAcInventoryWidgetTestAccess::DropAt(Inventory,
		DragOf(Inventory, ClubIid), CaptionGeometry.LocalToAbsolute(CaptionGeometry.GetLocalSize() * 0.5)));
	if (TestEqual(TEXT("a second request"), Window.Sent.Num(), 2))
	{
		TestTrue(TEXT("an exact move to the main pack's end, after its six items"), IsMove(Window.Sent[1], ClubIid, PlayerIid, 6u));
		Window.Model().AppendOperationResult(Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	}

	// Pack order: on an item, before or after it.
	Window.Paint();
	UAcInventoryItemWidget* Cap = Window.Slot(CapIid);
	if (!TestNotNull(TEXT("the cap has a slot"), Cap))
	{
		return false;
	}
	const FVector2D Trailing = Window.At(CapIid, 0.75, 0.5);
	Window.Over(DragOf(Inventory, ClubIid), Trailing);
	TestTrue(TEXT("over the cap's trailing half the bar shows after it"), Cap->GetDropPreview() == EAcInventoryItemDrop::InsertAfter);
	TestTrue(TEXT("the drop is the cap's"), Cap->HandleItemDropAt(DragOf(Inventory, ClubIid), Cap->GetCachedGeometry(), Trailing));
	if (TestEqual(TEXT("a third request"), Window.Sent.Num(), 3))
	{
		TestTrue(TEXT("the club out of the doll, after the cap: index 3 of the main pack"),
			IsMove(Window.Sent[2], ClubIid, PlayerIid, 3u));
		Window.Model().AppendOperationResult(Answer(Window.Sent[2], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	UAcInventoryItemWidget* Quiver = Window.Slot(QuiverIid);
	if (TestNotNull(TEXT("the pack's arrows have a slot"), Quiver))
	{
		const FVector2D OnQuiver = Window.At(QuiverIid, 0.25, 0.5);
		TestTrue(TEXT("the worn arrows onto them are taken"),
			Quiver->HandleItemDropAt(DragOf(Inventory, ArrowsIid), Quiver->GetCachedGeometry(), OnQuiver));
		if (TestEqual(TEXT("a fourth request"), Window.Sent.Num(), 4))
		{
			TestTrue(TEXT("they combine, all 40 fitting"), Window.Sent[3].Action == AC_INVENTORY_ACTION_MERGE &&
				Window.Sent[3].SourceIid == static_cast<uint32>(ArrowsIid) &&
				Window.Sent[3].TargetIid == static_cast<uint32>(QuiverIid) && Window.Sent[3].Quantity == 40u);
			Window.Model().AppendOperationResult(Answer(Window.Sent[3], AC_INVENTORY_OPERATION_SUCCEEDED));
		}
	}

	// Sorted by name: the pack's order is not shown, so onto an item means the end of its pack.
	Window.Domain->SetViewPreferences(EAcInventoryView::PhysicalBags, EAcInventorySort::Name, EAcInventoryFilter::All,
		false, AcInventoryWidgetParts::DefaultIconSize);
	Inventory.RefreshPresentationPreferences();
	Window.Paint();
	Cap = Window.Slot(CapIid);
	if (TestNotNull(TEXT("the cap has a slot sorted by name"), Cap))
	{
		const FVector2D Leading = Window.At(CapIid, 0.25, 0.5);
		TestTrue(TEXT("the pauldrons onto the cap are taken"),
			Cap->HandleItemDropAt(DragOf(Inventory, PauldronsIid), Cap->GetCachedGeometry(), Leading));
		TestTrue(TEXT("an exact move to the end of the main pack, after its six items"),
			Window.Sent.Num() == 5 && IsMove(Window.Sent[4], PauldronsIid, PlayerIid, 6u));
	}
	return true;
}

// A double-click on an owned item is the client's Use: it wields an item from a pack, and stows a
// worn one (the game decides which). While a request runs it is refused, and the footer says so.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDoubleClickUsesTest,
	"Mattekar.UI.Inventory.DoubleClickUses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDoubleClickUsesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryEquipTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out double-click checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Window.Paint();
	auto DoubleClick = [&Window](int64 Iid)
	{
		UAcInventoryItemWidget* ItemSlot = Window.Slot(Iid);
		UAcUiItemSlot* Tile = ItemSlot != nullptr ? ItemSlot->GetTile() : nullptr;
		if (Tile != nullptr)
		{
			Tile->OnSlotDoubleClicked().Broadcast(*Tile, Tile->GetPayload());
		}
		return Tile != nullptr;
	};
	if (!TestTrue(TEXT("the mace's slot takes a double-click"), DoubleClick(MaceIid)) ||
		!TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the client's Use of the mace"), Window.Sent[0].Action == AC_INVENTORY_ACTION_USE &&
		Window.Sent[0].SourceIid == static_cast<uint32>(MaceIid));
	const UAcUiItemSlot* MaceTile = Window.Slot(MaceIid) != nullptr ? Window.Slot(MaceIid)->GetTile() : nullptr;
	TestTrue(TEXT("while it runs the mace's art fades (pending)"), MaceTile != nullptr && MaceTile->IsPending());
	TestTrue(TEXT("a second double-click while it runs"), DoubleClick(CapIid));
	TestEqual(TEXT("is not sent"), Window.Sent.Num(), 1);
	TestEqual(TEXT("and says so centre-screen (F6b), not in the footer"), Window.Line(),
		FString(TEXT("You can only move or use one item at a time.")));
	TestTrue(TEXT("(the footer is the Inventory's own)"), Window.Footer().IsEmpty());
	Window.Model().AppendOperationResult(Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	TestTrue(TEXT("and comes back once it lands"), MaceTile != nullptr && !MaceTile->IsPending());
	// On the paper doll: the club's place.
	UAcInventoryItemWidget* WeaponPlace = Find<UAcInventoryItemWidget>(Inventory, TEXT("InventoryDollWeapon"));
	UAcUiItemSlot* WeaponTile = WeaponPlace != nullptr ? WeaponPlace->GetTile() : nullptr;
	if (TestTrue(TEXT("the worn club's place on the doll"), WeaponTile != nullptr && WeaponPlace->GetItemIid() == ClubIid))
	{
		WeaponTile->OnSlotDoubleClicked().Broadcast(*WeaponTile, WeaponTile->GetPayload());
	}
	TestTrue(TEXT("the client's Use of the club (it stows it)"), Window.Sent.Num() == 2 &&
		Window.Sent[1].Action == AC_INVENTORY_ACTION_USE && Window.Sent[1].SourceIid == static_cast<uint32>(ClubIid));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
