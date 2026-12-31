#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryItemWidget.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiRichTooltip.h"

#include "Debugging/SlateDebugging.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Input/HittestGrid.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"

#include "AcVendorWidgetTestFixture.h"

// #2403: the Inventory is where the player sells from. While a vendor is open an item's tooltip says
// what the vendor pays for it (or why it won't buy it), its item menu offers "Sell" (off, saying why, when
// the sell list won't take it), and a worn item dragged from the paper doll goes on the sell list.

namespace AcInventoryVendorSellTests
{
	using namespace AcVendorWidgetTests;

	constexpr int64 DaggerIid = 0x80002050;
	constexpr int64 StoneIid = 0x80002051;
	constexpr int64 ArrowsIid = 0x80002052;
	constexpr int64 ClubIid = 0x80002053;
	constexpr int64 MeleeWeapon = 0x00100000;

	/** In the pack: a Dagger (the vendor pays 40), a Mana Stone it won't buy and 10 Arrows (9 for all). */
	inline void PublishPack(FVendorWindow& Window)
	{
		Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0),
			MakeItem(StoneIid, TEXT("Mana Stone"), PackIid, 1), MakeItem(ArrowsIid, TEXT("Arrow"), PackIid, 2, 10)});
	}

	inline TArray<FAcUiVendorItem> Candidates()
	{
		FAcUiVendorItem Stone = MakeSellCandidate(StoneIid, 2436, TEXT("Mana Stone"), 30, 1, 30);
		Stone.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_REJECTED_MAGIC;
		return {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40), Stone,
			MakeSellCandidate(ArrowsIid, 300, TEXT("Arrow"), 1, 10, 9)};
	}

	inline bool Has(const FAcUiRichTooltipContent& Content, const TCHAR* Text, const TCHAR* Value = TEXT(""))
	{
		return Content.Lines.ContainsByPredicate([Text, Value](const FAcUiRichTooltipLine& Line)
		{
			return Line.Text.ToString() == Text && Line.Value.ToString() == Value;
		});
	}

	inline const FAcUiMenuItem* SellEntry(const TArray<FAcUiMenuItem>& Entries)
	{
		return Entries.FindByPredicate([](const FAcUiMenuItem& Entry) { return Entry.Label.ToString() == TEXT("Sell"); });
	}

	inline bool IsStaged(const FVendorWindow& Window, int64 Iid)
	{
		return Window.Model().GetVendorStage().ContainsByPredicate([Iid](const FAcUiVendorStageEntry& Entry)
		{
			return Entry.bSell && Entry.Iid == Iid;
		});
	}
}

// While a vendor is open, an item's Inventory tooltip says what the vendor pays for the whole of it, with
// the Pyreal (a stack's note says the whole stack goes), or, for one it won't buy, why not; with no
// vendor open it says neither.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorOfferTooltipTest,
	"Mattekar.UI.Inventory.VendorOfferTooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorOfferTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishPack(Window);
	const UAcInventoryWidget& Inventory = *Window.Inventory;
	TestFalse(TEXT("with no vendor open the tooltip names no offer"),
		Inventory.BuildItemTooltip(DaggerIid).ToText().ToString().Contains(TEXT("Vendor pays")));

	PublishVendorSelling(*Window.Domain, 30, Candidates(), 1000);
	const FAcUiRichTooltipContent Dagger = Inventory.BuildItemTooltip(DaggerIid);
	TestTrue(TEXT("the item tooltip keeps its title"), !Dagger.Lines.IsEmpty() &&
		Dagger.Lines[0].Kind == EAcUiRichTooltipLineKind::Title && Dagger.Lines[0].Text.ToString() == TEXT("Dagger"));
	TestTrue(TEXT("and says what the vendor pays"), Has(Dagger, TEXT("Vendor pays"), TEXT("40")));
	const FAcUiRichTooltipContent Arrows = Inventory.BuildItemTooltip(ArrowsIid);
	TestTrue(TEXT("a stack's offer is for all of it"), Has(Arrows, TEXT("Vendor pays"), TEXT("9")) &&
		Has(Arrows, TEXT("The vendor buys the whole stack.")));
	const FAcUiRichTooltipContent Stone = Inventory.BuildItemTooltip(StoneIid);
	TestTrue(TEXT("one the vendor won't buy says why, with no offer"),
		Has(Stone, TEXT("This vendor doesn't buy magical items.")) && !Stone.ToText().ToString().Contains(TEXT("Vendor pays")));

	PublishVendor(Window.Model(), 30, false);
	TestFalse(TEXT("once the vendor closes the offer goes"),
		Inventory.BuildItemTooltip(DaggerIid).ToText().ToString().Contains(TEXT("Vendor pays")));
	return true;
}

// While a vendor is open the Inventory's item menu offers "Sell": chosen, it puts the item on the sell list
// as a double-click would. It is off, saying why, for an item already on the list, one the vendor won't
// buy, and while a trade runs; with no vendor open it is not offered.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryItemMenuSellTest,
	"Mattekar.UI.Inventory.ItemMenuSell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryItemMenuSellTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishPack(Window);
	UAcInventoryWidget& Inventory = *Window.Inventory;
	TestNull(TEXT("with no vendor open there is no Sell"), SellEntry(Inventory.BuildItemMenuEntries(DaggerIid)));

	PublishVendorSelling(*Window.Domain, 31, Candidates(), 1000);
	const TArray<FAcUiMenuItem> Entries = Inventory.BuildItemMenuEntries(DaggerIid);
	const FAcUiMenuItem* Sell = SellEntry(Entries);
	if (!TestTrue(TEXT("with a vendor open the menu offers Sell"), Sell && Sell->bEnabled))
	{
		return false;
	}
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(Inventory);
	ON_SCOPE_EXIT { Menu->Close(); };
	Inventory.OpenItemMenu(DaggerIid, FVector2D(300.0, 300.0));
	Menu->GetItemButton(static_cast<int32>(Sell - Entries.GetData()))->OnClicked.Broadcast();
	TestTrue(TEXT("choosing it puts the dagger on the sell list"), IsStaged(Window, DaggerIid));
	TestTrue(TEXT("and sends nothing"), Window.Sent.IsEmpty());

	const auto Reason = [&Inventory](int64 Iid)
	{
		const TArray<FAcUiMenuItem> Items = Inventory.BuildItemMenuEntries(Iid);
		const FAcUiMenuItem* Entry = SellEntry(Items);
		return Entry && !Entry->bEnabled ? Entry->DisabledReason.ToString() : FString(TEXT("(enabled)"));
	};
	TestEqual(TEXT("an item on the list already: off, saying so"), Reason(DaggerIid),
		FString(TEXT("It's already on your sell list.")));
	TestEqual(TEXT("one the vendor won't buy: off, saying why"), Reason(StoneIid),
		FString(TEXT("This vendor doesn't buy magical items.")));
	TestEqual(TEXT("the arrows can go"), Reason(ArrowsIid), FString(TEXT("(enabled)")));

	Window.ClickCommit();
	if (TestEqual(TEXT("the sale runs"), Window.State(), EAcVendorTransactionState::Running))
	{
		TestEqual(TEXT("while it runs: off, saying why"), Reason(ArrowsIid), FString(TEXT("Wait for the trade to finish.")));
	}
	return true;
}

// #2445: the server refuses what retail's acceptability check passes when the item cannot be sold (its
// appraisal says so) or is a pack with something in it. Either is refused on the list, with the reason in
// the tooltip and the Sell entry, and comes off the sell list; a later vendor list keeps the refusal, and a
// pack emptied may be sold again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorServerRefusalsTest,
	"Mattekar.UI.Inventory.VendorServerRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorServerRefusalsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	constexpr int64 SidePackIid = 0x80002054;
	constexpr int64 PackedGemIid = 0x80002055;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiInventoryModel& Model = Window.Model();
	const TArray<FAcUiInventoryItem> Owned = {MakePack(PackIid, TEXT("Pack"), 0),
		MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0), MakeItem(ArrowsIid, TEXT("Arrow"), PackIid, 1, 10),
		MakePack(SidePackIid, TEXT("Sack"), 1)};
	TArray<FAcUiInventoryItem> WithGem = Owned;
	WithGem.Add(MakeItem(PackedGemIid, TEXT("Gem"), SidePackIid, 0));
	Publish(Model, WithGem);
	const TArray<FAcUiVendorItem> Offers = {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40),
		MakeSellCandidate(ArrowsIid, 300, TEXT("Arrow"), 1, 10, 9), MakeSellCandidate(SidePackIid, 166, TEXT("Sack"), 65, 1, 65)};
	PublishVendorSelling(*Window.Domain, 33, Offers, 1000);

	const UAcInventoryWidget& Inventory = *Window.Inventory;
	const auto Reason = [&Inventory](int64 Iid)
	{
		const TArray<FAcUiMenuItem> Items = Inventory.BuildItemMenuEntries(Iid);
		const FAcUiMenuItem* Entry = SellEntry(Items);
		return Entry && !Entry->bEnabled ? Entry->DisabledReason.ToString() : FString(TEXT("(enabled)"));
	};
	TestEqual(TEXT("a pack with something in it: off, saying why"), Reason(SidePackIid),
		FString(TEXT("Empty it before you sell it.")));
	TestTrue(TEXT("its tooltip names no offer"), Has(Inventory.BuildItemTooltip(SidePackIid), TEXT("Empty it before you sell it.")) &&
		!Inventory.BuildItemTooltip(SidePackIid).ToText().ToString().Contains(TEXT("Vendor pays")));
	TestFalse(TEXT("and it can't go on the sell list"), Model.StageVendorItem(SidePackIid, true));

	TestTrue(TEXT("the arrows go on the sell list"), Model.StageVendorItem(ArrowsIid, true) && IsStaged(Window, ArrowsIid));
	FAcUiInventoryDetail Appraised;
	Appraised.Iid = ArrowsIid;
	Appraised.PlayerEpoch = 1;
	Appraised.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	Appraised.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD;
	Model.SetItemDetail(Appraised);
	TestFalse(TEXT("an appraisal that says they cannot be sold takes them off it"), IsStaged(Window, ArrowsIid));
	TestEqual(TEXT("and turns their Sell off, saying why"), Reason(ArrowsIid), FString(TEXT("This item can't be sold.")));
	TestEqual(TEXT("the dagger is untouched"), Reason(DaggerIid), FString(TEXT("(enabled)")));

	PublishVendorSelling(*Window.Domain, 33, Offers, 1000);
	TestEqual(TEXT("a later vendor list keeps the refusal"), Reason(ArrowsIid), FString(TEXT("This item can't be sold.")));

	TArray<FAcUiInventoryItem> Partial = Owned;
	Model.ReplaceSnapshot(true, false, 0, 1, 1, PlayerIid, 900, 500, 10000, 0, 90, 5, 102, 7, Partial.Num(), 0,
		Partial.Num(), MoveTemp(Partial));
	FAcUiVendorItem Sack;
	TestTrue(TEXT("an incomplete snapshot that leaves the gem out doesn't show the sack empty"),
		Model.FindVendorItem(SidePackIid, true, Sack) && (Sack.Flags & AC_UI_VENDOR_ITEM_REJECTED_NOT_EMPTY) != 0 &&
		(Sack.Flags & AC_VENDOR_ITEM_ACCEPTED) == 0);

	Publish(Model, Owned);
	TestEqual(TEXT("the sack emptied may be sold"), Reason(SidePackIid), FString(TEXT("(enabled)")));
	return true;
}

// #7812: on the native backend the sell list is the session's shared stage, which Original View and Decal
// plugins edit too. A stack of Trade Notes on it whose appraisal says it cannot be sold is dimmed, but stays
// staged there, and Sell sends it as Original View does: the server decides. Before, Sell stopped at the
// window's own sellability guess with "The trade couldn't start."
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorNativeSellRefusedGuessTest,
	"Mattekar.UI.Inventory.VendorNativeSellRefusedGuess",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorNativeSellRefusedGuessTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	constexpr int64 NotesIid = 0x80002057;
	constexpr int64 TradeNoteWcid = 2626;
	constexpr int32 Session = 35;
	constexpr uint64 StageRevision = 7;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiInventoryModel& Model = Window.Model();
	UAcInventoryDomain& Domain = *Window.Domain;
	TArray<TPair<FAcInventoryOperationRequest, uint64>> NativeSent;
	FAcInventoryDomainTestAccess::ConnectNativeVendorSink(Domain, NativeSent);
	Publish(Model, {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(NotesIid, TEXT("Trade Note (50,000)"), PackIid, 0, 2)});

	FAcNativeVendorStageView Stage;
	Stage.VendorId = static_cast<uint32>(VendorIid);
	Stage.Generation = Session;
	Stage.Revision = StageRevision;
	Stage.SellItems.Add({static_cast<uint32>(NotesIid), 2u, StageRevision});
	FAcInventoryDomainTestAccess::AdoptNativeVendorStage(Domain, Stage);
	Model.ReplaceVendorSnapshot(MakeVendor(Session, true, false, 79),
		MakeVendorItems({MakeSellCandidate(NotesIid, TradeNoteWcid, TEXT("Trade Note (50,000)"), 50000, 2, 100000)}),
		false, &Stage);
	if (!TestTrue(TEXT("the two notes are on the sell list"), IsStaged(Window, NotesIid)))
	{
		return false;
	}

	FAcUiInventoryDetail Appraised;
	Appraised.Iid = NotesIid;
	Appraised.PlayerEpoch = 1;
	Appraised.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	Appraised.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD;
	Model.SetItemDetail(Appraised);
	TestFalse(TEXT("an appraisal that says they cannot be sold refuses them"), Model.CanStageVendorItem(NotesIid, true));
	TestTrue(TEXT("but the shared stage still holds them"), IsStaged(Window, NotesIid));

	TestTrue(TEXT("Sell starts the trade"), Domain.CommitVendorTransaction(false));
	TestEqual(TEXT("the trade runs"), Window.State(), EAcVendorTransactionState::Running);
	if (TestEqual(TEXT("one sale goes to the native session"), NativeSent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Sale = NativeSent[0].Key;
		TestEqual(TEXT("it names the stage it sells"), NativeSent[0].Value, StageRevision);
		TestTrue(TEXT("it is a sale"), (Sale.Flags & AC_INVENTORY_REQUEST_VENDOR_SELL) != 0);
		TestEqual(TEXT("for the 100,000 the window showed"), Sale.VendorTotal, 100000u);
		TestTrue(TEXT("of both notes"), Sale.VendorLines.Num() == 1 &&
			Sale.VendorLines[0].iid == static_cast<uint32>(NotesIid) && Sale.VendorLines[0].quantity == 2u);
	}
	TestTrue(TEXT("nothing goes to the bridge mailbox"), Window.Sent.IsEmpty());
	return true;
}

// #2552: the server won't buy Arrows (IsSellable false on the weenie) though retail's acceptability check
// passes them. An appraisal of any Arrow -- here the vendor's own unlimited stock -- refuses the player's
// arrows not yet appraised themselves; the darts of the same item type still sell, and the arrows' own
// appraisal, once it lands, decides for them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorUnsellableClassTest,
	"Mattekar.UI.Inventory.VendorUnsellableClass",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorUnsellableClassTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	constexpr int64 DartsIid = 0x80002056;
	constexpr int64 StockArrowIid = 0x80001DD0;
	constexpr int64 ArrowWcid = 300;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiInventoryModel& Model = Window.Model();
	Publish(Model, {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(ArrowsIid, TEXT("Arrow"), PackIid, 0, 10),
		MakeItem(DartsIid, TEXT("Throwing Dart"), PackIid, 1, 3)});
	PublishVendorSelling(*Window.Domain, 34, {MakeUnlimitedStock(StockArrowIid, ArrowWcid, TEXT("Arrow"), 2),
		MakeSellCandidate(ArrowsIid, ArrowWcid, TEXT("Arrow"), 1, 10, 9),
		MakeSellCandidate(DartsIid, 316, TEXT("Throwing Dart"), 2, 3, 5)}, 1000);

	const UAcInventoryWidget& Inventory = *Window.Inventory;
	const auto Reason = [&Inventory](int64 Iid)
	{
		const TArray<FAcUiMenuItem> Items = Inventory.BuildItemMenuEntries(Iid);
		const FAcUiMenuItem* Entry = SellEntry(Items);
		return Entry && !Entry->bEnabled ? Entry->DisabledReason.ToString() : FString(TEXT("(enabled)"));
	};
	TestEqual(TEXT("with no appraisal the arrows are offered"), Reason(ArrowsIid), FString(TEXT("(enabled)")));

	const auto Appraise = [&Model](int64 Iid, bool bSellable)
	{
		FAcUiInventoryDetail Detail;
		Detail.Iid = Iid;
		Detail.PlayerEpoch = 1;
		Detail.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
		Detail.Extras.ItemFlags = bSellable ? 0u : static_cast<uint32>(AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD);
		Model.SetItemDetail(Detail);
	};
	Appraise(StockArrowIid, false);
	TestEqual(TEXT("the vendor's Arrow appraised unsellable: the player's arrows are refused"), Reason(ArrowsIid),
		FString(TEXT("This item can't be sold.")));
	const FAcUiRichTooltipContent Arrows = Inventory.BuildItemTooltip(ArrowsIid);
	TestTrue(TEXT("their tooltip says so, with no offer"), Has(Arrows, TEXT("This item can't be sold.")) &&
		!Arrows.ToText().ToString().Contains(TEXT("Vendor pays")));
	TestEqual(TEXT("the darts still sell"), Reason(DartsIid), FString(TEXT("(enabled)")));
	TestTrue(TEXT("and go on the sell list"), Model.StageVendorItem(DartsIid, true) && IsStaged(Window, DartsIid));

	Appraise(ArrowsIid, true);
	TestEqual(TEXT("the arrows' own appraisal decides for them"), Reason(ArrowsIid), FString(TEXT("(enabled)")));
	return true;
}

// Worn items are sold by a drag from the paper doll: dragged onto the Vendor, the worn club shows Accept and
// goes on the sell list, marked worn (the commit asks first for it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryDollDragSellsTest,
	"Mattekar.UI.Inventory.DollDragSells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryDollDragSellsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiInventoryItem Club = MakeItem(ClubIid, TEXT("Club"), PlayerIid, 0);
	Club.bWielded = true;
	Club.ValidWieldLocations = MeleeWeapon;
	Club.CurrentWieldLocation = MeleeWeapon;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), Club});
	FAcUiVendorItem Offer = MakeSellCandidate(ClubIid, 309, TEXT("Club"), 25, 1, 25);
	Offer.Flags |= AC_VENDOR_ITEM_WIELDED;
	PublishVendorSelling(*Window.Domain, 32, {Offer}, 1000);

	UAcInventoryItemWidget* Place = Cast<UAcInventoryItemWidget>(
		Window.Inventory->WidgetTree->FindWidget(FName(TEXT("InventoryDollWeapon"))));
	UAcInventoryDragOperation* Drag = Place
		? Cast<UAcInventoryDragOperation>(Place->CreateOwnedDragOperation()) : nullptr;
	if (!TestTrue(TEXT("the club's doll place starts a drag of the club"), Drag &&
		Drag->SourceIids == TArray<int64>{ClubIid}))
	{
		return false;
	}
	TestTrue(TEXT("over the Vendor it shows Accept"), FAcVendorWidgetTestAccess::DragOver(*Window.Vendor, Drag) &&
		FAcVendorWidgetTestAccess::ShownVerdict(*Window.Vendor) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("dropped there it goes on the sell list"), FAcVendorWidgetTestAccess::Drop(*Window.Vendor, Drag) &&
		IsStaged(Window, ClubIid));
	const TArray<FAcUiVendorStageEntry> Stage = Window.Model().GetVendorStage();
	TestTrue(TEXT("marked worn"), Stage.Num() == 1 && Stage[0].bEquipped);
	TestTrue(TEXT("and nothing is sent until the commit"), Window.Sent.IsEmpty());
	return true;
}

// #2658: while a vendor is open the Inventory's grid dims what it won't buy, by the verdict the tooltip and the
// Sell entry show (the Salvage window's dim). A refusal the bridge reports dims at once; an item with no verdict
// yet (accepted by the bridge, not appraised) stays lit until an appraisal refuses it, and the dim shows through
// the body's paint cache (#2507). Closing the vendor clears it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorDimsUnsellableTest,
	"Mattekar.UI.Inventory.VendorDimsUnsellable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorDimsUnsellableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	constexpr int64 DartsIid = 0x80002056;
	constexpr int64 StockArrowIid = 0x80001DD0;
	constexpr int64 ArrowWcid = 300;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiInventoryModel& Model = Window.Model();
	// In the main pack, which the grid shows.
	Publish(Model, {MakeItem(ArrowsIid, TEXT("Arrow"), PlayerIid, 0, 10),
		MakeItem(DartsIid, TEXT("Throwing Dart"), PlayerIid, 1, 3), MakeItem(StoneIid, TEXT("Mana Stone"), PlayerIid, 2)});
	const UAcInventoryWidget& Inventory = *Window.Inventory;
	const auto Tile = [&Inventory](int64 Iid) -> UAcUiItemSlot*
	{
		for (const TObjectPtr<UAcInventoryItemWidget>& Widget : FAcInventoryWidgetTestAccess::Items(Inventory))
		{
			if (Widget && Widget->GetItemIid() == Iid)
			{
				return Widget->GetTile();
			}
		}
		return nullptr;
	};
	const auto Dimmed = [&Tile](int64 Iid)
	{
		const UAcUiItemSlot* Slot = Tile(Iid);
		return Slot != nullptr && Slot->IsDimmed();
	};
	if (!TestTrue(TEXT("the arrows, darts and stone show"), Tile(ArrowsIid) && Tile(DartsIid) && Tile(StoneIid)))
	{
		return false;
	}
	TestFalse(TEXT("with no vendor open nothing is dimmed"), Dimmed(ArrowsIid) || Dimmed(DartsIid) || Dimmed(StoneIid));

	FAcUiVendorItem Stone = MakeSellCandidate(StoneIid, 2436, TEXT("Mana Stone"), 30, 1, 30);
	Stone.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_REJECTED_MAGIC;
	PublishVendorSelling(*Window.Domain, 35, {MakeUnlimitedStock(StockArrowIid, ArrowWcid, TEXT("Arrow"), 2),
		MakeSellCandidate(ArrowsIid, ArrowWcid, TEXT("Arrow"), 1, 10, 9),
		MakeSellCandidate(DartsIid, 316, TEXT("Throwing Dart"), 2, 3, 5), Stone}, 1000);
	TestTrue(TEXT("vendor open: the stone it won't buy is dimmed"), Dimmed(StoneIid));
	TestFalse(TEXT("the darts it buys are not"), Dimmed(DartsIid));
	TestFalse(TEXT("nor the arrows, not yet judged"), Dimmed(ArrowsIid));

	// One window across frames, as the game viewport is: the dim must show through the body's cache.
	const bool bPaint = FApp::CanEverRender();
	const FIntPoint Size(1920, 1080);
	const TSharedRef<SVirtualWindow> Host = SNew(SVirtualWindow).Size(FVector2D(Size));
	Host->SetContent(Window.Viewport.Layer);
	const TUniquePtr<FHittestGrid> HitTestGrid = MakeUnique<FHittestGrid>();
	FWidgetRenderer* Renderer = bPaint ? new FWidgetRenderer(true) : nullptr;
	UTextureRenderTarget2D* Target = bPaint ? FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, true) : nullptr;
	ON_SCOPE_EXIT
	{
		if (bPaint)
		{
			FlushRenderingCommands();
			Target->ReleaseResource();
			BeginCleanup(Renderer);
		}
		Host->SetContent(SNullWidget::NullWidget);
	};
	TSet<const SWidget*> Painted;
#if WITH_SLATE_DEBUGGING
	const FDelegateHandle Watch = FSlateDebugging::BeginWidgetPaint.AddLambda(
		[&Painted](const SWidget* Widget, const FPaintArgs&, const FGeometry&, const FSlateRect&,
			const FSlateWindowElementList&, int32)
		{
			Painted.Add(Widget);
		});
	ON_SCOPE_EXIT { FSlateDebugging::BeginWidgetPaint.Remove(Watch); };
#endif
	const auto PaintFrames = [&](int32 Frames)
	{
		Painted.Reset();
		for (int32 Frame = 0; bPaint && Frame < Frames; ++Frame)
		{
			Renderer->DrawWindow(Target, *HitTestGrid, Host, 1.0f, FVector2D(Size), 0.016f);
		}
		if (bPaint)
		{
			FlushRenderingCommands();
		}
	};
	PaintFrames(4);
	PaintFrames(3);

	// The vendor's own Arrow appraised unsellable: the player's arrows are refused (#2552), and dim.
	FAcUiInventoryDetail Detail;
	Detail.Iid = StockArrowIid;
	Detail.PlayerEpoch = 1;
	Detail.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	Detail.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD;
	Model.SetItemDetail(Detail);
	TestTrue(TEXT("a verdict that comes later dims the arrows"), Dimmed(ArrowsIid));
	TestFalse(TEXT("and leaves the darts lit"), Dimmed(DartsIid));
	PaintFrames(2);
#if WITH_SLATE_DEBUGGING
	if (bPaint)
	{
		// Through its grid (#4010), so the slots beside it repaint with it.
		TestTrue(TEXT("the arrows' slot repaints under the body's cache"), Painted.Contains(Tile(ArrowsIid)->GetCachedWidget().Get()));
	}
#endif

	PublishVendor(Model, 35, false);
	TestFalse(TEXT("closing the vendor clears the dim"), Dimmed(ArrowsIid) || Dimmed(StoneIid) || Dimmed(DartsIid));
	PaintFrames(2);
#if WITH_SLATE_DEBUGGING
	if (bPaint)
	{
		TestTrue(TEXT("and the arrows' slot repaints lit"), Painted.Contains(Tile(ArrowsIid)->GetCachedWidget().Get()));
	}
#endif
	return true;
}

// #2682: an item on the open vendor's sell list is marked on its Inventory tile (retail's sell state): on the grid
// and on the paper doll, the kit's mark until retail's art loads, then the art. Unstaged, cleared, sold (a pooled
// slot showing another item next) or with the vendor closed, the mark goes. It sits beside the grid's dims: an
// item the vendor won't buy is dimmed beside a marked one, a staged item the Salvage rule dims keeps its mark, and
// a staged item an appraisal refuses leaves the list, so its mark gives way to the won't-buy dim.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorSellStagedMarkTest,
	"Mattekar.UI.Inventory.VendorSellStagedMark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorSellStagedMarkTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiInventoryModel& Model = Window.Model();
	UAcInventoryWidget& Inventory = *Window.Inventory;
	FAcUiInventoryItem Club = MakeItem(ClubIid, TEXT("Club"), PlayerIid, 0);
	Club.bWielded = true;
	Club.ValidWieldLocations = MeleeWeapon;
	Club.CurrentWieldLocation = MeleeWeapon;
	// In the main pack, which the grid shows, and the club worn.
	const TArray<FAcUiInventoryItem> Owned = {MakeItem(DaggerIid, TEXT("Dagger"), PlayerIid, 0),
		MakeItem(ArrowsIid, TEXT("Arrow"), PlayerIid, 1, 10), MakeItem(StoneIid, TEXT("Mana Stone"), PlayerIid, 2), Club};
	Publish(Model, Owned);
	const auto GridTile = [&Inventory](int64 Iid) -> UAcUiItemSlot*
	{
		for (const TObjectPtr<UAcInventoryItemWidget>& Widget : FAcInventoryWidgetTestAccess::Items(Inventory))
		{
			if (Widget && Widget->GetItemIid() == Iid)
			{
				return Widget->GetTile();
			}
		}
		return nullptr;
	};
	const UAcInventoryItemWidget* Place = Cast<UAcInventoryItemWidget>(
		Inventory.WidgetTree->FindWidget(FName(TEXT("InventoryDollWeapon"))));
	UAcUiItemSlot* const ClubTile = Place ? Place->GetTile() : nullptr;
	const auto Marked = [](const UAcUiItemSlot* Tile) { return Tile != nullptr && Tile->IsStagedMarked(); };
	const auto Dimmed = [](const UAcUiItemSlot* Tile) { return Tile != nullptr && Tile->IsDimmed(); };
	if (!TestTrue(TEXT("the dagger, arrows and stone show on the grid, the club on the doll"),
		GridTile(DaggerIid) && GridTile(ArrowsIid) && GridTile(StoneIid) && ClubTile && !ClubTile->IsEmpty()))
	{
		return false;
	}

	FAcUiVendorItem Stone = MakeSellCandidate(StoneIid, 2436, TEXT("Mana Stone"), 30, 1, 30);
	Stone.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_REJECTED_MAGIC;
	FAcUiVendorItem ClubOffer = MakeSellCandidate(ClubIid, 309, TEXT("Club"), 25, 1, 25);
	ClubOffer.Flags |= AC_VENDOR_ITEM_WIELDED;
	const TArray<FAcUiVendorItem> Offers = {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40),
		MakeSellCandidate(ArrowsIid, 300, TEXT("Arrow"), 1, 10, 9), Stone, ClubOffer};
	PublishVendorSelling(*Window.Domain, 36, Offers, 1000);
	TestFalse(TEXT("vendor open, nothing staged: no mark"), Marked(GridTile(DaggerIid)) || Marked(GridTile(ArrowsIid)) ||
		Marked(GridTile(StoneIid)) || Marked(ClubTile));

	TestTrue(TEXT("the dagger goes on the sell list"), Window.StageSale(DaggerIid) && Model.IsStagedForSale(DaggerIid));
	TestTrue(TEXT("its tile is marked (the kit's mark: retail's art isn't there yet)"), Marked(GridTile(DaggerIid)) &&
		GridTile(DaggerIid)->GetStagedMarkArt() == nullptr);
	TestFalse(TEXT("and only its tile"), Marked(GridTile(ArrowsIid)) || Marked(GridTile(StoneIid)) || Marked(ClubTile));
	TestTrue(TEXT("the stone it won't buy is dimmed beside it, the dagger not"), Dimmed(GridTile(StoneIid)) &&
		!Dimmed(GridTile(DaggerIid)) && !Marked(GridTile(StoneIid)));

	UTexture2D* SellState = NewObject<UTexture2D>(GetTransientPackage());
	FAcInventoryDomainTestAccess::IconLanded(*Window.Domain, AcInventoryHelpers::SellStateArtDid, *SellState);
	TestTrue(TEXT("once retail's sell-state art loads the mark is that art"),
		Marked(GridTile(DaggerIid)) && GridTile(DaggerIid)->GetStagedMarkArt() == SellState);

	TestTrue(TEXT("the worn club goes on the list too"), Model.StageVendorItem(ClubIid, true));
	TestTrue(TEXT("its doll place is marked"), Marked(ClubTile) && ClubTile->GetStagedMarkArt() == SellState);

	FAcInventoryWidgetTestAccess::SetSalvageDimRule(Inventory, [](const FAcUiInventoryItem& Item) { return Item.Iid == DaggerIid; });
	TestTrue(TEXT("the Salvage rule dims the staged dagger, which keeps its mark"), Dimmed(GridTile(DaggerIid)) &&
		Marked(GridTile(DaggerIid)));
	FAcInventoryWidgetTestAccess::SetSalvageDimRule(Inventory, nullptr);

	TestTrue(TEXT("the arrows go on the list"), Window.StageSale(ArrowsIid) && Marked(GridTile(ArrowsIid)));
	FAcUiInventoryDetail Appraised;
	Appraised.Iid = ArrowsIid;
	Appraised.PlayerEpoch = 1;
	Appraised.Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	Appraised.Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD;
	Model.SetItemDetail(Appraised);
	TestTrue(TEXT("refused by their appraisal they leave the list: no mark, dimmed"),
		!Model.IsStagedForSale(ArrowsIid) && !Marked(GridTile(ArrowsIid)) && Dimmed(GridTile(ArrowsIid)));

	TestTrue(TEXT("the club taken off the list"), Model.UnstageVendorItem(ClubIid, true));
	TestTrue(TEXT("unmarks its place, the dagger keeps its mark"), !Marked(ClubTile) && Marked(GridTile(DaggerIid)));
	Model.ClearVendorStage();
	TestFalse(TEXT("clearing the list unmarks the dagger"), Marked(GridTile(DaggerIid)));

	TestTrue(TEXT("staged again"), Window.StageSale(DaggerIid) && Marked(GridTile(DaggerIid)));
	// Sold: the dagger leaves the pack, and the grid's first pooled slot shows the arrows now.
	Publish(Model, {MakeItem(ArrowsIid, TEXT("Arrow"), PlayerIid, 0, 10), MakeItem(StoneIid, TEXT("Mana Stone"), PlayerIid, 1),
		Club});
	TestTrue(TEXT("sold: no tile for the dagger"), GridTile(DaggerIid) == nullptr);
	TestFalse(TEXT("and the pooled slots carry no mark over"), Marked(GridTile(ArrowsIid)) || Marked(GridTile(StoneIid)));

	Publish(Model, Owned);
	if (!Model.IsStagedForSale(DaggerIid))
	{
		Model.StageVendorItem(DaggerIid, true);
	}
	TestTrue(TEXT("back in the pack and on the list: marked"), Marked(GridTile(DaggerIid)));
	PublishVendor(Model, 36, false);
	TestFalse(TEXT("closing the vendor clears every mark"), Marked(GridTile(DaggerIid)) || Marked(GridTile(ArrowsIid)) ||
		Marked(GridTile(StoneIid)) || Marked(ClubTile));
	return true;
}

// #2687: a sale's request names the vendor, so the items being sold did not fade while it was out. During a sell
// commit every staged line's item is pending (UAcUiInventoryModel::IsItemRequestPending): on the grid and on the
// paper doll its tile fades beside its sell mark, an unstaged item's does not, and the sale's result clears them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorSellPendingFadeTest,
	"Mattekar.UI.Inventory.VendorSellPendingFade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorSellPendingFadeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiInventoryModel& Model = Window.Model();
	UAcInventoryWidget& Inventory = *Window.Inventory;
	FAcUiInventoryItem Club = MakeItem(ClubIid, TEXT("Club"), PlayerIid, 0);
	Club.bWielded = true;
	Club.ValidWieldLocations = MeleeWeapon;
	Club.CurrentWieldLocation = MeleeWeapon;
	Publish(Model, {MakeItem(DaggerIid, TEXT("Dagger"), PlayerIid, 0), MakeItem(ArrowsIid, TEXT("Arrow"), PlayerIid, 1, 10),
		Club});
	const auto GridTile = [&Inventory](int64 Iid) -> UAcUiItemSlot*
	{
		for (const TObjectPtr<UAcInventoryItemWidget>& Widget : FAcInventoryWidgetTestAccess::Items(Inventory))
		{
			if (Widget && Widget->GetItemIid() == Iid)
			{
				return Widget->GetTile();
			}
		}
		return nullptr;
	};
	const UAcInventoryItemWidget* Place = Cast<UAcInventoryItemWidget>(
		Inventory.WidgetTree->FindWidget(FName(TEXT("InventoryDollWeapon"))));
	const UAcUiItemSlot* const ClubTile = Place ? Place->GetTile() : nullptr;
	const UAcUiItemSlot* const DaggerTile = GridTile(DaggerIid);
	const UAcUiItemSlot* const ArrowsTile = GridTile(ArrowsIid);
	if (!TestTrue(TEXT("the dagger and arrows show on the grid, the club on the doll"),
		DaggerTile && ArrowsTile && ClubTile && !ClubTile->IsEmpty()))
	{
		return false;
	}
	FAcUiVendorItem ClubOffer = MakeSellCandidate(ClubIid, 309, TEXT("Club"), 25, 1, 25);
	ClubOffer.Flags |= AC_VENDOR_ITEM_WIELDED;
	PublishVendorSelling(*Window.Domain, 36, {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40),
		MakeSellCandidate(ArrowsIid, 300, TEXT("Arrow"), 1, 10, 9), ClubOffer}, 1000);
	TestTrue(TEXT("the dagger and the worn club go on the sell list"),
		Window.StageSale(DaggerIid) && Model.StageVendorItem(ClubIid, true));
	TestFalse(TEXT("staged is not pending"), DaggerTile->IsPending() || ClubTile->IsPending());

	// The club is worn, so the commit would ask first: this is its answer, yes.
	Window.Domain->CommitVendorTransaction(true);
	if (!TestEqual(TEXT("the sale goes as one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	const FAcInventoryOperationRequest Sale = Window.Sent[0];
	TestTrue(TEXT("a sell commit"), Sale.Action == AC_INVENTORY_ACTION_VENDOR_COMMIT &&
		(Sale.Flags & AC_INVENTORY_REQUEST_VENDOR_SELL) != 0u);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Sale, AC_INVENTORY_OPERATION_ACCEPTED));
	TestTrue(TEXT("while it is out the dagger's grid slot and the club's doll place fade"),
		DaggerTile->IsPending() && ClubTile->IsPending());
	TestTrue(TEXT("beside their sell marks"), DaggerTile->IsStagedMarked() && ClubTile->IsStagedMarked());
	TestFalse(TEXT("the arrows, not on the list, do not fade"), ArrowsTile->IsPending());

	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Sale, AC_INVENTORY_OPERATION_SUCCEEDED));
	TestFalse(TEXT("the sale's result clears the fade"), DaggerTile->IsPending() || ClubTile->IsPending() ||
		Model.IsItemRequestPending(DaggerIid) || Model.IsItemRequestPending(ClubIid));
	return true;
}

// #9045: a stack over 5000 sells whole. Only a buy line has that limit in retail; a sale carries any amount the
// packet can hold, and custom servers stack that high.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryVendorNativeSellLargeStackTest,
	"Mattekar.UI.Inventory.VendorNativeSellLargeStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryVendorNativeSellLargeStackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryVendorSellTests;
	constexpr int32 Session = 36;
	constexpr uint64 StageRevision = 8;
	constexpr int32 Count = 25000;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryDomain& Domain = *Window.Domain;
	TArray<TPair<FAcInventoryOperationRequest, uint64>> NativeSent;
	FAcInventoryDomainTestAccess::ConnectNativeVendorSink(Domain, NativeSent);
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(ArrowsIid, TEXT("Arrow"), PackIid, 0, Count)});

	FAcNativeVendorStageView Stage;
	Stage.VendorId = static_cast<uint32>(VendorIid);
	Stage.Generation = Session;
	Stage.Revision = StageRevision;
	Stage.SellItems.Add({static_cast<uint32>(ArrowsIid), static_cast<uint32>(Count), StageRevision});
	FAcInventoryDomainTestAccess::AdoptNativeVendorStage(Domain, Stage);
	Window.Model().ReplaceVendorSnapshot(MakeVendor(Session, true, false, 79),
		MakeVendorItems({MakeSellCandidate(ArrowsIid, 300, TEXT("Arrow"), 1, Count, Count)}), false, &Stage);
	TestTrue(TEXT("Sell starts the trade"), Domain.CommitVendorTransaction(false));
	if (TestEqual(TEXT("one sale goes to the native session"), NativeSent.Num(), 1))
	{
		const FAcInventoryOperationRequest& Sale = NativeSent[0].Key;
		TestTrue(TEXT("of the whole stack"), Sale.VendorLines.Num() == 1 &&
			Sale.VendorLines[0].quantity == static_cast<uint32>(Count));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
