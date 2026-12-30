#include "AcItemShortcutDomain.h"
#include "AcBridgeReader.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcNativePlayerState.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcItemShortcut.h"
#include "AcTargetedUseDomain.h"
#include "AcUiInventoryModel.h"
#include "AcItemShortcutPolicy.h"
#include "AcNotificationsDomain.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Framework/Application/SlateApplication.h"

static TAutoConsoleVariable<int32> CVarItemShortcuts(
	TEXT("ac.ItemShortcuts"), 1,
	TEXT("Show the client-authored retail item shortcut bar. 0 disables it."),
	ECVF_Default);

// #2528: the bar's shape is its saved size (the player resizes it in Edit HUD), not a setting of its own.

namespace
{
	// This deadline changes the UI to reconciliation mode. It never releases
	// ownership of a mailbox request that the client may still execute.
	constexpr double RequestTimeoutSeconds = 3.0;
	constexpr double MoveWorkflowTimeoutSeconds = 10.0;
}

// P4-4 (#2217): the bar has no footer, so only a real refusal or interruption is said, centre-screen, in the
// player's words; progress shows as the slots' pending fade, success as the slots themselves.
#define LOCTEXT_NAMESPACE "MattekarItemShortcuts"
static FText EditPendingText() { return LOCTEXT("EditPending", "Wait for your last shortcut change."); }
static FText SpellShortcutText() { return LOCTEXT("SpellShortcut", "That is a spell shortcut. It can't be changed here."); }
static FText ItemGoneText() { return LOCTEXT("ItemGone", "That item is no longer in your pack."); }
static FText UnavailableText() { return LOCTEXT("Unavailable", "Your shortcuts can't be changed right now."); }
static FText ChangeFailedText() { return LOCTEXT("ChangeFailed", "Couldn't change that shortcut."); }
static FText MoveFailedText() { return LOCTEXT("MoveFailed", "Couldn't move that shortcut."); }
static FText MoveUnsettledText() { return LOCTEXT("MoveUnsettled", "Couldn't move that shortcut. Check both slots."); }
static FText NoAnswerText() { return LOCTEXT("NoAnswer", "The game didn't answer. Try again."); }
static FText InterruptedText() { return LOCTEXT("Interrupted", "Your shortcut change was interrupted."); }
#undef LOCTEXT_NAMESPACE

void UAcItemShortcutDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	ConnectInventory(Owner.GetDomain<UAcInventoryDomain>());
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	State = FAcItemShortcutState();
	LastSnapshotSeq = ~0u;
	LastResultSeq = 0u;
	LastContextBridgeEpoch = 0u;
	LastContextPlayerGuid = 0u;
	NextRequestCounter = 1u;
	ClearPendingRequest();
	ResetSingleEditQueue();
	LastInventoryGeneration = 0u;
	ResetMoveWorkflow();
	LastReport = FText::GetEmpty();
}

void UAcItemShortcutDomain::Deinitialize()
{
	TeardownWidget();
	State = FAcItemShortcutState();
	ClearPendingRequest();
	ResetSingleEditQueue();
	ResetMoveWorkflow();
	ConnectInventory(nullptr);
	Notifications = nullptr;
	Subsystem = nullptr;
}

void UAcItemShortcutDomain::ConnectInventory(UAcInventoryDomain* InInventory)
{
	if (InventoryDomain != nullptr)
	{
		InventoryDomain->OnItemIconsChanged().RemoveAll(this);
		InventoryDomain->OnItemCooldownsChanged().RemoveAll(this);
		InventoryDomain->OnLootTiersChanged().RemoveAll(this);
	}
	if (InventoryModel != nullptr)
	{
		InventoryModel->OnOperationResult.RemoveDynamic(this, &UAcItemShortcutDomain::HandleInventoryOperationResult);
		InventoryModel = nullptr;
	}
	InventoryDomain = InInventory;
	if (InventoryDomain != nullptr)
	{
		// #2525: a shortcut filled before its item's art was built (at login) takes the art when it lands.
		InventoryDomain->OnItemIconsChanged().AddUObject(this, &UAcItemShortcutDomain::RefreshWidget);
		// #2679: a slot's cooldown is its item group's, read with every other item tile's.
		InventoryDomain->OnItemCooldownsChanged().AddUObject(this, &UAcItemShortcutDomain::RefreshWidget);
		// #8221: a slot's cantrip tier, as the item's pack slot shows it.
		InventoryDomain->OnLootTiersChanged().AddUObject(this, &UAcItemShortcutDomain::RefreshWidget);
		// #2687: a slot's item fades while a request on it is out (the bar's own Use too), as its grid slot does.
		InventoryModel = InventoryDomain->GetModel();
		if (InventoryModel != nullptr)
		{
			InventoryModel->OnOperationResult.AddUniqueDynamic(this, &UAcItemShortcutDomain::HandleInventoryOperationResult);
		}
	}
}

void UAcItemShortcutDomain::HandleInventoryOperationResult(const FAcUiInventoryOperationResult& Result)
{
	(void)Result;
	RefreshWidget();
}

void UAcItemShortcutDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	HandleContextEpoch(Ctx);
	if (CVarItemShortcuts.GetValueOnGameThread() == 0)
	{
		CheckOperationTimeouts();
		TeardownWidget();
		return;
	}
	if (!Ctx.bInWorld || Subsystem == nullptr)
	{
		CheckOperationTimeouts();
		return;
	}

	FAcBridgeReader* Reader = Subsystem->GetReader();
	bool bNewSnapshot = false;
	if (Reader != nullptr)
	{
		FAcItemShortcutState Next;
		if (Reader->ReadItemShortcuts(LastSnapshotSeq, Next))
		{
			HandleSnapshot(MoveTemp(Next));
			bNewSnapshot = true;
		}
	}

	if (UAcBridgeInput* Input = Subsystem->GetInputSource())
	{
		if (FAcBridgeInputWriter* Writer = Input->GetWriter())
		{
			FAcItemShortcutResultState Result;
			if (Writer->ReadItemShortcutResult(LastResultSeq, Result))
			{
				HandleResult(Result);
			}
		}
	}
	CheckOperationTimeouts();
	// The bridge frees its mailbox on a tick of its own, with nothing to read here: look each frame.
	DispatchHeldEdit();

	const UAcUiInventoryModel* Model =
		InventoryDomain ? InventoryDomain->GetModel() : nullptr;
	const uint64 InventoryGeneration =
		Model ? static_cast<uint64>(Model->GetGeneration()) : 0u;
	if (bNewSnapshot || InventoryGeneration != LastInventoryGeneration)
	{
		if (Reader && Reader->IsNative())
		{
			for (FAcItemShortcutSlotState& Slot : State.Slots)
			{
				FAcUiInventoryItem Item;
				if (Slot.Kind == AC_ITEM_SHORTCUT_ITEM)
				{
					Slot.Flags = AC_ITEM_SHORTCUT_FLAG_OCCUPIED | (FindItem(Slot.ObjectIid, Item)
						? AC_ITEM_SHORTCUT_FLAG_AVAILABLE : AC_ITEM_SHORTCUT_FLAG_CLIENT_GHOSTED);
				}
			}
		}
		LastInventoryGeneration = InventoryGeneration;
		RefreshWidget();
	}
	if (State.bValid && State.bComplete)
	{
		ContinueMoveWorkflow();
		EnsureWidget();
		RefreshHotkeyLabels();
		HandleShortcutKeys();
	}
}

void UAcItemShortcutDomain::OnBridgeLost()
{
	TeardownWidget();
	State = FAcItemShortcutState();
	LastSnapshotSeq = ~0u;
	LastResultSeq = 0u;
	LastContextBridgeEpoch = 0u;
	LastContextPlayerGuid = 0u;
	ClearPendingRequest();
	ResetSingleEditQueue();
	LastInventoryGeneration = 0u;
	ResetMoveWorkflow();
	LastReport = FText::GetEmpty();
}

void UAcItemShortcutDomain::HandleSnapshot(FAcItemShortcutState&& Next)
{
	const bool bRequestStale = PendingRequestId != 0u &&
		(Next.BridgeEpoch != PendingBridgeEpoch || Next.PlayerEpoch != PendingPlayerEpoch);
	const bool bQueueStale = (bAwaitingSnapshot || HeldEdit.Action != 0u) &&
		(Next.BridgeEpoch != State.BridgeEpoch || Next.PlayerEpoch != State.PlayerEpoch);
	if (bRequestStale || bQueueStale)
	{
		// Another epoch: the edit under way, and any held behind it, belong to the old one.
		ApplyPendingRequestEvent(
			EAcItemShortcutPendingEvent::ContextEpochChanged);
		ResetSingleEditQueue();
		ResetMoveWorkflow();
		Report(InterruptedText());
	}
	State = MoveTemp(Next);
	if (bAwaitingSnapshot && State.Generation != AwaitGeneration)
	{
		// #2230: this snapshot was gathered after the edit ran, so its generation is the one the next request needs.
		bAwaitingSnapshot = false;
		AwaitSlotIndex = INDEX_NONE;
		AwaitDeadline = 0.0;
	}
	RefreshWidget();
	DispatchHeldEdit();
}

void UAcItemShortcutDomain::ResetSingleEditQueue()
{
	const bool bShown = bAwaitingSnapshot || HeldEdit.Action != 0u;
	bAwaitingSnapshot = false;
	AwaitSlotIndex = INDEX_NONE;
	AwaitGeneration = 0u;
	AwaitDeadline = 0.0;
	HeldEdit = FHeldEdit();
	HeldDeadline = 0.0;
	if (bShown)
	{
		RefreshWidget();
	}
}

bool UAcItemShortcutDomain::IsMailboxIdle() const
{
	if (MailboxIdleOverride)
	{
		return MailboxIdleOverride();
	}
	if (SubmitOverride)
	{
		return true;
	}
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	// With no writer, Submit says why nothing can be sent.
	return !Writer || Writer->IsItemShortcutMailboxIdle();
}

bool UAcItemShortcutDomain::HoldEdit(uint32 Action, int32 SlotIndex, uint32 Iid)
{
	if (HeldEdit.Action != 0u)
	{
		// One edit waits behind the one under way; a third is refused, as any edit was before #2230.
		Report(EditPendingText());
		return false;
	}
	if (SlotIndex < 0 || !State.Slots.IsValidIndex(SlotIndex) ||
		(Action == AC_ITEM_SHORTCUT_ACTION_ASSIGN && Iid == 0u))
	{
		return false;
	}
	if (State.Slots[SlotIndex].Kind == AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL)
	{
		Report(SpellShortcutText());
		return false;
	}
	// The rest is checked against the snapshot it is sent with (DispatchHeldEdit).
	HeldEdit = FHeldEdit{Action, SlotIndex, Iid};
	HeldDeadline = 0.0;
	LastReport = FText::GetEmpty();
	RefreshWidget();
	// Nothing ahead of it but the mailbox: it may go at once, or starts its wait for the mailbox.
	DispatchHeldEdit();
	return true;
}

void UAcItemShortcutDomain::DispatchHeldEdit()
{
	if (HeldEdit.Action == 0u || IsSingleEditBusy() ||
		MoveStage != EAcItemShortcutMoveStage::None)
	{
		return;
	}
	if (!IsMailboxIdle())
	{
		// Only the mailbox is in the way now; it is bounded from here (CheckOperationTimeouts).
		if (HeldDeadline <= 0.0)
		{
			HeldDeadline = FPlatformTime::Seconds() + RequestTimeoutSeconds;
		}
		return;
	}
	const FHeldEdit Edit = HeldEdit;
	HeldEdit = FHeldEdit();
	HeldDeadline = 0.0;
	if (Edit.Action == AC_ITEM_SHORTCUT_ACTION_ASSIGN)
	{
		AssignItem(Edit.SlotIndex, Edit.Iid);
	}
	else
	{
		RemoveSlot(Edit.SlotIndex);
	}
	// The held slot's pending fade ends whether or not it was sent.
	RefreshWidget();
}

void UAcItemShortcutDomain::HandleContextEpoch(const FAcFrameContextV2& Ctx)
{
	if (AcItemShortcutContextEpochChanged(
		LastContextBridgeEpoch, LastContextPlayerGuid,
		Ctx.BridgeEpoch, Ctx.PlayerGuid))
	{
		const bool bInterrupted =
			PendingRequestId != 0u || HeldEdit.Action != 0u ||
			MoveStage != EAcItemShortcutMoveStage::None;
		State = FAcItemShortcutState();
		LastSnapshotSeq = ~0u;
		LastResultSeq = 0u;
		ApplyPendingRequestEvent(
			EAcItemShortcutPendingEvent::ContextEpochChanged);
		ResetSingleEditQueue();
		ResetMoveWorkflow();
		if (bInterrupted)
		{
			Report(InterruptedText());
		}
		RefreshWidget();
	}
	if (Ctx.BridgeEpoch != 0u)
	{
		LastContextBridgeEpoch = Ctx.BridgeEpoch;
	}
	if (Ctx.PlayerGuid != 0u)
	{
		LastContextPlayerGuid = Ctx.PlayerGuid;
	}
}

void UAcItemShortcutDomain::ApplyPendingRequestEvent(
	EAcItemShortcutPendingEvent Event)
{
	const FAcItemShortcutPendingPolicyState Current{
		PendingRequestId != 0u,
		bPendingRequestReconciling,
		static_cast<uint8>(MoveStage),
	};
	const FAcItemShortcutPendingPolicyState Next =
		AcItemShortcutReducePendingRequest(Current, Event);
	bPendingRequestReconciling = Next.reconciling;
	MoveStage = static_cast<EAcItemShortcutMoveStage>(Next.workflow_stage);
	if (!Next.owns_request)
	{
		ClearPendingRequest();
	}
}

void UAcItemShortcutDomain::ClearPendingRequest()
{
	const bool bSlotWasPending = PendingSlotIndex != INDEX_NONE;
	PendingSlotIndex = INDEX_NONE;
	PendingRequestId = 0u;
	PendingBridgeEpoch = 0u;
	PendingPlayerEpoch = 0u;
	PendingRequestDeadline = 0.0;
	bPendingRequestReconciling = false;
	if (bSlotWasPending)
	{
		// The slot's pending fade ends with its request.
		RefreshWidget();
	}
}

bool UAcItemShortcutDomain::IsSlotEditPending(int32 SlotIndex) const
{
	if (SlotIndex < 0)
	{
		return false;
	}
	return (PendingRequestId != 0u && PendingSlotIndex == SlotIndex) ||
		(bAwaitingSnapshot && AwaitSlotIndex == SlotIndex) ||
		(HeldEdit.Action != 0u && HeldEdit.SlotIndex == SlotIndex) ||
		(MoveStage != EAcItemShortcutMoveStage::None && (MoveSourceSlot == SlotIndex || MoveTargetSlot == SlotIndex));
}

void UAcItemShortcutDomain::Report(const FText& Text)
{
	LastReport = Text;
	if (Notifications != nullptr && !Text.IsEmpty())
	{
		Notifications->Post(Text, EAcNotificationSeverity::Warning);
	}
}

void UAcItemShortcutDomain::BeginRollback()
{
	MoveStage = EAcItemShortcutMoveStage::AwaitRollbackReady;
	MoveRetryAttempts = 0;
	MoveNextRetryAt = FPlatformTime::Seconds() +
		AcItemShortcutRetryDelaySeconds(1u);
}

void UAcItemShortcutDomain::ScheduleRollbackRetry()
{
	++MoveRetryAttempts;
	if (AcItemShortcutRetryExhausted(
		static_cast<uint32>(MoveRetryAttempts)))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: restore failed after %d attempts (slots %d and %d)"),
			MoveRetryAttempts, MoveSourceSlot, MoveTargetSlot);
		Report(MoveUnsettledText());
		ResetMoveWorkflow();
		return;
	}
	MoveStage = EAcItemShortcutMoveStage::AwaitRollbackReady;
	MoveNextRetryAt = FPlatformTime::Seconds() +
		AcItemShortcutRetryDelaySeconds(
			static_cast<uint32>(MoveRetryAttempts));
}

void UAcItemShortcutDomain::CheckOperationTimeouts()
{
	const double Now = FPlatformTime::Seconds();
	if (bAwaitingSnapshot && AcItemShortcutDeadlineExpired(Now, AwaitDeadline))
	{
		// The edit landed; only its snapshot is late. Stop waiting (a held edit may then be refused as stale).
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: no snapshot past generation %llu after slot %d changed"),
			static_cast<unsigned long long>(AwaitGeneration), AwaitSlotIndex);
		bAwaitingSnapshot = false;
		AwaitSlotIndex = INDEX_NONE;
		AwaitDeadline = 0.0;
		RefreshWidget();
		DispatchHeldEdit();
	}
	if (HeldEdit.Action != 0u && !IsSingleEditBusy() && AcItemShortcutDeadlineExpired(Now, HeldDeadline))
	{
		// Nothing ahead of it, yet the mailbox never came free: give the edit up, as a busy mailbox always did.
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: the request mailbox stayed busy; slot %d not changed"),
			HeldEdit.SlotIndex);
		HeldEdit = FHeldEdit();
		HeldDeadline = 0.0;
		Report(UnavailableText());
		RefreshWidget();
	}
	if (MoveStage != EAcItemShortcutMoveStage::None &&
		AcItemShortcutDeadlineExpired(Now, MoveWorkflowDeadline))
	{
		if (PendingRequestId != 0u)
		{
			ApplyPendingRequestEvent(
				EAcItemShortcutPendingEvent::DeadlineExpired);
			PendingRequestDeadline = 0.0;
			MoveWorkflowDeadline = 0.0;
			Report(NoAnswerText());
			RefreshWidget();
			return;
		}
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: move timed out at stage %d (slots %d and %d)"),
			static_cast<int32>(MoveStage), MoveSourceSlot, MoveTargetSlot);
		Report(MoveUnsettledText());
		ResetMoveWorkflow();
		RefreshWidget();
		return;
	}
	if (PendingRequestId == 0u ||
		!AcItemShortcutDeadlineExpired(Now, PendingRequestDeadline))
	{
		return;
	}

	ApplyPendingRequestEvent(
		EAcItemShortcutPendingEvent::DeadlineExpired);
	PendingRequestDeadline = 0.0;
	Report(NoAnswerText());
	RefreshWidget();
}

bool UAcItemShortcutDomain::FindItem(uint32 Iid, FAcUiInventoryItem& OutItem) const
{
	const UAcUiInventoryModel* Model =
		InventoryDomain ? InventoryDomain->GetModel() : nullptr;
	if (Model && Model->IsValid() && Iid != 0u && Iid == Model->GetPlayerIid())
	{
		const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
		if (!Reader || Reader->IsNative())
		{
			OutItem = AcInventoryHelpers::MakeMainPackItem(*Model);
			return true;
		}
	}
	return Model != nullptr && Model->FindItem(static_cast<int64>(Iid), OutItem);
}

bool UAcItemShortcutDomain::AssignItem(int32 SlotIndex, uint32 Iid)
{
	if (MoveStage != EAcItemShortcutMoveStage::None)
	{
		Report(EditPendingText());
		return false;
	}
	// #2230: behind a single edit under way, or a mailbox the bridge has not cleared yet, it waits its turn.
	if (IsSingleEditBusy() || HeldEdit.Action != 0u || !IsMailboxIdle())
	{
		return HoldEdit(AC_ITEM_SHORTCUT_ACTION_ASSIGN, SlotIndex, Iid);
	}
	if (SlotIndex < 0 || Iid == 0u ||
		!State.Slots.IsValidIndex(SlotIndex))
	{
		return false;
	}
	if (State.Slots[SlotIndex].Kind ==
		AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL)
	{
		Report(SpellShortcutText());
		return false;
	}
	FAcUiInventoryItem Item;
	if (!FindItem(Iid, Item))
	{
		Report(ItemGoneText());
		return false;
	}
	return Submit(AC_ITEM_SHORTCUT_ACTION_ASSIGN, SlotIndex, Iid);
}

bool UAcItemShortcutDomain::MoveOrSwapSlot(
	int32 SourceSlotIndex, int32 TargetSlotIndex)
{
	if (IsEditPending())
	{
		Report(EditPendingText());
		return false;
	}
	if (SourceSlotIndex < 0 || TargetSlotIndex < 0 ||
		!State.Slots.IsValidIndex(SourceSlotIndex) ||
		!State.Slots.IsValidIndex(TargetSlotIndex))
	{
		return false;
	}
	if (SourceSlotIndex == TargetSlotIndex)
	{
		return true;
	}
	const FAcItemShortcutSlotState& Source = State.Slots[SourceSlotIndex];
	const FAcItemShortcutSlotState& Target = State.Slots[TargetSlotIndex];
	if (Target.Kind == AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL)
	{
		Report(SpellShortcutText());
		return false;
	}
	if (Source.Kind != AC_ITEM_SHORTCUT_ITEM)
	{
		return false;
	}
	if (Target.Kind == AC_ITEM_SHORTCUT_ITEM &&
		Target.ObjectIid == Source.ObjectIid)
	{
		return true;
	}
	FAcUiInventoryItem SourceItem;
	if (!FindItem(Source.ObjectIid, SourceItem))
	{
		Report(ItemGoneText());
		return false;
	}
	if (Target.Kind == AC_ITEM_SHORTCUT_ITEM)
	{
		FAcUiInventoryItem TargetItem;
		if (!FindItem(Target.ObjectIid, TargetItem))
		{
			Report(ItemGoneText());
			return false;
		}
	}

	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && Lobby->IsNativeBackend())
	{
		return AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeShortcutEdit{Source.ObjectIid, TargetSlotIndex, SourceSlotIndex}});
	}
	MoveSourceSlot = SourceSlotIndex;
	MoveTargetSlot = TargetSlotIndex;
	MoveSourceIid = Source.ObjectIid;
	MoveTargetIid =
		Target.Kind == AC_ITEM_SHORTCUT_ITEM ? Target.ObjectIid : 0u;
	MoveStage = EAcItemShortcutMoveStage::AwaitTargetResult;
	MoveWorkflowDeadline =
		FPlatformTime::Seconds() + MoveWorkflowTimeoutSeconds;
	MoveNextRetryAt = 0.0;
	MoveRetryAttempts = 0;
	LastReport = FText::GetEmpty();
	if (!Submit(
		AC_ITEM_SHORTCUT_ACTION_ASSIGN, MoveTargetSlot, MoveSourceIid))
	{
		ResetMoveWorkflow();
		return false;
	}
	return true;
}

bool UAcItemShortcutDomain::RemoveSlot(int32 SlotIndex)
{
	if (MoveStage != EAcItemShortcutMoveStage::None)
	{
		Report(EditPendingText());
		return false;
	}
	// #2230: behind a single edit under way, or a mailbox the bridge has not cleared yet, it waits its turn.
	if (IsSingleEditBusy() || HeldEdit.Action != 0u || !IsMailboxIdle())
	{
		return HoldEdit(AC_ITEM_SHORTCUT_ACTION_REMOVE, SlotIndex, 0u);
	}
	if (SlotIndex < 0 || !State.Slots.IsValidIndex(SlotIndex) ||
		State.Slots[SlotIndex].Kind == AC_ITEM_SHORTCUT_EMPTY ||
		State.Slots[SlotIndex].Kind ==
			AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL)
	{
		if (State.Slots.IsValidIndex(SlotIndex) &&
			State.Slots[SlotIndex].Kind ==
				AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL)
		{
			Report(SpellShortcutText());
		}
		return false;
	}
	return Submit(AC_ITEM_SHORTCUT_ACTION_REMOVE, SlotIndex, 0u);
}

bool UAcItemShortcutDomain::UseSlot(int32 SlotIndex)
{
	if (!State.bValid || !State.bComplete || SlotIndex < 0 ||
		!State.Slots.IsValidIndex(SlotIndex))
	{
		return false;
	}
	const FAcItemShortcutSlotState& Shortcut = State.Slots[SlotIndex];
	const bool bAvailable = Shortcut.Kind == AC_ITEM_SHORTCUT_ITEM &&
		(Shortcut.Flags & AC_ITEM_SHORTCUT_FLAG_AVAILABLE) != 0u;
	UAcTargetedUseDomain* TargetedUse = InventoryDomain ? InventoryDomain->GetTargetedUse() : nullptr;
	if (TargetedUse && TargetedUse->IsArmed())
	{
		const bool bPicked = bAvailable && TargetedUse->Acquire(Shortcut.ObjectIid);
		// Retail ends target mode even if the slot is empty or the item cannot be picked.
		if (TargetedUse->IsArmed())
		{
			TargetedUse->Cancel();
		}
		return bPicked;
	}
	if (!bAvailable || !InventoryDomain)
	{
		return false;
	}
	if (Shortcut.ObjectIid == State.PlayerIid && Subsystem)
	{
		Subsystem->SendObjectCommand(AC_USE_VERB_SELECT, Shortcut.ObjectIid);
		return true;
	}
	return InventoryDomain->UseItem(static_cast<int64>(Shortcut.ObjectIid));
}

void UAcItemShortcutDomain::EnsureWidget()
{
	if (Widget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	Widget = CreateWidget<UAcItemShortcutWidget>(
		World, UAcItemShortcutWidget::StaticClass());
	if (Widget != nullptr)
	{
		Widget->SetDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Widget);
		// A new bar has no labels yet: the next relabel gives it them.
		LabelledInput.Reset();
		Widget->Refresh();
	}
}

void UAcItemShortcutDomain::RefreshHotkeyLabels()
{
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const uint64 Generation = Input ? Input->GetCommittedBindingsGeneration() : 0u;
	if (!Widget || !Input || (LabelledInput.Get() == Input && LabelledGeneration == Generation))
	{
		return;
	}
	LabelledInput = Input;
	LabelledGeneration = Generation;
	// P4-3 (#2216): retail slot s - 1 shows the key bound to item_shortcut.s (slot 0 is key 1, #2585); an
	// unbound one, none. #3698: all 18 have an action.
	TArray<FText> Labels;
	for (int32 Number = 1; Number <= AcInputActionCatalog::ItemShortcutKeyCount; ++Number)
	{
		Labels.Add(Input->GetSlotHotkeyLabel(TEXT("item_shortcut"), Number));
	}
	Widget->SetHotkeyLabels(Labels);
}

void UAcItemShortcutDomain::TeardownWidget()
{
	if (Widget != nullptr)
	{
		Widget->RemoveFromParent();
		Widget->SetDomain(nullptr);
		Widget = nullptr;
	}
}

bool UAcItemShortcutDomain::Submit(uint32 Action, int32 SlotIndex, uint32 Iid)
{
	if (PendingRequestId != 0u || bAwaitingSnapshot || !State.bValid || !State.bComplete ||
		SlotIndex < 0 || SlotIndex >= static_cast<int32>(AC_ITEM_SHORTCUT_SLOT_COUNT) ||
		(Subsystem == nullptr && !SubmitOverride))
	{
		return false;
	}
	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && Lobby->IsNativeBackend())
	{
		return Action == AC_ITEM_SHORTCUT_ACTION_REMOVE
			? AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {AcCore::FRemoveItemShortcut{SlotIndex}})
			: AcLobbyNativePlayerState::RequestPlayerState(*Lobby, {FAcNativeShortcutEdit{Iid, SlotIndex}});
	}
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	if (Writer == nullptr && !SubmitOverride)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: no input writer; slot %d not changed"), SlotIndex);
		Report(UnavailableText());
		return false;
	}

	uint64 RequestId =
		(static_cast<uint64>(State.PlayerEpoch) << 32) | NextRequestCounter++;
	if (RequestId == 0u)
	{
		RequestId = NextRequestCounter++;
	}
	FAcItemShortcutRequest Request;
	Request.RequestId = RequestId;
	Request.BridgeEpoch = State.BridgeEpoch;
	Request.PlayerEpoch = State.PlayerEpoch;
	Request.ExpectedGeneration = State.Generation;
	Request.Action = Action;
	Request.SlotIndex = static_cast<uint32>(SlotIndex);
	Request.ObjectIid = Iid;
	uint32 RequestSeq = 0u;
	const bool bSent = SubmitOverride ? SubmitOverride(Request) : Writer->SubmitItemShortcut(Request, RequestSeq);
	if (!bSent)
	{
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: the request mailbox is busy; slot %d not changed"), SlotIndex);
		Report(UnavailableText());
		return false;
	}
	PendingRequestId = RequestId;
	PendingSlotIndex = SlotIndex;
	PendingBridgeEpoch = State.BridgeEpoch;
	PendingPlayerEpoch = State.PlayerEpoch;
	PendingRequestDeadline =
		FPlatformTime::Seconds() + RequestTimeoutSeconds;
	ApplyPendingRequestEvent(
		EAcItemShortcutPendingEvent::Published);
	if (MoveStage == EAcItemShortcutMoveStage::None)
	{
		// A new edit: the last one's line is history (the MCP message reads the current edit's).
		LastReport = FText::GetEmpty();
	}
	RefreshWidget();
	return true;
}

void UAcItemShortcutDomain::HandleResult(
	const FAcItemShortcutResultState& Result)
{
	if (!AcItemShortcutResultMatchesPending(
		PendingRequestId, Result.RequestId))
	{
		return;
	}
	const bool bWasReconciling = bPendingRequestReconciling;
	const bool bSingleEdit = MoveStage == EAcItemShortcutMoveStage::None;
	const int32 ResultSlotIndex = PendingSlotIndex;
	ApplyPendingRequestEvent(
		EAcItemShortcutPendingEvent::MatchingTerminalResult);
	// #2230 (the cause): the bridge answers before it regathers the snapshot, so a slot the edit changed is
	// published under a new generation only after this result. Until that snapshot is read, State.Generation is
	// the one the edit replaced and the bridge refuses any request carrying it as stale; settle first.
	if (bSingleEdit && Result.BeforeObjectIid != Result.AfterObjectIid &&
		State.Generation == Result.ObservedGeneration)
	{
		bAwaitingSnapshot = true;
		AwaitSlotIndex = ResultSlotIndex;
		AwaitGeneration = Result.ObservedGeneration;
		AwaitDeadline = FPlatformTime::Seconds() + RequestTimeoutSeconds;
	}
	if (bWasReconciling &&
		MoveStage != EAcItemShortcutMoveStage::None)
	{
		MoveWorkflowDeadline =
			FPlatformTime::Seconds() + MoveWorkflowTimeoutSeconds;
	}
	if (Result.TerminalState == AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED)
	{
		if (MoveStage == EAcItemShortcutMoveStage::AwaitTargetResult)
		{
			MoveStage = EAcItemShortcutMoveStage::AwaitTargetSnapshot;
		}
		else if (MoveStage == EAcItemShortcutMoveStage::AwaitSourceResult)
		{
			MoveStage = EAcItemShortcutMoveStage::AwaitSourceSnapshot;
		}
		else if (MoveStage == EAcItemShortcutMoveStage::AwaitRollbackResult)
		{
			MoveStage = EAcItemShortcutMoveStage::AwaitRollbackSnapshot;
		}
	}
	else
	{
		// The player reads only what it means; the reason is the log's, whatever the stage.
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: request %llu on slot %u failed (terminal %u, error %u, move stage %d)"),
			static_cast<unsigned long long>(Result.RequestId), Result.SlotIndex, Result.TerminalState, Result.ErrorCode,
			static_cast<int32>(MoveStage));
		if (MoveStage == EAcItemShortcutMoveStage::AwaitTargetResult ||
			MoveStage == EAcItemShortcutMoveStage::AwaitSourceResult)
		{
			BeginRollback();
		}
		else if (MoveStage == EAcItemShortcutMoveStage::AwaitRollbackResult)
		{
			ScheduleRollbackRetry();
		}
		else
		{
			Report(ChangeFailedText());
			ResetMoveWorkflow();
		}
	}
	RefreshWidget();
	DispatchHeldEdit();
}

void UAcItemShortcutDomain::ContinueMoveWorkflow()
{
	if (MoveStage == EAcItemShortcutMoveStage::None)
	{
		return;
	}
	if (AcItemShortcutDeadlineExpired(
		FPlatformTime::Seconds(), MoveWorkflowDeadline))
	{
		if (PendingRequestId != 0u)
		{
			ApplyPendingRequestEvent(
				EAcItemShortcutPendingEvent::DeadlineExpired);
			PendingRequestDeadline = 0.0;
			MoveWorkflowDeadline = 0.0;
			Report(NoAnswerText());
			RefreshWidget();
			return;
		}
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: move timed out at stage %d (slots %d and %d)"),
			static_cast<int32>(MoveStage), MoveSourceSlot, MoveTargetSlot);
		Report(MoveUnsettledText());
		ResetMoveWorkflow();
		RefreshWidget();
		return;
	}
	if (PendingRequestId != 0u ||
		FPlatformTime::Seconds() < MoveNextRetryAt)
	{
		return;
	}
	if (!State.Slots.IsValidIndex(MoveSourceSlot) ||
		!State.Slots.IsValidIndex(MoveTargetSlot))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Item shortcuts: a move lost its slots (%d and %d)"), MoveSourceSlot,
			MoveTargetSlot);
		Report(MoveUnsettledText());
		ResetMoveWorkflow();
		RefreshWidget();
		return;
	}
	if (MoveStage == EAcItemShortcutMoveStage::AwaitTargetSnapshot)
	{
		const FAcItemShortcutSlotState& Target = State.Slots[MoveTargetSlot];
		if (Target.Kind != AC_ITEM_SHORTCUT_ITEM ||
			Target.ObjectIid != MoveSourceIid)
		{
			return;
		}
		MoveStage = EAcItemShortcutMoveStage::AwaitSourceResult;
		const uint32 Action = MoveTargetIid != 0u
			? AC_ITEM_SHORTCUT_ACTION_ASSIGN
			: AC_ITEM_SHORTCUT_ACTION_REMOVE;
		if (!Submit(Action, MoveSourceSlot, MoveTargetIid))
		{
			++MoveRetryAttempts;
			if (AcItemShortcutRetryExhausted(
				static_cast<uint32>(MoveRetryAttempts)))
			{
				BeginRollback();
			}
			else
			{
				MoveStage = EAcItemShortcutMoveStage::AwaitTargetSnapshot;
				MoveNextRetryAt = FPlatformTime::Seconds() +
					AcItemShortcutRetryDelaySeconds(
						static_cast<uint32>(MoveRetryAttempts));
			}
			RefreshWidget();
		}
		return;
	}
	if (MoveStage == EAcItemShortcutMoveStage::AwaitSourceSnapshot)
	{
		const FAcItemShortcutSlotState& Source = State.Slots[MoveSourceSlot];
		const bool bComplete = MoveTargetIid != 0u
			? Source.Kind == AC_ITEM_SHORTCUT_ITEM &&
				Source.ObjectIid == MoveTargetIid
			: Source.Kind == AC_ITEM_SHORTCUT_EMPTY;
		if (!bComplete)
		{
			return;
		}
		ResetMoveWorkflow();
		RefreshWidget();
		return;
	}
	if (MoveStage == EAcItemShortcutMoveStage::AwaitRollbackReady)
	{
		const FAcItemShortcutSlotState& Source = State.Slots[MoveSourceSlot];
		const FAcItemShortcutSlotState& Target = State.Slots[MoveTargetSlot];
		const bool bSourceAlreadyComplete = MoveTargetIid != 0u
			? Source.Kind == AC_ITEM_SHORTCUT_ITEM &&
				Source.ObjectIid == MoveTargetIid
			: Source.Kind == AC_ITEM_SHORTCUT_EMPTY;
		if (bSourceAlreadyComplete)
		{
			ResetMoveWorkflow();
			RefreshWidget();
			return;
		}
		const bool bSourceOriginal =
			Source.Kind == AC_ITEM_SHORTCUT_ITEM &&
			Source.ObjectIid == MoveSourceIid;
		const bool bTargetOriginal = MoveTargetIid != 0u
			? Target.Kind == AC_ITEM_SHORTCUT_ITEM &&
				Target.ObjectIid == MoveTargetIid
			: Target.Kind == AC_ITEM_SHORTCUT_EMPTY;
		if (bSourceOriginal && bTargetOriginal)
		{
			Report(MoveFailedText());
			ResetMoveWorkflow();
			RefreshWidget();
			return;
		}
		if (Source.Kind != AC_ITEM_SHORTCUT_ITEM ||
			Source.ObjectIid != MoveSourceIid ||
			Target.Kind != AC_ITEM_SHORTCUT_ITEM ||
			Target.ObjectIid != MoveSourceIid)
		{
			return;
		}
		MoveStage = EAcItemShortcutMoveStage::AwaitRollbackResult;
		const uint32 Action = MoveTargetIid != 0u
			? AC_ITEM_SHORTCUT_ACTION_ASSIGN
			: AC_ITEM_SHORTCUT_ACTION_REMOVE;
		if (!Submit(Action, MoveTargetSlot, MoveTargetIid))
		{
			ScheduleRollbackRetry();
			RefreshWidget();
		}
		return;
	}
	if (MoveStage == EAcItemShortcutMoveStage::AwaitRollbackSnapshot)
	{
		const FAcItemShortcutSlotState& Source = State.Slots[MoveSourceSlot];
		const FAcItemShortcutSlotState& Target = State.Slots[MoveTargetSlot];
		const bool bSourceRestored =
			Source.Kind == AC_ITEM_SHORTCUT_ITEM &&
			Source.ObjectIid == MoveSourceIid;
		const bool bTargetRestored = MoveTargetIid != 0u
			? Target.Kind == AC_ITEM_SHORTCUT_ITEM &&
				Target.ObjectIid == MoveTargetIid
			: Target.Kind == AC_ITEM_SHORTCUT_EMPTY;
		if (!bSourceRestored || !bTargetRestored)
		{
			return;
		}
		Report(MoveFailedText());
		ResetMoveWorkflow();
		RefreshWidget();
	}
}

void UAcItemShortcutDomain::ResetMoveWorkflow()
{
	MoveStage = EAcItemShortcutMoveStage::None;
	MoveSourceSlot = INDEX_NONE;
	MoveTargetSlot = INDEX_NONE;
	MoveSourceIid = 0u;
	MoveTargetIid = 0u;
	MoveWorkflowDeadline = 0.0;
	MoveNextRetryAt = 0.0;
	MoveRetryAttempts = 0;
	RefreshWidget();
}

void UAcItemShortcutDomain::HandleShortcutKeys()
{
	if (Subsystem == nullptr)
	{
		return;
	}
	UAcBridgeInput* Input = Subsystem->GetInputSource();
	if (Input == nullptr)
	{
		return;
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetKeyboardFocusedWidget() : nullptr;
	const bool bAllowPlayerInput = !Focused || !Focused->GetTypeAsString().Contains(TEXT("EditableText"));
	for (int32 Index = 0; Index < AcInputActionCatalog::ItemShortcutKeyCount; ++Index)
	{
		if (Input->ConsumeActionPressed(
			FName(*FString::Printf(TEXT("item_shortcut.%d"), Index + 1)), nullptr, bAllowPlayerInput))
		{
			UseSlot(Index);
			return;
		}
	}
}

void UAcItemShortcutDomain::RefreshWidget()
{
	if (Widget != nullptr)
	{
		Widget->Refresh();
	}
}
