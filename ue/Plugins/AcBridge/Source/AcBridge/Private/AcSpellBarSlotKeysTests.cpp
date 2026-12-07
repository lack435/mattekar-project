#include "AcSpellBarWindows.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeInputWriter.h"
#include "AcActionBarSlotWidget.h"
#include "AcBridgeInput.h"
#include "AcHudLayoutTestViewport.h"
#include "AcInputActionCatalog.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcNotificationsDomain.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2590 PR6: the spell bar's slot keys (`spell_bar.<tab>.<slot>`, unbound by default) and retail's spell-selection keys,
// through the domain the key presses reach: a slot key casts the spell in its tab's slot (its cell in Split mode, a gap
// casting nothing), opening the tab first when it is not open, in either mode; the slots show their keys' labels in
// every window, following a rebind; the spell-selection and cast-selected keys act on the window last used.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarSlotKeyCatalogTest,
	"Mattekar.UI.Input.SpellBarSlotKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarSlotKeyCatalogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FString Error;
	TestTrue(TEXT("the catalog is valid"), AcInputActionCatalog::ValidateCatalog(Error));
	FAcInputBindingSet Defaults;
	Defaults.ResetToDefaults();
	int32 Rows = 0;
	bool bAllUnbound = true;
	for (int32 Tab = 0; Tab < AcInputActionCatalog::SpellBarSlotKeyTabs; ++Tab)
	{
		for (int32 Slot = 0; Slot < AcInputActionCatalog::SpellBarSlotKeysPerTab; ++Slot)
		{
			const FName Id = AcInputActionCatalog::SpellBarSlotKeyId(Tab, Slot);
			const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Id);
			if (Definition == nullptr || !Definition->bRebindable)
			{
				continue;
			}
			++Rows;
			int32 ParsedTab = INDEX_NONE;
			int32 ParsedSlot = INDEX_NONE;
			bAllUnbound = bAllUnbound && Definition->Defaults.IsEmpty() &&
				AcInputActionCatalog::ParseSpellBarSlotKey(Id, ParsedTab, ParsedSlot) && ParsedTab == Tab &&
				ParsedSlot == Slot;
			for (EAcInputBindingDevice Device : {EAcInputBindingDevice::KeyboardMouse, EAcInputBindingDevice::Gamepad})
			{
				for (EAcInputBindingSlot BindingSlot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
				{
					const FAcInputChord* Chord = Defaults.Find(Id, Device, BindingSlot);
					bAllUnbound = bAllUnbound && Chord != nullptr && !Chord->IsValid();
				}
			}
		}
	}
	TestEqual(TEXT("96 rebindable slot keys, eight tabs of twelve"), Rows, 96);
	TestTrue(TEXT("every one unbound by default, and named back to its tab and slot"), bAllUnbound);
	TestEqual(TEXT("the first is spell_bar.1.1"), AcInputActionCatalog::SpellBarSlotKeyId(0, 0), FName(TEXT("spell_bar.1.1")));
	TestEqual(TEXT("the last is spell_bar.8.12"), AcInputActionCatalog::SpellBarSlotKeyId(7, 11), FName(TEXT("spell_bar.8.12")));
	TestEqual(TEXT("named for the player"),
		AcInputActionCatalog::Find(TEXT("spell_bar.3.12"))->DisplayName.ToString(), FString(TEXT("Spell Tab 3, Slot 12")));
	int32 Tab = 0;
	int32 Slot = 0;
	TestTrue(TEXT("no thirteenth slot or ninth tab, and no other action, reads as one"),
		AcInputActionCatalog::SpellBarSlotKeyId(0, 12).IsNone() && AcInputActionCatalog::SpellBarSlotKeyId(8, 0).IsNone() &&
		!AcInputActionCatalog::ParseSpellBarSlotKey(TEXT("spell_bar.1.13"), Tab, Slot) &&
		!AcInputActionCatalog::ParseSpellBarSlotKey(TEXT("spell_bar.01.1"), Tab, Slot) &&
		!AcInputActionCatalog::ParseSpellBarSlotKey(TEXT("action_bar.1"), Tab, Slot));
	// Retail's spell-selection keys, on retail's keys.
	const auto KeyOf = [&Defaults](const TCHAR* Id)
	{
		const FAcInputChord* Chord = Defaults.Find(Id, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
		return Chord != nullptr ? Chord->Key : FKey();
	};
	TestEqual(TEXT("Select Previous Spell is Delete"), KeyOf(TEXT("spell.select_previous")), EKeys::Delete);
	TestEqual(TEXT("Select Next Spell is Page Down"), KeyOf(TEXT("spell.select_next")), EKeys::PageDown);
	TestEqual(TEXT("Cast Selected Spell is End"), KeyOf(TEXT("spell.cast_selected")), EKeys::End);
	FAcInputBindingSet Repaired = Defaults;
	TestFalse(TEXT("the defaults need no repair (no key is bound twice)"), Repaired.ValidateAndRepair());
	return true;
}

namespace AcSpellBarSlotKeysTests
{
	constexpr uint32 Gid = 0x50000051u;

	void Fill(FAcUiActionBarState& State, int32 Tab, const TArray<int64>& Ids)
	{
		State.Tabs[Tab].Spells.Reset();
		for (const int64 Id : Ids)
		{
			FAcUiActionBarSpell& Spell = State.Tabs[Tab].Spells.AddDefaulted_GetRef();
			Spell.SpellId = Id;
			Spell.Name = FString::Printf(TEXT("Spell %lld"), Id);
		}
		State.Tabs[Tab].SourceCount = State.Tabs[Tab].Spells.Num();
	}

	/** The spell bar in magic stance, tab 1 open: tab 1 {10, 20}, tab 2 {30, 40}, tab 3 {50}. */
	FAcUiActionBarState Bar()
	{
		FAcUiActionBarState State;
		State.bValid = true;
		State.bSpellsValid = true;
		State.bCombatValid = true;
		State.Presentation = EAcUiActionBarPresentation::Spell;
		State.ActiveTab = 0;
		State.Tabs.SetNum(8);
		Fill(State, 0, {10, 20});
		Fill(State, 1, {30, 40});
		Fill(State, 2, {50});
		return State;
	}

	/** The spell bar on a painted test viewport, every request it sends logged in order. */
	struct FFixture
	{
		FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("SpellBarSlotKeys"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
		FAcUiActionBarState Snapshot = Bar();
		UAcActionBarWidget* SpellBar = nullptr;
		TArray<FString> Sent;
		uint32 NextSeq = 2u;

		explicit FFixture(const FString& ActionBarJson)
		{
			FAcLocalAccountScope Scope;
			Scope.Token = TEXT("v1-00000000000000cc");
			Scope.bWritable = true;
			FFileHelper::SaveStringToFile(FString::Printf(
				TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":true,\"panels\":{\"ActionBar\":%s}}"),
				*ActionBarJson),
				*FPaths::Combine(Root, TEXT("Accounts"), Scope.Token, TEXT("Layout"), FString::Printf(TEXT("%08X.json"), Gid)),
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			Manager->GetLayoutProfiles().SetRoot(Root);
			Manager->ActivateLayoutProfile(Scope, Gid);
			Domain->SetNotificationsForTesting(Notifications);
			Windows().BindForTesting(Viewport.World, Manager);
			SpellBar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
			SpellBar->SetActionBarDomain(Domain);
			Manager->Present(SpellBar);
			Domain->BindForTesting(SpellBar, &Snapshot);
			Tick();
		}

		~FFixture()
		{
			Windows().Teardown();
			SpellBar->RemoveFromParent();
			Domain->BindForTesting(nullptr, nullptr);
			Domain->SetInputForTesting(nullptr);
			Manager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		uint32 Next()
		{
			const uint32 Seq = NextSeq;
			NextSeq += 2u;
			return Seq;
		}

		UAcSpellBarWindows& Windows() const { return Domain->EnsureSpellBarWindows(); }

		/** The domain's tick (the windows follow the mode and the bar), then every window shows the snapshot and paints. */
		void Tick() const
		{
			Windows().TickWindows(true);
			Windows().TickDispatch(FPlatformTime::Seconds());
			SpellBar->RefreshSplitView();
			for (const FString& Key : Windows().GetWindowKeys())
			{
				if (UAcActionBarWidget* Window = Windows().FindWindow(Key))
				{
					Window->RefreshSplitView();
				}
			}
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}

		/** The key label slot Index of Window shows. */
		static FString Label(const UAcActionBarWidget* Window, int32 Index)
		{
			const UAcActionBarSlotWidget* SlotWidget = Window != nullptr ? Window->GetSpellSlot(Index) : nullptr;
			const UAcUiItemSlot* Tile = SlotWidget != nullptr ? SlotWidget->GetTile() : nullptr;
			return Tile != nullptr ? Tile->GetKeyLabel().ToString() : TEXT("<no slot>");
		}
	};

	void Bind(FAcInputBindingSet& Bindings, const TCHAR* ActionId, const FKey& Key)
	{
		if (FAcInputChord* Chord = Bindings.FindMutable(ActionId, EAcInputBindingDevice::KeyboardMouse,
			EAcInputBindingSlot::Primary))
		{
			*Chord = FAcInputChord();
			Chord->Key = Key;
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarSlotKeysTest,
	"Mattekar.UI.ActionBar.SlotKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarSlotKeysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarSlotKeysTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the spell bar slot key checks are skipped"));
		return true;
	}
	// Split, tab 1's cells 10 _ 20; tab 2 in a window of its own.
	FFixture Fixture(TEXT(R"({"spellBarMode":"split","spellTabs":[{"tab":1,"cells":[10,0,20]}]})"));
	UAcActionBarWidget* SpellBar = Fixture.SpellBar;
	UAcSpellBarWindows& Windows = Fixture.Windows();
	Fixture.Domain->TestSpellTabSender = [&Fixture](uint32 Tab)
	{
		Fixture.Sent.Add(FString::Printf(TEXT("tab %u"), Tab));
		return Fixture.Next();
	};
	Fixture.Domain->TestFavoriteSender = [&Fixture](uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
		uint32 SourceTabPlusOne)
	{
		(void)Count;
		(void)SourceTabPlusOne;
		Fixture.Sent.Add(FString::Printf(TEXT("op %u %u tab %u at %u"), Op, SpellId, Tab, Position));
		return Fixture.Next();
	};
	Fixture.Domain->TestSpellCastSender = [&Fixture](int64 SpellId)
	{
		Fixture.Sent.Add(FString::Printf(TEXT("cast %lld"), SpellId));
		return true;
	};
	Fixture.Domain->TestSpellSelectionSender = [&Fixture](int64 SpellId)
	{
		Fixture.Sent.Add(FString::Printf(TEXT("select %lld"), SpellId));
		return true;
	};
	const auto Answer = [&Fixture](uint32 Result)
	{
		FAcSpellFavoriteAckState Ack;
		Ack.RequestSeq = Fixture.Domain->FavoriteEdit.GetPendingSeq();
		Ack.Result = Result;
		Fixture.Domain->SettleFavoriteEdit(true, Ack, FPlatformTime::Seconds());
		Fixture.Windows().TickDispatch(FPlatformTime::Seconds());
	};
	TestTrue(TEXT("tab 2 goes into a window of its own"), Windows.DetachTab(1, nullptr));
	Fixture.Tick();
	UAcActionBarWidget* Window = Windows.FindWindow(TEXT("2"));
	if (!TestNotNull(TEXT("the window ActionBar.2"), Window))
	{
		return false;
	}

	// Labels: none while every slot key is unbound (action_bar.1-9 keep theirs on the spell bar).
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	Input->ApplyCommittedBindings(Bindings);
	Fixture.Domain->SetInputForTesting(Input);
	Fixture.Domain->RefreshHotkeyLabels();
	TestEqual(TEXT("the window's slots show no key"), FFixture::Label(Window, 1), FString());
	TestEqual(TEXT("the spell bar's first cell shows action_bar.1's"), FFixture::Label(SpellBar, 0), FString(TEXT("1")));
	// Bound: the window shows its tab's slot keys; the spell bar a slot key where no action bar key is bound.
	Bind(Bindings, TEXT("spell_bar.2.2"), EKeys::F6);
	Bind(Bindings, TEXT("spell_bar.1.3"), EKeys::F7);
	if (FAcInputChord* Third = Bindings.FindMutable(TEXT("action_bar.3"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary))
	{
		*Third = FAcInputChord();
	}
	Input->ApplyCommittedBindings(Bindings);
	Fixture.Domain->RefreshHotkeyLabels();
	TestEqual(TEXT("the window's slot 2 shows spell_bar.2.2"), FFixture::Label(Window, 1),
		EKeys::F6.GetDisplayName().ToString());
	TestEqual(TEXT("its slot 1 none"), FFixture::Label(Window, 0), FString());
	TestEqual(TEXT("the spell bar's 20, in cell 3, shows spell_bar.1.3 once action_bar.3 is unbound"),
		FFixture::Label(SpellBar, 1), EKeys::F7.GetDisplayName().ToString());
	Bind(Bindings, TEXT("spell_bar.2.2"), EKeys::F8);
	Input->ApplyCommittedBindings(Bindings);
	Fixture.Domain->RefreshHotkeyLabels();
	TestEqual(TEXT("a rebind moves the window's label"), FFixture::Label(Window, 1), EKeys::F8.GetDisplayName().ToString());
	// #3718: a slot's corner names its key in short words.
	Bind(Bindings, TEXT("spell_bar.2.2"), EKeys::ScrollLock);
	Input->ApplyCommittedBindings(Bindings);
	Fixture.Domain->RefreshHotkeyLabels();
	TestEqual(TEXT("a long key name is shortened"), FFixture::Label(Window, 1), FString(TEXT("ScrLk")));
	if (FAcInputChord* Unbound = Bindings.FindMutable(TEXT("spell_bar.2.2"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary))
	{
		*Unbound = FAcInputChord();
	}
	Input->ApplyCommittedBindings(Bindings);
	Fixture.Domain->RefreshHotkeyLabels();
	TestEqual(TEXT("and unbound it is blank"), FFixture::Label(Window, 1), FString());

	// Slot keys, Split mode: the open tab's cell casts at once; a gap, or a cell past the last spell, casts nothing.
	TestTrue(TEXT("tab 1 slot 1"), Fixture.Domain->CastSpellBarSlotKey(0, 0));
	TestEqual(TEXT("casts 10 at once"), Fixture.Sent, TArray<FString>({TEXT("cast 10")}));
	Fixture.Sent.Reset();
	TestFalse(TEXT("tab 1 slot 2 is a gap"), Fixture.Domain->CastSpellBarSlotKey(0, 1));
	TestFalse(TEXT("tab 1 slot 9 is past the last spell"), Fixture.Domain->CastSpellBarSlotKey(0, 8));
	TestTrue(TEXT("and both send nothing"), Fixture.Sent.IsEmpty());
	TestTrue(TEXT("tab 1 slot 3 is 20's cell"), Fixture.Domain->CastSpellBarSlotKey(0, 2));
	TestEqual(TEXT("casts 20"), Fixture.Sent, TArray<FString>({TEXT("cast 20")}));
	Fixture.Sent.Reset();
	TestTrue(TEXT("the spell bar was the window cast from"), Fixture.Domain->GetLastUsedSpellBarWindow() == SpellBar);

	// A tab that is not open: the tab switch first, then the cast once the bar shows it.
	TestTrue(TEXT("tab 2 slot 2"), Fixture.Domain->CastSpellBarSlotKey(1, 1));
	TestEqual(TEXT("the switch goes first"), Fixture.Sent, TArray<FString>({TEXT("tab 1")}));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Fixture.Snapshot.ActiveTab = 1;
	Fixture.Tick();
	TestEqual(TEXT("then 40 is cast"), Fixture.Sent, TArray<FString>({TEXT("tab 1"), TEXT("cast 40")}));
	Fixture.Sent.Reset();
	TestTrue(TEXT("tab 2's window is now the one last used"), Fixture.Domain->GetLastUsedSpellBarWindow() == Window);

	// The spell-selection keys and the cast-selected key act on that window (tab 2), not the spell bar (tab 1).
	Fixture.Snapshot.Tabs[1].SelectedSpellId = 30;
	Fixture.Snapshot.Tabs[0].SelectedSpellId = 10;
	Fixture.Tick();
	Fixture.Domain->StepSpellSelectionByKey(true);
	TestEqual(TEXT("next selects 40 on tab 2"), Fixture.Sent, TArray<FString>({TEXT("select 40")}));
	Fixture.Sent.Reset();
	Fixture.Snapshot.Tabs[1].SelectedSpellId = 40;
	Fixture.Tick();
	TestTrue(TEXT("cast selected"), Fixture.Domain->CastSelectedSpellByKey());
	TestEqual(TEXT("casts tab 2's selection"), Fixture.Sent, TArray<FString>({TEXT("cast 40")}));
	Fixture.Sent.Reset();

	// A cast that is refused, or whose switch fails, moves nothing: the window stays the last used.
	TestTrue(TEXT("a cast from the spell bar's tab 1 is queued"), Windows.CastOnTab(0, 10));
	TestFalse(TEXT("a slot key meanwhile is refused"), Fixture.Domain->CastSpellBarSlotKey(2, 0));
	TestTrue(TEXT("and does not move the window last used"), Fixture.Domain->GetLastUsedSpellBarWindow() == Window);
	Answer(AC_SPELL_FAVORITE_RESULT_STALE);
	Fixture.Tick();
	TestEqual(TEXT("the refused switch casts nothing"), Fixture.Sent, TArray<FString>({TEXT("tab 0")}));
	TestTrue(TEXT("nor moves it"), Fixture.Domain->GetLastUsedSpellBarWindow() == Window);
	Fixture.Sent.Reset();
	// A click on a slot does.
	SpellBar->SelectSlot(0);
	TestTrue(TEXT("a click on the spell bar's slot"), Fixture.Domain->GetLastUsedSpellBarWindow() == SpellBar);
	Answer(AC_SPELL_FAVORITE_RESULT_STALE);
	Fixture.Tick();
	Fixture.Sent.Reset();
	Windows.NoteWindowUsed(TEXT("2"));

	// A click on the spell bar makes it the one used; then the keys act on its tab (opening it first).
	SpellBar->HandleSpellTabSelected(0);
	TestTrue(TEXT("a click on the spell bar's strip"), Fixture.Domain->GetLastUsedSpellBarWindow() == SpellBar);
	TestTrue(TEXT("cast selected"), Fixture.Domain->CastSelectedSpellByKey());
	TestEqual(TEXT("opens tab 1 for its selection"), Fixture.Sent, TArray<FString>({TEXT("tab 0")}));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Fixture.Snapshot.ActiveTab = 0;
	Fixture.Tick();
	TestEqual(TEXT("and casts 10"), Fixture.Sent, TArray<FString>({TEXT("tab 0"), TEXT("cast 10")}));
	Fixture.Sent.Reset();

	// The window last used goes (its tab returns to the spell bar): the keys act on the spell bar.
	Windows.NoteWindowUsed(TEXT("2"));
	TestTrue(TEXT("tab 2 returns to the spell bar"), Windows.ReturnTab(1));
	Fixture.Tick();
	TestTrue(TEXT("a gone window falls back to the spell bar"), Fixture.Domain->GetLastUsedSpellBarWindow() == SpellBar);

	// Single mode: the keys work too, on retail's dense order; another tab opens first (the bar then shows it).
	Fixture.Manager->GetLayoutProfiles().SetSpellBarMode(EAcSpellBarMode::Single, FPlatformTime::Seconds());
	Fixture.Tick();
	TestTrue(TEXT("Single: tab 1 slot 2"), Fixture.Domain->CastSpellBarSlotKey(0, 1));
	TestEqual(TEXT("is 20, the second spell (no gaps)"), Fixture.Sent, TArray<FString>({TEXT("cast 20")}));
	Fixture.Sent.Reset();
	TestTrue(TEXT("Single: tab 3 slot 1"), Fixture.Domain->CastSpellBarSlotKey(2, 0));
	TestEqual(TEXT("the switch first"), Fixture.Sent, TArray<FString>({TEXT("tab 2")}));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Fixture.Snapshot.ActiveTab = 2;
	Fixture.Tick();
	TestEqual(TEXT("then 50"), Fixture.Sent, TArray<FString>({TEXT("tab 2"), TEXT("cast 50")}));
	TestFalse(TEXT("and the sequence ends"), Windows.IsDispatchPending());
	Fixture.Sent.Reset();
	TestFalse(TEXT("Single: an empty slot casts nothing"), Fixture.Domain->CastSpellBarSlotKey(2, 1));
	TestTrue(TEXT("Single: the keys act on the spell bar"), Fixture.Domain->GetLastUsedSpellBarWindow() == SpellBar);
	return true;
}

#endif
