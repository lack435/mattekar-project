#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcAudioDomain.h"
#include "AcInventoryDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcUiKitConformance.h"
#include "Kit/AcUiCheckBox.h"
#include "AcSettingsModel.h"
#include "AcUiTextCheck.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiTabStrip.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// ADR 0046 P3-20d: the Inventory's menus on the kit. One item menu (InventoryItemMenu) for every grid and
// doll slot, in the order the user chose (use and wear, within the packs, out of them, the marks, Inspect
// last), with the equip-slot choice where there is one; and the settings menu, whose controls the walks
// and tooling now reach (#1813). The window is presented on a test-owned game viewport overlay.

namespace AcInventoryMenuTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 PyrealIid = 0x80000030;
	constexpr int64 KitIid = 0x80000031;
	constexpr int64 BraceletIid = 0x80000032;
	constexpr int64 MaceIid = 0x80000033;
	constexpr int64 ClubIid = 0x80000034;

	FAcUiInventoryItem Carried(int64 Iid, const TCHAR* Name, int32 Ordinal, int64 Valid, int32 Stack = 1)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, PlayerIid, Ordinal, Stack);
		Item.ValidWieldLocations = Valid;
		return Item;
	}

	/** Pyreals (a stack), a healing kit, a bracelet, a mace in the pack; a club worn. */
	TArray<FAcUiInventoryItem> Items()
	{
		FAcUiInventoryItem Club = Carried(ClubIid, TEXT("Club"), 0, 0x00100000);
		Club.bWielded = true;
		Club.CurrentWieldLocation = 0x00100000;
		return {Carried(PyrealIid, TEXT("Pyreal"), 0, 0, 40), Carried(KitIid, TEXT("Healing Kit"), 1, 0),
			Carried(BraceletIid, TEXT("Silver Bracelet"), 2, 0x00030000), Carried(MaceIid, TEXT("Mace"), 3, 0x00100000),
			Club};
	}

	TArray<FString> Labels(const TArray<FAcUiMenuItem>& Entries)
	{
		TArray<FString> Out;
		for (const FAcUiMenuItem& Entry : Entries)
		{
			Out.Add(Entry.Label.ToString());
		}
		return Out;
	}
}

// An item's menu reads in the user's order, sentence case: use and wear first, then moving within the
// packs, then giving or dropping, then the marks, and Inspect last; there is no manual-slot entry (dragging
// in My order does that). A stack offers dropping some; a worn item Stow; a bracelet its two wrists instead of
// plain Equip; a melee weapon the shield slot beside Equip. Choosing a wrist sends one EQUIP_SLOT there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryItemMenuEntriesTest,
	"Mattekar.UI.Inventory.ItemMenuEntries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryItemMenuEntriesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryMenuTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Items());
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(*Window.Inventory);
	if (!TestNotNull(TEXT("the window has its item menu"), Menu))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	const FString Kit = FString::Join(Labels(Window.Inventory->BuildItemMenuEntries(KitIid)), TEXT("|"));
	TestEqual(TEXT("a single item's entries, in order"), Kit, FString(TEXT(
		"Use|Equip|Split off half|Combine with a matching stack|Move to the open pack|"
		"Give to your target|Drop|Add to favorites|Protect|Inspect")));
	const TArray<FAcUiMenuItem> Stack = Window.Inventory->BuildItemMenuEntries(PyrealIid);
	TestTrue(TEXT("a stack drops whole or in part"), Labels(Stack).Contains(TEXT("Drop the stack")) &&
		Labels(Stack).Contains(TEXT("Drop some...")) && Labels(Stack).Contains(TEXT("Give some to your target...")));
	int32 Groups = 0;
	for (const FAcUiMenuItem& Entry : Stack)
	{
		Groups += Entry.bSeparatorBefore ? 1 : 0;
	}
	TestEqual(TEXT("in five groups (four rules)"), Groups, 4);
	TestTrue(TEXT("Drop is no destructive action (the item can be picked up again)"), !Stack.ContainsByPredicate(
		[](const FAcUiMenuItem& Entry) { return Entry.Role == EAcUiButtonRole::Destructive; }));
	const TArray<FAcUiMenuItem> Split = Stack.FilterByPredicate([](const FAcUiMenuItem& Entry)
	{
		return Entry.Label.ToString() == TEXT("Combine with a matching stack");
	});
	TestTrue(TEXT("an entry that can't act now says why"), Split.Num() == 1 && !Split[0].bEnabled && !Split[0].DisabledReason.IsEmpty());
	TestTrue(TEXT("a worn item is stowed"), Labels(Window.Inventory->BuildItemMenuEntries(ClubIid)).Contains(TEXT("Stow")));
	const TArray<FString> Bracelet = Labels(Window.Inventory->BuildItemMenuEntries(BraceletIid));
	TestTrue(TEXT("a bracelet offers each wrist instead of plain Equip"), Bracelet.Contains(TEXT("Equip on left wrist")) &&
		Bracelet.Contains(TEXT("Equip on right wrist")) && !Bracelet.Contains(TEXT("Equip")));
	const TArray<FString> Mace = Labels(Window.Inventory->BuildItemMenuEntries(MaceIid));
	TestTrue(TEXT("a melee weapon offers the shield slot beside Equip"), Mace.Contains(TEXT("Equip")) &&
		Mace.Contains(TEXT("Equip on the shield slot")));
	for (const TArray<FString>* Each : {&Bracelet, &Mace})
	{
		TestFalse(TEXT("no manual-slot entries"), Each->ContainsByPredicate([](const FString& Label)
		{
			return Label.Contains(TEXT("slot earlier")) || Label.Contains(TEXT("slot later"));
		}));
	}

	TestTrue(TEXT("a right-click opens the item's menu"), Window.Inventory->OpenItemMenu(BraceletIid, FVector2D(300.0, 300.0)));
	TestEqual(TEXT("and selects the item"), Window.Inventory->GetSelectedItemIid(), BraceletIid);
	const int32 Right = Labels(Window.Inventory->BuildItemMenuEntries(BraceletIid)).IndexOfByKey(TEXT("Equip on right wrist"));
	UAcUiButton* RightWrist = Menu->GetItemButton(Right);
	if (!TestNotNull(TEXT("the right-wrist entry"), RightWrist))
	{
		return false;
	}
	Window.Sent.Reset();
	RightWrist->OnClicked.Broadcast();
	TestFalse(TEXT("choosing closes the menu"), Menu->IsOpen());
	TestTrue(TEXT("and sends one EQUIP_SLOT for the right wrist"), Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == AC_INVENTORY_ACTION_EQUIP_SLOT && Window.Sent[0].SourceIid == static_cast<uint32>(BraceletIid) &&
		Window.Sent[0].OrdinalOrWieldLocation == 0x00020000u);
	return true;
}

// The item menu is the window's and keyed on its item: it stays open while a rebuild re-targets the slots,
// and closes when its item goes (dropped, given away), and when the window closes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryItemMenuLifecycleTest,
	"Mattekar.UI.Inventory.ItemMenuFollowsItsItem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryItemMenuLifecycleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryMenuTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Items());
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(*Window.Inventory);
	ON_SCOPE_EXIT { Menu->Close(); };
	Window.Inventory->OpenItemMenu(KitIid, FVector2D(300.0, 300.0));
	TArray<FAcUiInventoryItem> Reordered = Items();
	Reordered[0].Ordinal = 5;
	Publish(Window.Model(), Reordered);
	TestTrue(TEXT("a rebuild with its item still there leaves the menu open"), Menu->IsOpen());
	Publish(Window.Model(), Items().FilterByPredicate([](const FAcUiInventoryItem& Item) { return Item.Iid != KitIid; }));
	TestFalse(TEXT("its item gone, it closes"), Menu->IsOpen());
	Window.Inventory->OpenItemMenu(PyrealIid, FVector2D(300.0, 300.0));
	Window.Inventory->SetInventoryOpen(false);
	TestFalse(TEXT("closing the window closes it"), Menu->IsOpen());
	return true;
}

// #1813: the settings menu's controls are the window's: interface audio binds them, and tooling resolves
// them by the menu's name while it is open (InventorySettingsMenu/InventoryIconSize/Tab0 picks Small).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventorySettingsMenuReachTest,
	"Mattekar.UI.Inventory.SettingsMenuReach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventorySettingsMenuReachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryMenuTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), Items());
	UAcUiContextMenu* Settings = FAcInventoryWidgetTestAccess::SettingsMenu(*Window.Inventory);
	UAcUiTabStrip* Sizes = FAcInventoryWidgetTestAccess::IconSizeStrip(*Window.Inventory);
	if (!TestTrue(TEXT("the settings menu and its icon sizes"), Settings != nullptr && Sizes != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { Settings->Close(); };
	FAcInventoryWidgetTestAccess::ClickSettings(*Window.Inventory);
	TestTrue(TEXT("the settings button opens it"), Settings->IsOpen());
	const UWidgetTree& Tree = *Window.Inventory->WidgetTree;
	UWidget* Small = AcUiKitChrome::Resolve(Tree, Window.Inventory->GetWindowFrame(), TEXT("InventorySettingsMenu/InventoryIconSize/Tab0"));
	TestTrue(TEXT("tooling resolves an icon size by the menu's name"), Small != nullptr && Small == Sizes->GetTabButton(0));
	TestNotNull(TEXT("and the menu's other controls"), AcUiKitChrome::Resolve(Tree, Window.Inventory->GetWindowFrame(),
		TEXT("InventorySettingsMenu/InventoryOneBag")));
	UAcAudioDomain* Audio = NewObject<UAcAudioDomain>(GetTransientPackage());
	Audio->BindInterfaceControls(Window.Inventory);
	const FName PressHandler(TEXT("HandleInterfaceButtonPressed"));
	for (int32 Index = 0; Index < Sizes->GetTabCount(); ++Index)
	{
		TestTrue(FString::Printf(TEXT("interface audio binds icon size %d"), Index),
			Sizes->GetTabButton(Index)->OnPressed.Contains(Audio, PressHandler));
	}
	TestTrue(TEXT("and the menu's buttons"), AcInventoryWidgetTests::Find<UAcUiButton>(*Window.Inventory, TEXT("InventorySettings"))
		->OnPressed.Contains(Audio, PressHandler));
	FAcInventoryWidgetTestAccess::ClickSettings(*Window.Inventory);
	TestFalse(TEXT("a second click on the button closes it"), Settings->IsOpen());
	return true;
}

// F3b: the settings menu's crafting-chance check is a second view of client option 26 (retail's "Use
// Crafting Chance of Success Dialog"): it shows the committed value, asks the option's owner on a click,
// follows the owner's commit, shows the value as it is when the owner takes nothing (and says so), and is
// off and disabled while the character's options are not known.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryCraftChanceOptionTest,
	"Mattekar.UI.Inventory.CraftChanceOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryCraftChanceOptionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryMenuTests;
	static const FName OptionId(TEXT("gameplay.use_craft_success_dialog"));
	constexpr uint64 OptionBit = uint64{1} << AC_PLAYER_OPTION_USE_CRAFT_SUCCESS_DIALOG;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcSettingsModel* Settings = NewObject<UAcSettingsModel>(GetTransientPackage());
	TArray<TPair<FName, bool>> Requests;
	bool bOwnerTakes = true;
	FAcInventoryDomainTestAccess::ConnectSettings(*Window.Domain, Settings, [&Requests, &bOwnerTakes](FName Id, bool bValue)
	{
		Requests.Add(TPair<FName, bool>(Id, bValue));
		return bOwnerTakes;
	});
	ON_SCOPE_EXIT { FAcInventoryDomainTestAccess::ConnectSettings(*Window.Domain, nullptr, nullptr); };
	Publish(Window.Model(), Items());
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::SettingsMenu(*Window.Inventory);
	UAcUiCheckBox* Check = FAcInventoryWidgetTestAccess::CraftChanceCheck(*Window.Inventory);
	if (!TestTrue(TEXT("the settings menu and its crafting-chance check"), Menu != nullptr && Check != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->Close(); };
	TestEqual(TEXT("labelled as the Settings page labels option 26"), Check->GetLabel().ToString(),
		FString(TEXT("Show Crafting Chance Confirmation")));
	FAcInventoryWidgetTestAccess::ClickSettings(*Window.Inventory);
	TestTrue(TEXT("unknown options: off and disabled"), !Check->IsChecked() && !Check->GetIsEnabled());

	Settings->SetGameplaySnapshot(1u, 1u, PlayerIid, 1u, OptionBit, OptionBit, 0u);
	TestTrue(TEXT("the committed value shows, and it can be set"), Check->IsChecked() && Check->GetIsEnabled());
	auto Toggle = [Check](bool bChecked)
	{
		Check->SetIsChecked(bChecked);
		Check->OnPayloadCheckChanged().Broadcast(*Check, bChecked, Check->GetPayload());
	};
	Toggle(false);
	TestTrue(TEXT("a click asks the owner for the option off"), Requests.Num() == 1 && Requests[0].Key == OptionId &&
		!Requests[0].Value);
	// The owner applying it: the check shows the value on its way and takes no other click meanwhile.
	Settings->SetGameplayDraftValue(OptionId, false);
	Settings->SetGameplayApplyPending(true);
	TestTrue(TEXT("while it applies: the new value, disabled"), !Check->IsChecked() && !Check->GetIsEnabled());
	Settings->CommitGameplayOption(OptionId, false);
	Settings->SetGameplayApplyPending(false);
	TestTrue(TEXT("the owner's commit shows, settable again"), !Check->IsChecked() && Check->GetIsEnabled());

	bOwnerTakes = false;
	Toggle(true);
	TestEqual(TEXT("a refused click still asked once"), Requests.Num(), 2);
	TestFalse(TEXT("and the check shows the option as it is"), Check->IsChecked());
	TestEqual(TEXT("and the footer says so"), Window.Footer(), FString(TEXT("That option can't be changed right now.")));

	Settings->SetGameplaySnapshot(1u, 1u, PlayerIid, 2u, 0u, 0u, 0u);
	TestTrue(TEXT("a client without the option: off and disabled"), !Check->IsChecked() && !Check->GetIsEnabled());
	return true;
}

// Kit conformance over the whole window, the pack column, the doll's places and both menus' controls:
// every actionable control is a kit class with a name, and a glyph button says what it is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryConformanceTest,
	"Mattekar.UI.Kit.Conformance.Inventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryConformanceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryMenuTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Loaded = Items();
	Loaded.Add(MakePack(PackIid, TEXT("Sack"), 0));
	Publish(Window.Model(), Loaded);
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(*Window.Inventory);
	ON_SCOPE_EXIT { Menu->Close(); };
	Window.Inventory->OpenItemMenu(PyrealIid, FVector2D(300.0, 300.0));
	TArray<AcUiKitConformance::FFinding> Findings;
	AcUiKitConformance::Check(*Window.Inventory, Findings);
	for (const AcUiKitConformance::FFinding& Finding : Findings)
	{
		AddError(FString::Printf(TEXT("conformance: %s %s"), *Finding.Rule.ToString(), *Finding.Widget));
	}
	bool bSawMenuEntry = false;
	bool bSawSetting = false;
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Window.Inventory->WidgetTree, [&](UWidget& Widget, const FString& Name)
	{
		bSawMenuEntry |= Name == TEXT("InventoryItemMenu/Item0");
		bSawSetting |= Name == TEXT("InventorySettingsMenu/InventoryCompact");
	});
	TestTrue(TEXT("the check reaches the item menu's entries and the settings menu's controls"), bSawMenuEntry && bSawSetting);
	return true;
}

// The window's words and both menus' read clean: no developer text, jargon or shouted capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryTextCheckCleanTest,
	"Mattekar.UI.Inventory.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryMenuTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Loaded = Items();
	Loaded.Add(MakePack(PackIid, TEXT("Sack"), 0));
	Publish(Window.Model(), Loaded);
	UAcUiContextMenu* ItemMenu = FAcInventoryWidgetTestAccess::ItemMenu(*Window.Inventory);
	UAcUiContextMenu* Settings = FAcInventoryWidgetTestAccess::SettingsMenu(*Window.Inventory);
	ON_SCOPE_EXIT { ItemMenu->Close(); Settings->Close(); };
	const auto Check = [this, &Window](const TCHAR* When, const UWidget* Extra)
	{
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		}
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Window.Inventory->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		const int32 WindowRuns = Runs.Num();
		if (const TSharedPtr<SWidget> Slate = Extra != nullptr ? Extra->GetCachedWidget() : nullptr)
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, WindowRuns), WindowRuns > 5);
		TestTrue(FString::Printf(TEXT("%s: and the menu"), When), Extra == nullptr || Runs.Num() > WindowRuns);
	};
	Check(TEXT("populated"), nullptr);
	Window.Inventory->OpenItemMenu(PyrealIid, FVector2D(300.0, 300.0));
	Check(TEXT("item menu"), ItemMenu->GetPlate());
	ItemMenu->Close();
	FAcInventoryWidgetTestAccess::ClickSettings(*Window.Inventory);
	Check(TEXT("settings menu"), Settings->GetPlate());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
