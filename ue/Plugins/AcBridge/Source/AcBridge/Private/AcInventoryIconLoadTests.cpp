#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryItemWidget.h"
#include "AcInventoryTestAccess.h"
#include "Curves/CurveFloat.h"
#include "Engine/Texture2D.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiItemSlot.h"
#include "UObject/Package.h"

namespace
{
	/** Streamable delegates run inside their request, not the frame after, for the guard's lifetime. */
	struct FNoStreamableDelegateDelay
	{
		IConsoleVariable* Delay = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
		int32 Previous = Delay ? Delay->GetInt() : 0;

		FNoStreamableDelegateDelay()
		{
			if (Delay)
			{
				Delay->Set(0, ECVF_SetByCode);
			}
		}
		~FNoStreamableDelegateDelay()
		{
			if (Delay)
			{
				Delay->Set(Previous, ECVF_SetByCode);
			}
		}
	};
}

// #3031: with the Remastered item-icon textures not fetched, every failed load refreshed the icon widgets, the
// refresh resolved the icon again, and that re-requested the same missing asset: a failure -> refresh -> request
// cycle every frame for every missing icon (a 52 FPS session fell to 8). A failed load now leaves the fallback on
// screen and refreshes nothing, and the same path is not requested again until its retry time.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryFailedIconLoadTest,
	"Mattekar.UI.Inventory.FailedIconLoadDoesNotRequeue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryFailedIconLoadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr int64 SwordIid = 0x80003110;
	constexpr uint32 SwordIconDid = 0x06003110u;

	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryDomain& Domain = *Window.Domain;
	FAcInventoryDomainTestAccess::UseIconLoader(Domain);
	// The authored provider's asset is no usable texture, so its load ends with nothing, as a missing one does
	// (an object in memory: the request completes without touching the disk).
	UCurveFloat* NotAnIcon = NewObject<UCurveFloat>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UCurveFloat::StaticClass(), TEXT("AcNotAnIcon")));
	FAcInventoryDomainTestAccess::IconAt(Domain, SwordIconDid, FSoftObjectPath(NotAnIcon));
	FAcUiInventoryItem Sword = MakeItem(SwordIid, TEXT("Long Sword"), PlayerIid, 0);
	Sword.BaseIconDid = SwordIconDid;
	Publish(Window.Model(), {Sword});

	const UAcInventoryItemWidget* SwordSlot = Window.Slot(SwordIid);
	const UAcUiItemSlot* Tile = SwordSlot ? SwordSlot->GetTile() : nullptr;
	if (!TestNotNull(TEXT("the sword shows on the grid"), Tile))
	{
		return false;
	}
	TestTrue(TEXT("showing the sword asks for its icon"), FAcInventoryDomainTestAccess::IsIconLoading(Domain, SwordIconDid));
	TestTrue(TEXT("while it loads the slot shows a throbber, not the missing-art mark"),
		Tile->GetArt().Base == nullptr && Tile->GetArt().bMissingBase && Tile->GetArt().bLoadingBase);

	FAcInventoryDomainTestAccess::IconLoadEnded(Domain, SwordIconDid);
	TestFalse(TEXT("the failed load does not ask for the same icon again"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, SwordIconDid));
	TestTrue(TEXT("the slot shows the missing-art mark once the load fails"),
		Tile->GetArt().Base == nullptr && Tile->GetArt().bMissingBase && !Tile->GetArt().bLoadingBase);

	Window.Inventory->RefreshItemIcons();
	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestFalse(TEXT("a later refresh or frame before the retry time asks for nothing"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, SwordIconDid));

	FAcInventoryDomainTestAccess::ExpireIconRetries(Domain);
	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestTrue(TEXT("once the retry time is up the next frame asks once more, the inventory idle (fetched art can arrive)"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, SwordIconDid));
	FAcInventoryDomainTestAccess::IconLoadEnded(Domain, SwordIconDid);
	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestFalse(TEXT("failing again, it waits out a new retry time"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, SwordIconDid));
	FAcInventoryDomainTestAccess::ExpireIconRetries(Domain);
	Window.Inventory->RefreshItemIcons();
	TestTrue(TEXT("an ordinary refresh after the retry time asks too"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, SwordIconDid));

	UTexture2D* SwordArt = UTexture2D::CreateTransient(4, 4);
	if (!TestNotNull(TEXT("the sword's art is made"), SwordArt))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::IconLoadEnded(Domain, SwordIconDid);
	FAcInventoryDomainTestAccess::IconAt(Domain, SwordIconDid, FSoftObjectPath(SwordArt));
	Window.Inventory->RefreshItemIcons();
	TestTrue(TEXT("a provider whose art is there shows at once, the earlier failure notwithstanding"),
		Tile->GetArt().Base == SwordArt && !Tile->GetArt().bMissingBase);
	return true;
}

// #3036 review: with no streamable delegate delay, a load of an asset already in memory calls back inside its request,
// before the request returns its handle. Recording that handle afterwards would leave the icon pending with no
// callback left to clear it, so the inventory reports its art loading for good (and the UI gallery waits on it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryInlineLoadCallbackTest,
	"Mattekar.UI.Inventory.InlineLoadCallbackLeavesNothingPending",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryInlineLoadCallbackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr int64 SwordIid = 0x80003110;
	constexpr uint32 SwordIconDid = 0x06003110u;

	const FNoStreamableDelegateDelay NoDelay;
	if (!TestNotNull(TEXT("the streamable delegate delay is a console variable"), NoDelay.Delay))
	{
		return false;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryDomain& Domain = *Window.Domain;
	FAcInventoryDomainTestAccess::UseIconLoader(Domain);
	UCurveFloat* NotArt = NewObject<UCurveFloat>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UCurveFloat::StaticClass(), TEXT("AcNotArt")));
	const FSoftObjectPath NotArtPath(NotArt);

	FAcInventoryDomainTestAccess::IconAt(Domain, SwordIconDid, NotArtPath);
	FAcUiInventoryItem Sword = MakeItem(SwordIid, TEXT("Long Sword"), PlayerIid, 0);
	Sword.BaseIconDid = SwordIconDid;
	Publish(Window.Model(), {Sword});
	TestFalse(TEXT("an icon load that called back inside its request is not left pending"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, SwordIconDid));
	Window.Inventory->RefreshItemIcons();
	TestFalse(TEXT("its failure waits out the retry time"), FAcInventoryDomainTestAccess::IsIconLoading(Domain, SwordIconDid));
	TestFalse(TEXT("the inventory's art is not left loading"), Domain.IsItemArtLoading());
	return true;
}

// #3560: every icon that landed re-applied every slot (its art, payload, drag and tooltip), so a full pack's frames,
// and with them the runtime builds committed two a frame, crawled until the icons took minutes. An icon that lands now
// re-applies only the slots that draw it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryLandedIconRefreshesItsSlotsTest,
	"Mattekar.UI.Inventory.LandedIconRefreshesOnlyItsSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryLandedIconRefreshesItsSlotsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr int64 RingIid = 0x80003140;
	constexpr int64 GemIid = 0x80003141;
	constexpr uint32 RingIconDid = 0x06003140u;
	constexpr uint32 GemIconDid = 0x06003141u;

	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryDomain& Domain = *Window.Domain;
	UTexture2D* RingArt = UTexture2D::CreateTransient(4, 4);
	UTexture2D* GemArt = UTexture2D::CreateTransient(4, 4);
	UTexture2D* NewGemArt = UTexture2D::CreateTransient(4, 4);
	if (!TestTrue(TEXT("the art is made"), RingArt && GemArt && NewGemArt))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::IconAt(Domain, RingIconDid, FSoftObjectPath(RingArt));
	FAcInventoryDomainTestAccess::IconAt(Domain, GemIconDid, FSoftObjectPath(GemArt));
	FAcUiInventoryItem Ring = MakeItem(RingIid, TEXT("Ring"), PlayerIid, 0);
	Ring.BaseIconDid = RingIconDid;
	FAcUiInventoryItem Gem = MakeItem(GemIid, TEXT("Gem"), PlayerIid, 1);
	Gem.BaseIconDid = GemIconDid;
	Publish(Window.Model(), {Ring, Gem});
	const UAcInventoryItemWidget* RingSlot = Window.Slot(RingIid);
	const UAcInventoryItemWidget* GemSlot = Window.Slot(GemIid);
	const UAcUiItemSlot* RingTile = RingSlot ? RingSlot->GetTile() : nullptr;
	const UAcUiItemSlot* GemTile = GemSlot ? GemSlot->GetTile() : nullptr;
	if (!TestTrue(TEXT("both show their art"), RingTile && GemTile &&
		RingTile->GetArt().Base == RingArt && GemTile->GetArt().Base == GemArt))
	{
		return false;
	}

	// The gem's art changes with nothing told, then the ring's load lands.
	FAcInventoryDomainTestAccess::IconSwapped(Domain, GemIconDid, *NewGemArt);
	FAcInventoryDomainTestAccess::IconLoadEnded(Domain, RingIconDid);
	TestTrue(TEXT("the ring's landing leaves the gem's slot as it was"), GemTile->GetArt().Base == GemArt);
	TestTrue(TEXT("and the ring's slot keeps its art"), RingTile->GetArt().Base == RingArt);

	FAcInventoryDomainTestAccess::IconAt(Domain, GemIconDid, FSoftObjectPath(NewGemArt));
	FAcInventoryDomainTestAccess::IconLoadEnded(Domain, GemIconDid);
	TestTrue(TEXT("the gem's own landing re-applies its slot"), GemTile->GetArt().Base == NewGemArt);
	return true;
}

// #3483: the icons of every carried item are asked for once the inventory is known, not only the open pack's, so a
// pack opened for the first time shows its art at once. An icon that fails waits out its retry time as a shown one
// does (#3031), and an item that arrives later is asked for with the snapshot that brings it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPrewarmCarriedIconsTest,
	"Mattekar.UI.Inventory.PrewarmsCarriedIcons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPrewarmCarriedIconsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr int64 RingIid = 0x80003120;
	constexpr int64 GemIid = 0x80003121;
	constexpr int64 CoinIid = 0x80003122;
	constexpr uint32 RingIconDid = 0x06003120u;
	constexpr uint32 GemIconDid = 0x06003121u;
	constexpr uint32 CoinIconDid = 0x06003122u;

	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryDomain& Domain = *Window.Domain;
	FAcInventoryDomainTestAccess::UseIconLoader(Domain);
	// The ring's art is in memory; the gem's provider is no usable texture, so its load ends with nothing.
	UTexture2D* RingArt = UTexture2D::CreateTransient(4, 4);
	UCurveFloat* NotAnIcon = NewObject<UCurveFloat>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UCurveFloat::StaticClass(), TEXT("AcNotAnIcon")));
	if (!TestNotNull(TEXT("the ring's art is made"), RingArt))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::IconAt(Domain, RingIconDid, FSoftObjectPath(RingArt));
	FAcInventoryDomainTestAccess::IconAt(Domain, GemIconDid, FSoftObjectPath(NotAnIcon));
	FAcInventoryDomainTestAccess::IconAt(Domain, CoinIconDid, FSoftObjectPath(NotAnIcon));
	FAcUiInventoryItem Ring = MakeItem(RingIid, TEXT("Ring"), PackIid, 0);
	Ring.BaseIconDid = RingIconDid;
	FAcUiInventoryItem Gem = MakeItem(GemIid, TEXT("Gem"), PackIid, 1);
	Gem.BaseIconDid = GemIconDid;
	// Both in the side pack: the main pack is open, so no slot shows them.
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), Ring, Gem});
	TestTrue(TEXT("a closed pack's items are not shown"), Window.Slot(GemIid) == nullptr);
	TestFalse(TEXT("so nothing has asked for their icons yet"), FAcInventoryDomainTestAccess::IsIconLoading(Domain, GemIconDid));

	TestFalse(TEXT("nor loaded them"), FAcInventoryDomainTestAccess::IsIconLoaded(Domain, RingIconDid));

	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestTrue(TEXT("the next frame asks for every carried item's icon"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, GemIconDid));
	TestTrue(TEXT("and keeps the art that is there, before the pack is opened"),
		FAcInventoryDomainTestAccess::IsIconLoaded(Domain, RingIconDid));
	Window.Inventory->SelectContainer(PackIid);
	const UAcInventoryItemWidget* RingSlot = Window.Slot(RingIid);
	const UAcUiItemSlot* RingTile = RingSlot ? RingSlot->GetTile() : nullptr;
	TestTrue(TEXT("opening the pack shows art already there, with no load of its own"), RingTile != nullptr &&
		RingTile->GetArt().Base == RingArt && !FAcInventoryDomainTestAccess::IsIconLoading(Domain, RingIconDid));

	FAcInventoryDomainTestAccess::IconLoadEnded(Domain, GemIconDid);
	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestFalse(TEXT("a failed icon waits out its retry time, prewarmed or not"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, GemIconDid));

	// The coin lands in the main pack while the side pack stays open, so no slot shows it.
	FAcUiInventoryItem Coin = MakeItem(CoinIid, TEXT("Coin"), PlayerIid, 0);
	Coin.BaseIconDid = CoinIconDid;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), Ring, Gem, Coin});
	TestTrue(TEXT("the coin is not shown"), Window.Slot(CoinIid) == nullptr);
	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestTrue(TEXT("an item that arrives later is asked for with its snapshot"),
		FAcInventoryDomainTestAccess::IsIconLoading(Domain, CoinIconDid));
	TestFalse(TEXT("and the failed one still waits"), FAcInventoryDomainTestAccess::IsIconLoading(Domain, GemIconDid));
	return true;
}

// #3483 review: a large inventory is asked for over a few frames, never all in one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryPrewarmSpreadsOverFramesTest,
	"Mattekar.UI.Inventory.PrewarmSpreadsOverFrames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryPrewarmSpreadsOverFramesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr int32 ItemCount = 100;
	constexpr uint32 FirstIconDid = 0x06004000u;

	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryDomain& Domain = *Window.Domain;
	FAcInventoryDomainTestAccess::UseIconLoader(Domain);
	UCurveFloat* NotAnIcon = NewObject<UCurveFloat>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UCurveFloat::StaticClass(), TEXT("AcNotAnIcon")));
	TArray<FAcUiInventoryItem> Items = {MakePack(PackIid, TEXT("Pack"), 0, ItemCount)};
	for (int32 Index = 0; Index < ItemCount; ++Index)
	{
		FAcUiInventoryItem Item = MakeItem(0x80004000 + Index, TEXT("Gem"), PackIid, Index);
		Item.BaseIconDid = FirstIconDid + Index;
		FAcInventoryDomainTestAccess::IconAt(Domain, FirstIconDid + Index, FSoftObjectPath(NotAnIcon));
		Items.Add(Item);
	}
	Publish(Window.Model(), MoveTemp(Items));
	const auto Loading = [&Domain]()
	{
		int32 Count = 0;
		for (int32 Index = 0; Index < ItemCount; ++Index)
		{
			Count += FAcInventoryDomainTestAccess::IsIconLoading(Domain, FirstIconDid + Index) ? 1 : 0;
		}
		return Count;
	};
	FAcInventoryDomainTestAccess::TickIcons(Domain);
	const int32 FirstFrame = Loading();
	TestTrue(FString::Printf(TEXT("one frame asks for some (%d), not all %d"), FirstFrame, ItemCount),
		FirstFrame > 0 && FirstFrame < ItemCount);
	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestEqual(TEXT("the next frame asks for the rest"), Loading(), ItemCount);
	return true;
}

// #3504: nothing asks for a ground object's icon before its drag (only carried items are prewarmed), so the first
// drag of one started with its icon not resident and kept the missing-art "!" for the whole drag. The picture now
// shows the icon once it lands, mid-drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryWorldDragPictureCatchesUpTest,
	"Mattekar.UI.Inventory.WorldDragPictureCatchesUp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryWorldDragPictureCatchesUpTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr int64 DaggerIid = 0x80003130;
	constexpr uint32 DaggerIconDid = 0x06003130u;

	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryDomain& Domain = *Window.Domain;
	FAcInventoryDomainTestAccess::IconPending(Domain, DaggerIconDid);
	Publish(Window.Model(), {MakeItem(0x80003131, TEXT("Axe"), PlayerIid, 0)});

	const UAcWorldObjectDragOperation* Drag = Cast<UAcWorldObjectDragOperation>(
		FAcInventoryWidgetTestAccess::WorldDrag(*Window.Inventory, DaggerIid, 0x1, DaggerIconDid));
	const UAcUiItemSlot* Picture = Drag ? FAcInventoryWidgetTestAccess::WorldDragPicture(*Drag) : nullptr;
	if (!TestTrue(TEXT("a drag that starts before the icon is there shows the missing art"),
			Picture != nullptr && Picture->GetArt().Base == nullptr && Picture->GetArt().bMissingBase))
	{
		return false;
	}
	UTexture2D* DaggerArt = UTexture2D::CreateTransient(4, 4);
	if (!TestNotNull(TEXT("the dagger's art is made"), DaggerArt))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::IconLanded(Domain, DaggerIconDid, *DaggerArt);
	TestTrue(TEXT("the icon landing mid-drag replaces it"),
		Picture->GetArt().Base == DaggerArt && !Picture->GetArt().bMissingBase);
	return true;
}

// #3504: once the world tooltip has named the ground object the pointer rests on, its icon is asked for, so it is
// there by the press and the first drag shows it at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryWarmsHoveredGroundObjectTest,
	"Mattekar.UI.Inventory.WarmsHoveredGroundObjectIcon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryWarmsHoveredGroundObjectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr int64 DaggerIid = 0x80003130;
	constexpr uint32 DaggerIconDid = 0x06003130u;

	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryDomain& Domain = *Window.Domain;
	FAcInventoryDomainTestAccess::UseIconLoader(Domain);
	UTexture2D* DaggerArt = UTexture2D::CreateTransient(4, 4);
	if (!TestNotNull(TEXT("the dagger's art is made"), DaggerArt))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::IconAt(Domain, DaggerIconDid, FSoftObjectPath(DaggerArt));
	Publish(Window.Model(), {MakeItem(0x80003131, TEXT("Axe"), PlayerIid, 0)});
	UAcWorldTooltipDomain* Tooltip = NewObject<UAcWorldTooltipDomain>();
	FAcInventoryDomainTestAccess::ConnectWorldTooltip(Domain, Tooltip);
	Tooltip->TickNameQuery(7u, 10u, nullptr, nullptr, 0u, 1.0);
	Tooltip->SetShownIidForTesting(static_cast<uint32>(DaggerIid));

	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestFalse(TEXT("until the tooltip has named it, nothing is asked for"),
		FAcInventoryDomainTestAccess::IsIconLoaded(Domain, DaggerIconDid));

	FAcWorldNameAckState Ack;
	Ack.BridgeEpoch = 7u;
	Ack.RequestSeq = 1u;
	Ack.Iid = static_cast<uint32>(DaggerIid);
	Ack.Result = AC_WORLD_NAME_NAMED;
	Ack.Name = TEXT("Dagger");
	Ack.ItemType = 0x1u;
	Ack.IconDid = DaggerIconDid;
	FAcWorldNameQuery& Query = Tooltip->GetNameQueryForTesting();
	Query.NoteRequested(static_cast<uint32>(DaggerIid), 1u, 1.0);
	if (!TestTrue(TEXT("the client names the dagger"), Query.ObserveAck(Ack, 1.1)))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::TickIcons(Domain);
	TestTrue(TEXT("named, the hovered dagger's icon is asked for before any press"),
		FAcInventoryDomainTestAccess::IsIconLoaded(Domain, DaggerIconDid));

	const UAcWorldObjectDragOperation* Drag = Cast<UAcWorldObjectDragOperation>(
		FAcInventoryWidgetTestAccess::WorldDrag(*Window.Inventory, DaggerIid, 0x1, DaggerIconDid));
	const UAcUiItemSlot* Picture = Drag ? FAcInventoryWidgetTestAccess::WorldDragPicture(*Drag) : nullptr;
	TestTrue(TEXT("so the first drag shows it at once"), Picture != nullptr && Picture->GetArt().Base == DaggerArt);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
