#include "AcEditHudDomain.h"
#include "AcEditHudWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInputActionCatalog.h"
#include "AcJumpBar.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcPresentationFrame.h"
#include "AcTargetHud.h"
#include "AcTargetedUseDomain.h"
#include "AcUiEscape.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "MattekarSettingsSubsystem.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"

#include "Components/TextBlock.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P5-1 (#2304): Edit HUD mode. The store's session (Done writes once, Cancel restores the exact
// document, leaving mid-session commits, a read-only scope writes nothing), and the mode itself: the key
// toggles it, Escape cancels it from the top of the Escape stack, Reset is undone by Cancel, the toolbar's
// band, and a hidden element's placeholder. Every test works under its own directory in the automation
// transient folder; none touches Saved/Mattekar/Accounts.

namespace AcEditHudTests
{
	constexpr uint32 GidA = 0x50000001u;
	constexpr uint32 GidB = 0x50000002u;

	struct FRoot
	{
		FString Path = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("EditHud"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		~FRoot() { IFileManager::Get().DeleteDirectory(*Path, false, true); }
	};

	FAcLocalAccountScope Writable()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000ed");
		Scope.bWritable = true;
		return Scope;
	}

	FAcLocalAccountScope ReadOnly()
	{
		FAcLocalAccountScope Scope;
		Scope.Diagnostic = TEXT("test read-only scope");
		return Scope;
	}

	FString CharacterFile(const FString& Root, uint32 Gid)
	{
		return FPaths::Combine(Root, TEXT("Accounts"), TEXT("v1-00000000000000ed"), TEXT("Layout"),
			FString::Printf(TEXT("%08X.json"), Gid));
	}

	FString ReadText(const FString& Path)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}

	FVector2D AnchorOf(const FAcLayoutProfileStore& Store, const TCHAR* Id)
	{
		const FAcLayoutEntry* Entry = Store.Find(Id);
		return Entry != nullptr && Entry->bHasAnchor ? Entry->Anchor : FVector2D(-1.0, -1.0);
	}

	TArray<FString> FilesUnder(const FString& Root)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
		return Files;
	}

	FAcFrameContextV2 InWorld(UWorld* World, uint32 Gid)
	{
		FAcFrameContextV2 Ctx;
		Ctx.bInWorld = true;
		Ctx.PlayerGuid = Gid;
		Ctx.World = World;
		return Ctx;
	}

	/** A window manager with GidA's profile active under Root, an Edit HUD domain on it, and a fake key. */
	struct FMode
	{
		FHudLayoutTestViewport Viewport;
		FRoot Root;
		UGameInstance* GameInstance = NewObject<UGameInstance>();
		UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcEditHudDomain* Domain = NewObject<UAcEditHudDomain>();
		bool bKeyPressed = false;

		explicit FMode(const FAcLocalAccountScope& Scope = Writable())
		{
			WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
			WindowManager->ActivateLayoutProfile(Scope, GidA);
			Domain->ConnectForTesting(*WindowManager, Viewport.World, Settings, GidA, [this]()
			{
				const bool bPressed = bKeyPressed;
				bKeyPressed = false;
				return bPressed;
			});
		}

		~FMode()
		{
			Domain->Deinitialize();
			WindowManager->GetLayoutProfiles().Deactivate();
		}

		FAcLayoutProfileStore& Store() { return WindowManager->GetLayoutProfiles(); }

		/** One frame in world for Gid (the key, if pressed, is read). */
		void Tick(uint32 Gid = GidA, bool bInWorld = true)
		{
			FAcFrameContextV2 Ctx = InWorld(Viewport.World, Gid);
			Ctx.bInWorld = bInWorld;
			Domain->TickDomain(Ctx, 0.016f);
		}
	};
}

// Done writes the session's changes once: nothing while it is open (the debounce is held), one file at
// Done, nothing more afterwards. A change still waiting when the session opens is the player's and is
// written first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudSessionDoneWritesOnceTest,
	"Mattekar.UI.LayoutProfile.EditSession.DoneWritesOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudSessionDoneWritesOnceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	FRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(Writable(), GidA);
	const FString File = CharacterFile(Root.Path, GidA);
	TestTrue(TEXT("a waiting change before the session"), Store.SetPanelPlacement(TEXT("Radar"), FVector2D(0.8, 0.2), nullptr, 1.0));
	TestTrue(TEXT("the session opens"), Store.BeginEditSession());
	TestTrue(TEXT("the waiting change was written first"), ReadText(File).Contains(TEXT("Radar")));
	TestFalse(TEXT("and a second Begin is refused"), Store.BeginEditSession());
	IFileManager::Get().Delete(*File);
	IFileManager::Get().Delete(*(File + TEXT(".lkg")));
	Store.SetPanelPlacement(TEXT("Vitals"), FVector2D(0.3, 0.4), nullptr, 2.0);
	Store.SetPanelPlacement(TEXT("ActionBar"), FVector2D(0.5, 0.7), nullptr, 2.5);
	Store.Tick(100.0);
	TestFalse(TEXT("nothing is written while the session is open, past the debounce"), FPaths::FileExists(File));
	TestTrue(TEXT("the change is held"), Store.HasPendingWrite());
	TestTrue(TEXT("Done ends the session"), Store.CommitEditSession());
	TestFalse(TEXT("it is closed"), Store.IsEditSessionOpen());
	const FString Written = ReadText(File);
	TestTrue(TEXT("one write, with both moves"), Written.Contains(TEXT("Vitals")) && Written.Contains(TEXT("ActionBar")));
	TestFalse(TEXT("nothing is left to write"), Store.HasPendingWrite());
	IFileManager::Get().Delete(*File);
	Store.Tick(200.0);
	Store.Flush();
	TestFalse(TEXT("and nothing writes it again"), FPaths::FileExists(File));
	TestFalse(TEXT("Done without a session is refused"), Store.CommitEditSession());
	return true;
}

// Cancel puts the character's document back exactly: its anchors, `inherits` and every unknown field, with
// nothing written and the generation unchanged. A later real change writes the restored document.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudSessionCancelRestoresTest,
	"Mattekar.UI.LayoutProfile.EditSession.CancelRestoresExactly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudSessionCancelRestoresTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	FRoot Root;
	const FString File = CharacterFile(Root.Path, GidA);
	const FString Original = FString(TEXT(R"({"schema":"mattekar.ui.layout","version":1,"inherits":false,"note":{"by":"a mod"},)")) +
		TEXT(R"("panels":{"Radar":{"anchor":[0.9,0.1],"glow":"amber","scale":1.25},"Vitals":{"anchor":[0.1,0.1]}}})");
	FFileHelper::SaveStringToFile(Original, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(Writable(), GidA);
	const int32 Generation = Store.GetGeneration();
	TestTrue(TEXT("the session opens"), Store.BeginEditSession());
	Store.SetPanelPlacement(TEXT("Radar"), FVector2D(0.5, 0.5), nullptr, 1.0);
	Store.SetPanelPlacement(TEXT("Chat"), FVector2D(0.2, 0.8), nullptr, 1.0);
	TestTrue(TEXT("Reset changes the held document"), Store.ResetPlacements({TEXT("Vitals")}, 1.5));
	TestTrue(TEXT("Vitals is at its default place in the session"), AnchorOf(Store, TEXT("Vitals")).Equals(FVector2D(-1.0, -1.0)));
	Store.Tick(100.0);
	TestTrue(TEXT("Cancel ends the session"), Store.CancelEditSession());
	TestFalse(TEXT("it is closed"), Store.IsEditSessionOpen());
	TestEqual(TEXT("the file is untouched"), ReadText(File), Original);
	TestEqual(TEXT("the generation does not move"), Store.GetGeneration(), Generation);
	TestFalse(TEXT("nothing is waiting to be written"), Store.HasPendingWrite());
	TestTrue(TEXT("the Radar is back"), AnchorOf(Store, TEXT("Radar")).Equals(FVector2D(0.9, 0.1)));
	TestTrue(TEXT("Vitals is back"), AnchorOf(Store, TEXT("Vitals")).Equals(FVector2D(0.1, 0.1)));
	TestNull(TEXT("Chat has no entry again (inherits false: none from the account)"), Store.Find(TEXT("Chat")));
	const FAcLayoutEntry* Radar = Store.Find(TEXT("Radar"));
	TestTrue(TEXT("the Radar keeps its unknown field and its scale"), Radar &&
		Radar->Extra->HasField(TEXT("glow")) && Radar->bHasScale && FMath::IsNearlyEqual(Radar->Scale, 1.25));
	Store.Tick(200.0);
	TestEqual(TEXT("still untouched later"), ReadText(File), Original);
	// The next real change writes the restored document, not the cancelled one.
	Store.SetPanelPlacement(TEXT("JumpBar"), FVector2D(0.5, 0.6), nullptr, 300.0);
	Store.Flush();
	const FString After = ReadText(File);
	TestTrue(TEXT("inherits false is kept"), After.Contains(TEXT("\"inherits\": false")));
	TestTrue(TEXT("the unknown top-level field is kept"), After.Contains(TEXT("\"note\"")));
	TestTrue(TEXT("and the unknown entry field"), After.Contains(TEXT("amber")));
	TestFalse(TEXT("the cancelled Chat move never reaches the file"), After.Contains(TEXT("\"Chat\"")));
	TestFalse(TEXT("Cancel without a session is refused"), Store.CancelEditSession());
	return true;
}

// The user's Q7(a): a GID change or bridge loss mid-session commits (the store flushes the session's
// changes to the character it was opened for), and so does leaving the world (a Flush).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudSessionInterruptCommitsTest,
	"Mattekar.UI.LayoutProfile.EditSession.InterruptCommits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudSessionInterruptCommitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	FRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(Writable(), GidA);
	Store.BeginEditSession();
	Store.SetPanelPlacement(TEXT("Vitals"), FVector2D(0.3, 0.4), nullptr, 1.0);
	Store.Activate(Writable(), GidB);
	TestTrue(TEXT("a GID change writes A's session"), ReadText(CharacterFile(Root.Path, GidA)).Contains(TEXT("Vitals")));
	TestFalse(TEXT("and ends it"), Store.IsEditSessionOpen());
	TestTrue(TEXT("B is active"), Store.GetGid() == GidB);

	Store.BeginEditSession();
	Store.SetPanelPlacement(TEXT("Radar"), FVector2D(0.8, 0.2), nullptr, 2.0);
	Store.Deactivate();
	TestTrue(TEXT("bridge loss (deactivation) writes B's session"), ReadText(CharacterFile(Root.Path, GidB)).Contains(TEXT("Radar")));
	TestFalse(TEXT("and ends it"), Store.IsEditSessionOpen());

	Store.Activate(Writable(), GidA);
	Store.BeginEditSession();
	Store.SetPanelPlacement(TEXT("Chat"), FVector2D(0.2, 0.8), nullptr, 3.0);
	Store.Flush();
	TestTrue(TEXT("leaving the world (a flush) writes it"), ReadText(CharacterFile(Root.Path, GidA)).Contains(TEXT("Chat")));
	TestFalse(TEXT("and ends it"), Store.IsEditSessionOpen());

	// A profile action mid-session (Settings' Reset HUD Layout) ends it first, keeping its changes.
	Store.BeginEditSession();
	Store.SetPanelPlacement(TEXT("JumpBar"), FVector2D(0.5, 0.6), nullptr, 4.0);
	FString Error;
	TestTrue(TEXT("a reset runs"), Store.ResetToGameDefault(Error));
	TestFalse(TEXT("and ended the session"), Store.IsEditSessionOpen());
	return true;
}

// A read-only account scope opens a session and keeps its changes in memory, but writes nothing, at Done or ever.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudSessionReadOnlyTest,
	"Mattekar.UI.LayoutProfile.EditSession.ReadOnlyScopeWritesNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudSessionReadOnlyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	FRoot Root;
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(ReadOnly(), GidA);
	TestTrue(TEXT("a read-only scope opens a session"), Store.BeginEditSession());
	Store.SetPanelPlacement(TEXT("Vitals"), FVector2D(0.3, 0.4), nullptr, 1.0);
	TestTrue(TEXT("the move applies in memory"), AnchorOf(Store, TEXT("Vitals")).Equals(FVector2D(0.3, 0.4)));
	TestTrue(TEXT("Done ends it"), Store.CommitEditSession());
	Store.Tick(100.0);
	Store.Deactivate();
	TestEqual(TEXT("no file anywhere"), FilesUnder(Root.Path).Num(), 0);
	return true;
}

// ui.edit_hud is a rebindable UI action on Ctrl+H, which no other default binds; pressed in world it enters
// Edit HUD, pressed again it is Done (and writes the session once). Out of world it does nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudKeyTogglesTest,
	"Mattekar.UI.EditHud.KeyTogglesTheMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudKeyTogglesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(TEXT("ui.edit_hud"));
	if (!TestNotNull(TEXT("ui.edit_hud is cataloged"), Definition))
	{
		return false;
	}
	TestTrue(TEXT("a rebindable UI action"), Definition->bRebindable && Definition->Context == EAcInputContext::Ui);
	FAcInputBindingSet Defaults;
	Defaults.ResetToDefaults();
	const FAcInputChord* Primary = Defaults.Find(TEXT("ui.edit_hud"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	TestTrue(TEXT("its default is Ctrl+H"), Primary && Primary->Key == EKeys::H && Primary->bControl &&
		!Primary->bShift && !Primary->bAlt);
	TestFalse(TEXT("the defaults have no conflict to repair"), Defaults.ValidateAndRepair());
	for (const FAcInputBindingEntry& Entry : Defaults.Entries)
	{
		TestFalse(FString::Printf(TEXT("%s does not share Ctrl+H"), *Entry.ActionId.ToString()),
			Entry.ActionId != TEXT("ui.edit_hud") && Primary && Entry.Chord.Equals(*Primary));
	}

	FMode Mode;
	Mode.Tick();
	TestFalse(TEXT("not editing at first"), Mode.Domain->IsEditing());
	TestFalse(TEXT("the HUD is locked"), UAcHudPanel::IsHudLayoutUnlockedIn(Mode.Viewport.World));
	Mode.bKeyPressed = true;
	Mode.Tick();
	TestTrue(TEXT("the key enters Edit HUD"), Mode.Domain->IsEditing());
	TestTrue(TEXT("the HUD is unlocked in this world"), UAcHudPanel::IsHudLayoutUnlockedIn(Mode.Viewport.World));
	TestTrue(TEXT("the store holds a session"), Mode.Store().IsEditSessionOpen());
	TestNotNull(TEXT("the toolbar is up"), Mode.Domain->GetWidget());
	Mode.Store().SetPanelPlacement(TEXT("Vitals"), FVector2D(0.3, 0.4), nullptr, 1.0);
	Mode.bKeyPressed = true;
	Mode.Tick();
	TestFalse(TEXT("pressed again it is Done"), Mode.Domain->IsEditing());
	TestFalse(TEXT("the HUD is locked again"), UAcHudPanel::IsHudLayoutUnlockedIn(Mode.Viewport.World));
	TestNull(TEXT("the toolbar is gone"), Mode.Domain->GetWidget());
	TestTrue(TEXT("and the move is saved"), ReadText(CharacterFile(Mode.Root.Path, GidA)).Contains(TEXT("Vitals")));
	Mode.bKeyPressed = true;
	Mode.Tick(GidA, false);
	TestFalse(TEXT("out of world the key does nothing"), Mode.Domain->IsEditing());
	return true;
}

// While editing, Edit HUD is the newest Escape surface, so it is first in the Escape stack (above target
// mode, registered before it); Escape is Cancel, which puts the layout back and leaves the mode. #2316: with a change
// since Begin, Escape asks Cancel's question first (a second Escape answers no and keeps editing; a yes cancels); with
// none it leaves at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudEscapeTest,
	"Mattekar.UI.EditHud.EscapeStackPutsItOnTop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudEscapeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	FMode Mode;
	Mode.Tick();
	UAcTargetedUseDomain* Older = NewObject<UAcTargetedUseDomain>();
	Mode.Settings->RegisterEscapeDismissable(Older);
	ON_SCOPE_EXIT { Mode.Settings->UnregisterEscapeDismissable(Older); };
	TArray<FAcUiEscapeStep> Steps;
	TArray<UObject*> Surfaces;
	Mode.Settings->BuildEscapePlan(Steps, Surfaces);
	TArray<FName> Order;
	AcUiPanels::BuildEscapeOrder(Steps, Order);
	TestFalse(TEXT("not editing: Edit HUD is not in the Escape stack"), Order.Contains(AcUiPanels::EditHudPanelId));

	Mode.Store().SetPanelPlacement(TEXT("Radar"), FVector2D(0.9, 0.1), nullptr, 1.0);
	Mode.Store().Flush();
	const FString Before = ReadText(CharacterFile(Mode.Root.Path, GidA));
	TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin());
	Mode.Settings->BuildEscapePlan(Steps, Surfaces);
	AcUiPanels::BuildEscapeOrder(Steps, Order);
	TestTrue(TEXT("Edit HUD is first in the Escape stack"), Order.Num() > 0 && Order[0] == AcUiPanels::EditHudPanelId);
	Mode.Store().SetPanelPlacement(TEXT("Radar"), FVector2D(0.4, 0.4), nullptr, 2.0);
	UAcUiConfirmation* CancelPrompt = Mode.Domain->GetWidget() ? Mode.Domain->GetWidget()->GetCancelPrompt() : nullptr;
	if (!TestNotNull(TEXT("the toolbar asks at its Cancel button"), CancelPrompt))
	{
		return false;
	}
	TestTrue(TEXT("Escape is consumed"), Mode.Settings->HandleEscape());
	TestTrue(TEXT("by Edit HUD, which asks first: there is a change to lose"), Mode.Domain->IsEditing() && CancelPrompt->IsPending());
	TestTrue(TEXT("a second Escape is consumed"), Mode.Settings->HandleEscape());
	TestTrue(TEXT("answering no: still editing"), Mode.Domain->IsEditing() && !CancelPrompt->IsPending());
	TestTrue(TEXT("with the change kept"), AnchorOf(Mode.Store(), TEXT("Radar")).Equals(FVector2D(0.4, 0.4)));
	TestTrue(TEXT("Escape asks again"), Mode.Settings->HandleEscape() && CancelPrompt->IsPending());
	TestTrue(TEXT("and a yes"), CancelPrompt->Confirm());
	TestFalse(TEXT("cancels Edit HUD"), Mode.Domain->IsEditing());
	TestTrue(TEXT("the Radar is back"), AnchorOf(Mode.Store(), TEXT("Radar")).Equals(FVector2D(0.9, 0.1)));
	TestEqual(TEXT("the file is unchanged"), ReadText(CharacterFile(Mode.Root.Path, GidA)), Before);
	Mode.Settings->BuildEscapePlan(Steps, Surfaces);
	AcUiPanels::BuildEscapeOrder(Steps, Order);
	TestFalse(TEXT("and it left the Escape stack"), Order.Contains(AcUiPanels::EditHudPanelId));
	TestFalse(TEXT("a further Escape is not Edit HUD's"), Mode.Domain->DismissForEscape());
	TestTrue(TEXT("Edit HUD opens again"), Mode.Domain->Begin());
	TestFalse(TEXT("nothing changed yet"), Mode.Domain->HasSessionChanges());
	TestTrue(TEXT("so Escape"), Mode.Settings->HandleEscape());
	TestFalse(TEXT("leaves at once, asking nothing"), Mode.Domain->IsEditing());
	return true;
}

// Reset puts every HUD element the profile places back at its default place inside the session, keeping a
// window's place; Cancel undoes it. Leaving the world or changing character mid-session keeps the session
// (Q7(a)), and the mode ends. The toolbar is the registry's EditHud panel, above the edited HUD.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudResetAndInterruptTest,
	"Mattekar.UI.EditHud.ResetAndInterrupt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudResetAndInterruptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(AcUiPanels::EditHudPanelId);
	if (!TestNotNull(TEXT("EditHud is registered"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("a HUD panel opened and closed by the ui.edit_hud key"), Descriptor->Tier == EAcUiTier::Hud &&
		Descriptor->Control == EAcUiPanelControl::OpenClose && Descriptor->ToggleAction == TEXT("ui.edit_hud"));
	const FAcUiPanelZ ToolbarZ = UAcUiWindowManager::ResolvePanelZ(AcUiPanels::EditHudPanelId, EAcUiPresentSource::FirstParty);
	const FAcUiPanelZ VitalsZ = UAcUiWindowManager::ResolvePanelZ(TEXT("Vitals"), EAcUiPresentSource::FirstParty);
	TestTrue(TEXT("the toolbar is over the edited HUD, under a kit menu"), ToolbarZ.Normal == AcUiZBands::EditHudToolbar &&
		AcUiZBands::HostedUmg(VitalsZ.LayoutEdit) < AcUiZBands::HostedUmg(ToolbarZ.Normal) &&
		AcUiZBands::HostedUmg(ToolbarZ.Normal) < AcUiZBands::KitMenu);
	TestTrue(TEXT("the edited HUD is over every window (Q11(a))"),
		AcUiZBands::HostedUmg(VitalsZ.LayoutEdit) > AcUiZBands::HostedUmg(AcUiZBands::WindowLast));
	TestEqual(TEXT("its name is a player's word"), AcUiPanels::GetDisplayName(AcUiPanels::EditHudPanelId).ToString(),
		FString(TEXT("Edit HUD")));
	TestEqual(TEXT("an element is named as a player reads it"), AcUiPanels::GetDisplayName(TEXT("ItemShortcuts")).ToString(),
		FString(TEXT("Item shortcuts")));

	FMode Mode;
	Mode.Tick();
	// An unframed mod panel (a mod extension reusing a first-party class: keyed Mod.JumpBar) is a HUD element.
	UAcJumpBarWidget* ModPanel = CreateWidget<UAcJumpBarWidget>(Mode.Viewport.World, UAcJumpBarWidget::StaticClass());
	if (!TestNotNull(TEXT("the mod panel is created"), ModPanel))
	{
		return false;
	}
	ON_SCOPE_EXIT { ModPanel->RemoveFromParent(); };
	Mode.WindowManager->Present(ModPanel, EAcUiPresentSource::ModExtension);
	const FName ModId = ModPanel->GetHudPanelId();
	Mode.Store().SetPanelPlacement(TEXT("Vitals"), FVector2D(0.3, 0.4), nullptr, 1.0);
	Mode.Store().SetPanelPlacement(TEXT("Inventory"), FVector2D(0.6, 0.5), nullptr, 1.0);
	Mode.Store().SetPanelPlacement(ModId, FVector2D(0.7, 0.2), nullptr, 1.0);
	Mode.Store().Flush();
	TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin());
	UAcUiButton* ResetButton = Mode.Domain->GetWidget() ? Mode.Domain->GetWidget()->GetResetButton() : nullptr;
	if (!TestNotNull(TEXT("the toolbar has Reset"), ResetButton))
	{
		return false;
	}
	ResetButton->OnClicked.Broadcast();
	UAcUiConfirmation* ResetPrompt = Mode.Domain->GetWidget()->GetResetPrompt();
	TestTrue(TEXT("Reset asks, and a yes"), ResetPrompt && ResetPrompt->IsPending() && ResetPrompt->Confirm());
	TestTrue(TEXT("Reset puts Vitals at its default place"), AnchorOf(Mode.Store(), TEXT("Vitals")).Equals(FVector2D(-1.0, -1.0)));
	TestTrue(TEXT("and leaves the Inventory, a window, where it is"), AnchorOf(Mode.Store(), TEXT("Inventory")).Equals(FVector2D(0.6, 0.5)));
	TestTrue(FString::Printf(TEXT("and puts the mod panel %s at its default place too"), *ModId.ToString()),
		Mode.Store().Find(ModId) == nullptr || !Mode.Store().Find(ModId)->bHasAnchor);
	TestTrue(TEXT("still editing"), Mode.Domain->IsEditing());
	Mode.Domain->GetWidget()->GetCancelButton()->OnClicked.Broadcast();
	UAcUiConfirmation* CancelPrompt = Mode.Domain->GetWidget()->GetCancelPrompt();
	TestTrue(TEXT("Cancel asks (the Reset is a change), and a yes"), CancelPrompt && CancelPrompt->IsPending() && CancelPrompt->Confirm());
	TestFalse(TEXT("Cancel leaves the mode"), Mode.Domain->IsEditing());
	TestTrue(TEXT("and undoes the Reset"), AnchorOf(Mode.Store(), TEXT("Vitals")).Equals(FVector2D(0.3, 0.4)));

	TestTrue(TEXT("Edit HUD opens again"), Mode.Domain->Begin());
	Mode.Store().SetPanelPlacement(TEXT("Radar"), FVector2D(0.8, 0.2), nullptr, 2.0);
	Mode.Tick(GidA, false);
	TestFalse(TEXT("leaving the world ends the mode"), Mode.Domain->IsEditing());
	TestTrue(TEXT("keeping the move (Q7(a))"), ReadText(CharacterFile(Mode.Root.Path, GidA)).Contains(TEXT("Radar")));
	Mode.Tick();
	TestTrue(TEXT("Edit HUD opens once more"), Mode.Domain->Begin());
	Mode.Store().SetPanelPlacement(TEXT("Chat"), FVector2D(0.2, 0.8), nullptr, 3.0);
	Mode.WindowManager->ActivateLayoutProfile(Writable(), GidB);
	Mode.Tick(GidB);
	TestFalse(TEXT("a GID change ends the mode"), Mode.Domain->IsEditing());
	TestTrue(TEXT("keeping the move for the first character"), ReadText(CharacterFile(Mode.Root.Path, GidA)).Contains(TEXT("Chat")));
	return true;
}

// #2316 (review 23: "reset and cancel could use a confirm step since it can be destructive"): the toolbar's Reset and
// Cancel each ask first, at the button, and a no changes nothing (the layout, the session, the file); Cancel with no
// change since Begin asks nothing; Done never asks; a question still open when the session ends goes unanswered.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudConfirmTest,
	"Mattekar.UI.EditHud.ResetAndCancelAsk",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudConfirmTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	FMode Mode;
	Mode.Tick();
	Mode.Store().SetPanelPlacement(TEXT("Vitals"), FVector2D(0.3, 0.4), nullptr, 1.0);
	Mode.Store().Flush();
	const FString Before = ReadText(CharacterFile(Mode.Root.Path, GidA));
	TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin());
	UAcEditHudWidget* Toolbar = Mode.Domain->GetWidget();
	if (!TestTrue(TEXT("the toolbar has both questions"), Toolbar && Toolbar->GetResetPrompt() && Toolbar->GetCancelPrompt()))
	{
		return false;
	}
	UAcUiConfirmation* ResetPrompt = Toolbar->GetResetPrompt();
	UAcUiConfirmation* CancelPrompt = Toolbar->GetCancelPrompt();
	// Cancel with nothing changed: no question, the mode ends.
	Toolbar->GetCancelButton()->OnClicked.Broadcast();
	TestFalse(TEXT("Cancel with no change asks nothing and leaves"), Mode.Domain->IsEditing());

	TestTrue(TEXT("Edit HUD opens again"), Mode.Domain->Begin());
	Toolbar = Mode.Domain->GetWidget();
	ResetPrompt = Toolbar->GetResetPrompt();
	CancelPrompt = Toolbar->GetCancelPrompt();
	// Reset asks; a no keeps everything.
	Toolbar->GetResetButton()->OnClicked.Broadcast();
	TestTrue(TEXT("Reset asks"), ResetPrompt->IsPending());
	TestEqual(TEXT("in the player's words"), ResetPrompt->GetQuestion().ToString(),
		FString(TEXT("Put every HUD element back in its default place?")));
	TestTrue(TEXT("its yes is destructive"), ResetPrompt->GetConfirmButton() &&
		ResetPrompt->GetConfirmButton()->GetRole() == EAcUiButtonRole::Destructive);
	TestTrue(TEXT("Vitals is not reset while it asks"), AnchorOf(Mode.Store(), TEXT("Vitals")).Equals(FVector2D(0.3, 0.4)));
	TestTrue(TEXT("a no"), ResetPrompt->Dismiss());
	TestTrue(TEXT("changes nothing"), AnchorOf(Mode.Store(), TEXT("Vitals")).Equals(FVector2D(0.3, 0.4)) &&
		!Mode.Domain->HasSessionChanges() && Mode.Domain->IsEditing());
	// A move, then Cancel asks; a no keeps editing with the move.
	Mode.Store().SetPanelPlacement(TEXT("Radar"), FVector2D(0.7, 0.3), nullptr, 2.0);
	TestTrue(TEXT("the move is a change"), Mode.Domain->HasSessionChanges());
	Toolbar->GetCancelButton()->OnClicked.Broadcast();
	TestTrue(TEXT("Cancel asks"), Mode.Domain->IsEditing() && CancelPrompt->IsPending());
	TestEqual(TEXT("in the player's words"), CancelPrompt->GetQuestion().ToString(), FString(TEXT("Discard your changes to the HUD?")));
	TestTrue(TEXT("a no"), CancelPrompt->Dismiss());
	TestTrue(TEXT("changes nothing: still editing, the move kept"), Mode.Domain->IsEditing() &&
		AnchorOf(Mode.Store(), TEXT("Radar")).Equals(FVector2D(0.7, 0.3)));
	TestEqual(TEXT("and nothing written"), ReadText(CharacterFile(Mode.Root.Path, GidA)), Before);
	// A question left open when the session ends (Done) goes unanswered: Done keeps the move.
	Toolbar->GetResetButton()->OnClicked.Broadcast();
	TestTrue(TEXT("Reset asks again"), ResetPrompt->IsPending());
	TestTrue(TEXT("Done never asks"), Mode.Domain->Done() && !Mode.Domain->IsEditing());
	TestFalse(TEXT("the open question went with it"), ResetPrompt->IsPending());
	TestTrue(TEXT("Vitals was not reset"), AnchorOf(Mode.Store(), TEXT("Vitals")).Equals(FVector2D(0.3, 0.4)));
	TestTrue(TEXT("and the move is saved"), AnchorOf(Mode.Store(), TEXT("Radar")).Equals(FVector2D(0.7, 0.3)));
	return true;
}

// A HUD element its state hides shows as a placeholder while editing, so it can be placed: the target frame
// with nothing selected shows its name; leaving Edit HUD hides it again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudPlaceholderTest,
	"Mattekar.UI.EditHud.PlaceholderForHiddenTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudPlaceholderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudTests;
	FMode Mode;
	Mode.Tick();
	UAcTargetHudWidget* Target = CreateWidget<UAcTargetHudWidget>(Mode.Viewport.World, UAcTargetHudWidget::StaticClass());
	if (!TestNotNull(TEXT("the target frame is created"), Target))
	{
		return false;
	}
	ON_SCOPE_EXIT { Target->RemoveFromParent(); };
	Mode.WindowManager->Present(Target);
	TestFalse(TEXT("nothing selected: hidden"), Target->IsVisible());
	TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin());
	TestTrue(TEXT("the frame shows as a placeholder"), Target->IsVisible());
	const UTextBlock* Name = Cast<UTextBlock>(Target->GetWidgetFromName(TEXT("NameText")));
	TestTrue(TEXT("named Target"), Name == nullptr || Name->GetText().ToString() == TEXT("Target"));
	TestTrue(TEXT("Done"), Mode.Domain->Done());
	TestFalse(TEXT("hidden again"), Target->IsVisible());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
