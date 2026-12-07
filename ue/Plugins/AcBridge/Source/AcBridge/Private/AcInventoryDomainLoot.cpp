// ============================================================================
// Inventory external-container and Loot All behavior (issue #525), and taking part of a stack from the
// ground or an open container (#2290, #2300)
// ============================================================================

#include "AcInventoryDomain.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcInventory.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryLootPolicy.h"
#include "AcInventoryWidget.h"
#include "AcObjectMirror.h"
#include "AcUiInventoryModel.h"
#include "AcWorldTooltipDomain.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ac_bridge_protocol.h"


static TAutoConsoleVariable<float> CVarInventoryLootAllInterval(
	TEXT("ac.Inventory.LootAllInterval"), 0.5f,
	TEXT("Seconds between serialized Loot All Take requests (default 0.5)."),
	ECVF_Default);

static FString LootAllFailureReason(int32 Error)
{
	switch (Error)
	{
	case AC_INVENTORY_ERROR_STALE_EPOCH:
		return TEXT("the player session changed");
	case AC_INVENTORY_ERROR_STALE_GENERATION:
		return TEXT("the inventory or external source changed");
	case AC_INVENTORY_ERROR_SNAPSHOT_INCOMPLETE:
		return TEXT("an authoritative snapshot became incomplete");
	case AC_INVENTORY_ERROR_SOURCE_NOT_FOUND:
		return TEXT("the source item was no longer present");
	case AC_INVENTORY_ERROR_NATIVE_NOT_READY:
		return TEXT("the client was busy");
	case AC_INVENTORY_ERROR_NATIVE_REJECTED:
		return TEXT("the client rejected the Take due to capacity, burden, or an item rule");
	case AC_INVENTORY_ERROR_TIMEOUT:
		return TEXT("the Take timed out without a confirmed outcome");
	default:
		return FString::Printf(TEXT("the Take failed with error %d"), Error);
	}
}

static FString LootAllCloseReason(int32 Reason)
{
	switch (Reason)
	{
	case AC_EXTERNAL_CLOSE_USER: return TEXT("the container closed");
	case AC_EXTERNAL_CLOSE_RANGE: return TEXT("the container closed due to range loss");
	case AC_EXTERNAL_CLOSE_SERVER: return TEXT("the server closed the container");
	case AC_EXTERNAL_CLOSE_PLAYER_EPOCH: return TEXT("the player session changed");
	default: return TEXT("the external source closed");
	}
}

bool UAcInventoryDomain::StartLootAll()
{
	if (Model == nullptr || Model->IsOperationPending() || LootAll.IsActive() ||
		Compaction.IsOpen() || BulkMove.IsOpen())
	{
		return false;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	if (!Model->IsValid() || !Model->IsComplete() || !Container.bActive ||
		!Container.bValid || !Container.bComplete || Container.RootIid <= 0 ||
		Container.Generation <= 0 || Container.SessionGeneration <= 0)
	{
		return false;
	}
	if (UiModel != nullptr)
	{
		const FAcUiActionBarState& ActionBar = UiModel->GetActionBar();
		uint32 AttackFlags = AC_INVENTORY_LOOT_INTERRUPT_NONE;
		if (ActionBar.Combat.bAttackInProgress) AttackFlags |= AC_INVENTORY_LOOT_INTERRUPT_ATTACK_IN_PROGRESS;
		if (ActionBar.Combat.bBuilding) AttackFlags |= AC_INVENTORY_LOOT_INTERRUPT_BUILDING;
		if (ActionBar.Combat.bRequestHeld) AttackFlags |= AC_INVENTORY_LOOT_INTERRUPT_REQUEST_HELD;
		if (ActionBar.Combat.bServerPending) AttackFlags |= AC_INVENTORY_LOOT_INTERRUPT_SERVER_PENDING;
		if (AcInventoryLootShouldInterrupt(ActionBar.bValid, ActionBar.bCombatValid,
			static_cast<uint32>(ActionBar.CombatMode), AttackFlags, false))
		{
			return false;
		}
	}
	int32 DirectItems = 0;
	for (const FAcUiInventoryItem& Item : Model->GetExternalItems())
	{
		if (Item.ParentIid == Container.RootIid)
		{
			++DirectItems;
		}
	}
	if (DirectItems == 0)
	{
		return false;
	}
	LootAll.Status = {};
	LootAll.Status.State = EAcInventoryLootAllState::Running;
	LootAll.Status.TotalItems = DirectItems;
	LootAll.Status.RemainingItems = DirectItems;
	LootAll.Status.Message = TEXT("Loot All starting...");
	LootAll.BridgeEpoch = Model->GetBridgeEpoch();
	LootAll.PlayerEpoch = Model->GetPlayerEpoch();
	LootAll.SessionGeneration = static_cast<uint32>(Container.SessionGeneration);
	LootAll.RootIid = static_cast<uint32>(Container.RootIid);
	LootAll.RequestId = 0u;
	LootAll.SubmitInventoryGeneration = 0u;
	LootAll.SubmitExternalGeneration = 0u;
	LootAll.ExpectedInventoryGeneration = 0u;
	LootAll.ExpectedExternalGeneration = 0u;
	LootAll.bCancelRequested = false;
	LootAll.bAwaitingSnapshot = false;
	LootAll.bAwaitingSubmission = false;
	LootAll.SubmissionDeadline = 0.0;
	LootAll.NextSubmitSeconds = 0.0;
	LootAll.StopMessage.Reset();
	SubmitNextLootAllItem();
	return LootAll.Status.State == EAcInventoryLootAllState::Running;
}

void UAcInventoryDomain::SubmitNextLootAllItem()
{
	if (LootAll.Status.State != EAcInventoryLootAllState::Running)
	{
		return;
	}
	if (LootAll.bCancelRequested)
	{
		StopLootAll(EAcInventoryLootAllState::Cancelled,
			LootAll.StopMessage.IsEmpty() ? TEXT("Loot All cancelled.") : LootAll.StopMessage,
			LootAll.Status.StopReason);
		return;
	}
	if (FPlatformTime::Seconds() < LootAll.NextSubmitSeconds)
	{
		return;
	}
	if (Model == nullptr)
	{
		StopLootAll(EAcInventoryLootAllState::Failed,
			TEXT("Loot All stopped because the inventory model is unavailable."),
			EAcInventoryLootAllStop::Unconfirmed);
		return;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	if (!Container.bActive || !Container.bValid || !Container.bComplete ||
		!AcInventoryLootSessionMatches(LootAll.BridgeEpoch, LootAll.PlayerEpoch,
			LootAll.SessionGeneration, LootAll.RootIid, Model->GetBridgeEpoch(),
			Model->GetPlayerEpoch(), static_cast<uint32>(Container.SessionGeneration),
			static_cast<uint32>(Container.RootIid)))
	{
		StopLootAll(EAcInventoryLootAllState::Failed,
			TEXT("Loot All stopped because the external container closed or changed."),
			EAcInventoryLootAllStop::ContainerClosed);
		return;
	}
	TArray<FAcUiInventoryItem> DirectItems;
	for (const FAcUiInventoryItem& Item : Model->GetExternalItems())
	{
		if (Item.ParentIid == Container.RootIid)
		{
			DirectItems.Add(Item);
		}
	}
	LootAll.Status.RemainingItems = DirectItems.Num();
	LootAll.Status.TotalItems = FMath::Max(LootAll.Status.TotalItems,
		LootAll.Status.CompletedItems + DirectItems.Num());
	if (DirectItems.IsEmpty())
	{
		StopLootAll(EAcInventoryLootAllState::Completed,
			FString::Printf(TEXT("Loot All completed %d transfers."),
				LootAll.Status.CompletedItems), EAcInventoryLootAllStop::None);
		return;
	}
	if (Model->IsOperationPending())
	{
		const double Now = FPlatformTime::Seconds();
		if (!LootAll.bAwaitingSubmission)
		{
			LootAll.bAwaitingSubmission = true;
			LootAll.SubmissionDeadline = Now + 10.0;
		}
		if (Now >= LootAll.SubmissionDeadline)
		{
			StopLootAll(EAcInventoryLootAllState::Failed,
				TEXT("Loot All timed out waiting for the operation mailbox."),
				EAcInventoryLootAllStop::Unconfirmed);
		}
		else
		{
			LootAll.Status.Message = TEXT("Loot All is waiting for the prior operation acknowledgement...");
			if (ExternalContainerWidget != nullptr) ExternalContainerWidget->RefreshLootAllStatus();
		}
		return;
	}
	const FAcUiInventoryItem& Item = DirectItems[0];
	LootAll.SubmitInventoryGeneration = static_cast<uint64>(Model->GetGeneration());
	LootAll.SubmitExternalGeneration = static_cast<uint64>(Container.Generation);
	LootAll.Status.CurrentItemIid = Item.Iid;
	LootAll.Status.CurrentItemName = Item.Name;
	if (!TakeItemPreferred(Item.Iid))
	{
		const double Now = FPlatformTime::Seconds();
		if (!LootAll.bAwaitingSubmission)
		{
			LootAll.bAwaitingSubmission = true;
			LootAll.SubmissionDeadline = Now + 10.0;
		}
		if (Now >= LootAll.SubmissionDeadline)
		{
			StopLootAll(EAcInventoryLootAllState::Failed,
				TEXT("Loot All could not submit the next Take request."),
				EAcInventoryLootAllStop::Unconfirmed);
		}
		return;
	}
	LootAll.bAwaitingSubmission = false;
	LootAll.SubmissionDeadline = 0.0;
	LootAll.RequestId = static_cast<uint64>(Model->GetPendingRequestId());
	LootAll.Status.Message = FString::Printf(TEXT("Taking %s (%d completed, %d remaining)..."),
		*Item.Name, LootAll.Status.CompletedItems, LootAll.Status.RemainingItems);
	if (ExternalContainerWidget != nullptr) ExternalContainerWidget->RefreshLootAllStatus();
}

void UAcInventoryDomain::HandleLootAllResult(const FAcUiInventoryOperationResult& Result)
{
	if (LootAll.RequestId == 0u || static_cast<uint64>(Result.RequestId) != LootAll.RequestId ||
		(LootAll.Status.State != EAcInventoryLootAllState::Running &&
		 LootAll.Status.State != EAcInventoryLootAllState::Cancelling))
	{
		return;
	}
	if (Result.State == AC_INVENTORY_OPERATION_SUCCEEDED)
	{
		LootAll.ExpectedInventoryGeneration = AcInventoryExpectedGeneration(
			LootAll.SubmitInventoryGeneration,
			static_cast<uint64>(FMath::Max<int64>(0, Result.ObservedInventoryGeneration)));
		LootAll.ExpectedExternalGeneration = AcInventoryExpectedGeneration(
			LootAll.SubmitExternalGeneration,
			static_cast<uint64>(FMath::Max<int64>(0, Result.ObservedExternalGeneration)));
		LootAll.RequestId = 0u;
		LootAll.bAwaitingSnapshot = true;
		LootAll.SnapshotDeadline = FPlatformTime::Seconds() + 10.0;
		LootAll.Status.Message = TEXT("Waiting for authoritative inventory and external snapshots...");
		if (ExternalContainerWidget != nullptr) ExternalContainerWidget->RefreshLootAllStatus();
		return;
	}
	if (Result.State == AC_INVENTORY_OPERATION_FAILED ||
		Result.State == AC_INVENTORY_OPERATION_CANCELLED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		Result.State == AC_INVENTORY_OPERATION_INDETERMINATE)
	{
		if (LootAll.bCancelRequested && Result.State != AC_INVENTORY_OPERATION_INDETERMINATE)
		{
			StopLootAll(EAcInventoryLootAllState::Cancelled,
				LootAll.StopMessage.IsEmpty()
					? TEXT("Loot All stopped after the active Take ended.")
					: LootAll.StopMessage,
				LootAll.Status.StopReason);
			return;
		}
		const bool bIndeterminate = Result.State == AC_INVENTORY_OPERATION_INDETERMINATE;
		StopLootAll(EAcInventoryLootAllState::Failed,
			bIndeterminate
				? FString::Printf(TEXT("Loot All stopped on %s because the Take outcome is indeterminate."),
					LootAll.Status.CurrentItemName.IsEmpty()
						? TEXT("the current item") : *LootAll.Status.CurrentItemName)
				: FString::Printf(TEXT("Loot All stopped on %s because %s."),
					LootAll.Status.CurrentItemName.IsEmpty()
						? TEXT("the current item") : *LootAll.Status.CurrentItemName,
					*LootAllFailureReason(Result.Error)),
			bIndeterminate ? EAcInventoryLootAllStop::Unconfirmed : EAcInventoryLootAllStop::Refused,
			Result.Error);
	}
}

void UAcInventoryDomain::AdvanceLootAllAfterSnapshots()
{
	if (!LootAll.bAwaitingSnapshot || Model == nullptr ||
		(LootAll.Status.State != EAcInventoryLootAllState::Running &&
		 LootAll.Status.State != EAcInventoryLootAllState::Cancelling))
	{
		return;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	if (!AcInventoryLootSnapshotsReconciled(
			static_cast<uint64>(Model->GetGeneration()),
			static_cast<uint64>(FMath::Max<int64>(0, Container.Generation)),
			LootAll.ExpectedInventoryGeneration, LootAll.ExpectedExternalGeneration))
	{
		// The game confirmed the Take but its snapshots never came: stop rather than wait for
		// ever (a close the player asked for waits on this).
		if (LootAll.SnapshotDeadline > 0.0 && FPlatformTime::Seconds() >= LootAll.SnapshotDeadline)
		{
			StopLootAll(EAcInventoryLootAllState::Failed,
				TEXT("Loot All stopped because the snapshots for the confirmed Take never arrived."),
				EAcInventoryLootAllStop::Unconfirmed);
		}
		return;
	}
	if (!AcInventoryLootSessionMatches(LootAll.BridgeEpoch, LootAll.PlayerEpoch,
		LootAll.SessionGeneration, LootAll.RootIid, Model->GetBridgeEpoch(),
		Model->GetPlayerEpoch(), static_cast<uint32>(Container.SessionGeneration),
		static_cast<uint32>(Container.RootIid)))
	{
		StopLootAll(EAcInventoryLootAllState::Failed,
			TEXT("Loot All stopped because the external session changed during reconciliation."),
			EAcInventoryLootAllStop::ContainerClosed);
		return;
	}
	LootAll.bAwaitingSnapshot = false;
	LootAll.SnapshotDeadline = 0.0;
	LootAll.ExpectedInventoryGeneration = 0u;
	LootAll.ExpectedExternalGeneration = 0u;
	++LootAll.Status.CompletedItems;
	int32 RemainingItems = 0;
	if (Container.bActive)
	{
		for (const FAcUiInventoryItem& Item : Model->GetExternalItems())
		{
			if (Item.ParentIid == Container.RootIid)
			{
				++RemainingItems;
			}
		}
	}
	else
	{
		RemainingItems = FMath::Max(0,
			LootAll.Status.TotalItems - LootAll.Status.CompletedItems);
	}
	LootAll.Status.RemainingItems = RemainingItems;
	LootAll.Status.TotalItems = FMath::Max(LootAll.Status.TotalItems,
		LootAll.Status.CompletedItems + RemainingItems);
	LootAll.Status.CurrentItemIid = 0;
	LootAll.Status.CurrentItemName.Reset();
	if (LootAll.bCancelRequested)
	{
		StopLootAll(EAcInventoryLootAllState::Cancelled,
			LootAll.StopMessage.IsEmpty()
				? TEXT("Loot All cancelled after reconciling the active Take.")
				: LootAll.StopMessage,
			LootAll.Status.StopReason);
		return;
	}
	const AcInventoryLootReconcileDisposition Disposition =
		AcInventoryLootAfterReconcile(Container.bActive,
			static_cast<uint32>(RemainingItems));
	if (Disposition == AC_INVENTORY_LOOT_RECONCILE_STOP_CLOSED)
	{
		StopLootAll(EAcInventoryLootAllState::Cancelled,
			FString::Printf(TEXT("Loot All stopped because %s; %d completed and %d remaining."),
				*LootAllCloseReason(Container.CloseReason), LootAll.Status.CompletedItems,
				LootAll.Status.RemainingItems), EAcInventoryLootAllStop::ContainerClosed);
		return;
	}
	if (Disposition == AC_INVENTORY_LOOT_RECONCILE_COMPLETE)
	{
		StopLootAll(EAcInventoryLootAllState::Completed,
			FString::Printf(TEXT("Loot All completed %d transfers."),
				LootAll.Status.CompletedItems), EAcInventoryLootAllStop::None);
		return;
	}
	LootAll.Status.State = EAcInventoryLootAllState::Running;
	LootAll.NextSubmitSeconds = FPlatformTime::Seconds() +
		FMath::Max(0.0, static_cast<double>(
			CVarInventoryLootAllInterval.GetValueOnGameThread()));
	// The item just taken is no longer in hand while the next waits its interval.
	if (ExternalContainerWidget != nullptr) ExternalContainerWidget->RefreshLootAllStatus();
	SubmitNextLootAllItem();
}

void UAcInventoryDomain::CancelLootAll()
{
	RequestLootAllStop(TEXT("Loot All cancelled by the player."), EAcInventoryLootAllStop::Player);
}

void UAcInventoryDomain::RequestLootAllStop(const FString& Message, EAcInventoryLootAllStop Reason)
{
	if (LootAll.Status.State != EAcInventoryLootAllState::Running &&
		LootAll.Status.State != EAcInventoryLootAllState::Cancelling)
	{
		return;
	}
	LootAll.bCancelRequested = true;
	LootAll.StopMessage = Message;
	// The latest ask names the stop: a player who pressed Stop and then closes the window is closing.
	LootAll.Status.StopReason = Reason;
	if (LootAll.RequestId == 0u && !LootAll.bAwaitingSnapshot)
	{
		StopLootAll(EAcInventoryLootAllState::Cancelled, Message, Reason);
		return;
	}
	// The Take in flight always finishes and reconciles; no further Take is sent.
	LootAll.Status.State = EAcInventoryLootAllState::Cancelling;
	LootAll.Status.Message = Message + TEXT(" Waiting for the active Take to reconcile...");
	if (ExternalContainerWidget != nullptr) ExternalContainerWidget->RefreshLootAllStatus();
}

void UAcInventoryDomain::StopLootAll(EAcInventoryLootAllState State, const FString& Message,
	EAcInventoryLootAllStop Reason, int32 Error)
{
	LootAll.Stop(State, Message);
	LootAll.Status.StopReason = Reason;
	LootAll.Status.StopError = Error;
	if (ExternalContainerWidget != nullptr) ExternalContainerWidget->RefreshLootAllStatus();
}

EAcExternalCloseRequest UAcInventoryDomain::RequestExternalContainerClose()
{
	if (Model == nullptr || !Model->GetExternalContainer().bActive)
	{
		return EAcExternalCloseRequest::Refused;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	if (bCloseExternalAfterLootAll && DeferredCloseSession == Container.SessionGeneration)
	{
		return EAcExternalCloseRequest::AlreadyPending;
	}
	if (LootAll.IsActive())
	{
		// Closing stops Loot All. Between Takes it stops at once and the close goes now; with a
		// Take in flight the close waits for it to settle (TickDeferredExternalClose), because
		// the game takes one inventory request at a time.
		RequestLootAllStop(TEXT("Loot All stopped because the player closed the container."),
			EAcInventoryLootAllStop::Closing);
		if (LootAll.IsActive())
		{
			bCloseExternalAfterLootAll = true;
			DeferredCloseSession = Container.SessionGeneration;
			DeferredCloseDeadline = 0.0;
			if (ExternalContainerWidget != nullptr) ExternalContainerWidget->RefreshLootAllStatus();
			return EAcExternalCloseRequest::Deferred;
		}
	}
	if (CloseExternalContainer())
	{
		return EAcExternalCloseRequest::Submitted;
	}
	// Refused only because a request (typically the previous close) is still in flight: the
	// container is still open and follows the server's answer.
	return Model->IsOperationPending() ? EAcExternalCloseRequest::AlreadyPending : EAcExternalCloseRequest::Refused;
}

void UAcInventoryDomain::TickDeferredExternalClose()
{
	if (!bCloseExternalAfterLootAll || LootAll.IsActive())
	{
		return;
	}
	const FAcUiExternalContainer Container = Model != nullptr ? Model->GetExternalContainer() : FAcUiExternalContainer{};
	if (!Container.bActive || Container.SessionGeneration != DeferredCloseSession)
	{
		// The container closed (or another opened) while the Take settled: nothing left to close.
		ClearDeferredExternalClose();
		return;
	}
	// Sent after this tick's snapshots, so the close binds the generations the Take left. One that
	// cannot go yet (a request still in flight, a snapshot still incomplete) is tried again each
	// frame for a few seconds; after that the intent lapses and the next Escape asks again. A close
	// the game refuses leaves the window open and says so.
	const double Now = FPlatformTime::Seconds();
	if (DeferredCloseDeadline <= 0.0)
	{
		DeferredCloseDeadline = Now + 10.0;
	}
	if (CloseExternalContainer() || Now >= DeferredCloseDeadline)
	{
		ClearDeferredExternalClose();
	}
}

void UAcInventoryDomain::ClearDeferredExternalClose()
{
	if (!bCloseExternalAfterLootAll)
	{
		return;
	}
	bCloseExternalAfterLootAll = false;
	DeferredCloseSession = 0;
	DeferredCloseDeadline = 0.0;
	if (ExternalContainerWidget != nullptr) ExternalContainerWidget->RefreshLootAllStatus();
}

void UAcInventoryDomain::HandleCombatHit(const FAcUiCombatHit& Hit)
{
	if (!Hit.bOutgoing && !Hit.bEvasion && Hit.Amount > 0 &&
		AcInventoryLootShouldInterrupt(false, false, 0u,
			AC_INVENTORY_LOOT_INTERRUPT_NONE, true))
	{
		RequestLootAllStop(TEXT("Loot All stopped because the player received damage."),
			EAcInventoryLootAllStop::Damage);
	}
}

static UAcInventoryDomain* FindLootInventoryDomain(UWorld* World)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetInventoryDomain() : nullptr;
}

static FAutoConsoleCommandWithWorld GInventoryLootAllCmd(
	TEXT("ac.Inventory.LootAll"),
	TEXT("Live certification: start serialized Loot All for the active external container."),
	FConsoleCommandWithWorldDelegate::CreateLambda(
		[](UWorld* World)
		{
			UAcInventoryDomain* Inventory = FindLootInventoryDomain(World);
			const bool bStarted = Inventory != nullptr && Inventory->StartLootAll();
			UE_LOG(LogAcInventory, Display, TEXT("AC_INVENTORY_LOOT_ALL started=%d"),
				bStarted ? 1 : 0);
		}));

static FAutoConsoleCommandWithWorld GInventoryLootCancelCmd(
	TEXT("ac.Inventory.LootCancel"),
	TEXT("Live certification: cancel Loot All after the active Take reconciles."),
	FConsoleCommandWithWorldDelegate::CreateLambda(
		[](UWorld* World)
		{
			if (UAcInventoryDomain* Inventory = FindLootInventoryDomain(World))
			{
				Inventory->CancelLootAll();
			}
		}));

static FAutoConsoleCommandWithWorld GInventoryLootStatusCmd(
	TEXT("ac.Inventory.LootStatus"),
	TEXT("Live certification: log the current Loot All terminal/progress state."),
	FConsoleCommandWithWorldDelegate::CreateLambda(
		[](UWorld* World)
		{
			UAcInventoryDomain* Inventory = FindLootInventoryDomain(World);
			const FAcInventoryLootAllStatus Status = Inventory != nullptr
				? Inventory->GetLootAllStatus() : FAcInventoryLootAllStatus{};
			UE_LOG(LogAcInventory, Display,
				TEXT("AC_INVENTORY_LOOT_STATUS state=%d completed=%d total=%d remaining=%d current=0x%08llX message=%s"),
				static_cast<int32>(Status.State), Status.CompletedItems, Status.TotalItems,
				Status.RemainingItems, static_cast<unsigned long long>(Status.CurrentItemIid),
				*Status.Message);
		}));

bool UAcInventoryDomain::AskTakePartOfStack(int64 Iid, int32 StackCount, const FString& Name)
{
	if (!InventoryWidget || StackCount < 2 || (!IsGroundObject(Iid) && !IsExternalStack(Iid)))
	{
		return false;
	}
	SetInventoryVisible(true);
	InventoryWidget->AskTakePartOfStack(Iid, StackCount, Name);
	return true;
}

bool UAcInventoryDomain::IsGroundObject(int64 Iid) const
{
	FAcUiInventoryItem Item;
	return Model != nullptr && Iid > 0 && Iid <= 0xFFFFFFFFll &&
		Iid != static_cast<int64>(Model->GetPlayerIid()) &&
		!Model->FindItem(Iid, Item) && !Model->FindExternalItem(Iid, Item);
}

bool UAcInventoryDomain::IsWorldObject(int64 Iid) const
{
	if (IsGroundObject(Iid))
	{
		return true;
	}
	const FAcUiExternalContainer Container = Model != nullptr ? Model->GetExternalContainer() : FAcUiExternalContainer{};
	return Iid > 0 && Container.bActive && Container.bValid && Container.RootIid == Iid;
}

bool UAcInventoryDomain::PickUpWorldObject(int64 Iid, int64 ContainerIid, int32 Ordinal, int32 Quantity)
{
	return IsWorldObject(Iid) && ContainerIid > 0 && Ordinal >= 0 && Quantity > 0 &&
		SubmitOperation(AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, Iid, 0, ContainerIid,
			static_cast<uint32>(Ordinal), static_cast<uint32>(Quantity));
}

bool UAcInventoryDomain::StartWorldObjectDrag(const FVector2D& PressPosition, const FPointerEvent& Event)
{
	// Open or not: retail drags an object off the ground onto the character as readily as into a pack.
	if (!Subsystem || !InventoryWidget)
	{
		return false;
	}
	const UAcObjectMirror* Mirror = Subsystem->GetDomain<UAcObjectMirror>();
	const uint32 Iid = Subsystem->PickWorldObjectAt(Subsystem->GetLastPublishedPlayerId(), PressPosition);
	FAcUiInventoryItem Object;
	if (!Mirror || !Mirror->IsLooseWorldObject(Iid) || !FindNamedGroundObject(Iid, Object))
	{
		return false;
	}
	return InventoryWidget->BeginWorldObjectDrag(Object, Event);
}

bool UAcInventoryDomain::FindNamedGroundObject(uint32 Iid, FAcUiInventoryItem& OutObject) const
{
	// The world tooltip asks the bridge what it is once the pointer rests on it. Until it knows, a press stays
	// the camera's: a pack taken for an item would be offered drops the bridge refuses. So does a press on a
	// stuck object (a portal, a chest; #3516), whose drop the bridge refuses whole.
	const UAcWorldTooltipDomain* Tooltip = FindWorldTooltipDomain();
	const FAcWorldNameEntry* Entry = Tooltip && IsGroundObject(Iid) ? Tooltip->GetNameQuery().Find(Iid) : nullptr;
	if (!Entry || Entry->ItemType == 0u || Entry->IsStuck())
	{
		return false;
	}
	OutObject = FAcUiInventoryItem();
	OutObject.Iid = Iid;
	OutObject.Name = Entry->Name;
	OutObject.ItemType = Entry->ItemType;
	OutObject.Wcid = Entry->Wcid;
	OutObject.StackSize = Entry->StackSize;
	OutObject.MaxStackSize = Entry->MaxStackSize;
	OutObject.BaseIconDid = Entry->IconDid;
	OutObject.UnderlayIconDid = Entry->UnderlayIconDid;
	OutObject.OverlayIconDid = Entry->OverlayIconDid;
	return true;
}

void UAcInventoryDomain::WarmHoveredGroundObjectArt()
{
	// #3504: a drag off the ground shows the object's art, which nothing else has asked for (only carried items are
	// prewarmed). Ask once the tooltip has named what the pointer rests on, so it is there by the press.
	const UAcWorldTooltipDomain* Tooltip = FindWorldTooltipDomain();
	const uint32 Iid = Tooltip ? Tooltip->GetShownIid() : 0u;
	// Runs every frame: an unchanged hover returns before building anything.
	const FAcWorldNameEntry* Entry = Iid != 0u ? Tooltip->GetNameQuery().Find(Iid) : nullptr;
	if (!Entry || (Iid == WarmedGroundObjectIid && static_cast<int64>(Entry->IconDid) == WarmedGroundObjectIconDid))
	{
		return;
	}
	FAcUiInventoryItem Object;
	if (!FindNamedGroundObject(Iid, Object))
	{
		return;
	}
	WarmedGroundObjectIid = Iid;
	WarmedGroundObjectIconDid = Object.BaseIconDid;
	// Not required, as the carried prewarm: an icon nothing shows yet logs nothing if it is missing.
	AcInventoryHelpers::WorldObjectDragArt(Object, [this](int64 Did, bool bRequired)
	{
		(void)bRequired;
		return ResolveItemIcon(static_cast<uint32>(Did), false);
	});
}

bool UAcInventoryDomain::IsExternalStack(int64 Iid) const
{
	FAcUiInventoryItem Item;
	if (!Model || !Model->FindExternalItem(Iid, Item) || Item.bContainerSlot || Item.StackSize < 2)
	{
		return false;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	return Container.bActive && Container.bValid && Container.bComplete && Container.RootIid > 0;
}

int32 UAcInventoryDomain::FindTakeSourceCount(int64 Iid, bool bFromContainer) const
{
	if (!Model)
	{
		return 0;
	}
	FAcUiInventoryItem Item;
	if (bFromContainer)
	{
		const FAcUiExternalContainer Container = Model->GetExternalContainer();
		if (!Container.bActive)
		{
			return 0;
		}
		if (Model->FindExternalItem(Iid, Item))
		{
			return Item.bContainerSlot ? 0 : FMath::Max(0, Item.StackSize);
		}
		// Not in a snapshot still arriving says nothing yet; not in a complete one, it left.
		return Container.bValid && Container.bComplete ? 0 : -1;
	}
	if (!IsGroundObject(Iid))
	{
		return 0;
	}
	// The world-name query's current named answer for it (a stack of one included: no part of it can be taken).
	// An answer an inventory change outdated (bStale) is being asked again: it tells nothing until it is back.
	const UAcWorldTooltipDomain* WorldTooltip = FindWorldTooltipDomain();
	const FAcWorldNameEntry* Entry = WorldTooltip ? WorldTooltip->GetNameQuery().Find(static_cast<uint32>(Iid)) : nullptr;
	return Entry && Entry->IsNamed() && !Entry->bStale && Entry->StackSize > 0u
		? static_cast<int32>(FMath::Min<uint32>(Entry->StackSize, static_cast<uint32>(MAX_int32))) : -1;
}

bool UAcInventoryDomain::TakePartOfContainerStack(int64 Iid, int32 Quantity, int32 StackSize)
{
	if (!IsExternalStack(Iid))
	{
		Notify(AcInventoryHelpers::InventoryRefusalText(AC_INVENTORY_ACTION_SPLIT_FROM_WORLD,
			AC_INVENTORY_ERROR_SOURCE_NOT_FOUND));
		return false;
	}
	return TakePartOfStack(Iid, Quantity, StackSize);
}

bool UAcInventoryDomain::TakePartOfContainerStackExact(int64 Iid, int32 Quantity, int64 ContainerIid, int32 Ordinal)
{
	FAcUiInventoryItem Item;
	if (!IsExternalStack(Iid) || !Model->FindExternalItem(Iid, Item) || Quantity < 1 ||
		Quantity >= Item.StackSize || ContainerIid <= 0 || Ordinal < 0)
	{
		return false;
	}
	if (!SubmitOperation(AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, Iid, 0, ContainerIid,
		static_cast<uint32>(Ordinal), static_cast<uint32>(Quantity)))
	{
		return false;
	}
	GroundSplitRequestId = static_cast<uint64>(Model->GetPendingRequestId());
	return true;
}

bool UAcInventoryDomain::TakePartOfStack(int64 Iid, int32 Quantity, int32 StackSize)
{
	const FText Refused = AcInventoryHelpers::InventoryRefusalText(AC_INVENTORY_ACTION_SPLIT_FROM_WORLD,
		AC_INVENTORY_ERROR_INVALID_QUANTITY);
	const bool bFromContainer = IsExternalStack(Iid);
	if (!Model || (!bFromContainer && !IsGroundObject(Iid)))
	{
		Notify(AcInventoryHelpers::InventoryRefusalText(AC_INVENTORY_ACTION_SPLIT_FROM_WORLD,
			AC_INVENTORY_ERROR_SOURCE_NOT_FOUND));
		return false;
	}
	if (const int32 Live = FindTakeSourceCount(Iid, bFromContainer); Live > 0)
	{
		// The container's snapshot, or the world-name query, knows the count now; the bridge checks the live
		// one again.
		StackSize = FMath::Min(StackSize, Live);
	}
	if (Quantity < 1 || Quantity > StackSize)
	{
		Notify(Refused);
		return false;
	}
	// Retail's AttemptToPlaceInContainer: the pack it was dropped on, else the first contained pack the
	// item fits in. With no drop the main pack comes first; its end is the place.
	const int64 PlayerIid = static_cast<int64>(Model->GetPlayerIid());
	int64 ContainerIid = 0;
	int32 Ordinal = Model->GetItemSlotCount(PlayerIid);
	if (Ordinal < Model->GetItemCapacity())
	{
		ContainerIid = PlayerIid;
	}
	else
	{
		for (const FAcUiInventoryItem& Pack : Model->GetChildren(PlayerIid))
		{
			const int32 Used = Pack.bContainerSlot && !Pack.bWielded ? Model->GetItemSlotCount(Pack.Iid) : 0;
			if (Pack.bContainerSlot && !Pack.bWielded && Used < Pack.ItemCapacity)
			{
				ContainerIid = Pack.Iid;
				Ordinal = Used;
				break;
			}
		}
	}
	if (ContainerIid == 0)
	{
		Notify(NSLOCTEXT("MattekarInventory", "GroundSplitNoRoom", "Couldn't take part of that stack: your packs are full."));
		return false;
	}
	if (!SubmitOperation(AC_INVENTORY_ACTION_SPLIT_FROM_WORLD, Iid, 0, ContainerIid,
			static_cast<uint32>(Ordinal), static_cast<uint32>(Quantity)))
	{
		Notify(AcInventoryHelpers::InventoryRefusalText(AC_INVENTORY_ACTION_SPLIT_FROM_WORLD,
			AC_INVENTORY_ERROR_NATIVE_NOT_READY));
		return false;
	}
	GroundSplitRequestId = static_cast<uint64>(Model->GetPendingRequestId());
	return true;
}

void UAcInventoryDomain::HandleGroundSplitResult(const FAcUiInventoryOperationResult& Result)
{
	if (GroundSplitRequestId == 0u || static_cast<uint64>(Result.RequestId) != GroundSplitRequestId ||
		Result.Action != AC_INVENTORY_ACTION_SPLIT_FROM_WORLD)
	{
		return;
	}
	const bool bFailed = Result.State == AC_INVENTORY_OPERATION_FAILED ||
		Result.State == AC_INVENTORY_OPERATION_CANCELLED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		Result.State == AC_INVENTORY_OPERATION_INDETERMINATE;
	if (!bFailed && Result.State != AC_INVENTORY_OPERATION_SUCCEEDED)
	{
		return;
	}
	GroundSplitRequestId = 0u;
	// The game's own line ("You can't reach that", "You are too encumbered") already said why.
	if (bFailed && (Result.Flags & AC_INVENTORY_RESULT_GAME_SCREEN_TEXT) == 0)
	{
		Notify(AcInventoryHelpers::InventoryRefusalText(Result.Action, Result.Error));
	}
}
