#include "AcTargetedUseDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeSubsystem.h"
#include "AcGamepadTestSwitch.h"
#include "AcLobbyDomain.h"
#include "AcFrameContext.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryTestAccess.h"
#include "AcInventoryWidgetParts.h"
#include "AcLegacyViewDomain.h"
#include "AcTargetedUse.h"
#include "AcUiModelTestAccess.h"
#include "MattekarCursorSubsystem.h"
#include "Engine/GameInstance.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ac_bridge_protocol.h"

// ADR 0040 (F3): target mode. A double-click (the client's Use) on an item whose use needs a target arms
// it; the next click picks the target and sends one USE_SOURCE_ON_TARGET; Escape, a right-click, a click
// on nothing leave it. A Protected or Favorite item is asked about first, and the client's own questions
// are asked in the Inventory's prompt. The Inventory runs on a domain with no bridge: requests go to a list.

struct FAcTargetedUseTestAccess
{
	static void WorldClick(UAcTargetedUseDomain& Domain, uint32 PickedIid) { Domain.HandleWorldClick(PickedIid); }
	static void Press(UAcTargetedUseDomain& Domain, const FVector2D& ScreenPosition, bool bLeft = true)
	{
		Domain.NotePress(ScreenPosition, bLeft);
	}
	static void Tick(UAcTargetedUseDomain& Domain, bool bButtonHeld) { Domain.ApplyPressCancel(bButtonHeld); }
	static void Confirmation(UAcTargetedUseDomain& Domain, const FAcCraftingConfirmationState& State)
	{
		Domain.HandleConfirmation(State);
	}
	static void RefreshQuestion(UAcTargetedUseDomain& Domain) { Domain.RefreshClientQuestion(); }
	/** The answers to the client's questions go to Responses; while bRefuse, the bridge takes none of them. */
	static void RecordResponses(UAcTargetedUseDomain& Domain, TArray<TPair<uint32, bool>>& Responses, const bool& bRefuse)
	{
		Domain.ConfirmationResponseSinkForTesting = [&Responses, &bRefuse](const FAcCraftingConfirmationState& State,
			bool bAccept)
		{
			Responses.Add(TPair<uint32, bool>(State.Generation, bAccept));
			return !bRefuse;
		};
	}
	/** The object commands (a world use, an examine) go to Commands as (verb, iid). */
	static void RecordCommands(UAcTargetedUseDomain& Domain, TArray<TPair<uint32, uint32>>& Commands)
	{
		Domain.ObjectCommandSinkForTesting = [&Commands](uint32 Verb, uint32 Iid)
		{
			Commands.Add(TPair<uint32, uint32>(Verb, Iid));
		};
	}
	/** The presentation the domain's tick reads: the native presentation mode, and whether retail's UI is hosted. */
	static void SetPresentation(UAcTargetedUseDomain& Domain, EAcLegacyViewMode Mode, bool bRetailUiHosting)
	{
		Domain.PresentationModeForTesting = Mode;
		Domain.bRetailUiHostingForTesting = bRetailUiHosting;
	}
	/** #9506: what a gamepad can use the armed item on, in place of the native session's answer. */
	static void SetAimTargets(UAcTargetedUseDomain& Domain, TArray<uint32> Targets)
	{
		Domain.AimTargetForTesting = [Targets = MoveTemp(Targets)](uint32 Iid) { return Targets.Contains(Iid); };
	}
	static void Disconnect(UAcTargetedUseDomain& Domain)
	{
		Domain.AimTargetForTesting = nullptr;
		Domain.ConfirmationResponseSinkForTesting = nullptr;
		Domain.ObjectCommandSinkForTesting = nullptr;
	}
	static void EndTrailingClick(UAcTargetedUseDomain& Domain) { Domain.TrailingUntilSeconds = 0.0; }
	static void SetCursor(UAcTargetedUseDomain& Domain, UMattekarCursorSubsystem* Cursor)
	{
		Domain.CursorSubsystem = Cursor;
	}
	/** The cursor the presenter would install now, and whether it is shown. */
	static bool ResolveCursor(const UMattekarCursorSubsystem& Cursor, FMattekarCursorResourceKey& OutKey, bool& bOutVisible)
	{
		return Cursor.ResolveResourceKey(OutKey, bOutVisible);
	}
};

namespace AcTargetedUseTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 BagIid = 0x80000201;
	constexpr int64 KitIid = 0x80000202;
	constexpr int64 DaggerIid = 0x80000203;
	constexpr int64 CapIid = 0x80000204;
	constexpr int64 CharmIid = 0x80000205;
	// Useability and type as Re's live snapshot reads them (28 September 2026): a salvage bag, a Handy
	// Healing Kit (self-target), the UST (useable, no target bits).
	constexpr int32 BagUseability = 0x00080008;
	constexpr int64 BagType = 0x40000000;
	constexpr int32 KitUseability = 0x00220008;
	constexpr int32 UstUseability = 0x00000008;
	constexpr int32 PlainUseability = 0x00000001;

	FAcUiInventoryItem Usable(int64 Iid, const TCHAR* Name, int32 Ordinal, int32 Useability, int64 Type = 0x80)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, PlayerIid, Ordinal);
		Item.Useability = Useability;
		Item.ItemType = Type;
		return Item;
	}

	TArray<FAcUiInventoryItem> Items()
	{
		return {Usable(BagIid, TEXT("Salvaged Iron"), 0, BagUseability, BagType),
			Usable(KitIid, TEXT("Handy Healing Kit"), 1, KitUseability),
			Usable(DaggerIid, TEXT("Dagger"), 2, PlainUseability, 0x1),
			Usable(CapIid, TEXT("Leather Cap"), 3, PlainUseability, 0x2),
			Usable(CharmIid, TEXT("Lucky Charm"), 4, PlainUseability)};
	}

	/** The Inventory on a domain whose requests go to Sent, with target mode on it. */
	struct FTargetWindow : FSinkWindow
	{
		UAcTargetedUseDomain* TargetedUse = nullptr;
		TArray<TPair<uint32, bool>> Responses;
		bool bRefuseAnswers = false;
		/** The object commands sent, as (verb, iid). */
		TArray<TPair<uint32, uint32>> Commands;

		bool Open(FAutomationTestBase& Test)
		{
			if (!FSinkWindow::Open(Test))
			{
				return false;
			}
			TargetedUse = NewObject<UAcTargetedUseDomain>();
			TargetedUse->ConnectForTesting(*Domain);

			FAcTargetedUseTestAccess::RecordResponses(*TargetedUse, Responses, bRefuseAnswers);
			FAcTargetedUseTestAccess::RecordCommands(*TargetedUse, Commands);
			Publish(Model(), Items());
			Paint();
			return true;
		}

		~FTargetWindow()
		{
			if (TargetedUse != nullptr)
			{
				TargetedUse->Cancel();
				FAcTargetedUseTestAccess::Disconnect(*TargetedUse);
				TargetedUse->Deinitialize();
			}
		}

		UAcUiItemSlot* Tile(int64 Iid) const
		{
			UAcInventoryItemWidget* Widget = Slot(Iid);
			return Widget != nullptr ? Widget->GetTile() : nullptr;
		}

		bool DoubleClick(int64 Iid) const
		{
			UAcUiItemSlot* Target = Tile(Iid);
			if (Target != nullptr)
			{
				Target->OnSlotDoubleClicked().Broadcast(*Target, Target->GetPayload());
			}
			return Target != nullptr;
		}

		bool Click(int64 Iid) const
		{
			UAcUiItemSlot* Target = Tile(Iid);
			if (Target != nullptr)
			{
				Target->OnSlotClicked().Broadcast(*Target, Target->GetPayload());
			}
			return Target != nullptr;
		}

		UAcUiConfirmation* Prompt() const { return Find<UAcUiConfirmation>(*Inventory, TEXT("InventoryPrompt")); }

		FName PromptKey() const
		{
			const UAcUiConfirmation* Question = Prompt();
			return Question != nullptr && Question->IsPending() ? Question->GetPayload().Key : NAME_None;
		}

		/** The client's question about the request Sent[Index], as the bridge publishes it. */
		FAcCraftingConfirmationState Question(int32 Index, uint32 Generation, const TCHAR* Text) const
		{
			FAcCraftingConfirmationState State;
			State.Generation = Generation;
			State.Flags = AC_CRAFTING_CONFIRMATION_VALID | AC_CRAFTING_CONFIRMATION_ACTIVE;
			State.RequestId = Sent[Index].RequestId;
			State.Kind = AC_CRAFTING_CONFIRMATION_KIND_LOCAL_DESTRUCTIVE;
			State.SourceIid = Sent[Index].SourceIid;
			State.TargetIid = Sent[Index].TargetIid;
			State.Text = Text;
			return State;
		}
	};

	bool IsUseOn(const FAcInventoryOperationRequest& Request, int64 Source, int64 Target)
	{
		return Request.Action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET &&
			Request.SourceIid == static_cast<uint32>(Source) && Request.TargetIid == static_cast<uint32>(Target);
	}
}

// Retail's order (ItemHolder_UseObject): a container opens, an unworn wieldable is wielded, the UST opens
// salvaging; only then do the useability's targeted bits (its high 16) enter target mode.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseNeedsTargetTest,
	"Mattekar.Inventory.TargetedUse.NeedsTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseNeedsTargetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	using AcTargetedUse::NeedsTarget;
	TestTrue(TEXT("a salvage bag"), NeedsTarget(Usable(BagIid, TEXT("Bag"), 0, BagUseability, BagType)));
	TestTrue(TEXT("a healing kit"), NeedsTarget(Usable(KitIid, TEXT("Kit"), 0, KitUseability)));
	TestTrue(TEXT("a lockpick"), NeedsTarget(Usable(DaggerIid, TEXT("Lockpick"), 0, 0x00200008)));
	TestFalse(TEXT("not the UST (it opens salvaging)"),
		NeedsTarget(Usable(CapIid, TEXT("Ust"), 0, UstUseability, AcTargetedUse::TinkeringToolType)));
	TestFalse(TEXT("nor a UST whose useability had target bits"),
		NeedsTarget(Usable(CapIid, TEXT("Ust"), 0, BagUseability, AcTargetedUse::TinkeringToolType)));
	TestFalse(TEXT("nor a plain useable item"), NeedsTarget(Usable(CapIid, TEXT("Potion"), 0, PlainUseability)));
	FAcUiInventoryItem Pack = MakePack(PackIid, TEXT("Sack"), 0);
	Pack.Useability = BagUseability;
	TestFalse(TEXT("nor a container"), NeedsTarget(Pack));
	FAcUiInventoryItem Wand = Usable(CapIid, TEXT("Wand"), 0, BagUseability);
	Wand.ValidWieldLocations = 0x01000000;
	TestFalse(TEXT("nor an unworn wieldable (its Use wields it)"), NeedsTarget(Wand));
	Wand.bWielded = true;
	TestTrue(TEXT("but once worn its target bits count"), NeedsTarget(Wand));
	TestTrue(TEXT("a useability past int32's range (high bit set) still reads unsigned"),
		NeedsTarget(Usable(KitIid, TEXT("Kit"), 0, static_cast<int32>(0x80080008u))));

	// A salvage bag short of its units: its meter and the server's refusal read differently.
	using AcTargetedUse::IsIncompleteSalvage;
	FAcUiInventoryItem Bag = Usable(BagIid, TEXT("Bag"), 0, BagUseability, BagType);
	Bag.MaxStructure = 100;
	Bag.Structure = 47;
	TestTrue(TEXT("a bag of 47 of 100 units is incomplete"), IsIncompleteSalvage(Bag));
	Bag.Structure = 100;
	TestFalse(TEXT("a full bag is not"), IsIncompleteSalvage(Bag));
	Bag.Structure = 0;
	Bag.MaxStructure = 0;
	TestFalse(TEXT("nor a bag with no units published"), IsIncompleteSalvage(Bag));
	FAcUiInventoryItem Kit = Usable(KitIid, TEXT("Kit"), 0, KitUseability);
	Kit.Structure = 5;
	Kit.MaxStructure = 20;
	TestFalse(TEXT("nor a partly used kit (not salvage)"), IsIncompleteSalvage(Kit));
	return true;
}

// #1946: retail's target cursors (ClientUISystem::UpdateCursorState): none under the pointer, or a target
// the client's own check (the bridge's answer) says the source won't take, else the compatible cursor --
// also while the answer is pending or the question could not be asked, so nothing is refused on a guess.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseCursorRoleTest,
	"Mattekar.Inventory.TargetedUse.CursorRole",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseCursorRoleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcTargetedUse::TargetCursorRole;
	TestEqual(TEXT("nothing under the pointer"), TargetCursorRole(false, AC_TARGET_QUERY_INCOMPATIBLE),
		static_cast<uint32>(AC_CURSOR_ROLE_TARGET_NONE));
	TestEqual(TEXT("a target the source won't take"), TargetCursorRole(true, AC_TARGET_QUERY_INCOMPATIBLE),
		static_cast<uint32>(AC_CURSOR_ROLE_TARGET_UNAVAILABLE));
	TestEqual(TEXT("a target it takes"), TargetCursorRole(true, AC_TARGET_QUERY_COMPATIBLE),
		static_cast<uint32>(AC_CURSOR_ROLE_TARGET_COMPATIBLE));
	TestEqual(TEXT("an answer still pending"), TargetCursorRole(true, AC_TARGET_QUERY_NONE),
		static_cast<uint32>(AC_CURSOR_ROLE_TARGET_COMPATIBLE));
	TestEqual(TEXT("a question the bridge could not ask"), TargetCursorRole(true, AC_TARGET_QUERY_UNAVAILABLE),
		static_cast<uint32>(AC_CURSOR_ROLE_TARGET_COMPATIBLE));
	return true;
}

// F3b: the plain words of a refused use on something, by what refused it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseNativeObjectCommandTest,
	"Mattekar.Inventory.TargetedUse.NativeObjectCommand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseNativeObjectCommandTest::RunTest(const FString&)
{
	using namespace AcTargetedUseTests;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetInventoryDomain() : nullptr;
	UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	UAcTargetedUseDomain* TargetedUse = Inventory ? Inventory->GetTargetedUse() : nullptr;
	if (!TestNotNull(TEXT("Native input has a lobby"), Lobby) ||
		!TestNotNull(TEXT("The world publishes its owned inventory"), Model) ||
		!TestNotNull(TEXT("The inventory has a target mode"), TargetedUse))
	{
		return false;
	}
	Publish(*Model, Items());
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(World);
	Input->SetWorld(World);
	FAcBridgeInputTestAccess::SetNativeLobby(*Input, *Lobby);

	Input->SendObjectCommand(AC_USE_VERB_USE, KitIid);
	TestTrue(TEXT("The native Use route arms a healing kit"), TargetedUse->IsArmed());
	TestEqual(TEXT("The exact kit is waiting for a target"), TargetedUse->GetSourceIid(), KitIid);
	TargetedUse->Cancel();
	return true;
}

// #7146: target mode runs in Remastered and in native Original View, and its cursor must show in both. A
// Remastered-only lease was ignored in Original View, so a kit armed there kept the arrow.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseCursorBothViewsTest,
	"Mattekar.Inventory.TargetedUse.CursorInBothViews",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseCursorBothViewsTest::RunTest(const FString&)
{
	using namespace AcTargetedUseTests;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetInventoryDomain() : nullptr;
	UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	UAcTargetedUseDomain* TargetedUse = Inventory ? Inventory->GetTargetedUse() : nullptr;
	if (!TestNotNull(TEXT("The world publishes its owned inventory"), Model) ||
		!TestNotNull(TEXT("The inventory has a target mode"), TargetedUse))
	{
		return false;
	}
	// No attached viewport: the cursor's arbitration runs without touching the OS cursor.
	UMattekarCursorSubsystem* Cursor = NewObject<UMattekarCursorSubsystem>(NewObject<UGameInstance>());
	FAcTargetedUseTestAccess::SetCursor(*TargetedUse, Cursor);
	ON_SCOPE_EXIT { TargetedUse->Cancel(); FAcTargetedUseTestAccess::SetCursor(*TargetedUse, nullptr); };
	Publish(*Model, Items());

	for (const bool bOriginalView : {false, true})
	{
		Cursor->SetOriginalViewActive(bOriginalView, bOriginalView,
			bOriginalView ? TOptional<uint32>(AC_CURSOR_MODE_DEFAULT) : TOptional<uint32>());
		const FString View = bOriginalView ? TEXT("native Original View") : TEXT("Remastered");
		if (!TestTrue(FString::Printf(TEXT("%s: using a healing kit arms target mode"), *View), Inventory->UseItem(KitIid)))
		{
			return false;
		}
		FMattekarCursorResourceKey Key{};
		bool bVisible = false;
		TestTrue(FString::Printf(TEXT("%s: the cursor shows"), *View),
			FAcTargetedUseTestAccess::ResolveCursor(*Cursor, Key, bVisible) && bVisible);
		TestEqual(FString::Printf(TEXT("%s: it is the target cursor"), *View), Key.Role,
			static_cast<uint32>(AC_CURSOR_ROLE_TARGET_NONE));
		TargetedUse->Cancel();
		FAcTargetedUseTestAccess::ResolveCursor(*Cursor, Key, bVisible);
		TestEqual(FString::Printf(TEXT("%s: leaving target mode restores the arrow"), *View), Key.Role,
			static_cast<uint32>(AC_CURSOR_ROLE_ARROW));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseRefusalCopyTest,
	"Mattekar.Inventory.TargetedUse.RefusalCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseRefusalCopyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto Line = [](int32 Error, int32 NativeError, const TCHAR* Target, bool bPlayer, bool bIncomplete = false)
	{
		FAcUiInventoryOperationResult Result;
		Result.Action = AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET;
		Result.State = AC_INVENTORY_OPERATION_FAILED;
		Result.Error = Error;
		Result.NativeError = NativeError;
		return AcInventoryHelpers::TargetedUseRefusalText(Result, TEXT("Handy Healing Kit"), Target, bPlayer, bIncomplete)
			.ToString();
	};
	constexpr int32 Native = AC_INVENTORY_ERROR_NATIVE_REJECTED;
	constexpr int32 Server = AC_INVENTORY_ERROR_SERVER_REFUSED;
	TestEqual(TEXT("the client's refusal"), Line(Native, 0, TEXT("Dagger"), false), FString(TEXT("Those don't combine.")));
	TestEqual(TEXT("the client's refusal on yourself"), Line(Native, 0, TEXT(""), true),
		FString(TEXT("You can't use the Handy Healing Kit on yourself.")));
	TestEqual(TEXT("a kit on yourself at full health"), Line(Server, 0x04FF, TEXT(""), true),
		FString(TEXT("You're already at full health.")));
	TestEqual(TEXT("a kit on another character at full health names them"), Line(Server, 0x04FF, TEXT("John Doe"), false),
		FString(TEXT("John Doe is already at full health.")));
	TestEqual(TEXT("and never shows an id for a name it doesn't know"), Line(Server, 0x04FF, TEXT(""), false),
		FString(TEXT("They're already at full health.")));
	TestEqual(TEXT("an incomplete bag's refused craft"), Line(Server, 0x0437, TEXT("Leggings"), false, true),
		FString(TEXT("That salvage isn't a full bag yet.")));
	TestEqual(TEXT("another craft's requirement"), Line(Server, 0x0437, TEXT("Leggings"), false),
		FString(TEXT("That craft's requirements aren't met.")));
	TestEqual(TEXT("busy"), Line(Server, 0x001D, TEXT("Dagger"), false), FString(TEXT("You're busy. Try again in a moment.")));
	TestEqual(TEXT("in combat"), Line(Server, 0x043A, TEXT("Dagger"), false), FString(TEXT("Leave combat first.")));
	TestEqual(TEXT("no answer code: nothing happened"), Line(Server, 0, TEXT("Dagger"), false),
		FString(TEXT("That had no effect.")));
	TestEqual(TEXT("an unknown code reads the same"), Line(Server, 0x0999, TEXT("Dagger"), false),
		FString(TEXT("That had no effect.")));
	TestEqual(TEXT("any other failure keeps the window's line"), Line(AC_INVENTORY_ERROR_TIMEOUT, 0, TEXT("Dagger"), false),
		FString(TEXT("Couldn't use that: the game didn't say whether it worked.")));
	return true;
}

// A salvage bag short of its units shows retail's units meter and still picks a target, as in retail; the
// server decides (#9046). A partly used kit
// shows its meter too; a full item none. The server's refusal of a use reads plainly in the footer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseIncompleteSalvageTest,
	"Mattekar.UI.TargetedUse.IncompleteSalvage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseIncompleteSalvageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out target mode checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Stock = Items();
	Stock[0].Structure = 47;
	Stock[0].MaxStructure = 100;
	Stock[1].Structure = 5;
	Stock[1].MaxStructure = 20;
	Stock[3].Structure = 10;
	Stock[3].MaxStructure = 10;
	Publish(Window.Model(), Stock);
	Window.Paint();
	const UAcUiItemSlot* Bag = Window.Tile(BagIid);
	const UAcUiItemSlot* Kit = Window.Tile(KitIid);
	const UAcUiItemSlot* Cap = Window.Tile(CapIid);
	const UAcUiItemSlot* Dagger = Window.Tile(DaggerIid);
	if (!TestNotNull(TEXT("the bag's slot"), Bag) || !TestNotNull(TEXT("the kit's slot"), Kit) ||
		!TestNotNull(TEXT("the cap's slot"), Cap) || !TestNotNull(TEXT("the dagger's slot"), Dagger))
	{
		return false;
	}
	TestEqual(TEXT("the bag's meter shows its units"), Bag->GetFullness(), 0.47f, 0.001f);
	TestEqual(TEXT("the kit's its uses left"), Kit->GetFullness(), 0.25f, 0.001f);
	TestTrue(TEXT("a full item shows none"), Cap->GetFullness() < 0.0f);
	TestTrue(TEXT("nor does one with no units"), Dagger->GetFullness() < 0.0f);

	Window.DoubleClick(BagIid);
	TestTrue(TEXT("the incomplete bag's double-click asks for a target"), Window.TargetedUse->IsArmed());
	Window.TargetedUse->Cancel();
	TestEqual(TEXT("and has sent nothing yet"), Window.Sent.Num(), 0);

	// The server's refusals, in plain words.
	Window.DoubleClick(KitIid);
	FAcTargetedUseTestAccess::WorldClick(*Window.TargetedUse, PlayerIid);
	if (!TestEqual(TEXT("the kit used on the player"), Window.Sent.Num(), 1))
	{
		return false;
	}
	FAcUiInventoryOperationResult Full = Answer(Window.Sent[0], AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_SERVER_REFUSED);
	Full.SourceIid = KitIid;
	Full.TargetIid = PlayerIid;
	Full.NativeError = 0x04FF;
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Full);
	TestEqual(TEXT("at full health, centre-screen"), Window.Line(), FString(TEXT("You're already at full health.")));
	TestTrue(TEXT("not in the footer"), Window.Footer().IsEmpty());
	TestFalse(TEXT("and the use is over at once"), Window.TargetedUse->IsBusy());
	FAcTargetedUseTestAccess::EndTrailingClick(*Window.TargetedUse);
	Window.DoubleClick(KitIid);
	Window.Click(DaggerIid);
	if (!TestEqual(TEXT("the kit used on the dagger"), Window.Sent.Num(), 2))
	{
		return false;
	}
	FAcUiInventoryOperationResult Rejected = Answer(Window.Sent[1], AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_NATIVE_REJECTED);
	Rejected.SourceIid = KitIid;
	Rejected.TargetIid = DaggerIid;
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Rejected);
	TestEqual(TEXT("the client's refusal"), Window.Line(), FString(TEXT("Those don't combine.")));

	// F6b: the game showed its own line for the refusal ("Re is already at full health!"): no copy of ours.
	FAcTargetedUseTestAccess::EndTrailingClick(*Window.TargetedUse);
	Window.DoubleClick(KitIid);
	TestEqual(TEXT("target mode asked for a target"), Window.Line(), FString(TEXT("Choose a target for the Handy Healing Kit.")));
	FAcTargetedUseTestAccess::WorldClick(*Window.TargetedUse, PlayerIid);
	if (!TestEqual(TEXT("the kit used on the player again"), Window.Sent.Num(), 3))
	{
		return false;
	}
	TestEqual(TEXT("and no longer asks once it has one"), Window.Line(), FString(TEXT("Those don't combine.")));
	FAcUiInventoryOperationResult Shown = Answer(Window.Sent[2], AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_SERVER_REFUSED);
	Shown.SourceIid = KitIid;
	Shown.TargetIid = PlayerIid;
	Shown.NativeError = 0x04FF;
	Shown.Flags |= AC_INVENTORY_RESULT_GAME_SCREEN_TEXT;
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Shown);
	TestEqual(TEXT("the game's own line stands alone: nothing of ours after it"), Window.Line(),
		FString(TEXT("Those don't combine.")));
	TestFalse(TEXT("and the use is over"), Window.TargetedUse->IsBusy());

	// A refusal with no code and no line of the game's reads plainly.
	FAcTargetedUseTestAccess::EndTrailingClick(*Window.TargetedUse);
	Window.DoubleClick(KitIid);
	FAcTargetedUseTestAccess::WorldClick(*Window.TargetedUse, PlayerIid);
	if (!TestEqual(TEXT("and once more"), Window.Sent.Num(), 4))
	{
		return false;
	}
	FAcUiInventoryOperationResult NoCode = Answer(Window.Sent[3], AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_SERVER_REFUSED);
	NoCode.SourceIid = KitIid;
	NoCode.TargetIid = PlayerIid;
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, NoCode);
	TestEqual(TEXT("no code, no line of the game's"), Window.Line(), FString(TEXT("That had no effect.")));
	TestTrue(TEXT("and the footer stays the Inventory's"), Window.Footer().IsEmpty());
	return true;
}

// A double-click on a salvage bag sends nothing and asks for a target; a click on another item sends one
// use of the bag on it and leaves target mode; the pick's own second click is no Use of the target. A
// click on the bag itself (the arming double-click's trailing click) is no target. An item that needs no
// target is still used at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseDoubleClickThenTargetTest,
	"Mattekar.UI.TargetedUse.DoubleClickThenTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseDoubleClickThenTargetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out target mode checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this) || !TestTrue(TEXT("the bag's slot takes a double-click"), Window.DoubleClick(BagIid)))
	{
		return false;
	}
	TestEqual(TEXT("the double-click sends nothing"), Window.Sent.Num(), 0);
	TestTrue(TEXT("and arms target mode with the bag"), Window.TargetedUse->IsArmed() &&
		Window.TargetedUse->GetSourceIid() == BagIid);
	TestEqual(TEXT("the line asks for a target"), Window.Line(), FString(TEXT("Choose a target for the Salvaged Iron.")));
	TestTrue(TEXT("not the footer"), Window.Footer().IsEmpty());
	Window.Click(BagIid);
	TestTrue(TEXT("a click on the bag itself picks nothing"), Window.TargetedUse->IsArmed() && Window.Sent.Num() == 0);
	Window.Click(DaggerIid);
	if (!TestEqual(TEXT("a click on the dagger sends one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the bag used on the dagger"), IsUseOn(Window.Sent[0], BagIid, DaggerIid));
	TestFalse(TEXT("target mode is over"), Window.TargetedUse->IsArmed());
	TestTrue(TEXT("and neither the line nor the footer asks any more"), Window.Line().IsEmpty() && Window.Footer().IsEmpty());
	TestNotEqual(TEXT("the dagger is not selected by the pick"), Window.Inventory->GetSelectedItemIid(), DaggerIid);
	Window.DoubleClick(DaggerIid);
	TestEqual(TEXT("the pick's own second click uses nothing"), Window.Sent.Num(), 1);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	TestFalse(TEXT("the use is done"), Window.TargetedUse->IsBusy());
	FAcTargetedUseTestAccess::EndTrailingClick(*Window.TargetedUse);
	Window.DoubleClick(CapIid);
	TestTrue(TEXT("a cap needs no target: the double-click is the client's Use"), Window.Sent.Num() == 2 &&
		Window.Sent[1].Action == AC_INVENTORY_ACTION_USE && Window.Sent[1].SourceIid == static_cast<uint32>(CapIid));
	TestFalse(TEXT("and arms nothing"), Window.TargetedUse->IsArmed());
	return true;
}

// #8272: with target mode armed, a click in the pack column picks the pack as the target, as an item click does: it
// neither opens the pack nor makes it the game's selection.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUsePackColumnTargetTest,
	"Mattekar.UI.TargetedUse.PackColumnTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUsePackColumnTargetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out target mode checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 PackTargetIid = 0x80000210;
	TArray<FAcUiInventoryItem> WithPack = Items();
	WithPack.Add(MakePack(PackTargetIid, TEXT("Sack"), 5));
	Publish(Window.Model(), WithPack);
	Window.Paint();
	TArray<TPair<uint32, uint32>> Selected;
	FAcInventoryDomainTestAccess::RecordObjectCommands(*Window.Domain, Selected);
	const int64 OpenBefore = Window.Inventory->GetSelectedContainerIid();
	if (!TestTrue(TEXT("the bag arms target mode"), Window.DoubleClick(BagIid) && Window.TargetedUse->IsArmed()))
	{
		return false;
	}
	UAcUiItemSlot* Pack = Find<UAcUiItemSlot>(*Window.Inventory, TEXT("InventoryPack1"));
	if (!TestNotNull(TEXT("the sack is in the pack column"), Pack))
	{
		return false;
	}
	Pack->OnSlotClicked().Broadcast(*Pack, Pack->GetPayload());
	TestTrue(TEXT("the click uses the bag on the sack"), Window.Sent.Num() == 1 && IsUseOn(Window.Sent[0], BagIid, PackTargetIid));
	TestEqual(TEXT("it does not open the sack"), Window.Inventory->GetSelectedContainerIid(), OpenBefore);
	TestEqual(TEXT("nor select it in game"), Selected.Num(), 0);
	return true;
}

// #2613: a double-click puts on or takes off before it aims, as retail's ItemHolder_DetermineUseResult decides
// (2 for an item the player wears, 3 for an unworn caster) before the useability's targeted bits are read. A
// wand with a spell double-clicked in the pack is the client's Use (it wields it); worn, on the paper doll, the
// client's Use too (it takes it off), never target mode. An item that is not worn and needs a target still
// aims, and the item menu's Use of the worn wand still aims its spell.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseDoubleClickWearsBeforeAimingTest,
	"Mattekar.UI.TargetedUse.DoubleClickWearsBeforeAiming",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseDoubleClickWearsBeforeAimingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out double-click checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 PackWandIid = 0x80000206;
	constexpr int64 WornWandIid = 0x80000207;
	// A wand whose spell takes a target (targeted useability bits), a caster (ITEM_TYPE 0x8000), held.
	constexpr int32 WandUseability = 0x00200008;
	constexpr int64 CasterType = 0x8000;
	constexpr int64 Held = 0x01000000;
	TArray<FAcUiInventoryItem> Owned = Items();
	FAcUiInventoryItem PackWand = Usable(PackWandIid, TEXT("Wand of Flame"), 5, WandUseability, CasterType);
	PackWand.ValidWieldLocations = Held;
	FAcUiInventoryItem WornWand = Usable(WornWandIid, TEXT("Staff of Frost"), 0, WandUseability, CasterType);
	WornWand.ValidWieldLocations = Held;
	WornWand.CurrentWieldLocation = Held;
	WornWand.bWielded = true;
	Owned.Add(PackWand);
	Owned.Add(WornWand);
	Publish(Window.Model(), MoveTemp(Owned));
	Window.Paint();

	if (!TestTrue(TEXT("the pack wand's slot takes a double-click"), Window.DoubleClick(PackWandIid)) ||
		!TestEqual(TEXT("one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the client's Use of the pack wand (it wields it)"), Window.Sent[0].Action == AC_INVENTORY_ACTION_USE &&
		Window.Sent[0].SourceIid == static_cast<uint32>(PackWandIid));
	TestFalse(TEXT("its spell does not aim"), Window.TargetedUse->IsArmed());
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));

	UAcInventoryItemWidget* WeaponPlace = Find<UAcInventoryItemWidget>(*Window.Inventory, TEXT("InventoryDollWeapon"));
	UAcUiItemSlot* WeaponTile = WeaponPlace != nullptr ? WeaponPlace->GetTile() : nullptr;
	if (!TestTrue(TEXT("the worn wand's place on the doll"), WeaponTile != nullptr && WeaponPlace->GetItemIid() == WornWandIid))
	{
		return false;
	}
	WeaponTile->OnSlotDoubleClicked().Broadcast(*WeaponTile, WeaponTile->GetPayload());
	if (TestEqual(TEXT("a second request"), Window.Sent.Num(), 2))
	{
		TestTrue(TEXT("the client's Use of the worn wand (it takes it off)"), Window.Sent[1].Action == AC_INVENTORY_ACTION_USE &&
			Window.Sent[1].SourceIid == static_cast<uint32>(WornWandIid));
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	TestFalse(TEXT("its spell does not aim either"), Window.TargetedUse->IsArmed());

	Window.DoubleClick(KitIid);
	TestTrue(TEXT("a healing kit is not worn: it still aims"), Window.TargetedUse->IsArmed() &&
		Window.TargetedUse->GetSourceIid() == KitIid && Window.Sent.Num() == 2);
	Window.TargetedUse->Cancel();
	FAcTargetedUseTestAccess::EndTrailingClick(*Window.TargetedUse);
	TestTrue(TEXT("the item menu's Use of the worn wand still aims its spell"), Window.Domain->UseItem(WornWandIid) &&
		Window.TargetedUse->IsArmed() && Window.TargetedUse->GetSourceIid() == WornWandIid);
	TestEqual(TEXT("and sends nothing yet"), Window.Sent.Num(), 2);
	return true;
}

// Leaving target mode sends nothing: Escape (target mode's own Escape surface, before any window), a
// click on the world with nothing under the pointer, a press on anything that picks nothing (once its
// button is up), a right-click on an item (which opens no menu). The player is a target: the world's pick
// of them, and the paper doll's figure.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseCancelPathsTest,
	"Mattekar.UI.TargetedUse.CancelPaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseCancelPathsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out target mode checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcTargetedUseDomain& TargetedUse = *Window.TargetedUse;
	Window.DoubleClick(KitIid);
	TestTrue(TEXT("Escape leaves target mode"), TargetedUse.IsArmed() && TargetedUse.DismissForEscape() &&
		!TargetedUse.IsArmed());
	TestFalse(TEXT("and the next Escape is not target mode's"), TargetedUse.DismissForEscape());
	TestTrue(TEXT("and neither the line nor the footer asks any more"), Window.Line().IsEmpty() && Window.Footer().IsEmpty());

	Window.DoubleClick(KitIid);
	FAcTargetedUseTestAccess::WorldClick(TargetedUse, 0u);
	TestFalse(TEXT("a click on nothing in the world leaves it"), TargetedUse.IsArmed());

	Window.DoubleClick(KitIid);
	FAcTargetedUseTestAccess::Press(TargetedUse, FVector2D(1.0, 1.0));
	FAcTargetedUseTestAccess::Tick(TargetedUse, true);
	TestTrue(TEXT("a press that picked nothing waits for its release"), TargetedUse.IsArmed());
	FAcTargetedUseTestAccess::Tick(TargetedUse, false);
	TestFalse(TEXT("then leaves"), TargetedUse.IsArmed());

	Window.DoubleClick(KitIid);
	UAcUiItemSlot* Dagger = Window.Tile(DaggerIid);
	if (TestNotNull(TEXT("the dagger's slot"), Dagger))
	{
		Dagger->OnSlotRightPressed().Broadcast(*Dagger, Dagger->GetPayload(), Window.At(DaggerIid, 0.5, 0.5));
	}
	TestFalse(TEXT("a right-click on an item leaves it"), TargetedUse.IsArmed());
	TestTrue(TEXT("and opens no menu"), UAcUiContextMenu::GetOpenMenu() == nullptr);
	TestEqual(TEXT("none of these sent anything"), Window.Sent.Num(), 0);

	Window.DoubleClick(KitIid);
	FAcTargetedUseTestAccess::WorldClick(TargetedUse, PlayerIid);
	TestTrue(TEXT("the world's pick of the player uses the kit on them"), Window.Sent.Num() == 1 &&
		IsUseOn(Window.Sent[0], KitIid, PlayerIid));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));

	// #1944, #2914: the paper doll's figure, standing among its places, is the player. A press on it waits for its
	// release (the figure's own press handler sees target mode still armed and selects nothing).
	Window.DoubleClick(KitIid);
	const UWidget* FigureWidget = Find<UWidget>(*Window.Inventory, TEXT("InventoryDollFigure"));
	if (TestTrue(TEXT("the figure shows"), FigureWidget != nullptr && Window.Inventory->IsPortraitShown()))
	{
		const FGeometry& Geometry = FigureWidget->GetCachedGeometry();
		const FVector2D Centre = Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5);
		TestTrue(TEXT("its middle is the figure"), Window.Inventory->IsOverDollFigure(Centre));
		FAcTargetedUseTestAccess::Press(TargetedUse, Centre);
		FAcTargetedUseTestAccess::Tick(TargetedUse, true);
		TestEqual(TEXT("a press on the figure waits for its release"), Window.Sent.Num(), 1);
		FAcTargetedUseTestAccess::Tick(TargetedUse, false);
		TestTrue(TEXT("whose release uses the kit on the player"), Window.Sent.Num() == 2 &&
			IsUseOn(Window.Sent[1], KitIid, PlayerIid));
		if (Window.Sent.Num() == 2)
		{
			FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
		}
	}
	// Retail's figure is its drag mask alone: the doll's ground beside it (left of it, under the neck's place) is not.
	const UWidget* Canvas = Find<UWidget>(*Window.Inventory, TEXT("InventoryDollCanvas"));
	if (TestNotNull(TEXT("the doll's canvas"), Canvas))
	{
		const FVector2D Beside = Canvas->GetCachedGeometry().LocalToAbsolute(FVector2D(39.0, 10.0));
		TestFalse(TEXT("the ground beside the figure is not the figure"), Window.Inventory->IsOverDollFigure(Beside));
	}
	return true;
}

// A Protected or Favorite item is asked about first (Keep sends nothing). The client's question about a
// running use is asked in the Inventory's prompt, in its own words, and answered: no by Escape and by
// closing the window. A question no request of ours asked is answered no at once, and asks nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseQuestionsTest,
	"Mattekar.UI.TargetedUse.ProtectedAndClientQuestion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseQuestionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	namespace InvParts = AcInventoryWidgetParts;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out target mode checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcTargetedUseDomain& TargetedUse = *Window.TargetedUse;
	UAcUiConfirmation* Prompt = Window.Prompt();
	if (!TestNotNull(TEXT("the Inventory's prompt"), Prompt))
	{
		return false;
	}
	Window.Model().SetProtected(CharmIid, true);
	Window.DoubleClick(BagIid);
	Window.Click(CharmIid);
	TestEqual(TEXT("a protected target is asked about first"), Window.PromptKey(), InvParts::TargetUseForcePromptKey);
	TestEqual(TEXT("in the player's words"), Prompt->GetQuestion().ToString(),
		FString(TEXT("The Lucky Charm is protected. Use the Salvaged Iron on it anyway?")));
	TestTrue(TEXT("Destructive, with Keep"), Prompt->GetConfirmButton() != nullptr &&
		Prompt->GetConfirmButton()->GetRole() == EAcUiButtonRole::Destructive && Prompt->GetCancelButton() != nullptr &&
		Prompt->GetCancelButton()->GetLabel().ToString() == TEXT("Keep"));
	TestEqual(TEXT("nothing is sent yet"), Window.Sent.Num(), 0);
	TestFalse(TEXT("while it asks, no other item is used (an item shortcut)"), Window.Domain->UseItem(CapIid));
	TestEqual(TEXT("so nothing is sent"), Window.Sent.Num(), 0);
	Prompt->Dismiss();
	TestTrue(TEXT("Keep sends nothing"), Window.Sent.Num() == 0 && !TargetedUse.IsBusy());

	Window.DoubleClick(BagIid);
	Window.Click(CharmIid);
	Prompt->Confirm();
	if (!TestTrue(TEXT("Use anyway sends the use"), Window.Sent.Num() == 1 && IsUseOn(Window.Sent[0], BagIid, CharmIid)))
	{
		return false;
	}
	FAcTargetedUseTestAccess::Confirmation(TargetedUse, Window.Question(0, 7u, TEXT("The Lucky Charm will be destroyed.")));
	TestEqual(TEXT("the client's question is asked in the prompt"), Window.PromptKey(), InvParts::TargetUseQuestionPromptKey);
	TestEqual(TEXT("in its own words"), Prompt->GetQuestion().ToString(), FString(TEXT("The Lucky Charm will be destroyed.")));
	TestEqual(TEXT("Escape answers it no"), Window.Inventory->DismissForEscape() ? 1 : 0, 1);
	TestTrue(TEXT("to the client"), Window.Responses.Num() == 1 && Window.Responses[0].Key == 7u && !Window.Responses[0].Value);

	FAcTargetedUseTestAccess::Confirmation(TargetedUse, Window.Question(0, 8u, TEXT("Again?")));
	Window.Inventory->SetInventoryOpen(false);
	TestTrue(TEXT("closing the window answers it no"), Window.Responses.Num() == 2 && Window.Responses[1].Key == 8u &&
		!Window.Responses[1].Value);
	Window.Inventory->SetInventoryOpen(true);

	FAcCraftingConfirmationState Silent = Window.Question(0, 9u, TEXT(""));
	FAcTargetedUseTestAccess::Confirmation(TargetedUse, Silent);
	TestEqual(TEXT("the client's local warning, which has no text, says what it warns of"),
		Prompt->GetQuestion().ToString(),
		FString(TEXT("Use the Salvaged Iron on the Lucky Charm? The Lucky Charm may be changed or destroyed.")));
	Window.bRefuseAnswers = true;
	Prompt->Confirm();
	TestTrue(TEXT("an answer the bridge doesn't take is asked again"), Window.Responses.Num() == 3 &&
		Window.PromptKey() == InvParts::TargetUseQuestionPromptKey);
	TestEqual(TEXT("and the line says so"), Window.Line(), FString(TEXT("The game didn't take that answer. Try again.")));
	Window.bRefuseAnswers = false;
	Prompt->Confirm();
	TestTrue(TEXT("Use answers it yes"), Window.Responses.Num() == 4 && Window.Responses[3].Key == 9u &&
		Window.Responses[3].Value && Window.PromptKey() == NAME_None);

	FAcCraftingConfirmationState Orphan = Window.Question(0, 10u, TEXT("Whose?"));
	Orphan.RequestId += 99u;
	FAcTargetedUseTestAccess::Confirmation(TargetedUse, Orphan);
	TestTrue(TEXT("a question no request of ours asked is answered no"), Window.Responses.Num() == 5 &&
		Window.Responses[4].Key == 10u && !Window.Responses[4].Value);
	TestEqual(TEXT("and asks nothing"), Window.PromptKey(), NAME_None);
	FAcTargetedUseTestAccess::Confirmation(TargetedUse, Window.Question(0, 11u, TEXT("Still waiting?")));
	TargetedUse.WithdrawInventoryClientQuestion();
	Window.Inventory->SetInventoryOpen(false);
	TestTrue(TEXT("closing Inventory after detaching its footer leaves the question unanswered"),
		Window.PromptKey() == NAME_None && Window.Responses.Num() == 5 && TargetedUse.HasActiveClientQuestion());
	Window.Inventory->SetInventoryOpen(true);
	FAcTargetedUseTestAccess::RefreshQuestion(TargetedUse);
	TestEqual(TEXT("returning to Inventory shows the same question"), Prompt->GetQuestion().ToString(),
		FString(TEXT("Still waiting?")));
	Prompt->Confirm();
	TestTrue(TEXT("the restored prompt still answers the original generation"),
		Window.Responses.Num() == 6 && Window.Responses[5].Key == 11u && Window.Responses[5].Value);

	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	TestFalse(TEXT("the use is done"), TargetedUse.IsBusy());

	// The Protected question ends with its context: here the bag leaves the pack while it asks.
	Window.DoubleClick(BagIid);
	Window.Click(CharmIid);
	TestEqual(TEXT("asked again"), Window.PromptKey(), InvParts::TargetUseForcePromptKey);
	TArray<FAcUiInventoryItem> WithoutBag = Items();
	WithoutBag.RemoveAt(0);
	Publish(Window.Model(), WithoutBag);
	FAcFrameContextV2 Context;
	Context.bInWorld = true;
	Context.PlayerGuid = PlayerIid;
	TargetedUse.TickDomain(Context, 0.0f);
	TestTrue(TEXT("the bag gone, the question is withdrawn and nothing is sent"), !TargetedUse.IsBusy() &&
		Window.PromptKey() == NAME_None && Window.Sent.Num() == 1);
	return true;
}

// #5403: Original View's emulated modes host retail's UI on UE's own input, so an armed target mode survives their tick;
// inside retail's own frame (Original View not hosted) the client has the input, and target mode leaves.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseHostedOriginalViewTest,
	"Mattekar.UI.TargetedUse.HostedOriginalView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseHostedOriginalViewTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out target mode checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcTargetedUseDomain& TargetedUse = *Window.TargetedUse;
	FAcFrameContextV2 Context;
	Context.bInWorld = true;
	Context.PlayerGuid = PlayerIid;
	Window.DoubleClick(KitIid);
	FAcTargetedUseTestAccess::SetPresentation(TargetedUse, EAcLegacyViewMode::Original, true);
	TargetedUse.TickDomain(Context, 0.0f);
	TestTrue(TEXT("the kit's target mode survives a tick while retail's UI is hosted"), TargetedUse.IsArmed() &&
		TargetedUse.GetSourceIid() == KitIid);
	FAcTargetedUseTestAccess::SetPresentation(TargetedUse, EAcLegacyViewMode::Original, false);
	TargetedUse.TickDomain(Context, 0.0f);
	TestFalse(TEXT("inside retail's own frame it leaves"), TargetedUse.IsArmed());
	TestEqual(TEXT("and sends nothing"), Window.Sent.Num(), 0);
	return true;
}

// #6481: while Original View hosts retail's UI the Inventory is the player's. Retail asks nothing about a Protected
// target (the marks' question is Mattekar's, in a footer Original View does not show), and the client's question about
// the running use is retail's own dialog: neither opens the Inventory.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseOriginalViewKeepsInventoryTest,
	"Mattekar.UI.TargetedUse.OriginalViewKeepsInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseOriginalViewKeepsInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out target mode checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcTargetedUseDomain& TargetedUse = *Window.TargetedUse;
	FAcTargetedUseTestAccess::SetPresentation(TargetedUse, EAcLegacyViewMode::Original, true);
	Window.Model().SetProtected(CharmIid, true);
	Window.DoubleClick(BagIid);
	Window.Click(CharmIid);
	TestEqual(TEXT("a protected target is not asked about"), Window.PromptKey(), NAME_None);
	if (!TestTrue(TEXT("the use is sent at once, as retail's"), Window.Sent.Num() == 1 &&
		IsUseOn(Window.Sent[0], BagIid, CharmIid)))
	{
		return false;
	}
	Window.Inventory->SetInventoryOpen(false);
	FAcTargetedUseTestAccess::Confirmation(TargetedUse, Window.Question(0, 7u, TEXT("The Lucky Charm will be destroyed.")));
	TestFalse(TEXT("the client's question leaves the closed Inventory closed"), Window.Inventory->IsInventoryOpen());
	TestTrue(TEXT("and stays to be answered"), TargetedUse.HasActiveClientQuestion() && Window.Responses.IsEmpty());
	return true;
}

// #5403: the toolbar's Use and Examine with nothing selected arm USE and EXAMINE (ClientUISystem::UseObject(0),
// ExamineObject(0)). The next pick is examined, or used: the player's own item through the Inventory (a kit then aims in
// turn), a world object as a use of it. Neither prints a line; any press that picks nothing leaves them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseUseAndExamineModesTest,
	"Mattekar.UI.TargetedUse.UseAndExamineModes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseUseAndExamineModesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTargetedUseTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out target mode checks are skipped"));
		return true;
	}
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcTargetedUseDomain& TargetedUse = *Window.TargetedUse;
	constexpr uint32 DoorIid = 0x7A000001u;
	FAcFrameContextV2 Context;
	Context.bInWorld = true;
	Context.PlayerGuid = PlayerIid;

	TestTrue(TEXT("Examine arms with no item"), TargetedUse.BeginPick(EAcTargetMode::Examine) && TargetedUse.IsArmed() &&
		TargetedUse.GetSourceIid() == 0);
	TestTrue(TEXT("and prints no line"), Window.Line().IsEmpty());
	TargetedUse.TickDomain(Context, 0.0f);
	TestTrue(TEXT("with no item to lose, a tick keeps it"), TargetedUse.IsArmed());
	FAcTargetedUseTestAccess::WorldClick(TargetedUse, DoorIid);
	TestTrue(TEXT("a world pick is examined"), Window.Commands.Num() == 1 &&
		Window.Commands[0].Key == static_cast<uint32>(AC_USE_VERB_EXAMINE) && Window.Commands[0].Value == DoorIid);
	TestFalse(TEXT("and the mode is over"), TargetedUse.IsArmed());

	FAcTargetedUseTestAccess::EndTrailingClick(TargetedUse);
	TargetedUse.BeginPick(EAcTargetMode::Use);
	FAcTargetedUseTestAccess::WorldClick(TargetedUse, DoorIid);
	TestTrue(TEXT("Use uses a world pick"), Window.Commands.Num() == 2 &&
		Window.Commands[1].Key == static_cast<uint32>(AC_USE_VERB_USE) && Window.Commands[1].Value == DoorIid);

	FAcTargetedUseTestAccess::EndTrailingClick(TargetedUse);
	TargetedUse.BeginPick(EAcTargetMode::Use);
	Window.Click(DaggerIid);
	if (!TestEqual(TEXT("an owned pick is used through the Inventory"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("as the client's Use of it"), Window.Sent[0].Action == AC_INVENTORY_ACTION_USE &&
		Window.Sent[0].SourceIid == static_cast<uint32>(DaggerIid));
	TestNotEqual(TEXT("and the pick selects nothing"), Window.Inventory->GetSelectedItemIid(), DaggerIid);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));

	FAcTargetedUseTestAccess::EndTrailingClick(TargetedUse);
	TargetedUse.BeginPick(EAcTargetMode::Use);
	Window.Click(KitIid);
	TestTrue(TEXT("a kit picked for Use aims in turn"), TargetedUse.IsArmed() && TargetedUse.GetSourceIid() == KitIid &&
		Window.Sent.Num() == 1);
	TestEqual(TEXT("asking for its target"), Window.Line(), FString(TEXT("Choose a target for the Handy Healing Kit.")));
	TestTrue(TEXT("Examine replaces the waiting kit"), TargetedUse.BeginPick(EAcTargetMode::Examine) &&
		TargetedUse.IsArmed() && TargetedUse.GetSourceIid() == 0);

	FAcTargetedUseTestAccess::Press(TargetedUse, FVector2D(1.0, 1.0));
	FAcTargetedUseTestAccess::Tick(TargetedUse, false);
	TestFalse(TEXT("a press that picked nothing leaves it"), TargetedUse.IsArmed());
	TargetedUse.BeginPick(EAcTargetMode::Use);
	FAcTargetedUseTestAccess::Press(TargetedUse, FVector2D(1.0, 1.0), false);
	FAcTargetedUseTestAccess::Tick(TargetedUse, false);
	TestFalse(TEXT("so does a right press"), TargetedUse.IsArmed());
	TestTrue(TEXT("neither sent anything"), Window.Commands.Num() == 2 && Window.Sent.Num() == 1);
	return true;
}

// #9506: an item used from a gamepad's trigger set waits for its target with no pointer to pick one. Its buttons then
// choose it, and none of them goes on to do what it does otherwise: open, loot, attack.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseGamepadTest, "Mattekar.UI.TargetedUse.Gamepad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseGamepadTest::RunTest(const FString&)
{
	using namespace AcTargetedUseTests;
	using Access = FAcBridgeInputTestAccess;
	constexpr uint32 Friend = 0x50000777;
	constexpr uint32 Corpse = 0x80000777;
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey X = EKeys::Gamepad_FaceButton_Left;
	const FKey RB = EKeys::Gamepad_RightShoulder;
	FScopedGamepadSwitch Switch(true);
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcTargetedUseDomain& Aim = *Window.TargetedUse;
	FAcTargetedUseTestAccess::SetAimTargets(Aim, {Friend, static_cast<uint32>(PlayerIid)});
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->ApplyCommittedBindings(Player);
	const auto Press = [Input](const FKey& Key)
	{
		const bool bTaken = Access::PressForAim(*Input, Key);
		Input->GetGamepadCursor().Release(Key);
		return bTaken;
	};
	const auto Finish = [&Window, Input]()
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
		Access::EndSecondPress(*Input);
	};

	Access::SetAim(*Input, Aim, 0);
	TestTrue(TEXT("with nothing waiting every button is its own"), !Press(A) && !Press(B) && !Press(X) && !Press(RB));
	TestTrue(TEXT("the kit waits for its target"), Aim.Begin(KitIid));
	TestTrue(TEXT("the use button is taken with no target"), Press(A));
	TestTrue(TEXT("and only says so"), Aim.IsArmed() && Window.Sent.IsEmpty() &&
		Window.Line() == TEXT("Choose a target for the Handy Healing Kit first."));
	Access::SetAim(*Input, Aim, Corpse);
	TestTrue(TEXT("nor does it touch a corpse that is selected"), Press(A) && Aim.IsArmed() && Window.Sent.IsEmpty());
	TestTrue(TEXT("whose line offers no such use"), Aim.DescribeGamepadAim(Corpse).Press.IsEmpty());
	Aim.DescribeRefusedPress().Act();
	TestTrue(TEXT("nor an item in a window that is no target"), Aim.IsArmed() && Window.Sent.IsEmpty() &&
		Window.Line() == TEXT("Choose a target for the Handy Healing Kit first."));
	TestTrue(TEXT("the target buttons are taken"), Press(RB) && Aim.IsArmed());
	TestFalse(TEXT("moving, the camera and the windows are not"), Press(EKeys::Gamepad_DPad_Right) ||
		Press(EKeys::Gamepad_FaceButton_Top) || Press(EKeys::Gamepad_RightThumbstick));
	TestTrue(TEXT("cancel leaves target mode"), Press(B) && !Aim.IsArmed() && Window.Sent.IsEmpty());
	TestFalse(TEXT("once"), Press(B));

	Aim.Begin(KitIid);
	TestTrue(TEXT("the line offers the player"), Aim.DescribeGamepadAim(0).bTakesPlayer);
	TestTrue(TEXT("whose button uses the kit on them"), Press(X) && !Aim.IsArmed() && Window.Sent.Num() == 1 &&
		IsUseOn(Window.Sent[0], KitIid, PlayerIid));
	TestTrue(TEXT("a quick second press is no attack, nor the use button a use"), Press(X) && Press(A));
	Finish();
	TestTrue(TEXT("later ones are"), !Press(X) && !Press(A));

	Access::SetAim(*Input, Aim, Friend);
	Aim.Begin(KitIid);
	TestEqual(TEXT("a target that fits is offered the kit"), Aim.DescribeGamepadAim(Friend).Press.ToString(),
		FString(TEXT("Use Handy Healing Kit on Target")));
	TestTrue(TEXT("and the use button uses the kit on it"), Press(A) && Window.Sent.Num() == 2 &&
		IsUseOn(Window.Sent[1], KitIid, Friend));
	Finish();

	FAcTargetedUseTestAccess::SetAimTargets(Aim, {});
	Aim.Begin(BagIid);
	const UAcTargetedUseDomain::FGamepadAim Bag = Aim.DescribeGamepadAim(Friend);
	TestTrue(TEXT("a salvage bag is for the player's own things"), !Bag.bTakesPlayer && !Bag.bTakesWorld && Bag.Press.IsEmpty());
	TestTrue(TEXT("the button for the player says no"), Press(X) && Aim.IsArmed() && Window.Sent.Num() == 2 &&
		Window.Line() == TEXT("You can't use the Salvaged Iron on yourself."));

	Access::SetInWorld(*Input, false);
	TestFalse(TEXT("out of the world nothing is taken"), Press(A));
	Access::SetInWorld(*Input, true);
	Switch.Set(false);
	Access::FollowGamepadSwitch(*Input);
	TestTrue(TEXT("nor with the switch off"), !Press(A) && !Press(X) && !Press(B) && Aim.IsArmed());
	return true;
}

// #9506: someone is targeted, items are worn and used, and one is given, all from a gamepad: the target in the world is
// never lost to an item. With nobody targeted the item's Give waits for someone, and the pad comes back to the windows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTargetedUseGamepadGiveTest, "Mattekar.UI.TargetedUse.GamepadGive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTargetedUseGamepadGiveTest::RunTest(const FString&)
{
	using namespace AcTargetedUseTests;
	using Access = FAcBridgeInputTestAccess;
	constexpr uint32 Collector = 0x70000777;
	constexpr uint32 Monster = 0x80000778;
	constexpr int64 PyrealIid = 0x80000206;
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	FScopedGamepadSwitch Switch(true);
	FTargetWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Owned = Items();
	Owned.Add(MakeItem(PyrealIid, TEXT("Pyreal"), PlayerIid, 5, 40));
	Publish(Window.Model(), Owned);
	UAcTargetedUseDomain& Aim = *Window.TargetedUse;
	FAcTargetedUseTestAccess::SetAimTargets(Aim, {Collector});
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->ApplyCommittedBindings(Player);
	Access::SetPlaced(*Input, {Collector, Monster, static_cast<uint32>(PlayerIid)});
	FAcInventoryDomainTestAccess::SetGamepad(*Window.Domain, *Input, [](int64 Iid) { return Iid == Collector; });
	const auto Target = [this, &Window, &Aim, Input](uint32 Iid, const TCHAR* Name)
	{
		Access::SetAim(*Input, Aim, Iid);
		FAcUiSelection Selection;
		Selection.bValid = true;
		Selection.bHasTarget = Iid != 0;
		Selection.SelectedIid = Iid;
		Selection.Name = Name;
		FAcUiModelTestAccess::SetSelection(FAcInventoryDomainTestAccess::UiModel(*Window.Domain), Selection);
	};
	const auto Send = [Input](uint32 Verb, int64 Iid)
	{
		Input->SendObjectCommand(Verb, static_cast<uint32>(Iid));
		return Input->GetGamepadAimTarget();
	};
	const auto Label = [&Window](int64 Iid)
	{
		return Window.Inventory->ItemActionLabel(Iid, EAcInventoryItemAction::Give).ToString();
	};
	const auto Finish = [&Window, Input]()
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
		Access::EndSecondPress(*Input);
	};
	const auto IsGift = [](const FAcInventoryOperationRequest& Request, int64 Iid)
	{
		return Request.Action == AC_INVENTORY_ACTION_GIVE && Request.SourceIid == static_cast<uint32>(Iid) &&
			Request.TargetIid == Collector;
	};

	// The mouse picks items as retail does, and its menu reads as it did.
	Access::DeviceTracker(*Input).NoteKey(EKeys::LeftMouseButton);
	Target(Collector, TEXT("Collector"));
	TestEqual(TEXT("the mouse selects the item"), Send(AC_USE_VERB_SELECT, CapIid), static_cast<uint32>(CapIid));
	TestEqual(TEXT("its Give"), Label(CapIid), FString(TEXT("Give to Your Target")));

	Access::DeviceTracker(*Input).NoteKey(A);
	Target(Collector, TEXT("Collector"));
	TestTrue(TEXT("the pad's target outlasts selecting, wearing, using and inspecting items"),
		Send(AC_USE_VERB_SELECT, CapIid) == Collector && Send(AC_USE_VERB_USE, CapIid) == Collector &&
		Send(AC_USE_VERB_USE, CharmIid) == Collector && Send(AC_USE_VERB_EXAMINE, CharmIid) == Collector);
	TestEqual(TEXT("a new one in the world replaces it"), Send(AC_USE_VERB_SELECT, Monster), Monster);
	TestEqual(TEXT("so does the player"), Send(AC_USE_VERB_SELECT, PlayerIid), static_cast<uint32>(PlayerIid));
	Target(Collector, TEXT("Collector"));
	TestEqual(TEXT("and it can be let go"), Send(AC_USE_VERB_SELECT, 0), 0u);
	Target(0, TEXT(""));
	TestEqual(TEXT("with none, the item is selected"), Send(AC_USE_VERB_SELECT, CapIid), static_cast<uint32>(CapIid));

	Target(Collector, TEXT("Collector"));
	TArray<TPair<uint32, uint32>> Selected;
	FAcInventoryDomainTestAccess::RecordObjectCommands(*Window.Domain, Selected);
	Window.Domain->SelectOtherItem(PlayerIid);
	TestTrue(TEXT("opening the main pack chooses nobody"), Selected.IsEmpty());
	TestEqual(TEXT("the menu names who gets it"), Label(CapIid), FString(TEXT("Give to Collector")));
	TestEqual(TEXT("a stack asks how many"), Label(PyrealIid), FString(TEXT("Give Some to Collector...")));
	Window.Inventory->ExecuteItemAction(CapIid, EAcInventoryItemAction::Give);
	TestTrue(TEXT("and gives it at once"), !Aim.IsArmed() && Window.Sent.Num() == 1 && IsGift(Window.Sent[0], CapIid));
	Finish();

	// A monster is nobody to give things to.
	Target(Monster, TEXT("Drudge"));
	TestEqual(TEXT("with nobody suitable it says so"), Label(CapIid), FString(TEXT("Give to...")));
	Window.Inventory->ExecuteItemAction(CapIid, EAcInventoryItemAction::Give);
	TestTrue(TEXT("and waits for someone"), Aim.IsGiving() && Window.Sent.Num() == 1 && Window.Inventory->IsVisible());
	TestTrue(TEXT("the monster isn't offered it"), Aim.DescribeGamepadAim(Monster).Press.IsEmpty() &&
		!Aim.DescribeGamepadAim(Monster).bTakesPlayer);
	TestTrue(TEXT("nor given it"), Access::PressForAim(*Input, A) && Aim.IsGiving() && Window.Sent.Num() == 1 &&
		Window.Line() == TEXT("Choose who to give the Leather Cap to first."));
	TestTrue(TEXT("B goes back"), Access::PressForAim(*Input, B) && !Aim.IsArmed() && Window.Sent.Num() == 1);

	Window.Inventory->ExecuteItemAction(CapIid, EAcInventoryItemAction::Give);
	Target(Collector, TEXT("Collector"));
	TestEqual(TEXT("the line names who gets it"), Aim.DescribeGamepadAim(Collector).Press.ToString(), FString(TEXT("Give Leather Cap to Collector")));
	Target(Collector, TEXT("Collector of Drudge Charms and Other Trophies"));
	TestEqual(TEXT("two long names would run wide"), Aim.DescribeGamepadAim(Collector).Press.ToString(),
		FString(TEXT("Give to Collector of Drudge Charms and Other Trophies")));
	Target(Collector, TEXT("Collector"));
	TestTrue(TEXT("A gives it"), Access::PressForAim(*Input, A) && !Aim.IsArmed() && Window.Sent.Num() == 2 &&
		IsGift(Window.Sent[1], CapIid));
	Finish();
	TestEqual(TEXT("the target stays for the next"), Label(CharmIid), FString(TEXT("Give to Collector")));

	Target(0, TEXT(""));
	Window.Inventory->ExecuteItemAction(PyrealIid, EAcInventoryItemAction::Give);
	Target(Collector, TEXT("Collector"));
	TestTrue(TEXT("a stack asks how many once someone is chosen"), Access::PressForAim(*Input, A) && !Aim.IsArmed() &&
		Window.Sent.Num() == 2 && Window.Prompt()->IsPending());
	TestTrue(TEXT("which a quick second press doesn't answer"), Access::PressForAim(*Input, A) && Window.Prompt()->IsPending());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
