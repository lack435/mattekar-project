// ============================================================================
// Inventory compaction and bulk-move behavior (issue #525)
// ============================================================================

#include "AcInventoryDomain.h"

#include "AcInventory.h"
#include "AcUiInventoryModel.h"
#include "HAL/PlatformTime.h"
#include "ac_bridge_protocol.h"


bool UAcInventoryDomain::PreviewCompaction(int64 ContainerIid, bool bExcludeFavorites)
{
	if (Model == nullptr || !Model->IsComplete() || Model->IsOperationPending() ||
		Compaction.Status.State == EAcInventoryCompactionState::Running ||
		Compaction.Status.State == EAcInventoryCompactionState::Cancelling ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Preview ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Running ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Cancelling)
	{
		return false;
	}
	Compaction.Scope.Reset();
	Compaction.ProtectedIids.Reset();
	Compaction.FavoriteIids.Reset();
	if (ContainerIid > 0 && ContainerIid <= 0xFFFFFFFFll)
	{
		Compaction.Scope.Add(static_cast<uint32>(ContainerIid));
	}
	else
	{
		Compaction.Scope.Add(Model->GetPlayerIid());
		for (const FAcUiInventoryItem& Item : Model->GetItems())
		{
			if (!Item.bWielded && (Item.ItemCapacity > 0 || Item.ContainerCapacity > 0))
			{
				Compaction.Scope.Add(static_cast<uint32>(Item.Iid));
			}
		}
	}
	for (const FAcUiInventoryItem& Item : Model->GetItems())
	{
		if (Item.Iid <= 0 || Item.Iid > 0xFFFFFFFFll) continue;
		const uint32 Iid = static_cast<uint32>(Item.Iid);
		if (Item.bProtected) Compaction.ProtectedIids.Add(Iid);
		if (Item.bFavorite) Compaction.FavoriteIids.Add(Iid);
	}
	Compaction.bExcludeFavorites = bExcludeFavorites;
	Compaction.Status = {};
	Compaction.Status.State = EAcInventoryCompactionState::Preview;
	RebuildCompactionPlan();
	Compaction.PreviewGeneration = static_cast<uint64>(Model->GetGeneration());
	Compaction.PreviewBridgeEpoch = Model->GetBridgeEpoch();
	Compaction.PreviewPlayerEpoch = Model->GetPlayerEpoch();
	if (Compaction.Steps.IsEmpty())
	{
		Compaction.Status.Message = TEXT("No compatible partial stacks can be compacted in this scope.");
	}
	else
	{
		TArray<FString> Lines;
		Lines.Add(FString::Printf(TEXT("Preview: %d merges can free %d slots."),
			Compaction.Status.PlannedOperations, Compaction.Status.ExpectedFreedSlots));
		const int32 Shown = FMath::Min(8, Compaction.Status.PreviewPairs.Num());
		for (int32 Index = 0; Index < Shown; ++Index) Lines.Add(Compaction.Status.PreviewPairs[Index]);
		if (Shown < Compaction.Status.PreviewPairs.Num())
		{
			Lines.Add(FString::Printf(TEXT("... and %d more"),
				Compaction.Status.PreviewPairs.Num() - Shown));
		}
		Compaction.Status.Message = FString::Join(Lines, TEXT("\n"));
	}
	if (InventoryWidget != nullptr) InventoryWidget->RefreshCompactionStatus();
	return true;
}

void UAcInventoryDomain::RebuildCompactionPlan()
{
	std::vector<AcInventoryCompactionItem> Source;
	if (Model != nullptr)
	{
		Source.reserve(static_cast<size_t>(Model->GetItemCount()));
		for (const FAcUiInventoryItem& Item : Model->GetItems())
		{
			if (Item.Iid > 0 && Item.Iid <= 0xFFFFFFFFll && Item.Wcid > 0 &&
				Item.Wcid <= 0xFFFFFFFFll && Item.ParentIid > 0 && Item.ParentIid <= 0xFFFFFFFFll)
			{
				Source.push_back({static_cast<uint32>(Item.Iid), static_cast<uint32>(Item.Wcid),
					static_cast<uint32>(Item.ParentIid), static_cast<uint32>(FMath::Max(0, Item.Ordinal)),
					static_cast<uint32>(FMath::Max(0, Item.StackSize)),
					static_cast<uint32>(FMath::Max(0, Item.MaxStackSize)),
					Item.bProtected || Compaction.ProtectedIids.Contains(static_cast<uint32>(Item.Iid)),
					Item.bFavorite || Compaction.FavoriteIids.Contains(static_cast<uint32>(Item.Iid))});
			}
		}
	}
	std::vector<uint32_t> Scope;
	Scope.reserve(static_cast<size_t>(Compaction.Scope.Num()));
	for (uint32 Iid : Compaction.Scope) Scope.push_back(Iid);
	const AcInventoryCompactionPlan Plan = AcInventoryBuildCompactionPlan(
		MoveTemp(Source), Scope, Compaction.bExcludeFavorites);
	Compaction.Steps.Reset(static_cast<int32>(Plan.steps.size()));
	Compaction.Status.PreviewPairs.Reset();
	for (const AcInventoryCompactionStep& Step : Plan.steps) Compaction.Steps.Add(Step);
	for (const AcInventoryCompactionStep& Step : Plan.steps)
	{
		FAcUiInventoryItem SourceItem;
		FAcUiInventoryItem TargetItem;
		const FString SourceName = Model != nullptr && Model->FindItem(Step.source_iid, SourceItem) &&
			!SourceItem.Name.IsEmpty() ? SourceItem.Name : TEXT("Unknown item");
		const FString TargetName = Model != nullptr && Model->FindItem(Step.target_iid, TargetItem) &&
			!TargetItem.Name.IsEmpty() ? TargetItem.Name : TEXT("Unknown item");
		const int32 SourceBag = Compaction.Scope.IndexOfByKey(Step.source_container_iid) + 1;
		const int32 TargetBag = Compaction.Scope.IndexOfByKey(
			static_cast<uint32>(TargetItem.ParentIid)) + 1;
		Compaction.Status.PreviewPairs.Add(FString::Printf(
			TEXT("%s (bag %d slot %d) x%d -> %s (bag %d slot %d) x%d"),
			*SourceName, SourceBag, SourceItem.Ordinal + 1, Step.quantity,
			*TargetName, TargetBag, TargetItem.Ordinal + 1, Step.quantity));
	}
	Compaction.Status.PlannedOperations = Compaction.Status.CompletedOperations + Compaction.Steps.Num();
	Compaction.Status.ExpectedFreedSlots = static_cast<int32>(Plan.expected_freed_slots);
	Compaction.Status.SkippedProtected = static_cast<int32>(Plan.skipped_protected);
	Compaction.Status.SkippedFavorites = static_cast<int32>(Plan.skipped_favorites);
}

bool UAcInventoryDomain::StartCompaction()
{
	if (Compaction.Status.State != EAcInventoryCompactionState::Preview || Compaction.Steps.IsEmpty())
	{
		return false;
	}
	if (Model == nullptr || Model->GetBridgeEpoch() != Compaction.PreviewBridgeEpoch ||
		Model->GetPlayerEpoch() != Compaction.PreviewPlayerEpoch ||
		static_cast<uint64>(Model->GetGeneration()) != Compaction.PreviewGeneration)
	{
		StopCompaction(EAcInventoryCompactionState::Cancelled,
			TEXT("Compaction preview expired because inventory changed; preview again."));
		return false;
	}
	Compaction.Status.State = EAcInventoryCompactionState::Running;
	Compaction.Status.CompletedOperations = 0;
	Compaction.bCancelRequested = false;
	Compaction.bAwaitingSnapshot = false;
	Compaction.bAwaitingSubmission = false;
	Compaction.SubmissionDeadline = 0.0;
	SubmitNextCompactionStep();
	return Compaction.Status.State == EAcInventoryCompactionState::Running;
}

void UAcInventoryDomain::SubmitNextCompactionStep()
{
	if (Compaction.bCancelRequested)
	{
		StopCompaction(EAcInventoryCompactionState::Cancelled, TEXT("Compaction cancelled."));
		return;
	}
	if (Compaction.Steps.IsEmpty())
	{
		StopCompaction(EAcInventoryCompactionState::Completed,
			FString::Printf(TEXT("Compaction completed %d merge operations."),
				Compaction.Status.CompletedOperations));
		return;
	}
	const AcInventoryCompactionStep Step = Compaction.Steps[0];
	Compaction.SubmitGeneration = Model != nullptr ? static_cast<uint64>(Model->GetGeneration()) : 0u;
	Compaction.ExpectedGeneration = AcInventoryExpectedGeneration(Compaction.SubmitGeneration, 0u);
	if (!MergeItem(Step.source_iid, Step.target_iid, static_cast<int32>(Step.quantity)))
	{
		const double Now = FPlatformTime::Seconds();
		if (!Compaction.bAwaitingSubmission)
		{
			Compaction.bAwaitingSubmission = true;
			Compaction.SubmissionDeadline = Now + 10.0;
		}
		if (Now >= Compaction.SubmissionDeadline)
		{
			StopCompaction(EAcInventoryCompactionState::Failed,
				TEXT("Compaction timed out waiting for the operation mailbox."));
		}
		else
		{
			Compaction.Status.Message = TEXT("Waiting for the prior merge acknowledgement...");
			if (InventoryWidget != nullptr) InventoryWidget->RefreshCompactionStatus();
		}
		return;
	}
	Compaction.bAwaitingSubmission = false;
	Compaction.SubmissionDeadline = 0.0;
	Compaction.RequestId = Model != nullptr ? static_cast<uint64>(Model->GetPendingRequestId()) : 0u;
	Compaction.Status.Message = FString::Printf(TEXT("Compacting %d of %d..."),
		Compaction.Status.CompletedOperations + 1, Compaction.Status.PlannedOperations);
	if (InventoryWidget != nullptr) InventoryWidget->RefreshCompactionStatus();
}

void UAcInventoryDomain::HandleCompactionResult(const FAcUiInventoryOperationResult& Result)
{
	if (Compaction.RequestId == 0u || static_cast<uint64>(Result.RequestId) != Compaction.RequestId ||
		(Compaction.Status.State != EAcInventoryCompactionState::Running &&
		 Compaction.Status.State != EAcInventoryCompactionState::Cancelling))
	{
		return;
	}
	if (Result.State == AC_INVENTORY_OPERATION_SUCCEEDED)
	{
		++Compaction.Status.CompletedOperations;
		Compaction.ExpectedGeneration = AcInventoryExpectedGeneration(Compaction.SubmitGeneration,
			static_cast<uint64>(FMath::Max<int64>(0, Result.ObservedInventoryGeneration)));
		Compaction.RequestId = 0u;
		const bool bSnapshotReconciled = Model != nullptr && AcInventoryGenerationReached(
			static_cast<uint64>(Model->GetGeneration()), Compaction.ExpectedGeneration);
		if (Compaction.bCancelRequested && bSnapshotReconciled)
		{
			StopCompaction(EAcInventoryCompactionState::Cancelled,
				TEXT("Compaction stopped after reconciling the active merge."));
			return;
		}
		if (!Compaction.bCancelRequested && bSnapshotReconciled)
		{
			RebuildCompactionPlan();
			SubmitNextCompactionStep();
			return;
		}
		Compaction.bAwaitingSnapshot = true;
		Compaction.Status.Message = TEXT("Waiting for the authoritative inventory snapshot...");
		if (InventoryWidget != nullptr) InventoryWidget->RefreshCompactionStatus();
	}
	else if (Result.State == AC_INVENTORY_OPERATION_FAILED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		Result.State == AC_INVENTORY_OPERATION_INDETERMINATE ||
		Result.State == AC_INVENTORY_OPERATION_CANCELLED)
	{
		StopCompaction(EAcInventoryCompactionState::Failed,
			TEXT("Compaction stopped after the active merge did not complete safely."));
	}
}

void UAcInventoryDomain::CancelCompaction()
{
	if (Compaction.Status.State == EAcInventoryCompactionState::Preview)
	{
		StopCompaction(EAcInventoryCompactionState::Cancelled, TEXT("Compaction preview dismissed."));
		return;
	}
	if (Compaction.Status.State != EAcInventoryCompactionState::Running) return;
	Compaction.bCancelRequested = true;
	if (Compaction.RequestId == 0u && !Compaction.bAwaitingSnapshot)
	{
		StopCompaction(EAcInventoryCompactionState::Cancelled, TEXT("Compaction cancelled."));
	}
	else
	{
		Compaction.Status.State = EAcInventoryCompactionState::Cancelling;
		Compaction.Status.Message = TEXT("Cancelling after the active merge is reconciled...");
	}
}

void UAcInventoryDomain::StopCompaction(EAcInventoryCompactionState State,
	const FString& Message)
{
	Compaction.Stop(State, Message);
	if (InventoryWidget != nullptr) InventoryWidget->RefreshCompactionStatus();
}

bool UAcInventoryDomain::PreviewBulkMove(
	const TArray<int64>& SelectedIids, int64 DestinationIid)
{
	if (Model == nullptr || !Model->IsComplete() || Model->IsOperationPending() ||
		DestinationIid <= 0 || DestinationIid > UINT32_MAX ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Running ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Cancelling ||
		Compaction.Status.State == EAcInventoryCompactionState::Preview ||
		Compaction.Status.State == EAcInventoryCompactionState::Running ||
		Compaction.Status.State == EAcInventoryCompactionState::Cancelling ||
		LootAll.Status.State == EAcInventoryLootAllState::Running ||
		LootAll.Status.State == EAcInventoryLootAllState::Cancelling ||
		Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return false;
	}

	// ADR 0017 s20 (2026-09-28): a selection may also go into the open external container (not a hook),
	// one store at a time.
	const bool bExternal = IsExternalStoreDestination(DestinationIid);
	if (BulkMoveDestinationCapacity(DestinationIid, bExternal) <= 0)
	{
		return false;
	}

	BulkMove.RemainingIids.Reset();
	BulkMove.ProtectedIids.Reset();
	TSet<uint32> Unique;
	for (int64 Iid : SelectedIids)
	{
		if (Iid > 0 && Iid <= UINT32_MAX)
		{
			const uint32 Key = static_cast<uint32>(Iid);
			if (!Unique.Contains(Key))
			{
				Unique.Add(Key);
				BulkMove.RemainingIids.Add(Key);
				FAcUiInventoryItem Item;
				if (Model->FindItem(Iid, Item) && Item.bProtected)
				{
					BulkMove.ProtectedIids.Add(Key);
				}
			}
		}
	}
	if (BulkMove.RemainingIids.IsEmpty())
	{
		return false;
	}

	BulkMove.Status = {};
	BulkMove.Status.State = EAcInventoryBulkMoveState::Preview;
	BulkMove.Status.DestinationIid = DestinationIid;
	BulkMove.bExternalDestination = bExternal;
	BulkMove.ExternalSession = bExternal ? Model->GetExternalContainer().SessionGeneration : 0;
	BulkMove.PreviewExternalGeneration = bExternal
		? static_cast<uint64>(FMath::Max<int64>(0, Model->GetExternalContainer().Generation)) : 0u;
	BulkMove.Status.bStore = bExternal;
	RebuildBulkMovePlan();
	BulkMove.PreviewGeneration = static_cast<uint64>(Model->GetGeneration());
	BulkMove.PreviewBridgeEpoch = Model->GetBridgeEpoch();
	BulkMove.PreviewPlayerEpoch = Model->GetPlayerEpoch();
	if (BulkMove.Steps.IsEmpty())
	{
		BulkMove.Status.Message = FString::Printf(
			TEXT("No selected items can move to this destination. Already there: %d, stale: %d, protected: %d, invalid: %d, no slots: %d."),
			BulkMove.Status.SkippedAlreadyThere, BulkMove.Status.SkippedStale,
			BulkMove.Status.SkippedProtected, BulkMove.Status.SkippedInvalid,
			BulkMove.Status.SkippedCapacity);
	}
	else
	{
		BulkMove.Status.Message = FString::Printf(
			TEXT("Preview: move %d of %d selected items to container 0x%08X in serialized operations."),
			BulkMove.Status.PlannedOperations, BulkMove.Status.SelectedItems,
			static_cast<uint32>(DestinationIid));
	}
	if (InventoryWidget != nullptr) InventoryWidget->RefreshBulkMoveStatus();
	return true;
}

int32 UAcInventoryDomain::BulkMoveDestinationCapacity(int64 DestinationIid, bool bExternal) const
{
	if (Model == nullptr || DestinationIid <= 0)
	{
		return 0;
	}
	if (bExternal)
	{
		// Still the container shown (a closed or replaced one takes nothing); an unbounded one is held to a
		// number the plan can walk.
		if (!IsExternalStoreDestination(DestinationIid) ||
			(BulkMove.ExternalSession != 0 && Model->GetExternalContainer().SessionGeneration != BulkMove.ExternalSession))
		{
			return 0;
		}
		// The container's own item room, or the pack's (#1800).
		FAcUiInventoryItem Pack;
		const int64 Capacity = DestinationIid == GetOpenExternalRootIid() ? Model->GetExternalContainer().ItemCapacity
			: Model->FindExternalItem(DestinationIid, Pack) ? Pack.ItemCapacity : 0;
		return static_cast<int32>(FMath::Clamp<int64>(Capacity, 0, 1 << 20));
	}
	if (DestinationIid == Model->GetPlayerIidForRequest() || DestinationIid == Model->GetPlayerIid())
	{
		return Model->GetItemCapacity();
	}
	FAcUiInventoryItem Destination;
	return Model->FindItem(DestinationIid, Destination) && !Destination.bWielded ? Destination.ItemCapacity : 0;
}

void UAcInventoryDomain::RebuildBulkMovePlan()
{
	if (Model == nullptr)
	{
		BulkMove.Steps.Reset();
		return;
	}
	const uint32 DestinationIid =
		static_cast<uint32>(BulkMove.Status.DestinationIid);
	const int32 DestinationCapacity = BulkMoveDestinationCapacity(DestinationIid, BulkMove.bExternalDestination);

	std::vector<AcInventoryBulkMoveItem> Source;
	Source.reserve(static_cast<size_t>(Model->GetItemCount()));
	for (const FAcUiInventoryItem& Item : Model->GetItems())
	{
		if (Item.Iid <= 0 || Item.Iid > UINT32_MAX ||
			Item.ParentIid <= 0 || Item.ParentIid > UINT32_MAX)
		{
			continue;
		}
		Source.push_back({
			static_cast<uint32>(Item.Iid),
			static_cast<uint32>(Item.ParentIid),
			static_cast<uint32>(FMath::Max(0, Item.Ordinal)),
			!Item.bWielded && !Item.bContainerSlot,
			Item.bProtected || BulkMove.ProtectedIids.Contains(
				static_cast<uint32>(Item.Iid)),
			static_cast<uint32>(FMath::Clamp<int64>(Item.Wcid, 0, UINT32_MAX)),
			static_cast<uint32>(FMath::Max(0, Item.StackSize)),
			static_cast<uint32>(FMath::Max(0, Item.MaxStackSize)),
			// #10294: an item joins the first stack of its kind with room for it, in a pack of the player's own.
			!BulkMove.bExternalDestination && !Model->IsOfferedInTrade(Item.Iid),
		});
	}
	if (BulkMove.bExternalDestination)
	{
		// What the container holds already takes its places (its packs have places of their own).
		for (const FAcUiInventoryItem& Held : Model->GetExternalChildren(DestinationIid))
		{
			if (Held.Iid > 0 && Held.Iid <= UINT32_MAX && !Held.bContainerSlot)
			{
				Source.push_back({static_cast<uint32>(Held.Iid), DestinationIid,
					static_cast<uint32>(FMath::Max(0, Held.Ordinal)), true, false});
			}
		}
	}
	std::vector<uint32_t> Selected;
	Selected.reserve(static_cast<size_t>(BulkMove.RemainingIids.Num()));
	for (uint32 Iid : BulkMove.RemainingIids)
	{
		Selected.push_back(Iid);
	}
	const AcInventoryBulkMovePlan Plan = AcInventoryBuildBulkMovePlan(
		Source, Selected, DestinationIid,
		static_cast<uint32>(FMath::Max(0, DestinationCapacity)));
	BulkMove.Steps.Reset(static_cast<int32>(Plan.steps.size()));
	for (const AcInventoryBulkMoveStep& Step : Plan.steps)
	{
		BulkMove.Steps.Add(Step);
	}
	BulkMove.Status.SelectedItems =
		BulkMove.Status.CompletedOperations + static_cast<int32>(Plan.selected_count);
	BulkMove.Status.PlannedOperations =
		BulkMove.Status.CompletedOperations + BulkMove.Steps.Num();
	BulkMove.Status.SkippedStale = static_cast<int32>(Plan.skipped_missing);
	BulkMove.Status.SkippedAlreadyThere =
		static_cast<int32>(Plan.skipped_same_destination);
	BulkMove.Status.SkippedInvalid = static_cast<int32>(Plan.skipped_invalid);
	BulkMove.Status.SkippedProtected = static_cast<int32>(Plan.skipped_protected);
	BulkMove.Status.SkippedCapacity = static_cast<int32>(Plan.skipped_capacity);
	BulkMove.Status.PreviewMoves.Reset();
	for (const AcInventoryBulkMoveStep& Step : Plan.steps)
	{
		FAcUiInventoryItem Item;
		const FString Name = Model->FindItem(Step.source_iid, Item) &&
			!Item.Name.IsEmpty() ? Item.Name : TEXT("Unknown item");
		BulkMove.Status.PreviewMoves.Add(FString::Printf(
			TEXT("%s: container 0x%08X slot %d -> 0x%08X slot %d%s"),
			*Name, static_cast<uint32>(Item.ParentIid), Item.Ordinal + 1,
			Step.destination_iid, Step.ordinal + 1, Step.join_iid != 0u ? TEXT(" (joins its stack)") : TEXT("")));
	}
}

bool UAcInventoryDomain::StartBulkMove()
{
	if (BulkMove.Status.State != EAcInventoryBulkMoveState::Preview ||
		BulkMove.Steps.IsEmpty() || Model == nullptr ||
		Model->GetBridgeEpoch() != BulkMove.PreviewBridgeEpoch ||
		Model->GetPlayerEpoch() != BulkMove.PreviewPlayerEpoch ||
		static_cast<uint64>(Model->GetGeneration()) != BulkMove.PreviewGeneration ||
		// A store's places were chosen from the container as previewed: a change since expires it.
		(BulkMove.bExternalDestination && (!IsBulkStoreDestinationOpen() ||
			static_cast<uint64>(FMath::Max<int64>(0, Model->GetExternalContainer().Generation)) != BulkMove.PreviewExternalGeneration)))
	{
		if (BulkMove.Status.State == EAcInventoryBulkMoveState::Preview)
		{
			StopBulkMove(EAcInventoryBulkMoveState::Cancelled,
				TEXT("Bulk move preview expired because inventory changed; preview again."));
		}
		return false;
	}
	BulkMove.Status.State = EAcInventoryBulkMoveState::Running;
	BulkMove.Status.CompletedOperations = 0;
	BulkMove.bCancelRequested = false;
	BulkMove.bAwaitingSnapshot = false;
	BulkMove.bTimeoutReconciliation = false;
	BulkMove.bAwaitingSubmission = false;
	BulkMove.SubmissionDeadline = 0.0;
	SubmitNextBulkMoveStep();
	return BulkMove.Status.State == EAcInventoryBulkMoveState::Running;
}

bool UAcInventoryDomain::IsBulkStoreDestinationOpen() const
{
	return Model != nullptr && IsExternalStoreDestination(BulkMove.Status.DestinationIid) &&
		Model->GetExternalContainer().SessionGeneration == BulkMove.ExternalSession;
}

bool UAcInventoryDomain::IsBulkMoveReconciled() const
{
	return Model != nullptr &&
		AcInventoryGenerationReached(static_cast<uint64>(Model->GetGeneration()), BulkMove.ExpectedGeneration) &&
		(!BulkMove.bExternalDestination || AcInventoryGenerationReached(
			static_cast<uint64>(FMath::Max<int64>(0, Model->GetExternalContainer().Generation)), BulkMove.ExpectedExternalGeneration));
}

void UAcInventoryDomain::SubmitNextBulkMoveStep()
{
	if (BulkMove.bExternalDestination && !BulkMove.bCancelRequested && !IsBulkStoreDestinationOpen())
	{
		// Checked before an empty plan could read as done: a closed or other container takes nothing more.
		StopBulkMove(EAcInventoryBulkMoveState::Failed, TEXT("Bulk store stopped: the container closed."));
		return;
	}
	if (BulkMove.bCancelRequested)
	{
		StopBulkMove(EAcInventoryBulkMoveState::Cancelled,
			TEXT("Bulk move cancelled."));
		return;
	}
	if (BulkMove.Steps.IsEmpty())
	{
		StopBulkMove(EAcInventoryBulkMoveState::Completed,
			FString::Printf(TEXT("Bulk move completed %d operations."),
				BulkMove.Status.CompletedOperations));
		return;
	}
	const AcInventoryBulkMoveStep Step = BulkMove.Steps[0];
	BulkMove.SubmitGeneration = Model != nullptr
		? static_cast<uint64>(Model->GetGeneration()) : 0u;
	BulkMove.ExpectedGeneration =
		AcInventoryExpectedGeneration(BulkMove.SubmitGeneration, 0u);
	BulkMove.SubmitExternalGeneration = BulkMove.bExternalDestination && Model != nullptr
		? static_cast<uint64>(FMath::Max<int64>(0, Model->GetExternalContainer().Generation)) : 0u;
	BulkMove.ExpectedExternalGeneration = BulkMove.bExternalDestination
		? AcInventoryExpectedGeneration(BulkMove.SubmitExternalGeneration, 0u) : 0u;
	const bool bSubmitted = BulkMove.bExternalDestination
		? SubmitOperation(AC_INVENTORY_ACTION_STORE_EXACT, Step.source_iid,
			Model != nullptr ? Model->GetExternalContainer().RootIid : 0,
			Step.destination_iid, Step.ordinal, 0u)
		: Step.join_iid != 0u
		? MergeItem(Step.source_iid, Step.join_iid, static_cast<int32>(Step.join_quantity))
		: MoveItemExact(Step.source_iid, Step.destination_iid, static_cast<int32>(Step.ordinal));
	if (!bSubmitted)
	{
		const double Now = FPlatformTime::Seconds();
		if (!BulkMove.bAwaitingSubmission)
		{
			BulkMove.bAwaitingSubmission = true;
			BulkMove.SubmissionDeadline = Now + 10.0;
		}
		if (Now >= BulkMove.SubmissionDeadline)
		{
			StopBulkMove(EAcInventoryBulkMoveState::Failed,
				TEXT("Bulk move timed out waiting for the operation mailbox."));
		}
		else
		{
			BulkMove.Status.Message =
				TEXT("Waiting for the prior inventory acknowledgement...");
			if (InventoryWidget != nullptr)
			{
				InventoryWidget->RefreshBulkMoveStatus();
			}
		}
		return;
	}
	BulkMove.bAwaitingSubmission = false;
	BulkMove.SubmissionDeadline = 0.0;
	BulkMove.RequestId = Model != nullptr
		? static_cast<uint64>(Model->GetPendingRequestId()) : 0u;
	BulkMove.ActiveSourceIid = Step.source_iid;
	BulkMove.bActiveJoins = Step.join_iid != 0u;
	BulkMove.Status.Message = FString::Printf(TEXT("Moving %d of %d..."),
		BulkMove.Status.CompletedOperations + 1,
		BulkMove.Status.PlannedOperations);
	if (InventoryWidget != nullptr) InventoryWidget->RefreshBulkMoveStatus();
}

void UAcInventoryDomain::HandleBulkMoveResult(
	const FAcUiInventoryOperationResult& Result)
{
	if (BulkMove.RequestId == 0u ||
		static_cast<uint64>(Result.RequestId) != BulkMove.RequestId ||
		(BulkMove.Status.State != EAcInventoryBulkMoveState::Running &&
		 BulkMove.Status.State != EAcInventoryBulkMoveState::Cancelling))
	{
		return;
	}
	if (Result.State == AC_INVENTORY_OPERATION_SUCCEEDED)
	{
		++BulkMove.Status.CompletedOperations;
		BulkMove.RemainingIids.Remove(BulkMove.ActiveSourceIid);
		BulkMove.ExpectedGeneration = AcInventoryExpectedGeneration(
			BulkMove.SubmitGeneration,
			static_cast<uint64>(FMath::Max<int64>(
				0, Result.ObservedInventoryGeneration)));
		if (BulkMove.bExternalDestination)
		{
			// A store changes the container too: its next free place is read from the container's snapshot.
			BulkMove.ExpectedExternalGeneration = AcInventoryExpectedGeneration(BulkMove.SubmitExternalGeneration,
				static_cast<uint64>(FMath::Max<int64>(0, Result.ObservedExternalGeneration)));
		}
		BulkMove.RequestId = 0u;
		BulkMove.ActiveSourceIid = 0u;
		const bool bSnapshotReconciled = IsBulkMoveReconciled();
		if (BulkMove.bCancelRequested && bSnapshotReconciled)
		{
			StopBulkMove(EAcInventoryBulkMoveState::Cancelled,
				TEXT("Bulk move stopped after reconciling the active move."));
		}
		else if (!BulkMove.bCancelRequested && bSnapshotReconciled)
		{
			RebuildBulkMovePlan();
			SubmitNextBulkMoveStep();
		}
		else
		{
			BulkMove.bAwaitingSnapshot = true;
			BulkMove.Status.Message =
				TEXT("Waiting for the authoritative inventory snapshot...");
			if (InventoryWidget != nullptr)
			{
				InventoryWidget->RefreshBulkMoveStatus();
			}
		}
	}
	else if (Result.State == AC_INVENTORY_OPERATION_TIMED_OUT)
	{
		BulkMove.ExpectedGeneration = FMath::Max<uint64>(
			BulkMove.SubmitGeneration,
			static_cast<uint64>(FMath::Max<int64>(
				0, Result.ObservedInventoryGeneration)));
		BulkMove.ExpectedExternalGeneration = FMath::Max<uint64>(BulkMove.SubmitExternalGeneration,
			static_cast<uint64>(FMath::Max<int64>(0, Result.ObservedExternalGeneration)));
		BulkMove.RequestId = 0u;
		BulkMove.bAwaitingSnapshot = true;
		BulkMove.bTimeoutReconciliation = true;
		BulkMove.Status.Message =
			TEXT("The active move timed out; waiting for an authoritative snapshot before deciding its outcome.");
		if (InventoryWidget != nullptr)
		{
			InventoryWidget->RefreshBulkMoveStatus();
		}
	}
	else if (Result.State == AC_INVENTORY_OPERATION_FAILED ||
		Result.State == AC_INVENTORY_OPERATION_INDETERMINATE ||
		Result.State == AC_INVENTORY_OPERATION_CANCELLED)
	{
		StopBulkMove(EAcInventoryBulkMoveState::Failed,
			TEXT("Bulk move stopped after the active move did not complete safely."));
	}
}

void UAcInventoryDomain::CancelBulkMove()
{
	if (BulkMove.Status.State == EAcInventoryBulkMoveState::Preview)
	{
		StopBulkMove(EAcInventoryBulkMoveState::Cancelled,
			TEXT("Bulk move preview dismissed."));
		return;
	}
	if (BulkMove.Status.State != EAcInventoryBulkMoveState::Running)
	{
		return;
	}
	BulkMove.bCancelRequested = true;
	if (BulkMove.RequestId == 0u && !BulkMove.bAwaitingSnapshot)
	{
		StopBulkMove(EAcInventoryBulkMoveState::Cancelled,
			TEXT("Bulk move cancelled."));
	}
	else
	{
		BulkMove.Status.State = EAcInventoryBulkMoveState::Cancelling;
		BulkMove.Status.Message =
			TEXT("Cancelling after the active move is reconciled...");
		if (InventoryWidget != nullptr)
		{
			InventoryWidget->RefreshBulkMoveStatus();
		}
	}
}

void UAcInventoryDomain::StopBulkMove(
	EAcInventoryBulkMoveState State, const FString& Message)
{
	BulkMove.Stop(State, Message);
	if (InventoryWidget != nullptr)
	{
		InventoryWidget->HandleBulkMoveStopped(
			State == EAcInventoryBulkMoveState::Completed);
	}
}
