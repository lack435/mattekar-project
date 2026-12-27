#include "AcVendorWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiCommand.h"
#include "AcUiCommandPointer.h"
#include "AcVendorWidgetParts.h"
#include "Kit/AcUiDropdown.h"

#include "Dom/JsonObject.h"

#include "AcVendorWidgetTestFixture.h"

// #2403 slice C: the Vendor's goods filter by retail's categories (gmVendorUI's type menu, an ItemType mask
// each), "All" first and the default; only the categories the goods hold are offered. The chosen one is kept
// while it is offered, for the vendor's session only; the trade list is never filtered.

namespace AcVendorCategoryTests
{
	using namespace AcVendorWidgetTests;

	inline FAcUiVendorItem Typed(FAcUiVendorItem Item, int64 ItemType)
	{
		Item.ItemType = ItemType;
		return Item;
	}

	/** The options' keys, comma-separated. */
	inline FString Keys(const TArray<FAcUiDropdownOption>& Options)
	{
		TArray<FString> Result;
		for (const FAcUiDropdownOption& Option : Options)
		{
			Result.Add(Option.Key.ToString());
		}
		return FString::Join(Result, TEXT(","));
	}

	/** The names the goods list shows, sorted (the stock's own order is not under test), comma-separated. */
	inline FString ShownGoods(const FVendorWindow& Window)
	{
		TArray<FString> Names;
		for (int32 Index = 0;; ++Index)
		{
			const UAcUiListRow* Row = Window.Find<UAcUiListRow>(*FString::Printf(TEXT("VendorStockRow%d"), Index));
			if (!Row)
			{
				break;
			}
			if (Row->IsVisible())
			{
				FAcUiVendorItem Item;
				Names.Add(Window.Model().FindVendorGoods(Row->GetPayload().Id, Item) ? Item.Name : FString(TEXT("?")));
			}
		}
		Names.Sort();
		return FString::Join(Names, TEXT(","));
	}

	constexpr int64 SwordIid = 0x80002101;
	constexpr int64 BowIid = 0x80002102;
	constexpr int64 ArmorIid = 0x80002103;
	constexpr int64 SoldDaggerIid = 0x70002104;

	/** A weapon vendor's goods: a sword, a bow, a hauberk and a potion, then a dagger it bought back. */
	inline TArray<FAcUiVendorItem> MixedGoods(bool bWeapons)
	{
		TArray<FAcUiVendorItem> Items;
		if (bWeapons)
		{
			Items.Add(Typed(MakeStock(SwordIid, 301, TEXT("Long Sword"), 500, 1), 0x1));
			Items.Add(Typed(MakeStock(BowIid, 302, TEXT("Yumi"), 600, 1), 0x100));
		}
		Items.Add(Typed(MakeStock(ArmorIid, 303, TEXT("Chainmail Hauberk"), 900, 1), 0x2));
		Items.Add(Typed(MakeStock(PotionIid, 377, TEXT("Healing Potion"), 150, 20), 0x20));
		if (bWeapons)
		{
			FAcUiVendorItem Dagger = Typed(MakeStock(SoldDaggerIid, 304, TEXT("Dagger"), 40, 1), 0x1);
			Dagger.Flags = AC_VENDOR_ITEM_RECENTLY_SOLD;
			Items.Add(Dagger);
		}
		return Items;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorCategoriesTest,
	"Mattekar.UI.Vendor.Categories",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorCategoriesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorCategoryTests;
	using AcVendorWidgetParts::IsInCategory;
	using AcVendorWidgetParts::PresentCategories;
	const FAcUiVendorItem Bow = Typed(MakeStock(BowIid, 302, TEXT("Yumi"), 600, 1), 0x100);
	const FAcUiVendorItem Creature = Typed(MakeStock(0x80002201, 305, TEXT("Drudge Doll"), 10, 1), 0x10);
	const FAcUiVendorItem Money = Typed(MakeStock(0x80002202, 273, TEXT("Pyreal"), 1, 1), 0x40);
	const FAcUiVendorItem Untyped = Typed(MakeStock(0x80002203, 306, TEXT("Oddity"), 1, 1), 0);
	const FAcUiVendorItem Armor = Typed(MakeStock(ArmorIid, 303, TEXT("Chainmail Hauberk"), 900, 1), 0x2);
	const FAcUiVendorItem Tool = Typed(MakeStock(0x80002204, 307, TEXT("Lockpick"), 400, 1), 0x20000000);

	TestEqual(TEXT("nothing for sale: All alone"), Keys(PresentCategories({})), FString(TEXT("All")));
	// Given out of retail's order: the options come back in it, All first, absent categories left out.
	TestEqual(TEXT("only the present categories, in retail's order with All first"),
		Keys(PresentCategories({Bow, Tool, Creature, Armor})),
		FString(TEXT("All,Armor,KeysTools,Miscellaneous,Weapons")));
	TestTrue(TEXT("a missile weapon (0x100) is under Weapons"), IsInCategory(Bow, TEXT("Weapons")));
	TestFalse(TEXT("... and not under Armor"), IsInCategory(Bow, TEXT("Armor")));
	TestTrue(TEXT("a creature type (0x10) is under Miscellaneous"), IsInCategory(Creature, TEXT("Miscellaneous")));
	TestEqual(TEXT("money alone (0x40) offers only All"), Keys(PresentCategories({Money})), FString(TEXT("All")));
	TestTrue(TEXT("money shows under All"), IsInCategory(Money, AcVendorWidgetParts::AllCategoryKey));
	TestEqual(TEXT("an untyped item (0) offers only All"), Keys(PresentCategories({Untyped})), FString(TEXT("All")));
	TestFalse(TEXT("an unknown key holds nothing"), IsInCategory(Bow, TEXT("NoSuchCategory")));
	const TArray<FAcUiDropdownOption> Labels = PresentCategories({Tool});
	TestTrue(TEXT("retail's own label"), Labels.Num() == 2 && Labels[1].Label.ToString() == TEXT("Keys, Tools"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorCategoryFilterTest,
	"Mattekar.UI.Vendor.CategoryFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorCategoryFilterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorCategoryTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Model().ReplaceVendorSnapshot(MakeVendor(50, true, false, 100000), MixedGoods(true));
	UAcUiDropdown* Category = Window.Find<UAcUiDropdown>(TEXT("VendorCategory"));
	if (!TestNotNull(TEXT("the category dropdown is in the For sale heading row"), Category))
	{
		return false;
	}
	TestEqual(TEXT("it offers the goods' categories, All first"), Keys(Category->GetDropdownOptions()),
		FString(TEXT("All,Armor,Food,Weapons")));
	TestEqual(TEXT("All is the default"), Category->GetSelectedKey(), AcVendorWidgetParts::AllCategoryKey);
	TestEqual(TEXT("All shows the stock and what the vendor bought back"), ShownGoods(Window),
		FString(TEXT("Chainmail Hauberk,Dagger,Healing Potion,Long Sword,Yumi")));
	TestTrue(TEXT("a purchase is staged"), Window.Domain->StageVendorBuy(PotionIid, 2));

	TestTrue(TEXT("the player picks Weapons"), Category->SelectKey(TEXT("Weapons")));
	TestEqual(TEXT("Weapons shows only the weapons, the bought-back dagger too"), ShownGoods(Window),
		FString(TEXT("Dagger,Long Sword,Yumi")));
	TestEqual(TEXT("the trade list is not filtered: the potion stays staged"), Window.Model().GetVendorStage().Num(), 1);
	const UWidget* Line = Window.Find<UWidget>(TEXT("VendorStagedRow0"));
	TestTrue(TEXT("... and its line still shows"), Line && Line->GetParent() && Line->IsVisible());

	// The same vendor publishes again (a purchase changed its stock): the choice stays while it is offered.
	Window.Model().ReplaceVendorSnapshot(MakeVendor(50, true, false, 100000), MixedGoods(true));
	TestEqual(TEXT("a republish with weapons keeps Weapons"), Category->GetSelectedKey(), FName(TEXT("Weapons")));
	Window.Model().ReplaceVendorSnapshot(MakeVendor(50, true, false, 100000), MixedGoods(false));
	TestEqual(TEXT("a republish without weapons falls back to All"), Category->GetSelectedKey(),
		AcVendorWidgetParts::AllCategoryKey);
	TestEqual(TEXT("... showing everything"), ShownGoods(Window),
		FString(TEXT("Chainmail Hauberk,Healing Potion")));
	TestEqual(TEXT("... and offering only what is left"), Keys(Category->GetDropdownOptions()),
		FString(TEXT("All,Armor,Food")));
	Window.Model().ReplaceVendorSnapshot(MakeVendor(50, true, false, 100000), MixedGoods(true));
	TestEqual(TEXT("the fallback forgets the choice: weapons coming back stay under All"), Category->GetSelectedKey(),
		AcVendorWidgetParts::AllCategoryKey);
	TestEqual(TEXT("the staged purchase survived every republish"), Window.Model().GetVendorStage().Num(), 1);

	// A new vendor session starts at All.
	Category->SelectKey(TEXT("Armor"));
	Window.Model().ReplaceVendorSnapshot(MakeVendor(50, false, false, 100000), {});
	Window.Model().ReplaceVendorSnapshot(MakeVendor(51, true, false, 100000), MixedGoods(true));
	TestEqual(TEXT("the next vendor starts at All"), Category->GetSelectedKey(), AcVendorWidgetParts::AllCategoryKey);
	return true;
}

// ac_ui choose (#2403): a kit dropdown's option chosen as the player's pick does, with no pointer event; only a
// kit dropdown is chosen on, and each refusal changes nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerChooseDropdownTest,
	"Mattekar.UI.Pointer.ChooseDropdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerChooseDropdownTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorCategoryTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	bool bWarnedUnreadable = false;
	const auto Choose = [this, &Window, &bWarnedUnreadable](const TCHAR* Widget, const TCHAR* Key, FString& OutReason)
	{
		FJsonObject Params;
		Params.SetStringField(TEXT("action"), TEXT("choose"));
		Params.SetStringField(TEXT("id"), TEXT("Vendor"));
		Params.SetStringField(TEXT("widget"), Widget);
		Params.SetStringField(TEXT("key"), Key);
		AcUiCommand::FUiActionResult Result;
		FString Error;
		OutReason.Reset();
		if (!AcUiCommand::Execute(*Window.Viewport.World, Params, Result, Error) || !Result.Json.IsValid())
		{
			AddError(FString::Printf(TEXT("choose %s %s failed: %s"), Widget, Key, *Error));
			return FString();
		}
		Result.Json->TryGetStringField(TEXT("reason"), OutReason);
		if (Result.OnSettled)
		{
			Result.OnSettled(*Result.Json);
		}
		bool bOsUnchanged = false;
		if (!OutReason.IsEmpty())
		{
			TestFalse(TEXT("a refusal touches nothing, so it has no OS report"), Result.Json->HasField(TEXT("os_cursor_unchanged")));
		}
		else
		{
			const bool bHasOsUnchanged = Result.Json->TryGetBoolField(TEXT("os_cursor_unchanged"), bOsUnchanged);
			const TSharedPtr<FJsonObject>* Os = nullptr;
			bool bReadable = false;
			TestTrue(TEXT("a choice reports os_cursor_unchanged and os.readable"),
				bHasOsUnchanged && Result.Json->TryGetObjectField(TEXT("os"), Os) && Os && Os->IsValid() &&
				(*Os)->TryGetBoolField(TEXT("readable"), bReadable));
			if (bReadable)
			{
				TestTrue(TEXT("a choice reports the OS pointer unchanged"), bOsUnchanged);
			}
			else
			{
				// Locked/secure/disconnected Windows desktops make GetCursorPos/GetClipCursor fail
				// (bValid == false); choose sends no pointer events, and ReportOsPointerState fails closed (#9866).
				TestFalse(TEXT("an unreadable OS desktop fails closed on os_cursor_unchanged"), bOsUnchanged);
				bool bCaptureUnchanged = false;
				bool bClipUnchanged = false;
				TestTrue(TEXT("an unreadable OS desktop still reports unchanged capture and clip"),
					Os && Os->IsValid() &&
					(*Os)->TryGetBoolField(TEXT("capture_unchanged"), bCaptureUnchanged) && bCaptureUnchanged &&
					(*Os)->TryGetBoolField(TEXT("clip_unchanged"), bClipUnchanged) && bClipUnchanged);
				if (!bWarnedUnreadable)
				{
					bWarnedUnreadable = true;
					AddWarning(TEXT("OS pointer state unreadable (locked or secure desktop): skipped"));
				}
			}
		}
		return Result.Json->GetStringField(TEXT("result"));
	};
	FString Reason;
	TestEqual(TEXT("a closed window refuses"), Choose(TEXT("VendorCategory"), TEXT("Weapons"), Reason), FString(TEXT("refused")));
	TestEqual(TEXT("... as not visible"), Reason, FString(TEXT("panel_not_visible")));

	Window.Model().ReplaceVendorSnapshot(MakeVendor(60, true, false, 100000), MixedGoods(true));
	UAcUiDropdown* Category = Window.Find<UAcUiDropdown>(TEXT("VendorCategory"));
	if (!TestNotNull(TEXT("the category dropdown"), Category))
	{
		return false;
	}
	TestEqual(TEXT("choose picks the option"), Choose(TEXT("VendorCategory"), TEXT("Weapons"), Reason), FString(TEXT("chosen")));
	TestEqual(TEXT("... and the window heard it: only weapons show"), ShownGoods(Window),
		FString(TEXT("Dagger,Long Sword,Yumi")));
	TestEqual(TEXT("the same option again"), Choose(TEXT("VendorCategory"), TEXT("Weapons"), Reason), FString(TEXT("unchanged")));
	TestEqual(TEXT("an option it does not offer"), Choose(TEXT("VendorCategory"), TEXT("Gems"), Reason), FString(TEXT("refused")));
	TestEqual(TEXT("... is option_missing"), Reason, FString(TEXT("option_missing")));
	TestEqual(TEXT("a button is not a dropdown"), Choose(TEXT("VendorCommit"), TEXT("Weapons"), Reason), FString(TEXT("refused")));
	TestEqual(TEXT("... not_dropdown"), Reason, FString(TEXT("not_dropdown")));
	TestEqual(TEXT("a widget the window does not have"), Choose(TEXT("NoSuchWidget"), TEXT("All"), Reason), FString(TEXT("refused")));
	TestEqual(TEXT("... widget_missing"), Reason, FString(TEXT("widget_missing")));
	Category->SetIsEnabled(false);
	TestEqual(TEXT("a disabled dropdown"), Choose(TEXT("VendorCategory"), TEXT("All"), Reason), FString(TEXT("refused")));
	TestEqual(TEXT("... widget_disabled"), Reason, FString(TEXT("widget_disabled")));
	Category->SetIsEnabled(true);
	TestEqual(TEXT("no refusal changed the choice"), Category->GetSelectedKey(), FName(TEXT("Weapons")));

	// ReportOsPointerState must fail closed and mark os.readable=false when Before is unreadable (#9866).
	AcUiCommand::FUiActionResult UnreadableResult;
	UnreadableResult.Json = MakeShared<FJsonObject>();
	AcUiPointer::FOsPointerState UnreadableBefore;
	UnreadableBefore.bValid = false;
	AcUiPointer::ReportOsPointerState(UnreadableBefore, UnreadableResult);
	if (UnreadableResult.OnSettled)
	{
		UnreadableResult.OnSettled(*UnreadableResult.Json);
	}
	bool bUnreadableUnchanged = true;
	bool bUnreadableSettled = true;
	bool bUnreadableField = true;
	const TSharedPtr<FJsonObject>* UnreadableOs = nullptr;
	TestTrue(TEXT("unreadable Before fails closed on os_cursor_unchanged"),
		UnreadableResult.Json->TryGetBoolField(TEXT("os_cursor_unchanged"), bUnreadableUnchanged) &&
		!bUnreadableUnchanged);
	TestTrue(TEXT("unreadable Before fails closed on os_settled_unchanged"),
		UnreadableResult.Json->TryGetBoolField(TEXT("os_settled_unchanged"), bUnreadableSettled) &&
		!bUnreadableSettled);
	TestTrue(TEXT("unreadable Before reports os.readable false"),
		UnreadableResult.Json->TryGetObjectField(TEXT("os"), UnreadableOs) && UnreadableOs && UnreadableOs->IsValid() &&
		(*UnreadableOs)->TryGetBoolField(TEXT("readable"), bUnreadableField) && !bUnreadableField);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
