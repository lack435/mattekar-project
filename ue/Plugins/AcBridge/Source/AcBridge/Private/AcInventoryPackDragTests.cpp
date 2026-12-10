#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcUiLayoutDat.h"
#include "AcHudPanel.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryPackDragOperation.h"
#include "AcItemShortcutSlotWidget.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcTradeDomain.h"
#include "AcTradeWidget.h"
#include "Components/GridSlot.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"

#include "AcInventoryTestAccess.h"
#include "AcVendorWidgetTestFixture.h"

// #3484: a pack dragged from the Inventory's pack column works as retail's drag of it. A side pack is the owned
// item dragged: a release over the world drops it (or gives it to the creature under the pointer). The Vendor and
// trade windows take what it holds, each item on its own, or the pack itself when it holds nothing
// (gmVendorUI::AddItem, gmSecureTradeUI::AddItem). Among the items it is refused ("Cannot place container in item
// list"); in the pack column it moves to another slot (#3487). The main pack carries no item: the Vendor and trade
// take nothing from it, and nothing drops or moves it.

struct FAcTradeWidgetTestAccess
{
	static bool Drop(UAcTradeWidget& Trade, UDragDropOperation* Operation)
	{
		return Trade.NativeOnDrop(FGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(FVector2D::ZeroVector), Operation);
	}
	static EAcUiItemSlotDrop Verdict(const UAcTradeWidget& Trade, const UDragDropOperation* Operation)
	{
		return Trade.DropVerdict(Operation);
	}
};

namespace AcInventoryPackDragTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 GemIid = 0x80000401;
	constexpr int64 RingIid = 0x80000402;
	constexpr int64 AxeIid = 0x80000403;

	/** The Pack holding a gem and a ring, the Sack empty, an axe in the main pack. */
	TArray<FAcUiInventoryItem> Kit()
	{
		return {MakePack(PackIid, TEXT("Pack"), 0), MakePack(SackIid, TEXT("Sack"), 1), MakeItem(AxeIid, TEXT("Axe"), PlayerIid, 0),
			MakeItem(RingIid, TEXT("Ring"), PackIid, 1), MakeItem(GemIid, TEXT("Gem"), PackIid, 0)};
	}

	UAcUiItemSlot* PackSlot(const UAcInventoryWidget& Inventory, int64 ShownPackIid)
	{
		for (UAcUiItemSlot* Candidate : FAcInventoryWidgetTestAccess::PackSlots(Inventory))
		{
			if (Candidate != nullptr && Candidate->GetPayload().Id == ShownPackIid)
			{
				return Candidate;
			}
		}
		return nullptr;
	}

	class FTestAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem&, EAcOriginalViewItemArtUse) const override
		{
			FAcUiItemArt Art;
			Art.BackdropColor = FLinearColor::Green;
			return Art;
		}

		FSlateFontInfo ResolveFont(FName, const FSlateFontInfo& StockFont) const override
		{
			FSlateFontInfo Font = StockFont;
			Font.Size += 3.0f;
			return Font;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewInventoryLayoutTest,
	"Mattekar.UI.Inventory.OriginalView.LayoutKeepsNativeActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewInventoryLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryPackDragTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Publish(Window.Model(), Kit());
	UAcInventoryItemWidget* Axe = Window.Slot(AxeIid);
	UAcUiItemSlot* SidePack = PackSlot(Inventory, PackIid);
	UWidget* PackColumn = Find<UWidget>(Inventory, TEXT("InventoryPackColumn"));
	UGridSlot* PackColumnSlot = PackColumn ? Cast<UGridSlot>(PackColumn->Slot) : nullptr;
	UTextBlock* Caption = Find<UTextBlock>(Inventory, TEXT("InventoryPackCaption"));
	if (!TestTrue(TEXT("Normal inventory has placed items and packs"), Axe && Axe->GetTile() && SidePack && PackColumnSlot && Caption))
	{
		return false;
	}
	TestEqual(TEXT("Normal pack rail is on the right"), PackColumnSlot->GetColumn(), 1);
	const float NormalCaptionSize = Caption->GetFont().Size;

	const auto AddRegion = [](AcCore::FUiLayoutElement& Parent, uint32 Key, int32 X, int32 Y, int32 Width)
	{
		AcCore::FUiLayoutElement& Region = Parent.Children.emplace_back();
		Region.Key = Key;
		Region.X = X;
		Region.Y = Y;
		Region.Width = Width;
	};
	AcCore::FUiLayoutDat Layout;
	AcCore::FUiLayoutElement& Root = Layout.Elements.emplace_back();
	Root.Key = 0x100001CCu;
	AddRegion(Root, 0x100001CDu, 0, 24, 200);
	AddRegion(Root, 0x100001CEu, 222, 24, 35);
	AddRegion(Root, 0x100001CFu, 0, 200, 210);
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, IAcOriginalViewUiAppearance::GetDefault());
	TestEqual(TEXT("Preview places the descriptor's pack rail on the right"), PackColumnSlot->GetColumn(), 1);
	TestEqual(TEXT("The pack gap follows the descriptor"), PackColumnSlot->GetPadding().Left, 12.0f);
	TestTrue(TEXT("The preview keeps the existing item and pack controls"),
		Window.Slot(AxeIid) == Axe && PackSlot(Inventory, PackIid) == SidePack);
	const FAcUiItemArt PreviewArt = Axe->GetTile()->GetArt();
	TestTrue(TEXT("The occupied item shows a native color swatch"), !Axe->GetTile()->IsEmpty() &&
		!PreviewArt.Base && !PreviewArt.bMissingBase && PreviewArt.BackdropColor.A > 0.0f);
	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, &Layout, MakeShared<FTestAppearance>());
	TestTrue(TEXT("Another appearance supplies art to the same item slot"),
		Axe->GetTile()->GetArt().BackdropColor == FLinearColor::Green);
	TestEqual(TEXT("Another appearance supplies the caption font"), Caption->GetFont().Size, NormalCaptionSize + 3.0f);

	const uint32 RejectIcon = AcInventoryHelpers::DropVerdictArtDid(EAcUiItemSlotDrop::Reject);
	UTexture2D* Icon = UTexture2D::CreateTransient(4, 4);
	if (TestNotNull(TEXT("A verdict texture is available to the native resolver"), Icon))
	{
		FAcInventoryDomainTestAccess::IconAt(*Window.Domain, RejectIcon, FSoftObjectPath(Icon));
		Axe->SetDropPreview(EAcInventoryItemDrop::Reject);
		TestEqual(TEXT("The preview still shows the rejection"), Axe->GetTile()->GetDropFeedback(), EAcUiItemSlotDrop::Reject);
		TestFalse(TEXT("The preview uses the kit mark without resolving the verdict texture"),
			FAcInventoryDomainTestAccess::IsIconLoaded(*Window.Domain, RejectIcon));
		Axe->SetDropPreview(EAcInventoryItemDrop::None);
	}

	UDragDropOperation* Drag = Window.Drag(AxeIid);
	if (TestNotNull(TEXT("The original item still starts a drag"), Drag))
	{
		TestTrue(TEXT("The original pack slot accepts the item"),
			FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *SidePack, Drag));
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		TestTrue(TEXT("The domain submits the authoritative move"),
			Window.Sent.ContainsByPredicate([](const FAcInventoryOperationRequest& Request)
			{
				return Request.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Request.SourceIid == static_cast<uint32>(AxeIid) &&
					Request.DestinationIid == static_cast<uint32>(PackIid);
			}));
	}

	FAcInventoryWidgetTestAccess::SetOriginalViewLayout(Inventory, nullptr, nullptr);
	TestEqual(TEXT("The normal pack placement resumes"), PackColumnSlot->GetColumn(), 1);
	TestEqual(TEXT("The normal caption font resumes"), Caption->GetFont().Size, NormalCaptionSize);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackDragCarriesPackTest,
	"Mattekar.UI.Inventory.PackDrag.CarriesSidePack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackDragCarriesPackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryPackDragTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	UAcInventoryWidget& Inventory = *Window.Inventory;
	const UAcInventoryPackDragOperation* Pack = Cast<UAcInventoryPackDragOperation>(
		FAcInventoryWidgetTestAccess::PackDrag(Inventory, PackIid));
	const UAcInventoryPackDragOperation* Sack = Cast<UAcInventoryPackDragOperation>(
		FAcInventoryWidgetTestAccess::PackDrag(Inventory, SackIid));
	const UAcInventoryPackDragOperation* Main = Cast<UAcInventoryPackDragOperation>(
		FAcInventoryWidgetTestAccess::PackDrag(Inventory, PlayerIid));
	if (!TestTrue(TEXT("each pack in the column starts a pack drag"), Pack != nullptr && Sack != nullptr && Main != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("a side pack's drag carries the pack as its one item"), Pack->IsSidePack() && Pack->PrimaryIid == PackIid &&
		Pack->SourceIids == TArray<int64>({PackIid}));
	TestTrue(TEXT("the main pack's carries no item"), !Main->IsSidePack() && Main->PrimaryIid == 0 && Main->SourceIids.IsEmpty());
	TestTrue(TEXT("a pack sells or trades what it holds, in pack order"),
		Pack->ItemsForSaleOrTrade(Window.Model()) == TArray<int64>({GemIid, RingIid}));
	TestTrue(TEXT("an empty pack, itself"), Sack->ItemsForSaleOrTrade(Window.Model()) == TArray<int64>({SackIid}));
	TestTrue(TEXT("the main pack, nothing"), Main->ItemsForSaleOrTrade(Window.Model()).IsEmpty());

	// Released over the world: the pack itself is dropped.
	if (FApp::CanEverRender())
	{
		Window.Paint();
		const FAcHudPanelDiagnostics Frame = Inventory.GetHudPanelDiagnostics();
		const FVector2D World(Frame.FrameAbsolutePosition.X - 40.0, Frame.FrameAbsolutePosition.Y + 40.0);
		if (TestFalse(TEXT("left of the Inventory is the world"), UAcHudPanel::IsPointerOverHud(World)))
		{
			TestTrue(TEXT("a release there is taken"), Inventory.DropInventoryOperationToWorld(
				const_cast<UAcInventoryPackDragOperation*>(Pack), World));
			FAcInventoryDomainTestAccess::Tick(*Window.Domain);
			TestTrue(TEXT("and drops the pack"), Window.Sent.ContainsByPredicate([](const FAcInventoryOperationRequest& Request)
			{
				return Request.Action == AC_INVENTORY_ACTION_DROP && Request.SourceIid == static_cast<uint32>(PackIid);
			}));
		}
	}
	else
	{
		AddWarning(TEXT("No renderer: the world drop is skipped"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackDragRefusedAmongItemsTest,
	"Mattekar.UI.Inventory.PackDrag.RefusedAmongItems",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackDragRefusedAmongItemsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryPackDragTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	UAcInventoryWidget& Inventory = *Window.Inventory;
	UDragDropOperation* Pack = FAcInventoryWidgetTestAccess::PackDrag(Inventory, PackIid);
	const FString AmongItems = TEXT("A pack goes in the pack column, not among your items.");
	TestTrue(TEXT("a pack dropped on the window's ground is taken"), FAcInventoryWidgetTestAccess::DropAt(Inventory, Pack, FVector2D::ZeroVector));
	TestEqual(TEXT("and refused, in retail's sense"), Window.Footer(), AmongItems);
	Inventory.SetFooter(FText::GetEmpty(), EAcUiTone::Normal);
	TestTrue(TEXT("on an empty slot too"), Inventory.DropOnEmptyCell(Pack) && Window.Footer() == AmongItems);
	TestTrue(TEXT("and on an item"), Inventory.DropOntoItem(Pack, AxeIid, false) && Window.Footer() == AmongItems);
	if (FApp::CanEverRender())
	{
		Window.Paint();
		Window.Over(Pack, Window.At(AxeIid, 0.5, 0.5));
		const UAcInventoryItemWidget* Axe = Window.Slot(AxeIid);
		TestTrue(TEXT("over an item, that item shows the refusal"), Window.Marked() == AxeIid && Axe != nullptr &&
			FSinkWindow::Shows(*Axe, TEXT("Reject")));
		Window.Over(FAcInventoryWidgetTestAccess::PackDrag(Inventory, PlayerIid), Window.At(AxeIid, 0.5, 0.5));
		TestTrue(TEXT("the main pack's too"), Window.Marked() == AxeIid && Axe != nullptr && FSinkWindow::Shows(*Axe, TEXT("Reject")));
		// The slots abut: just past the axe is the empty slot after it.
		Window.Over(Pack, Window.At(AxeIid, 1.0, 0.5) + FVector2D(2.0, 0.0));
		const TArray<UAcUiItemSlot*> Cells = FAcInventoryWidgetTestAccess::EmptyCells(Inventory);
		TestTrue(TEXT("and an empty slot shows it too"), !Cells.IsEmpty() && Cells[0]->GetDropFeedback() == EAcUiItemSlotDrop::Reject);
	}
	else
	{
		AddWarning(TEXT("No renderer: the grid's hover verdicts are skipped"));
	}

	TestEqual(TEXT("none of it sends anything"), Window.Sent.Num(), 0);
	return true;
}

// #3487: a side pack dropped on another pack's slot in the column takes that pack's place (it and those after it
// move down one, as ACE inserts), and one dropped on an empty pack slot goes after the last; each by an exact move
// into the player at that place. Its own slot, or the end when it is last already, leaves it where it is. The main
// pack never moves, and nothing takes its place.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackDragRearrangesTest,
	"Mattekar.UI.Inventory.PackDrag.RearrangesInColumn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackDragRearrangesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryPackDragTests;
	constexpr int64 BagIid = 0x80000412;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Items = Kit();
	Items.Add(MakePack(BagIid, TEXT("Bag"), 2));
	Publish(Window.Model(), Items);
	UAcInventoryWidget& Inventory = *Window.Inventory;
	UAcUiItemSlot* OwnSlot = PackSlot(Inventory, PackIid);
	UAcUiItemSlot* BagSlot = PackSlot(Inventory, BagIid);
	UAcUiItemSlot* MainSlot = PackSlot(Inventory, PlayerIid);
	const TArray<UAcUiItemSlot*> Empty = FAcInventoryWidgetTestAccess::EmptyPackSlots(Inventory);
	if (!TestTrue(TEXT("the column shows the packs and an empty slot"), OwnSlot && BagSlot && MainSlot && !Empty.IsEmpty()))
	{
		return false;
	}
	const auto Moved = [&Window](int64 Iid, uint32 Place)
	{
		const FAcInventoryOperationRequest& Request = Window.Sent.Last();
		return Request.Action == AC_INVENTORY_ACTION_MOVE_EXACT && Request.SourceIid == static_cast<uint32>(Iid) &&
			Request.DestinationIid == PlayerIid && Request.OrdinalOrWieldLocation == Place;
	};
	UDragDropOperation* Pack = FAcInventoryWidgetTestAccess::PackDrag(Inventory, PackIid);
	UDragDropOperation* Bag = FAcInventoryWidgetTestAccess::PackDrag(Inventory, BagIid);
	UDragDropOperation* Main = FAcInventoryWidgetTestAccess::PackDrag(Inventory, PlayerIid);

	TestEqual(TEXT("over its own slot a pack shows nothing"),
		FAcInventoryWidgetTestAccess::PackSlotVerdict(Inventory, Pack, PackIid), EAcUiItemSlotDrop::None);
	TestTrue(TEXT("and dropped there it stays"), FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *OwnSlot, Pack) &&
		Window.Sent.IsEmpty());
	TestEqual(TEXT("over another pack's slot it shows Accept"),
		FAcInventoryWidgetTestAccess::PackSlotVerdict(Inventory, Pack, BagIid), EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("and dropped there it takes that pack's place"),
		FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *BagSlot, Pack) && Window.Sent.Num() == 1 && Moved(PackIid, 2u));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));

	TestEqual(TEXT("the last pack over an empty pack slot shows nothing"),
		FAcInventoryWidgetTestAccess::EmptyPackSlotVerdict(Inventory, Bag), EAcUiItemSlotDrop::None);
	TestTrue(TEXT("and dropped there it stays"), FAcInventoryWidgetTestAccess::DropOnEmptyPackSlot(Inventory, *Empty[0], Bag) &&
		Window.Sent.Num() == 1);
	TestEqual(TEXT("another pack over an empty pack slot shows Accept"),
		FAcInventoryWidgetTestAccess::EmptyPackSlotVerdict(Inventory, Pack), EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("and dropped there it goes after the last"),
		FAcInventoryWidgetTestAccess::DropOnEmptyPackSlot(Inventory, *Empty[0], Pack) && Window.Sent.Num() == 2 && Moved(PackIid, 2u));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));

	TestEqual(TEXT("the main pack is refused in the column"),
		FAcInventoryWidgetTestAccess::PackSlotVerdict(Inventory, Main, BagIid), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("and nothing takes the main pack's place"),
		FAcInventoryWidgetTestAccess::PackSlotVerdict(Inventory, Bag, PlayerIid), EAcUiItemSlotDrop::Reject);
	FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *BagSlot, Main);
	FAcInventoryWidgetTestAccess::DropOnPackSlot(Inventory, *MainSlot, Bag);
	TestEqual(TEXT("neither sends anything"), Window.Sent.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackDragSellsContentsTest,
	"Mattekar.UI.Inventory.PackDrag.VendorSellsContents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackDragSellsContentsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	using namespace AcInventoryPackDragTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	// The vendor buys the gem and the empty sack, not the ring.
	FAcUiVendorItem Ring = MakeSellCandidate(RingIid, 297, TEXT("Ring"), 30, 1, 30);
	Ring.Flags &= ~static_cast<int64>(AC_VENDOR_ITEM_ACCEPTED);
	PublishVendorSelling(*Window.Domain, 14, {MakeSellCandidate(GemIid, 2413, TEXT("Gem"), 40, 1, 40), Ring,
		MakeSellCandidate(SackIid, 166, TEXT("Sack"), 10, 1, 10)}, 1000);
	UAcVendorWidget& Vendor = *Window.Vendor;
	if (!TestTrue(TEXT("the Vendor is open"), Vendor.IsEffectivelyShown()))
	{
		return false;
	}
	UDragDropOperation* Pack = FAcInventoryWidgetTestAccess::PackDrag(*Window.Inventory, PackIid);
	FAcVendorWidgetTestAccess::DragOver(Vendor, Pack);
	TestEqual(TEXT("a pack holding something the vendor buys shows Accept"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor),
		EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("its drop is the window's"), FAcVendorWidgetTestAccess::Drop(Vendor, Pack));
	const auto Staged = [&Window]()
	{
		TArray<int64> Iids;
		for (const FAcUiVendorStageEntry& Entry : Window.Model().GetVendorStage())
		{
			Iids.Add(Entry.Iid);
		}
		return Iids;
	};
	TestTrue(TEXT("what it holds goes on the sell list, not the pack"), Staged() == TArray<int64>({GemIid}));
	TestEqual(TEXT("and the footer says what the vendor refused"), Window.Footer(),
		FString(TEXT("Added 1 of 2 items to your sell list. The vendor won't buy the rest.")));

	FAcVendorWidgetTestAccess::Drop(Vendor, FAcInventoryWidgetTestAccess::PackDrag(*Window.Inventory, SackIid));
	TestTrue(TEXT("an empty pack goes itself"), Staged() == TArray<int64>({GemIid, SackIid}));

	UDragDropOperation* Main = FAcInventoryWidgetTestAccess::PackDrag(*Window.Inventory, PlayerIid);
	FAcVendorWidgetTestAccess::DragOver(Vendor, Main);
	TestEqual(TEXT("the main pack shows Reject"), FAcVendorWidgetTestAccess::ShownVerdict(Vendor), EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("its drop ends on the window"), FAcVendorWidgetTestAccess::Drop(Vendor, Main));
	TestTrue(TEXT("and stages nothing"), Staged() == TArray<int64>({GemIid, SackIid}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackDragTradesContentsTest,
	"Mattekar.UI.Inventory.PackDrag.TradeAddsContents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackDragTradesContentsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryPackDragTests;
	FSinkWindow Inventory;
	if (!Inventory.Open(*this))
	{
		return false;
	}
	Publish(Inventory.Model(), Kit());
	UAcTradeDomain* Domain = NewObject<UAcTradeDomain>();
	UAcTradeWidget* Trade = CreateWidget<UAcTradeWidget>(Inventory.Viewport.World, UAcTradeWidget::StaticClass());
	if (!TestNotNull(TEXT("the trade window is created"), Trade))
	{
		return false;
	}
	ON_SCOPE_EXIT { Trade->RemoveFromParent(); };
	TArray<uint32> Added;
	uint32 NextSeq = 10u;
	FAcTradeSessionState Session;
	Domain->RegisterWindowHooks(*Inventory.WindowManager);
	Domain->ConnectForTesting(Trade, Inventory.Domain, Inventory.Notifications,
		[&Added, &NextSeq](uint32 BridgeEpoch, uint32 Generation, uint32 Operation, uint32 TargetIid, uint32& OutSeq)
		{
			(void)BridgeEpoch;
			(void)Generation;
			OutSeq = ++NextSeq;
			if (Operation == AC_TRADE_OP_ADD)
			{
				Added.Add(TargetIid);
			}
			return true;
		});
	Inventory.WindowManager->Present(Trade);
	Session.bValid = true;
	Session.BridgeEpoch = 5u;
	Session.bOpen = true;
	Session.PartnerIid = 0x50000016u;
	Session.PartnerName = TEXT("Ander");
	Session.SessionGeneration = 1u;
	Domain->ApplyForTesting(&Session, true);
	// The bridge takes each request as it comes, so the next one goes.
	const auto Answer = [&]()
	{
		Session.LastRequestSeq = NextSeq;
		Session.LastResult = AC_TRADE_RESULT_SENT;
		Domain->ApplyForTesting(&Session, true);
	};

	TestTrue(TEXT("a pack dropped on the trade is the trade's"),
		FAcTradeWidgetTestAccess::Drop(*Trade, FAcInventoryWidgetTestAccess::PackDrag(*Inventory.Inventory, PackIid)));
	for (int32 Step = 0; Step < 4; ++Step)
	{
		Answer();
		Domain->ApplyForTesting(nullptr, true, 0.0f);
	}
	TestTrue(TEXT("what it holds goes on, one item at a time, not the pack"), Added == TArray<uint32>({
		static_cast<uint32>(GemIid), static_cast<uint32>(RingIid)}));

	Added.Reset();
	FAcTradeWidgetTestAccess::Drop(*Trade, FAcInventoryWidgetTestAccess::PackDrag(*Inventory.Inventory, SackIid));
	Answer();
	TestTrue(TEXT("an empty pack goes itself"), Added == TArray<uint32>({static_cast<uint32>(SackIid)}));

	Added.Reset();
	UDragDropOperation* Main = FAcInventoryWidgetTestAccess::PackDrag(*Inventory.Inventory, PlayerIid);
	TestEqual(TEXT("the main pack shows Reject"), FAcTradeWidgetTestAccess::Verdict(*Trade, Main), EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("its drop ends on the window"), FAcTradeWidgetTestAccess::Drop(*Trade, Main));
	Answer();
	TestTrue(TEXT("and adds nothing"), Added.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPackDragShortcutTest,
	"Mattekar.UI.Inventory.PackDrag.ItemShortcut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPackDragShortcutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryPackDragTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Kit());
	FAcItemShortcutSlotState Empty;
	Empty.Index = 2;
	const auto Carried = [&Window](uint32 Iid)
	{
		FAcUiInventoryItem Item;
		return Iid == PlayerIid || Window.Model().FindItem(Iid, Item);
	};
	TestEqual(TEXT("a side pack goes on an item shortcut, as any item"), AcItemShortcutDropVerdict(Empty, 2,
		FAcInventoryWidgetTestAccess::PackDrag(*Window.Inventory, PackIid), false, Carried), EAcUiItemSlotDrop::Accept);
	UDragDropOperation* MainPack = FAcInventoryWidgetTestAccess::PackDrag(*Window.Inventory, PlayerIid);
	TestEqual(TEXT("a main pack goes on an item shortcut as self"), AcItemShortcutDropVerdict(Empty, 2,
		MainPack, false, Carried), EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("the shared shortcut drop uses the player ID"),
		AcInventoryHelpers::ShortcutDropObject(MainPack), PlayerIid);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
