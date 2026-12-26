#include "AcItemShortcutSlotWidget.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalInventoryDragOperation.h"
#include "AcGamepadItemAsk.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryTestAccess.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeReaderTestAccess.h"
#include "AcItemShortcut.h"
#include "AcItemShortcutDomain.h"
#include "AcItemShortcutDragOperation.h"
#include "AcTargetedUseDomain.h"
#include "AcNotificationsDomain.h"
#include "AcPresentationFrame.h"
#include "AcEditHudDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcHudResizeGripTestHelpers.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiWindowManager.h"
#include "ac_bridge_protocol.h"

#include "Engine/Texture2D.h"
#include "HAL/UnrealMemory.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Slate/SObjectWidget.h"
#include "Slate/UMGDragDropOp.h"
#include "UObject/Package.h"

// #1951: what a drag over an item shortcut slot shows. One inventory item, or another shortcut moved here,
// is accepted (retail's green plus); several items, a loot item, a retail spell slot or a drop while a
// shortcut edit runs are refused, as their drops are; anything else shows nothing.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutDropVerdictTest,
	"Mattekar.UI.ItemShortcut.DropVerdict",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutDropVerdictTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcItemShortcutSlotState Empty;
	Empty.Index = 3;
	FAcItemShortcutSlotState Holding;
	Holding.Index = 4;
	Holding.Kind = AC_ITEM_SHORTCUT_ITEM;
	Holding.ObjectIid = 0x80003001u;
	FAcItemShortcutSlotState Spell;
	Spell.Index = 5;
	Spell.Kind = AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL;

	UAcInventoryDragOperation* One = NewObject<UAcInventoryDragOperation>(GetTransientPackage());
	One->PrimaryIid = 0x80003002;
	One->SourceIids = {0x80003002};
	UAcInventoryDragOperation* Several = NewObject<UAcInventoryDragOperation>(GetTransientPackage());
	Several->PrimaryIid = 0x80003002;
	Several->SourceIids = {0x80003002, 0x80003003};
	UAcItemShortcutDragOperation* Moved = NewObject<UAcItemShortcutDragOperation>(GetTransientPackage());
	Moved->SourceSlotIndex = 4;
	Moved->ObjectIid = Holding.ObjectIid;
	UAcItemShortcutDragOperation* Moved2 = NewObject<UAcItemShortcutDragOperation>(GetTransientPackage());
	Moved2->SourceSlotIndex = 6;
	Moved2->ObjectIid = 0x80003005u;
	UAcExternalInventoryDragOperation* Loot = NewObject<UAcExternalInventoryDragOperation>(GetTransientPackage());
	Loot->SourceIid = 0x80003004;
	UDragDropOperation* Other = NewObject<UDragDropOperation>(GetTransientPackage());
	const auto Owned = [](uint32 Iid) { return Iid != 0u; };
	// The player no longer holds the dragged item (0x80003002), or the item the target slot shows (0x80003001).
	const auto DraggedGone = [](uint32 Iid) { return Iid != 0x80003002u; };
	const auto TargetGone = [](uint32 Iid) { return Iid != 0x80003001u; };

	TestEqual(TEXT("one item onto an empty slot"), AcItemShortcutDropVerdict(Empty, 3, One, false, Owned), EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("one item onto a slot holding another"), AcItemShortcutDropVerdict(Holding, 4, One, false, Owned),
		EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("a shortcut moved to another slot"), AcItemShortcutDropVerdict(Empty, 3, Moved, false, Owned),
		EAcUiItemSlotDrop::Accept);

	TestEqual(TEXT("several items"), AcItemShortcutDropVerdict(Empty, 3, Several, false, Owned), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("an item onto a spell slot"), AcItemShortcutDropVerdict(Spell, 5, One, false, Owned), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a shortcut onto a spell slot"), AcItemShortcutDropVerdict(Spell, 5, Moved, false, Owned),
		EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("an item while an edit runs"), AcItemShortcutDropVerdict(Empty, 3, One, true, Owned), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a shortcut while an edit runs"), AcItemShortcutDropVerdict(Empty, 3, Moved, true, Owned),
		EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a loot item"), AcItemShortcutDropVerdict(Empty, 3, Loot, false, Owned), EAcUiItemSlotDrop::Reject);

	TestEqual(TEXT("an item no longer the player's"), AcItemShortcutDropVerdict(Empty, 3, One, false, DraggedGone),
		EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a shortcut onto a slot whose item is gone"), AcItemShortcutDropVerdict(Holding, 4, Moved2, false, TargetGone),
		EAcUiItemSlotDrop::Reject);

	TestEqual(TEXT("a shortcut onto another slot showing the same item while an edit runs"),
		AcItemShortcutDropVerdict(Holding, 6, Moved, true, Owned), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("and with none running (a no-op)"), AcItemShortcutDropVerdict(Holding, 6, Moved, false, Owned),
		EAcUiItemSlotDrop::None);
	TestEqual(TEXT("a shortcut over its own slot"), AcItemShortcutDropVerdict(Holding, 4, Moved, false, Owned),
		EAcUiItemSlotDrop::None);
	TestEqual(TEXT("a drag that is not an item's"), AcItemShortcutDropVerdict(Empty, 3, Other, false, Owned), EAcUiItemSlotDrop::None);
	TestEqual(TEXT("no drag"), AcItemShortcutDropVerdict(Empty, 3, nullptr, false, Owned), EAcUiItemSlotDrop::None);
	TestEqual(TEXT("slot 0, retail's first shortcut (#2585), takes an item"), AcItemShortcutDropVerdict(Empty, 0, One, false, Owned),
		EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("a slot widget with no slot"), AcItemShortcutDropVerdict(Empty, INDEX_NONE, One, false, Owned),
		EAcUiItemSlotDrop::None);
	return true;
}

/** Poses the domain's snapshot and request in flight as the bridge would leave them. */
class FAcItemShortcutDomainTestAccess
{
public:
	static void SeedSnapshot(UAcItemShortcutDomain& Domain, int32 SpellSlotIndex)
	{
		Domain.State.bValid = true;
		Domain.State.bComplete = true;
		Domain.State.Slots.SetNum(static_cast<int32>(AC_ITEM_SHORTCUT_SLOT_COUNT));
		for (int32 Index = 0; Index < Domain.State.Slots.Num(); ++Index)
		{
			Domain.State.Slots[Index].Index = static_cast<uint32>(Index);
		}
		Domain.State.Slots[SpellSlotIndex].Kind = AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL;
	}

	static void SeedPendingRequest(UAcItemShortcutDomain& Domain, int32 SlotIndex, uint64 RequestId)
	{
		Domain.PendingRequestId = RequestId;
		Domain.PendingSlotIndex = SlotIndex;
	}

	static void Answer(UAcItemShortcutDomain& Domain, uint64 RequestId, uint32 TerminalState, uint32 ErrorCode = 0u)
	{
		FAcItemShortcutResultState Result;
		Result.RequestId = RequestId;
		Result.Action = AC_ITEM_SHORTCUT_ACTION_ASSIGN;
		Result.TerminalState = TerminalState;
		Result.ErrorCode = ErrorCode;
		Domain.HandleResult(Result);
	}

	/** Requests go to Sent (accepted) instead of the bridge's mailbox. */
	static void CaptureRequests(UAcItemShortcutDomain& Domain, TArray<FAcItemShortcutRequest>& Sent)
	{
		Domain.SubmitOverride = [&Sent](const FAcItemShortcutRequest& Request)
		{
			Sent.Add(Request);
			return true;
		};
	}

	/** The bridge's answer to a request that took slot SlotIndex from Before to After, at Generation. */
	static void AnswerChange(UAcItemShortcutDomain& Domain, const FAcItemShortcutRequest& Request, uint32 TerminalState,
		uint32 Before, uint32 After, uint64 Generation, uint32 ErrorCode = 0u)
	{
		FAcItemShortcutResultState Result;
		Result.RequestId = Request.RequestId;
		Result.Action = Request.Action;
		Result.SlotIndex = Request.SlotIndex;
		Result.ObjectIid = Request.ObjectIid;
		Result.TerminalState = TerminalState;
		Result.ErrorCode = ErrorCode;
		Result.BeforeObjectIid = Before;
		Result.AfterObjectIid = After;
		Result.ObservedGeneration = Generation;
		Domain.HandleResult(Result);
	}

	static void SetGeneration(UAcItemShortcutDomain& Domain, uint64 Generation) { Domain.State.Generation = Generation; }

	/** The bridge publishes State, as the subsystem hands each read snapshot over. */
	static void ShowSnapshot(UAcItemShortcutDomain& Domain, FAcItemShortcutState State)
	{
		Domain.HandleSnapshot(MoveTemp(State));
	}

	/** The Inventory domain the bar reads its items (and their art) from, as Initialize connects it. */
	static void ConnectInventory(UAcItemShortcutDomain& Domain, UAcInventoryDomain* Inventory)
	{
		Domain.ConnectInventory(Inventory);
	}

	/** The bar is built and shows Domain, as EnsureWidget leaves it. */
	static void ShowBar(UAcItemShortcutDomain& Domain, UAcItemShortcutWidget& Bar)
	{
		Domain.Widget = &Bar;
		Bar.SetDomain(&Domain);
	}

	static void SetSlotItem(UAcItemShortcutDomain& Domain, int32 SlotIndex, uint32 Iid)
	{
		Domain.State.Slots[SlotIndex].Kind = Iid != 0u ? AC_ITEM_SHORTCUT_ITEM : AC_ITEM_SHORTCUT_EMPTY;
		Domain.State.Slots[SlotIndex].ObjectIid = Iid;
	}

	/** The bridge publishes its snapshot again at Generation, slot SlotIndex now holding Iid (0: empty). */
	static void Publish(UAcItemShortcutDomain& Domain, uint64 Generation, int32 SlotIndex, uint32 Iid)
	{
		FAcItemShortcutState Next = Domain.State;
		Next.Generation = Generation;
		Next.Slots[SlotIndex].Kind = Iid != 0u ? AC_ITEM_SHORTCUT_ITEM : AC_ITEM_SHORTCUT_EMPTY;
		Next.Slots[SlotIndex].ObjectIid = Iid;
		Domain.HandleSnapshot(MoveTemp(Next));
	}

	/** The bridge's mailbox reads idle while bIdle is true. */
	static void MailboxIdleWhile(UAcItemShortcutDomain& Domain, const bool& bIdle)
	{
		Domain.MailboxIdleOverride = [&bIdle]() { return bIdle; };
	}

	/** A frame with nothing new to read: the held edit looks at the mailbox again. */
	static void Frame(UAcItemShortcutDomain& Domain)
	{
		Domain.CheckOperationTimeouts();
		Domain.DispatchHeldEdit();
	}

	/** The held edit's wait for the mailbox has run out. */
	static void ExpireHeldWait(UAcItemShortcutDomain& Domain)
	{
		Domain.HeldDeadline = 1.0;
		Domain.CheckOperationTimeouts();
	}

	/** The settling wait's deadline passes now. */
	static void ExpireSnapshotWait(UAcItemShortcutDomain& Domain)
	{
		Domain.AwaitDeadline = 1.0;
		Domain.CheckOperationTimeouts();
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutSelfTargetTest,
	"Mattekar.UI.ItemShortcut.MainPackTargetsSelf",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutSelfTargetTest::RunTest(const FString&)
{
	using namespace AcInventoryWidgetTests;
	constexpr uint32 KitIid = 0x80003003u;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiInventoryItem Kit = MakeItem(KitIid, TEXT("Healing Kit"), PlayerIid, 0);
	Kit.Useability = 0x00080008;
	Publish(Window.Model(), {Kit});
	UAcTargetedUseDomain* TargetedUse = NewObject<UAcTargetedUseDomain>(Window.Domain);
	TargetedUse->ConnectForTesting(*Window.Domain);
	ON_SCOPE_EXIT { TargetedUse->Deinitialize(); };

	UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>();
	FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, Window.Domain);
	ON_SCOPE_EXIT { FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, nullptr); };
	TArray<FAcItemShortcutRequest> Edits;
	FAcItemShortcutDomainTestAccess::CaptureRequests(*Shortcuts, Edits);
	FAcItemShortcutDomainTestAccess::SeedSnapshot(*Shortcuts, 5);
	TestTrue(TEXT("assigning the main pack requests a normal item shortcut"), Shortcuts->AssignItem(1, PlayerIid));
	if (TestEqual(TEXT("one shortcut edit"), Edits.Num(), 1))
	{
		TestEqual(TEXT("the edit uses the local player object ID"), Edits[0].ObjectIid, PlayerIid);
		TestEqual(TEXT("the edit uses the existing assign action"), Edits[0].Action,
			static_cast<uint32>(AC_ITEM_SHORTCUT_ACTION_ASSIGN));
	}

	FAcItemShortcutState Snapshot = Shortcuts->GetState();
	Snapshot.PlayerIid = PlayerIid;
	Snapshot.Slots[0].Kind = AC_ITEM_SHORTCUT_ITEM;
	Snapshot.Slots[0].ObjectIid = KitIid;
	Snapshot.Slots[0].Flags = AC_ITEM_SHORTCUT_FLAG_AVAILABLE;
	Snapshot.Slots[1].Kind = AC_ITEM_SHORTCUT_ITEM;
	Snapshot.Slots[1].ObjectIid = PlayerIid;
	Snapshot.Slots[1].Flags = AC_ITEM_SHORTCUT_FLAG_AVAILABLE;
	FAcItemShortcutDomainTestAccess::ShowSnapshot(*Shortcuts, MoveTemp(Snapshot));
	TestTrue(TEXT("the kit shortcut arms a use-on-target"), Shortcuts->UseSlot(0) && TargetedUse->IsArmed());
	TestTrue(TEXT("the main pack shortcut supplies the target"), Shortcuts->UseSlot(1));
	if (TestEqual(TEXT("one inventory operation"), Window.Sent.Num(), 1))
	{
		TestEqual(TEXT("the action uses the kit on a target"), Window.Sent[0].Action,
			static_cast<uint32>(AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET));
		TestEqual(TEXT("the source is the kit"), Window.Sent[0].SourceIid, KitIid);
		TestEqual(TEXT("the target is the player"), Window.Sent[0].TargetIid, PlayerIid);
	}
	return true;
}

// #9506: with a gamepad an item goes on a slot by the buttons that will use it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutGamepadAskTest, "Mattekar.UI.ItemShortcut.PutOnAGamepadButton",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutGamepadAskTest::RunTest(const FString&)
{
	using namespace AcInventoryWidgetTests;
	using ESet = EAcGamepadCrossSet;
	constexpr uint32 KitIid = 0x80003003u;
	constexpr uint32 KeyIid = 0x80003004u;
	constexpr int32 SpellSlot = 5;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), {MakeItem(KitIid, TEXT("Healing Kit"), PlayerIid, 0), MakeItem(KeyIid, TEXT("Old Key"), PlayerIid, 1)});
	UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>();
	FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, Window.Domain);
	ON_SCOPE_EXIT { FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, nullptr); };
	TArray<FAcItemShortcutRequest> Edits;
	FAcItemShortcutDomainTestAccess::CaptureRequests(*Shortcuts, Edits);
	FAcItemShortcutDomainTestAccess::SeedSnapshot(*Shortcuts, SpellSlot);
	FAcItemShortcutDomainTestAccess::SetSlotItem(*Shortcuts, 9, KeyIid);

	FAcGamepadItemAsk Ask;
	Ask.Start(KitIid, TEXT("Healing Kit"), ESet::Left);
	TestTrue(TEXT("the first eight show until a trigger is held"), Ask.FindShownSet(ESet::None) == ESet::Left &&
		Ask.FindShownSet(ESet::Right) == ESet::Right);
	TestFalse(TEXT("a slot with a spell is not offered"), FAcGamepadItemAsk::IsOffered(ESet::Left, SpellSlot, *Shortcuts));
	TestFalse(TEXT("nor one the bar has not"), FAcGamepadItemAsk::IsOffered(ESet::Both, 2, *Shortcuts));
	Ask.Press({ESet::Left, SpellSlot}, *Shortcuts, 100.0);
	Ask.Press({ESet::Both, 2}, *Shortcuts, 100.0);
	TestTrue(TEXT("and pressing them does nothing"), Edits.IsEmpty() && !Ask.IsAnswered());
	Ask.Press({ESet::Right, 1}, *Shortcuts, 100.0);
	TestTrue(TEXT("a used one gives way"), Edits.Num() == 1 && Edits[0].SlotIndex == 9u && Edits[0].ObjectIid == KitIid &&
		Edits[0].Action == static_cast<uint32>(AC_ITEM_SHORTCUT_ACTION_ASSIGN));
	TestEqual(TEXT("and its item is named"), Ask.GetNote().ToString(), TEXT("Replaces Old Key"));
	TestTrue(TEXT("which shows for a moment, with its own set"), Ask.IsAnswered() && !Ask.IsOver(101.0) && Ask.IsOver(102.0) &&
		Ask.FindShownSet(ESet::None) == ESet::Right);
	Ask.Press({ESet::Left, 0}, *Shortcuts, 100.5);
	TestEqual(TEXT("one answer is all"), Edits.Num(), 1);

	Ask.Start(KeyIid, TEXT("Old Key"), ESet::Left);
	Ask.Press({ESet::Right, 1}, *Shortcuts, 100.0);
	TestTrue(TEXT("on its own button nothing is sent"), Ask.IsAnswered() && Edits.Num() == 1);
	Ask.Start(KitIid, TEXT("Healing Kit"), ESet::Left);
	Ask.Press({ESet::None, FAcGamepadCrosses::Cancel}, *Shortcuts, 100.0);
	TestTrue(TEXT("Cancel sends nothing"), Ask.IsOver(100.0) && !Ask.IsAnswered() && Edits.Num() == 1);
	return true;
}

// P4-4 (#2217): the bar has no footer, so a refusal or an interruption is one centre-screen Warning in the
// player's words, and an edit that lands, or is under way, says nothing (its slot shows it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutNotificationsTest,
	"Mattekar.UI.ItemShortcut.Notifications",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutNotificationsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>(GetTransientPackage());
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
	Shortcuts->SetNotificationsForTesting(Notifications);
	int32 Posted = 0;
	Notifications->OnPosted().AddLambda([&Posted](const FText&) { ++Posted; });
	auto Newest = [Notifications]() -> const FAcNotificationLine*
	{
		const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
		return Lines.IsEmpty() ? nullptr : &Lines[0];
	};
	FAcItemShortcutDomainTestAccess::SeedSnapshot(*Shortcuts, 2);

	TestFalse(TEXT("a retail spell shortcut takes no item"), Shortcuts->AssignItem(2, 0x80003002u));
	const FAcNotificationLine* Line = Newest();
	TestEqual(TEXT("its refusal is posted once"), Posted, 1);
	TestTrue(TEXT("as a Warning, in the player's words"), Line && Line->Severity == EAcNotificationSeverity::Warning &&
		Line->Text.ToString() == TEXT("That is a spell shortcut. It can't be changed here."));
	TestEqual(TEXT("and kept as the last report (the MCP message)"), Shortcuts->GetLastReport().ToString(),
		FString(TEXT("That is a spell shortcut. It can't be changed here.")));

	TestFalse(TEXT("nor does a shortcut moved onto it"), Shortcuts->MoveOrSwapSlot(1, 2));
	TestEqual(TEXT("which says so once too"), Posted, 2);

	FAcItemShortcutDomainTestAccess::SeedPendingRequest(*Shortcuts, 1, 7u);
	TestTrue(TEXT("an edit in flight shows on its slot (the pending fade), not in words"),
		Shortcuts->IsSlotEditPending(1) && !Shortcuts->IsSlotEditPending(3) && Posted == 2);
	TestTrue(TEXT("a second edit meanwhile waits behind it, saying nothing (#2230)"),
		Shortcuts->RemoveSlot(3) && Posted == 2 && Shortcuts->IsSlotEditPending(3));
	TestFalse(TEXT("a third is refused"), Shortcuts->RemoveSlot(4));
	Line = Newest();
	TestTrue(TEXT("once, saying to wait"), Posted == 3 && Line &&
		Line->Text.ToString() == TEXT("Wait for your last shortcut change."));

	// The held removal then finds its slot empty, which is nothing to do and nothing to say.
	FAcItemShortcutDomainTestAccess::Answer(*Shortcuts, 7u, AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED);
	TestTrue(TEXT("an edit that lands posts nothing"), Posted == 3 && !Shortcuts->IsEditPending());
	FAcItemShortcutDomainTestAccess::SeedPendingRequest(*Shortcuts, 1, 8u);
	FAcItemShortcutDomainTestAccess::Answer(*Shortcuts, 8u, AC_ITEM_SHORTCUT_TERMINAL_REJECTED, 5u);
	Line = Newest();
	TestTrue(TEXT("one the client refused says so, without its error code"), Posted == 4 && Line &&
		Line->Text.ToString() == TEXT("Couldn't change that shortcut."));

	FAcItemShortcutDomainTestAccess::SeedPendingRequest(*Shortcuts, 1, 9u);
	FAcFrameContextV2 Frame;
	Frame.BridgeEpoch = 1u;
	Frame.PlayerGuid = 0x50000016u;
	Shortcuts->TickDomain(Frame, 0.0f);
	TestEqual(TEXT("a frame of the same epoch posts nothing"), Posted, 4);
	Frame.BridgeEpoch = 2u;
	Shortcuts->TickDomain(Frame, 0.0f);
	Line = Newest();
	TestTrue(TEXT("a new epoch interrupts the edit in flight, posted once"), Posted == 5 && Line &&
		Line->Text.ToString() == TEXT("Your shortcut change was interrupted.") && !Shortcuts->IsEditPending());
	Shortcuts->TickDomain(Frame, 0.0f);
	Frame.BridgeEpoch = 3u;
	Shortcuts->TickDomain(Frame, 0.0f);
	TestEqual(TEXT("and another epoch with nothing in flight posts nothing"), Posted, 5);
	return true;
}

namespace AcItemShortcutQueueTests
{
	constexpr uint32 FirstIid = 0x80003003u;
	constexpr uint32 SecondIid = 0x80003004u;

	/** A shortcut domain whose snapshot is generation 5 with items on slots 3 and 4, sending into Sent. */
	struct FBar
	{
		UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>(GetTransientPackage());
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
		TArray<FAcItemShortcutRequest> Sent;
		int32 Posted = 0;

		FBar()
		{
			Shortcuts->SetNotificationsForTesting(Notifications);
			Notifications->OnPosted().AddLambda([this](const FText&) { ++Posted; });
			FAcItemShortcutDomainTestAccess::SeedSnapshot(*Shortcuts, 2);
			FAcItemShortcutDomainTestAccess::SetGeneration(*Shortcuts, 5u);
			FAcItemShortcutDomainTestAccess::SetSlotItem(*Shortcuts, 3, FirstIid);
			FAcItemShortcutDomainTestAccess::SetSlotItem(*Shortcuts, 4, SecondIid);
			FAcItemShortcutDomainTestAccess::CaptureRequests(*Shortcuts, Sent);
		}
	};
}

// #2230: two edits back to back (a second drop, or tooling, before the first has landed) both apply. The second
// waits behind the first and goes with the generation the first produced; nothing is refused or said.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutBackToBackTest,
	"Mattekar.UI.ItemShortcut.BackToBackEditsBothApply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutBackToBackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemShortcutQueueTests;
	FBar Bar;
	UAcItemShortcutDomain& Shortcuts = *Bar.Shortcuts;
	TestTrue(TEXT("the first edit is taken"), Shortcuts.RemoveSlot(3));
	TestTrue(TEXT("the second, in the same frame, is taken too"), Shortcuts.RemoveSlot(4));
	if (!TestEqual(TEXT("only the first is sent"), Bar.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the first goes with the snapshot's generation"),
		Bar.Sent[0].SlotIndex == 3u && Bar.Sent[0].ExpectedGeneration == 5u);
	TestTrue(TEXT("both slots show their edit pending"), Shortcuts.IsSlotEditPending(3) && Shortcuts.IsSlotEditPending(4));

	FAcItemShortcutDomainTestAccess::AnswerChange(Shortcuts, Bar.Sent[0], AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED, FirstIid,
		0u, 5u);
	TestEqual(TEXT("the first lands: the second still waits for its snapshot"), Bar.Sent.Num(), 1);
	FAcItemShortcutDomainTestAccess::Publish(Shortcuts, 6u, 3, 0u);
	if (!TestEqual(TEXT("the snapshot comes: the second is sent"), Bar.Sent.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("with the new generation"), Bar.Sent[1].SlotIndex == 4u && Bar.Sent[1].ExpectedGeneration == 6u &&
		Bar.Sent[1].Action == AC_ITEM_SHORTCUT_ACTION_REMOVE);
	FAcItemShortcutDomainTestAccess::AnswerChange(Shortcuts, Bar.Sent[1], AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED, SecondIid,
		0u, 6u);
	FAcItemShortcutDomainTestAccess::Publish(Shortcuts, 7u, 4, 0u);
	TestTrue(TEXT("both applied and nothing is under way"), Shortcuts.GetState().Slots[3].Kind == AC_ITEM_SHORTCUT_EMPTY &&
		Shortcuts.GetState().Slots[4].Kind == AC_ITEM_SHORTCUT_EMPTY && !Shortcuts.IsEditPending());
	TestEqual(TEXT("and nothing was said"), Bar.Posted, 0);
	return true;
}

// #2230, the cause: the bridge answers an edit before it publishes the snapshot the edit changed, so an edit made
// after the answer and before that snapshot would carry the replaced generation and be refused as stale. It is
// held until a snapshot past that generation is read (a republish at the same generation is not enough); a
// no-op answer releases at once; and a snapshot that never comes ends the wait at the deadline.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutAwaitSnapshotTest,
	"Mattekar.UI.ItemShortcut.EditWaitsForItsSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutAwaitSnapshotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemShortcutQueueTests;
	{
		FBar Bar;
		UAcItemShortcutDomain& Shortcuts = *Bar.Shortcuts;
		Shortcuts.RemoveSlot(3);
		if (!TestEqual(TEXT("the first edit is sent"), Bar.Sent.Num(), 1))
		{
			return false;
		}
		FAcItemShortcutDomainTestAccess::AnswerChange(Shortcuts, Bar.Sent[0], AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED, FirstIid,
			0u, 5u);
		TestTrue(TEXT("answered, its slot settles until its snapshot"), Shortcuts.IsEditPending() &&
			Shortcuts.IsSlotEditPending(3));
		TestTrue(TEXT("an edit now is taken"), Shortcuts.RemoveSlot(4));
		TestEqual(TEXT("but not sent with the replaced generation"), Bar.Sent.Num(), 1);
		FAcItemShortcutDomainTestAccess::Publish(Shortcuts, 5u, 3, FirstIid);
		TestEqual(TEXT("a republish at that generation does not release it"), Bar.Sent.Num(), 1);
		FAcItemShortcutDomainTestAccess::Publish(Shortcuts, 6u, 3, 0u);
		TestTrue(TEXT("the changed snapshot does, with its generation"), Bar.Sent.Num() == 2 &&
			Bar.Sent[1].ExpectedGeneration == 6u);
		TestEqual(TEXT("nothing was said"), Bar.Posted, 0);
	}
	{
		FBar Bar;
		UAcItemShortcutDomain& Shortcuts = *Bar.Shortcuts;
		Shortcuts.RemoveSlot(3);
		FAcItemShortcutDomainTestAccess::AnswerChange(Shortcuts, Bar.Sent[0], AC_ITEM_SHORTCUT_TERMINAL_REJECTED, FirstIid,
			FirstIid, 5u, AC_ITEM_SHORTCUT_ERROR_NATIVE_REJECTED);
		TestFalse(TEXT("an answer that changed nothing has no snapshot to wait for"), Shortcuts.IsEditPending());
		Shortcuts.RemoveSlot(4);
		TestTrue(TEXT("the next edit goes at once"), Bar.Sent.Num() == 2 && Bar.Sent[1].ExpectedGeneration == 5u);
	}
	{
		FBar Bar;
		UAcItemShortcutDomain& Shortcuts = *Bar.Shortcuts;
		Shortcuts.RemoveSlot(3);
		FAcItemShortcutDomainTestAccess::AnswerChange(Shortcuts, Bar.Sent[0], AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED, FirstIid,
			0u, 5u);
		Shortcuts.RemoveSlot(4);
		FAcItemShortcutDomainTestAccess::ExpireSnapshotWait(Shortcuts);
		TestTrue(TEXT("past the deadline the wait ends and the held edit goes"), Bar.Sent.Num() == 2 &&
			!Shortcuts.IsSlotEditPending(3));
	}
	return true;
}

// #2230, found live: the bridge clears an answered request's mailbox only on its next tick, so an edit made right
// after the answer (and its snapshot) found the mailbox busy and was refused ("Your shortcuts can't be changed right
// now."). It waits for the mailbox instead, and is given up, as before, only if the mailbox never comes free.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutAwaitMailboxTest,
	"Mattekar.UI.ItemShortcut.EditWaitsForTheMailbox",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutAwaitMailboxTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemShortcutQueueTests;
	{
		FBar Bar;
		UAcItemShortcutDomain& Shortcuts = *Bar.Shortcuts;
		bool bIdle = false;
		FAcItemShortcutDomainTestAccess::MailboxIdleWhile(Shortcuts, bIdle);
		TestTrue(TEXT("an edit while the mailbox is still busy is taken"), Shortcuts.RemoveSlot(4));
		TestTrue(TEXT("held, not sent or refused"), Bar.Sent.Num() == 0 && Bar.Posted == 0 &&
			Shortcuts.IsSlotEditPending(4));
		FAcItemShortcutDomainTestAccess::Frame(Shortcuts);
		TestEqual(TEXT("a frame with the mailbox busy sends nothing"), Bar.Sent.Num(), 0);
		bIdle = true;
		FAcItemShortcutDomainTestAccess::Frame(Shortcuts);
		TestTrue(TEXT("the bridge frees it: the edit goes"), Bar.Sent.Num() == 1 && Bar.Sent[0].SlotIndex == 4u &&
			Bar.Posted == 0);
	}
	{
		FBar Bar;
		UAcItemShortcutDomain& Shortcuts = *Bar.Shortcuts;
		bool bIdle = false;
		FAcItemShortcutDomainTestAccess::MailboxIdleWhile(Shortcuts, bIdle);
		Shortcuts.RemoveSlot(4);
		FAcItemShortcutDomainTestAccess::ExpireHeldWait(Shortcuts);
		TestTrue(TEXT("a mailbox that never comes free gives the edit up, saying so once"), Bar.Sent.Num() == 0 &&
			Bar.Posted == 1 && !Shortcuts.IsEditPending() &&
			Shortcuts.GetLastReport().ToString() == TEXT("Your shortcuts can't be changed right now."));
	}
	return true;
}

// #2525, found live: at login the bar fills from the snapshot before the item's art is built (Classic icons come
// from the runtime icon corpus, built on demand), so the slot shows the missing-art "!". The build committing
// only refreshed the Inventory's own windows, so the "!" stuck until a drag rebuilt the slot. The art arriving
// now repaints the slot, with nothing else changing (no snapshot, no inventory change, no drag).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutLateIconTest,
	"Mattekar.UI.ItemShortcut.IconArrivingAfterTheShortcutShows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutLateIconTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr uint32 PotionIid = 0x80003010u;
	constexpr uint32 PotionIconDid = 0x06001A2Bu;
	constexpr int32 SlotIndex = 3;

	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Inventory = NewObject<UAcInventoryDomain>(GetTransientPackage());
	FAcUiInventoryItem Potion = MakeItem(PotionIid, TEXT("Healing Draught"), PlayerIid, 0);
	Potion.BaseIconDid = PotionIconDid;
	Publish(FAcInventoryDomainTestAccess::EnsureModel(*Inventory), {Potion});
	FAcInventoryDomainTestAccess::IconPending(*Inventory, PotionIconDid);

	UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>(GetTransientPackage());
	FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, Inventory);
	FAcItemShortcutDomainTestAccess::SeedSnapshot(*Shortcuts, 2);
	FAcItemShortcutDomainTestAccess::SetSlotItem(*Shortcuts, SlotIndex, PotionIid);

	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcItemShortcutWidget* Bar = CreateWidget<UAcItemShortcutWidget>(Viewport.World, UAcItemShortcutWidget::StaticClass());
	if (!TestNotNull(TEXT("the bar is created"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, nullptr);
		Bar->RemoveFromParent();
	};
	WindowManager->Present(Bar);
	FAcItemShortcutDomainTestAccess::ShowBar(*Shortcuts, *Bar);

	const UAcItemShortcutSlotWidget* SlotWidget =
		Cast<UAcItemShortcutSlotWidget>(Bar->WidgetTree->FindWidget(*FString::Printf(TEXT("ItemShortcut%d"), SlotIndex + 1)));
	const UAcUiItemSlot* Tile = SlotWidget != nullptr
		? Cast<UAcUiItemSlot>(SlotWidget->WidgetTree->FindWidget(TEXT("Slot"))) : nullptr;
	if (!TestNotNull(TEXT("the shortcut's slot is built"), Tile))
	{
		return false;
	}
	TestTrue(TEXT("before its art is built the slot shows the item with the missing-art mark"),
		!Tile->IsEmpty() && Tile->GetArt().bMissingBase && Tile->GetArt().Base == nullptr);

	UTexture2D* PotionArt = UTexture2D::CreateTransient(4, 4);
	if (!TestNotNull(TEXT("the item's art is made"), PotionArt))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::IconLanded(*Inventory, PotionIconDid, *PotionArt);
	TestTrue(TEXT("once it lands the slot shows it, with no drag or new snapshot"),
		Tile->GetArt().Base == PotionArt && !Tile->GetArt().bMissingBase);
	return true;
}

// #2679: an item's cooldown (Blackmoor's Favor) showed on the shortcut bar but not in the Inventory. Every item
// tile now reads its item's group from the one source, the Inventory domain's item cooldowns (v135): the shortcut
// slot, the item's grid slot, another item of the same group and a worn item of it on the paper doll all show the
// same share and seconds, an item of no group none; as the time falls they follow together, and when the group
// ends every tile clears at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutCooldownEveryTileTest,
	"Mattekar.UI.ItemShortcut.CooldownSameOnEveryItemTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutCooldownEveryTileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr uint32 FavorIid = 0x80003020u;
	constexpr uint32 SecondFavorIid = 0x80003021u;
	constexpr uint32 PlainIid = 0x80003022u;
	constexpr uint32 WornIid = 0x80003023u;
	constexpr int64 RingSlot = 0x40000;
	constexpr uint32 FavorGroup = 221u;
	constexpr int32 SlotIndex = 3;

	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiInventoryItem Favor = MakeItem(FavorIid, TEXT("Blackmoor's Favor"), PlayerIid, 0);
	Favor.CooldownId = FavorGroup;
	FAcUiInventoryItem SecondFavor = MakeItem(SecondFavorIid, TEXT("Blackmoor's Favor"), PlayerIid, 1);
	SecondFavor.CooldownId = FavorGroup;
	const FAcUiInventoryItem Plain = MakeItem(PlainIid, TEXT("Mana Stone"), PlayerIid, 2);
	FAcUiInventoryItem Worn = MakeItem(WornIid, TEXT("Signet of the Favored"), PlayerIid, 0);
	Worn.bWielded = true;
	Worn.ValidWieldLocations = RingSlot;
	Worn.CurrentWieldLocation = RingSlot;
	Worn.CooldownId = FavorGroup;
	Publish(Window.Model(), {Favor, SecondFavor, Plain, Worn});
	Window.Paint();

	UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>(GetTransientPackage());
	FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, Window.Domain);
	FAcItemShortcutDomainTestAccess::SeedSnapshot(*Shortcuts, 2);
	FAcItemShortcutState Bridge;
	Bridge.bValid = true;
	Bridge.bComplete = true;
	Bridge.Slots.SetNum(static_cast<int32>(AC_ITEM_SHORTCUT_SLOT_COUNT));
	for (int32 Index = 0; Index < Bridge.Slots.Num(); ++Index)
	{
		Bridge.Slots[Index].Index = static_cast<uint32>(Index);
	}
	// The slot carries no cooldown group, as native publishes it (#7100): the bar reads the item's own group, and
	// never paints from the slot's own (possibly stale) copy.
	FAcItemShortcutSlotState& Held = Bridge.Slots[SlotIndex];
	Held.Kind = AC_ITEM_SHORTCUT_ITEM;
	Held.ObjectIid = FavorIid;
	Held.Flags = AC_ITEM_SHORTCUT_FLAG_OCCUPIED | AC_ITEM_SHORTCUT_FLAG_AVAILABLE;

	UAcItemShortcutWidget* Bar = CreateWidget<UAcItemShortcutWidget>(Window.Viewport.World, UAcItemShortcutWidget::StaticClass());
	if (!TestNotNull(TEXT("the bar is created"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, nullptr);
		Bar->RemoveFromParent();
	};
	Window.WindowManager->Present(Bar);
	FAcItemShortcutDomainTestAccess::ShowBar(*Shortcuts, *Bar);
	FAcItemShortcutDomainTestAccess::ShowSnapshot(*Shortcuts, MoveTemp(Bridge));

	const UAcItemShortcutSlotWidget* SlotWidget =
		Cast<UAcItemShortcutSlotWidget>(Bar->WidgetTree->FindWidget(*FString::Printf(TEXT("ItemShortcut%d"), SlotIndex + 1)));
	const UAcUiItemSlot* ShortcutTile = SlotWidget != nullptr
		? Cast<UAcUiItemSlot>(SlotWidget->WidgetTree->FindWidget(TEXT("Slot"))) : nullptr;
	const UAcInventoryItemWidget* FavorWidget = Window.Slot(FavorIid);
	const UAcInventoryItemWidget* SecondWidget = Window.Slot(SecondFavorIid);
	const UAcInventoryItemWidget* PlainWidget = Window.Slot(PlainIid);
	const UAcInventoryItemWidget* DollWidget = nullptr;
	for (const TObjectPtr<UAcInventoryItemWidget>& Place : FAcInventoryWidgetTestAccess::Doll(*Window.Inventory))
	{
		if (Place != nullptr && Place->GetItemIid() == WornIid)
		{
			DollWidget = Place;
		}
	}
	if (!TestNotNull(TEXT("the shortcut's slot is built"), ShortcutTile) ||
		!TestNotNull(TEXT("the item's grid slot is shown"), FavorWidget) ||
		!TestNotNull(TEXT("the second item of the group is shown"), SecondWidget) ||
		!TestNotNull(TEXT("the item of no group is shown"), PlainWidget) ||
		!TestNotNull(TEXT("the worn item is on the paper doll"), DollWidget))
	{
		return false;
	}
	const UAcUiItemSlot* FavorTile = FavorWidget->GetTile();
	const UAcUiItemSlot* SecondTile = SecondWidget->GetTile();
	const UAcUiItemSlot* PlainTile = PlainWidget->GetTile();
	const UAcUiItemSlot* DollTile = DollWidget->GetTile();
	TestTrue(TEXT("before the group runs no tile shows a cooldown"), ShortcutTile->GetCooldownRatio() == 0.0f &&
		FavorTile->GetCooldownRatio() == 0.0f && DollTile->GetCooldownRatio() == 0.0f);

	const auto Running = [](float Remaining)
	{
		FAcItemCooldownsState State;
		State.bValid = true;
		State.PlayerIid = PlayerIid;
		State.Cooldowns.Add({FavorGroup, 30.0f, Remaining});
		return State;
	};
	FAcInventoryDomainTestAccess::SetItemCooldowns(*Window.Domain, Running(12.5f));
	const float Expected = 12.5f / 30.0f;
	TestTrue(FString::Printf(TEXT("the shortcut shows the group's share left (%.3f), not its own stale copy"),
		ShortcutTile->GetCooldownRatio()), FMath::IsNearlyEqual(ShortcutTile->GetCooldownRatio(), Expected, 0.001f));
	TestEqual(TEXT("the item's grid slot shows the same share"), FavorTile->GetCooldownRatio(), ShortcutTile->GetCooldownRatio());
	TestEqual(TEXT("and the seconds left"), FavorTile->GetCooldownText().ToString(), ShortcutTile->GetCooldownText().ToString());
	TestEqual(TEXT("the seconds read 13"), ShortcutTile->GetCooldownText().ToString(), FString(TEXT("13")));
	TestEqual(TEXT("another item of the group cools down with it"), SecondTile->GetCooldownRatio(), ShortcutTile->GetCooldownRatio());
	TestEqual(TEXT("a worn item of the group, on the paper doll, too"), DollTile->GetCooldownRatio(), ShortcutTile->GetCooldownRatio());
	TestEqual(TEXT("an item of no group shows none"), PlainTile->GetCooldownRatio(), 0.0f);

	FAcInventoryDomainTestAccess::SetItemCooldowns(*Window.Domain, Running(3.0f));
	TestTrue(TEXT("as the time falls every tile follows, with no inventory change"),
		FMath::IsNearlyEqual(FavorTile->GetCooldownRatio(), 0.1f, 0.001f) &&
		FavorTile->GetCooldownRatio() == ShortcutTile->GetCooldownRatio() &&
		DollTile->GetCooldownRatio() == ShortcutTile->GetCooldownRatio());

	FAcItemCooldownsState Ended;
	Ended.bValid = true;
	Ended.PlayerIid = PlayerIid;
	FAcInventoryDomainTestAccess::SetItemCooldowns(*Window.Domain, MoveTemp(Ended));
	TestTrue(TEXT("when the group ends every tile clears together"), ShortcutTile->GetCooldownRatio() == 0.0f &&
		FavorTile->GetCooldownRatio() == 0.0f && SecondTile->GetCooldownRatio() == 0.0f &&
		DollTile->GetCooldownRatio() == 0.0f && FavorTile->GetCooldownText().IsEmpty());
	return true;
}

// #2687: a Use from the shortcut bar faded the item in the Inventory but not on the bar. Every item tile reads one
// answer, UAcUiInventoryModel::IsItemRequestPending: once the bar's Use is out the shortcut tile and the item's grid
// slot both fade, another item's do not, and when its result comes both clear together.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutPendingUseFadesEveryTileTest,
	"Mattekar.UI.ItemShortcut.PendingUseFadesEveryTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutPendingUseFadesEveryTileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr uint32 PotionIid = 0x80003030u;
	constexpr uint32 OtherIid = 0x80003031u;
	constexpr int32 SlotIndex = 2;

	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), {MakeItem(PotionIid, TEXT("Health Potion"), PlayerIid, 0),
		MakeItem(OtherIid, TEXT("Mana Stone"), PlayerIid, 1)});
	Window.Paint();

	UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>(GetTransientPackage());
	FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, Window.Domain);
	FAcItemShortcutDomainTestAccess::SeedSnapshot(*Shortcuts, 2);
	FAcItemShortcutState Bridge;
	Bridge.bValid = true;
	Bridge.bComplete = true;
	Bridge.Slots.SetNum(static_cast<int32>(AC_ITEM_SHORTCUT_SLOT_COUNT));
	for (int32 Index = 0; Index < Bridge.Slots.Num(); ++Index)
	{
		Bridge.Slots[Index].Index = static_cast<uint32>(Index);
	}
	FAcItemShortcutSlotState& Held = Bridge.Slots[SlotIndex];
	Held.Kind = AC_ITEM_SHORTCUT_ITEM;
	Held.ObjectIid = PotionIid;
	Held.Flags = AC_ITEM_SHORTCUT_FLAG_OCCUPIED | AC_ITEM_SHORTCUT_FLAG_AVAILABLE;

	UAcItemShortcutWidget* Bar = CreateWidget<UAcItemShortcutWidget>(Window.Viewport.World, UAcItemShortcutWidget::StaticClass());
	if (!TestNotNull(TEXT("the bar is created"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, nullptr);
		Bar->RemoveFromParent();
	};
	Window.WindowManager->Present(Bar);
	FAcItemShortcutDomainTestAccess::ShowBar(*Shortcuts, *Bar);
	FAcItemShortcutDomainTestAccess::ShowSnapshot(*Shortcuts, MoveTemp(Bridge));

	const UAcItemShortcutSlotWidget* SlotWidget =
		Cast<UAcItemShortcutSlotWidget>(Bar->WidgetTree->FindWidget(*FString::Printf(TEXT("ItemShortcut%d"), SlotIndex + 1)));
	const UAcUiItemSlot* ShortcutTile = SlotWidget != nullptr ? SlotWidget->GetTile() : nullptr;
	const UAcInventoryItemWidget* PotionWidget = Window.Slot(PotionIid);
	const UAcInventoryItemWidget* OtherWidget = Window.Slot(OtherIid);
	if (!TestNotNull(TEXT("the shortcut's slot is built"), ShortcutTile) ||
		!TestNotNull(TEXT("the potion's grid slot is shown"), PotionWidget) ||
		!TestNotNull(TEXT("the other item's grid slot is shown"), OtherWidget))
	{
		return false;
	}
	const UAcUiItemSlot* PotionTile = PotionWidget->GetTile();
	const UAcUiItemSlot* OtherTile = OtherWidget->GetTile();
	TestFalse(TEXT("nothing is pending at first"), ShortcutTile->IsPending() || PotionTile->IsPending() || OtherTile->IsPending());

	if (!TestTrue(TEXT("the bar's Use goes out"), Shortcuts->UseSlot(SlotIndex)) ||
		!TestEqual(TEXT("as one Use of the potion"), Window.Sent.Num(), 1))
	{
		return false;
	}
	const FAcInventoryOperationRequest Use = Window.Sent[0];
	TestTrue(TEXT("a Use of the potion"), Use.Action == AC_INVENTORY_ACTION_USE && Use.SourceIid == PotionIid);
	TestTrue(TEXT("the model says a request on the potion is out, not on the other item"),
		Window.Model().IsItemRequestPending(PotionIid) && !Window.Model().IsItemRequestPending(OtherIid));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Use, AC_INVENTORY_OPERATION_ACCEPTED));
	TestTrue(TEXT("the bridge takes it: the shortcut tile and the grid slot fade together"),
		ShortcutTile->IsPending() && PotionTile->IsPending());
	TestFalse(TEXT("the other item's slot does not"), OtherTile->IsPending());

	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Use, AC_INVENTORY_OPERATION_SUCCEEDED));
	TestFalse(TEXT("its result clears both together"), ShortcutTile->IsPending() || PotionTile->IsPending() ||
		Window.Model().IsItemRequestPending(PotionIid));
	return true;
}

// #2585: retail's first shortcut, key 1, is slot 0 -- an ordinary slot, not an inventory alias. +Rethree keeps a
// Pyreal coin stack there, slot 1 empty and arrowshafts in slots 2 and 3. The reader takes the coin stack in slot 0,
// the bar's first cell shows it under key 1's label with the arrowshafts in the third and fourth, the bar has a
// cell for each of the 18 slots, and an edit of slot 0 goes to the bridge as slot 0.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutSlotZeroTest,
	"Mattekar.UI.ItemShortcut.RetailSlotZeroIsKeyOne",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutSlotZeroTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	constexpr uint32 PyrealIid = 0x8000288Fu;
	constexpr uint32 ShaftIid = 0x80002D71u;
	constexpr uint32 OtherShaftIid = 0x80002D65u;

	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcItemShortcutSnapshot& Snapshot = Shared->item_shortcut_extension.snapshot;
	Snapshot.schema = AC_ITEM_SHORTCUT_SCHEMA;
	Snapshot.byte_size = sizeof(AcItemShortcutSnapshot);
	Snapshot.flags = AC_ITEM_SHORTCUT_SNAPSHOT_VALID | AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE;
	Snapshot.bridge_epoch = 1u;
	Snapshot.player_epoch = 1u;
	Snapshot.player_iid = PlayerIid;
	Snapshot.generation_lo = 21u;
	Snapshot.slot_count = AC_ITEM_SHORTCUT_SLOT_COUNT;
	Snapshot.occupied_count = 3u;
	for (uint32 Index = 0u; Index < AC_ITEM_SHORTCUT_SLOT_COUNT; ++Index)
	{
		Snapshot.slots[Index].index = Index;
	}
	const auto PutItem = [&Snapshot](uint32 Index, uint32 Iid)
	{
		Snapshot.slots[Index].kind = AC_ITEM_SHORTCUT_ITEM;
		Snapshot.slots[Index].object_iid = Iid;
		Snapshot.slots[Index].flags = AC_ITEM_SHORTCUT_FLAG_OCCUPIED | AC_ITEM_SHORTCUT_FLAG_AVAILABLE;
	};
	PutItem(0u, PyrealIid);
	PutItem(2u, ShaftIid);
	PutItem(3u, OtherShaftIid);
	Snapshot.seq = 2u;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 LastSeq = 0u;
	FAcItemShortcutState Read;
	if (!TestTrue(TEXT("the reader takes a coin stack in slot 0"), Reader.ReadItemShortcuts(LastSeq, Read)))
	{
		return false;
	}
	TestTrue(TEXT("slot 0 holds the Pyreals, slot 1 is empty"), Read.Slots.Num() == 18 &&
		Read.Slots[0].Kind == AC_ITEM_SHORTCUT_ITEM && Read.Slots[0].ObjectIid == PyrealIid &&
		Read.Slots[1].Kind == AC_ITEM_SHORTCUT_EMPTY && Read.Slots[2].ObjectIid == ShaftIid);

	FHudLayoutTestViewport Viewport;
	UAcInventoryDomain* Inventory = NewObject<UAcInventoryDomain>(GetTransientPackage());
	Publish(FAcInventoryDomainTestAccess::EnsureModel(*Inventory), {
		MakeItem(PyrealIid, TEXT("Pyreals"), PlayerIid, 0, 250),
		MakeItem(ShaftIid, TEXT("Wrapped Bundle of Arrowshafts"), PlayerIid, 1, 8),
		MakeItem(OtherShaftIid, TEXT("Wrapped Bundle of Arrowshafts"), PlayerIid, 2, 8)});
	UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>(GetTransientPackage());
	FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, Inventory);
	TArray<FAcItemShortcutRequest> Sent;
	FAcItemShortcutDomainTestAccess::CaptureRequests(*Shortcuts, Sent);
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcItemShortcutWidget* Bar = CreateWidget<UAcItemShortcutWidget>(Viewport.World, UAcItemShortcutWidget::StaticClass());
	if (!TestNotNull(TEXT("the bar is created"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		FAcItemShortcutDomainTestAccess::ConnectInventory(*Shortcuts, nullptr);
		Bar->RemoveFromParent();
	};
	WindowManager->Present(Bar);
	FAcItemShortcutDomainTestAccess::ShowBar(*Shortcuts, *Bar);
	FAcItemShortcutDomainTestAccess::ShowSnapshot(*Shortcuts, Read);
	TArray<FText> Keys;
	for (int32 Number = 1; Number <= 9; ++Number)
	{
		Keys.Add(FText::FromString(FString::Printf(TEXT("Ctrl+%d"), Number)));
	}
	Bar->SetHotkeyLabels(Keys);

	const auto Cell = [Bar](int32 Number) -> const UAcItemShortcutSlotWidget*
	{
		return Cast<UAcItemShortcutSlotWidget>(Bar->WidgetTree->FindWidget(*FString::Printf(TEXT("ItemShortcut%d"), Number)));
	};
	const UAcItemShortcutSlotWidget* First = Cell(1);
	const UAcItemShortcutSlotWidget* Second = Cell(2);
	const UAcItemShortcutSlotWidget* Third = Cell(3);
	if (!TestTrue(TEXT("the first three cells are built"), First && Second && Third && First->GetTile() &&
		Second->GetTile() && Third->GetTile()))
	{
		return false;
	}
	TestEqual(TEXT("the first cell is slot 0"), First->GetSlotIndex(), 0);
	TestTrue(TEXT("and shows the Pyreals"), !First->GetTile()->IsEmpty());
	TestEqual(TEXT("under key 1"), First->GetTile()->GetKeyLabel().ToString(), FString(TEXT("Ctrl+1")));
	TestTrue(TEXT("the second cell (slot 1, key 2) is empty"), Second->GetSlotIndex() == 1 && Second->GetTile()->IsEmpty() &&
		Second->GetTile()->GetKeyLabel().ToString() == TEXT("Ctrl+2"));
	TestTrue(TEXT("the arrowshafts are in the third cell (slot 2, key 3)"), Third->GetSlotIndex() == 2 &&
		!Third->GetTile()->IsEmpty() && Third->GetTile()->GetKeyLabel().ToString() == TEXT("Ctrl+3"));
	TestTrue(TEXT("a cell for each of the 18 slots"), Cell(18) != nullptr && Cell(19) == nullptr);

	TestTrue(TEXT("slot 0's shortcut can be taken off"), Shortcuts->RemoveSlot(0));
	TestTrue(TEXT("the request names slot 0"), Sent.Num() == 1 && Sent[0].SlotIndex == 0u &&
		Sent[0].Action == AC_ITEM_SHORTCUT_ACTION_REMOVE);
	return true;
}

namespace AcItemShortcutGridTests
{
	constexpr uint32 Gid = 0x50000031u;
	const TCHAR* const Token = TEXT("v1-00000000000000f1");

	/** A profile root of its own, Gid's profile active on a window manager, an Edit HUD domain on it, and the bar. */
	struct FGridMode
	{
		FHudLayoutTestViewport Viewport;
		FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("ItemShortcutGrid"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcEditHudDomain* EditHud = NewObject<UAcEditHudDomain>();
		UAcItemShortcutDomain* Shortcuts = NewObject<UAcItemShortcutDomain>(GetTransientPackage());
		UAcItemShortcutWidget* Bar = nullptr;

		FGridMode()
		{
			FAcLocalAccountScope Account;
			Account.Token = Token;
			Account.bWritable = true;
			WindowManager->GetLayoutProfiles().SetRoot(Root);
			WindowManager->ActivateLayoutProfile(Account, Gid);
			EditHud->ConnectForTesting(*WindowManager, Viewport.World, nullptr, Gid, []() { return false; });
			FAcItemShortcutDomainTestAccess::SeedSnapshot(*Shortcuts, 2);
			Bar = CreateWidget<UAcItemShortcutWidget>(Viewport.World, UAcItemShortcutWidget::StaticClass());
			if (Bar)
			{
				WindowManager->Present(Bar);
				FAcItemShortcutDomainTestAccess::ShowBar(*Shortcuts, *Bar);
			}
		}

		~FGridMode()
		{
			if (Bar)
			{
				Bar->RemoveFromParent();
			}
			EditHud->Deinitialize();
			WindowManager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		FString CharacterFileText() const
		{
			FString Text;
			FFileHelper::LoadFileToString(Text, *FPaths::Combine(Root, TEXT("Accounts"), Token, TEXT("Layout"),
				FString::Printf(TEXT("%08X.json"), Gid)));
			return Text;
		}

		FBox2D Frame() const
		{
			FBox2D Rect(ForceInit);
			Bar->GetFrameCanvasRect(Rect);
			return Rect;
		}

		/** Slot SlotIndex's top-left in absolute (Slate) space. */
		FVector2D SlotTopLeft(int32 SlotIndex) const
		{
			const UWidget* SlotWidget = Bar->WidgetTree->FindWidget(*FString::Printf(TEXT("ItemShortcut%d"), SlotIndex));
			return SlotWidget ? FVector2D(SlotWidget->GetCachedGeometry().GetAbsolutePosition()) : FVector2D::ZeroVector;
		}

		/** A press on the grip, a move of Delta canvas layout units, and the release, as the pointer would make them. */
		bool DragGrip(const FVector2D& Delta)
		{
			FAcHudPanelResizeFacts Facts;
			TSharedPtr<SWidget> Target;
			if (!Bar->FindLayoutResizePoint(Facts, Target) || !Bar->IsLayoutResizeHandleHit(Facts.PressScreen))
			{
				return false;
			}
			const auto Event = [](const FVector2D& Position, bool bHeld)
			{
				TSet<FKey> Pressed;
				if (bHeld)
				{
					Pressed.Add(EKeys::LeftMouseButton);
				}
				return FPointerEvent(0, 0, Position, Position, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
			};
			UAcHudPanel& Panel = *Bar;
			const FVector2D Release = Facts.PressScreen + Delta * Facts.LayoutScale;
			if (!Panel.NativeOnPreviewMouseButtonDown(Panel.GetCachedGeometry(), Event(Facts.PressScreen, true)).IsEventHandled())
			{
				return false;
			}
			Panel.NativeOnMouseMove(Panel.GetCachedGeometry(), Event(Release, true));
			Panel.NativeOnMouseButtonUp(Panel.GetCachedGeometry(), Event(Release, false));
			return true;
		}
	};
}

// #2528 S1: in Edit HUD the shortcut bar's top-right grip resizes it in whole slots, its bottom-left corner staying put:
// dragged to 3x2 the slots fill across each row (slot 4 under slot 1), Done writes the slot area as its `size`; a
// second session's resize, at Size 150% (the pointer's travel counts at the bar's scale), is undone by Cancel; and
// Reset element puts it back at 6x1, its 362x66 frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutGridResizeTest,
	"Mattekar.UI.ItemShortcut.EditHudGripResizesTheGrid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutGridResizeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemShortcutGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is skipped"));
		return true;
	}
	FGridMode Mode;
	if (!TestNotNull(TEXT("the bar is created"), Mode.Bar))
	{
		return false;
	}
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("6x1 by default"), Mode.Bar->GetGridShape(), FIntPoint(6, 1));
	TestTrue(FString::Printf(TEXT("at today's 362x66 (%s)"), *Mode.Frame().GetSize().ToString()),
		Mode.Frame().GetSize().Equals(FVector2D(362.0, 66.0), 0.5));
	TestFalse(TEXT("locked, the grip is not there"), Mode.DragGrip(FVector2D(-174.0, -58.0)));
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.EditHud->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("the bar keeps Size % beside its resize"), Mode.Bar->CanScaleElement());
	const FBox2D Before = Mode.Frame();
	if (!TestTrue(TEXT("the grip drags up and left"), Mode.DragGrip(FVector2D(-174.0, -58.0))))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	const FBox2D After = Mode.Frame();
	TestEqual(TEXT("to 3x2"), Mode.Bar->GetGridShape(), FIntPoint(3, 2));
	TestTrue(FString::Printf(TEXT("a 188x124 frame (%s)"), *After.GetSize().ToString()),
		After.GetSize().Equals(FVector2D(188.0, 124.0), 0.5));
	TestTrue(FString::Printf(TEXT("its bottom-left corner stayed put (%s to %s)"), *FVector2D(Before.Min.X, Before.Max.Y).ToString(),
		*FVector2D(After.Min.X, After.Max.Y).ToString()),
		FVector2D(After.Min.X, After.Max.Y).Equals(FVector2D(Before.Min.X, Before.Max.Y), 0.5));
	const FVector2D First = Mode.SlotTopLeft(1);
	const FVector2D Fourth = Mode.SlotTopLeft(4);
	TestTrue(FString::Printf(TEXT("filled across each row: slot 4 is under slot 1 (%s, %s)"), *First.ToString(), *Fourth.ToString()),
		FMath::IsNearlyEqual(First.X, Fourth.X, 0.5) && Fourth.Y > First.Y + 10.0);
	TestTrue(TEXT("slots 1 to 6 show, 7 on are collapsed"), Mode.Bar->WidgetTree->FindWidget(TEXT("ItemShortcut6"))->IsVisible() &&
		!Mode.Bar->WidgetTree->FindWidget(TEXT("ItemShortcut7"))->IsVisible());
	TestTrue(TEXT("Done"), Mode.EditHud->Done());
	const FString Written = Mode.CharacterFileText();
	TestTrue(FString::Printf(TEXT("Done wrote its slot area, 174x116, as its size: %s"), *Written),
		Written.Contains(TEXT("\"ItemShortcuts\"")) && Written.Contains(TEXT("174")) && Written.Contains(TEXT("116")));

	// Another session: at Size 150% one column of pointer travel is 87 units; Cancel undoes the resize and the scale.
	if (!TestTrue(TEXT("Edit HUD opens again"), Mode.EditHud->Begin()))
	{
		return false;
	}
	TestTrue(TEXT("Size 150%"), Mode.EditHud->SetElementScale(TEXT("ItemShortcuts"), 1.5));
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("the grip drags right one scaled slot"), Mode.DragGrip(FVector2D(87.0, 0.0)));
	Window.Paint();
	TestEqual(TEXT("4x2: the travel counts at the bar's scale"), Mode.Bar->GetGridShape(), FIntPoint(4, 2));
	TestTrue(TEXT("Cancel"), Mode.EditHud->Cancel());
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("Cancel puts back the saved 3x2"), Mode.Bar->GetGridShape(), FIntPoint(3, 2));
	TestEqual(TEXT("and the scale"), Mode.Bar->GetElementScale(), 1.0);
	TestTrue(TEXT("and the file still says 174x116"), Mode.CharacterFileText() == Written);

	// Reset element: the game default, 6x1.
	if (!TestTrue(TEXT("Edit HUD opens a third time"), Mode.EditHud->Begin()))
	{
		return false;
	}
	TestTrue(TEXT("Reset element"), Mode.EditHud->ResetElement(TEXT("ItemShortcuts")));
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("puts it back at 6x1"), Mode.Bar->GetGridShape(), FIntPoint(6, 1));
	TestTrue(FString::Printf(TEXT("at 362x66 (%s)"), *Mode.Frame().GetSize().ToString()),
		Mode.Frame().GetSize().Equals(FVector2D(362.0, 66.0), 0.5));
	TestTrue(TEXT("Done"), Mode.EditHud->Done());
	return true;
}

// #2584 (review 29: "the grab handle is partially intersecting with the bar, at lower resolutions its almost impossible
// to see"): in Edit HUD the shortcut bar's grip sits above the frame in the name bar's row, clear of every slot and of
// the name bar and its settings button, at least 20 px on screen and found by the pointer, at 1920x1080 and at
// 1280x720 with UI Scale 0.75, at the default 6x1 and at 1x1 (a frame narrower than its name bar), where it still
// drags; Cancel puts the bar back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutGripClearTest,
	"Mattekar.UI.ItemShortcut.EditHudGripClearOfTheSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutGripClearTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemShortcutGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is skipped"));
		return true;
	}
	struct FCase
	{
		FIntPoint Pixels;
		float UiScale = 1.0f;
	};
	for (const FCase& Case : {FCase{FIntPoint(1920, 1080), 1.0f}, FCase{FIntPoint(1280, 720), 0.75f}})
	{
		const float PaintScale = AcHudResizeGripTests::PaintScaleFor(Case.Pixels, Case.UiScale);
		const FString At = FString::Printf(TEXT("%dx%d at UI Scale %.2f (paint scale %.3f)"), Case.Pixels.X, Case.Pixels.Y,
			Case.UiScale, PaintScale);
		FGridMode Mode;
		if (!TestNotNull(At + TEXT(": the bar is created"), Mode.Bar))
		{
			return false;
		}
		const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, Case.Pixels, PaintScale);
		Window.Paint();
		Window.Paint();
		if (!TestTrue(At + TEXT(": Edit HUD opens"), Mode.EditHud->Begin()))
		{
			return false;
		}
		Window.Paint();
		Window.Paint();
		TArray<FString> ClearOf = {TEXT("ItemShortcutFrame"), TEXT("ItemShortcutSlotArea"), TEXT("HudDragHandle"),
			TEXT("HudElementSettingsBox")};
		for (int32 SlotIndex = 0; SlotIndex <= 18; ++SlotIndex)
		{
			ClearOf.Add(FString::Printf(TEXT("ItemShortcut%d"), SlotIndex));
		}
		FBox2D Grip(ForceInit);
		AcHudResizeGripTests::ExpectGripClear(*this, At + TEXT(", 6x1"), *Mode.Bar, Window, ClearOf, Grip);
		const FBox2D Frame = Mode.Frame();
		TestTrue(At + TEXT(": the grip is above the frame, at its right edge"),
			Grip.Max.Y <= Frame.Min.Y * PaintScale + 0.5 && FMath::IsNearlyEqual(Grip.Max.X, Frame.Max.X * PaintScale, 1.0));
		if (!TestTrue(At + TEXT(": the grip drags to 1x1"), Mode.DragGrip(FVector2D(-5.0 * 58.0, 0.0))))
		{
			return false;
		}
		Window.Paint();
		Window.Paint();
		TestEqual(At + TEXT(": 1x1"), Mode.Bar->GetGridShape(), FIntPoint(1, 1));
		TestTrue(FString::Printf(TEXT("%s: the frame is the one slot's, 72x66 (the grip holds no width: %s)"), *At,
			*Mode.Frame().GetSize().ToString()), Mode.Frame().GetSize().Equals(FVector2D(72.0, 66.0), 0.5));
		AcHudResizeGripTests::ExpectGripClear(*this, At + TEXT(", 1x1"), *Mode.Bar, Window, ClearOf, Grip);
		TestTrue(At + TEXT(": Cancel"), Mode.EditHud->Cancel());
		Window.Paint();
		TestEqual(At + TEXT(": Cancel puts back 6x1"), Mode.Bar->GetGridShape(), FIntPoint(6, 1));
	}
	return true;
}

// #3514: a shortcut dragged off the bar and released over nothing comes off it. A true cancellation (Escape, or
// the world ending mid-drag) carries no effecting button and keeps it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemShortcutDragCancelTest,
	"Mattekar.UI.ItemShortcut.DragCancelKeepsShortcut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemShortcutDragCancelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemShortcutQueueTests;
	FHudLayoutTestViewport Viewport;
	FBar Bar;
	UAcItemShortcutSlotWidget* SlotWidget = CreateWidget<UAcItemShortcutSlotWidget>(Viewport.World,
		UAcItemShortcutSlotWidget::StaticClass());
	if (!TestNotNull(TEXT("the slot is created"), SlotWidget))
	{
		return false;
	}
	SlotWidget->InitializeSlot(Bar.Shortcuts, 4);
	FAcItemShortcutSlotState Holding;
	Holding.Index = 4;
	Holding.Kind = AC_ITEM_SHORTCUT_ITEM;
	Holding.ObjectIid = SecondIid;
	SlotWidget->ApplySlot(Holding, nullptr);
	const TSharedPtr<SObjectWidget> Source = StaticCastSharedRef<SObjectWidget>(SlotWidget->TakeWidget());
	// The drag's end as Slate delivers one nothing took: the source widget hears the cancellation.
	const auto EndUntaken = [&Viewport, &Source](const FPointerEvent& Event)
	{
		UAcItemShortcutDragOperation* Drag = NewObject<UAcItemShortcutDragOperation>(Viewport.World);
		Drag->SourceSlotIndex = 4;
		Drag->ObjectIid = SecondIid;
		FUMGDragDropOp::New(Drag, 0, FVector2D::ZeroVector, FVector2D::ZeroVector, 1.0f, Source)->OnDrop(false, Event);
	};
	EndUntaken(FPointerEvent());
	TestEqual(TEXT("Escape, or the world ending, keeps the shortcut"), Bar.Sent.Num(), 0);
	const FVector2D At(40.0, 40.0);
	EndUntaken(FPointerEvent(0, At, At, TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
	TestTrue(TEXT("a release over nothing takes it off the bar"), Bar.Sent.Num() == 1 &&
		Bar.Sent[0].Action == AC_ITEM_SHORTCUT_ACTION_REMOVE && Bar.Sent[0].SlotIndex == 4u);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
