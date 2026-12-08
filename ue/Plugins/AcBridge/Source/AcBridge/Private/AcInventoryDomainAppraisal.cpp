// ADR 0046 P3-14b: the Inventory's background appraisal. The queue (AcBackgroundAppraisal.h) decides
// what to appraise and when. This sends its requests through the active backend without selecting.
// HandleAppraisal and IngestItemDetails report the answers to the queue.

#include "AcInventoryDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeSubsystem.h"
#include "AcExternalContainerWidget.h"
#include "AcFrameContext.h"
#include "AcInventoryWidget.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcTradeDomain.h"
#include "AcUiInventoryModel.h"
#include "AcVendorWidget.h"
#include "AcWorldTooltipDomain.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

double UAcInventoryDomain::GetWorldSeconds() const
{
	const UWorld* World = GetWorld();
	return World != nullptr ? World->GetTimeSeconds() : 0.0;
}

void UAcInventoryDomain::NoteItemHovered(int64 Iid, bool bHovered)
{
	if (bHovered)
	{
		BackgroundAppraisal.SetHovered(Iid, GetWorldSeconds());
	}
	else
	{
		BackgroundAppraisal.ClearHovered(Iid);
	}
}

bool UAcInventoryDomain::IsDetailRequestAbandoned(int64 Iid) const
{
	return BackgroundAppraisal.IsGivenUp(Iid, GetWorldSeconds());
}

bool UAcInventoryDomain::IsDetailRequestWaiting(int64 Iid) const
{
	return Iid > 0 && !IsDetailRequestPending(Iid) && FAcBackgroundAppraisalQueue::IsGateHold(BackgroundAppraisalHold);
}

bool UAcInventoryDomain::IsInventoryWorkPending() const
{
	return (Model != nullptr && Model->IsOperationPending()) || PendingDetailIid != 0 ||
		Compaction.Status.State == EAcInventoryCompactionState::Running ||
		Compaction.Status.State == EAcInventoryCompactionState::Cancelling ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Running ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Cancelling ||
		LootAll.IsActive() || bCloseExternalAfterLootAll ||
		Vendor.Status.State == EAcVendorTransactionState::Running;
}

bool UAcInventoryDomain::IsItemWindowShown() const
{
	// On screen, not just open: the HUD toggle hides every window without closing it.
	if ((InventoryWidget != nullptr && InventoryWidget->IsEffectivelyShown()) ||
		(VendorWidget != nullptr && VendorWidget->IsEffectivelyShown()) ||
		(ExternalContainerWidget != nullptr && ExternalContainerWidget->IsEffectivelyShown()))
	{
		return true;
	}
	const UAcTradeDomain* Trade = Subsystem != nullptr ? Subsystem->GetDomain<UAcTradeDomain>() : nullptr;
	return Trade != nullptr && Trade->IsWindowEffectivelyShown();
}

bool UAcInventoryDomain::HasInventoryWorkOverrun(double Now)
{
	// #7488: a request that never gets its result would hold the queue until the next login. The clock restarts
	// with each new request, so a long workflow (a bulk move, Loot All) that keeps making progress still holds it.
	const int64 RequestId = Model != nullptr ? Model->GetPendingRequestId() : 0;
	if (InventoryWorkPendingSinceSeconds <= 0.0 || RequestId != InventoryWorkPendingRequestId)
	{
		InventoryWorkPendingSinceSeconds = Now;
		InventoryWorkPendingRequestId = RequestId;
		bInventoryWorkOverrunLogged = false;
		return false;
	}
	if (Now - InventoryWorkPendingSinceSeconds < FAcBackgroundAppraisalQueue::OperationPendingHoldLimitSeconds)
	{
		return false;
	}
	if (!bInventoryWorkOverrunLogged)
	{
		bInventoryWorkOverrunLogged = true;
		UE_LOG(LogAcInventory, Warning,
			TEXT("Inventory work has been pending for %.0f s with no new request (request %lld, detail %lld): "
				"background appraisal no longer waits for it."),
			Now - InventoryWorkPendingSinceSeconds, RequestId, PendingDetailIid);
	}
	return true;
}

void UAcInventoryDomain::NoteBackgroundAppraisalHold(EAcBackgroundAppraisalHold Hold, double Now)
{
	if (Hold != BackgroundAppraisalHold)
	{
		UE_LOG(LogAcInventory, VeryVerbose, TEXT("Background appraisal hold: %s -> %s"),
			FAcBackgroundAppraisalQueue::HoldName(BackgroundAppraisalHold), FAcBackgroundAppraisalQueue::HoldName(Hold));
		BackgroundAppraisalHold = Hold;
		BackgroundAppraisalHoldSinceSeconds = Now;
		bBackgroundAppraisalLongHoldLogged = false;
		return;
	}
	// #7488: a player's report of a hover that never resolves needs the reason in a default log.
	if (!bBackgroundAppraisalLongHoldLogged && FAcBackgroundAppraisalQueue::IsGateHold(Hold) &&
		Now - BackgroundAppraisalHoldSinceSeconds >= FAcBackgroundAppraisalQueue::LongHoldLogSeconds &&
		BackgroundAppraisal.GetHoveredIid() != 0)
	{
		bBackgroundAppraisalLongHoldLogged = true;
		UE_LOG(LogAcInventory, Log, TEXT("Background appraisal held by %s for %.0f s with item 0x%08llX hovered."),
			FAcBackgroundAppraisalQueue::HoldName(Hold), Now - BackgroundAppraisalHoldSinceSeconds,
			static_cast<uint64>(BackgroundAppraisal.GetHoveredIid()));
	}
}

void UAcInventoryDomain::TickBackgroundAppraisal(FAcBridgeInputWriter* Writer, const FAcFrameContextV2& Ctx)
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	UAcLobbyDomain* NativeLobby = Lobby && Lobby->IsNativeBackend() ? Lobby : nullptr;
	if (!Model || !InventoryWidget || (!Writer && !NativeLobby))
	{
		return;
	}
	const double Now = GetWorldSeconds();
	if (Model->GetPlayerEpoch() != BackgroundAppraisalEpoch)
	{
		BackgroundAppraisal.Reset();
		BackgroundAppraisalEpoch = Model->GetPlayerEpoch();
		BackgroundAppraisalHold = EAcBackgroundAppraisalHold::None;
		bBackgroundAppraisalLongHoldLogged = false;
		InventoryWorkPendingSinceSeconds = 0.0;
		bInventoryWorkOverrunLogged = false;
	}
	// A hover only counts while a window that shows it is up (the Inventory, the Vendor's rows, #2321,
	// the loot window's slots, #2325, or the Trade window's, #3019): a window that closes under the
	// pointer sends no unhover.
	const bool bItemWindowShown = IsItemWindowShown();
	if (!bItemWindowShown)
	{
		BackgroundAppraisal.SetHovered(0, Now);
	}
	if (const uint32 AwaitedSeq = BackgroundAppraisal.GetAwaitedAckSeq(); Writer && AwaitedSeq != 0u)
	{
		FAcAppraisalAckState Ack;
		if (Writer->ReadAppraisalAck(Ack) && Ack.RequestSeq == AwaitedSeq)
		{
			BackgroundAppraisal.NoteAck(Ack.RequestSeq, Ack.Result, Now);
		}
	}
	BackgroundAppraisal.Tick(Now);

	FAcBackgroundAppraisalGate Gate;
	Gate.bSnapshotComplete = Model->IsValid() && Model->IsComplete() && (!NativeLobby || Ctx.bInWorld);
	const UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	Gate.bInputDisabled = Input == nullptr || Input->IsGameplayInputSuppressed();
	const bool bWorkPending = IsInventoryWorkPending();
	Gate.bOperationPending = bWorkPending && !HasInventoryWorkOverrun(Now);
	if (!bWorkPending)
	{
		InventoryWorkPendingSinceSeconds = 0.0;
	}
	const double LastCommand = NativeLobby ? NativeLobby->GetLastNativePlayerCommandSeconds() : Writer->GetLastCommandSeconds();
	if (LastCommand > 0.0)
	{
		Gate.SecondsSincePlayerCommand = FPlatformTime::Seconds() - LastCommand;
	}
	// The bridge holds its own channel after an MCP appraise or command; the native session's admin commands hold here.
	if (const double LastAdminTarget = NativeLobby ? NativeLobby->GetLastNativeAdminTargetSeconds() : 0.0; LastAdminTarget > 0.0)
	{
		Gate.SecondsSinceAdminTargetUse = FPlatformTime::Seconds() - LastAdminTarget;
	}
	FAcBackgroundAppraisalFocus Focus;
	Focus.SelectedIid = InventoryWidget->GetSelectedItemIid();
	Focus.OpenPackIid = InventoryWidget->GetSelectedContainerIid();
	Focus.bItemWindowShown = bItemWindowShown;
	// The creature the player looks at in the world, for the level the target frame and world tooltip frame, or a
	// portal, for the restrictions the world tooltip shows (v163).
	if (const UAcWorldTooltipDomain* WorldTooltip = Subsystem != nullptr ? Subsystem->GetDomain<UAcWorldTooltipDomain>() : nullptr)
	{
		Focus.WorldIid = static_cast<int64>(WorldTooltip->FindLevelWantedIid(Ctx.PlayerGuid, Ctx.Frame,
			[this, Now](uint32 Iid) { return BackgroundAppraisal.IsWorldWanted(static_cast<int64>(Iid), Now); }));
	}

	int64 Iid = 0;
	const EAcBackgroundAppraisalHold Hold = BackgroundAppraisal.Next(*Model, Gate, Focus, Now, Iid);
	NoteBackgroundAppraisalHold(Hold, Now);
	if (Hold != EAcBackgroundAppraisalHold::None || Iid <= 0 || Iid > 0xFFFFFFFFll)
	{
		return;
	}
	const uint32 ObjectId = static_cast<uint32>(Iid);
	if (NativeLobby)
	{
		if (NativeLobby->RequestNativeAppraise(ObjectId, /*bBackground=*/true) == EAcNativeGameplayResult::Queued)
		{
			BackgroundAppraisal.NoteQueued(Iid, Now);
		}
		else
		{
			BackgroundAppraisal.DeferSubmission(Now);
		}
	}
	else if (const uint32 Seq = Writer->RequestAppraisal(ObjectId); Seq != 0u)
	{
		BackgroundAppraisal.NoteSent(Iid, Seq, Now);
	}
}
