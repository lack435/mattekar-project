#include "AcNativeSessionWorker.h"

#include "AcNativeSession.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcWorldDrop.h"
#include "Misc/ScopeLock.h"

static constexpr double TradeResponseSeconds = 3.0;
/** Retail's trade window closes when the partner is farther than this (gmSecureTradeUI's range check). */
static constexpr double TradeRangeMeters = 5.0;

bool FAcNativeSessionWorker::CopyExternalContainer(uint32& InOutRevision, AcExternalContainerSnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld &&
		ExternalContainer.Copy(WorldState, InventoryRevision, InOutRevision, Out);
}

bool FAcNativeSessionWorker::CopyVendor(uint32& InOutRevision, AcVendorSnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Vendor.Revision == InOutRevision || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return false;
	}
	AcProjectNativeVendor(WorldState, Vendor, Out);
	InOutRevision = Vendor.Revision;
	return true;
}

bool FAcNativeSessionWorker::CopyTrade(uint32& InOutRevision, AcTradeSession& Out, TArray<AcInventoryNode>& OutSelfItems,
	TArray<AcInventoryNode>& OutPartnerItems, uint32& OutCompletionCount) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Trade.Revision == InOutRevision || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return false;
	}
	AcProjectNativeTrade(WorldState, Trade, Out, OutSelfItems, OutPartnerItems);
	OutCompletionCount = Trade.CompletionCount;
	InOutRevision = Trade.Revision;
	return true;
}

bool FAcNativeSessionWorker::IsOtherPlayer(uint32 ObjectId) const
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && AcCore::IsOtherPlayer(WorldState, ObjectId);
}

bool FAcNativeSessionWorker::PlanWorldDrop(uint32 ItemId, uint32 TargetId, uint32 Quantity,
	AcCore::FWorldDropDecision& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return false;
	}
	AcCore::FWorldDropQuery Query{ItemId, TargetId, Quantity, ExternalContainer.GetOpenId()};
	// On a server without secure trade the item is given, as with the option off.
	Query.bTradeOnPlayer = GetClientRules().Supports(AcCore::EServerFeature::Trade) &&
		IsPlayerOptionEnabled(AcCore::DragItemOnPlayerOpensTradeOptionId);
	Query.bPlayerAirborne = bPlayerAirborne;
	Out = AcCore::PlanWorldDrop(WorldState, Query);
	return true;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestVendor(const FAcNativeVendorCommand& Command)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	if (Command.StageRevision && !MatchesVendorStageLocked(Command))
	{
		// #7812: name what differs, since the window only says the trade couldn't start.
		UE_LOG(LogAcNativeSession, Warning,
			TEXT("Vendor %s refused: the shared stage differs (vendor 0x%08X/0x%08X gen %u/%u, stage vendor 0x%08X gen %u ")
			TEXT("rev %llu asked %llu, split 0x%08X, lines %d asked %d whole=%d)"),
			Command.bSell ? TEXT("sale") : TEXT("purchase"), Vendor.Id, Command.Order.VendorId, Vendor.Generation,
			Command.SessionGeneration, DecalVendorStage.VendorId, DecalVendorStage.Generation,
			static_cast<unsigned long long>(DecalVendorStage.Revision), static_cast<unsigned long long>(Command.StageRevision),
			DecalVendorStage.SplitSourceId,
			(Command.bSell ? DecalVendorStage.SellItems : DecalVendorStage.BuyItems).Num(),
			static_cast<int32>(Command.Order.Items.size()), Command.bWholeStageSide ? 1 : 0);
		return EAcNativeGameplayResult::Unavailable;
	}
	if (IsInventoryBusyLocked())
	{
		UE_LOG(LogAcNativeSession, Warning, TEXT("Vendor %s refused: another inventory action is still in flight"),
			Command.bSell ? TEXT("sale") : TEXT("purchase"));
		return EAcNativeGameplayResult::Busy;
	}
	const EAcNativeGameplayResult Result = GameplayCommands.Enqueue(Command);
	if (Result == EAcNativeGameplayResult::Queued)
	{
		HoldInventoryLocked();
	}
	return Result;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestTrade(const FAcNativeTradeCommand& Command)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	if (Trade.bQueued)
	{
		return EAcNativeGameplayResult::Busy;
	}
	const EAcNativeGameplayResult Result = GameplayCommands.Enqueue(Command);
	Trade.bQueued = Result == EAcNativeGameplayResult::Queued;
	return Result;
}

void FAcNativeSessionWorker::SendVendor(const FAcNativeVendorCommand& Command, double Now)
{
	ReleaseUseAwaitingDone();
	PendingInventoryRequestId = Command.RequestId;
	const uint32 VendorId = Command.Order.VendorId;
	bool bCurrentStage = true;
	if (Command.StageRevision)
	{
		// A queued Buy Now can fail this recheck, so retain its stage reference before validation.
		PendingStagedVendor = Command;
		FScopeLock Lock(&UpdateMutex);
		bCurrentStage = MatchesVendorStageLocked(Command);
	}
	if (!bCurrentStage || !VendorId || VendorId != Vendor.Id || Vendor.Generation != Command.SessionGeneration ||
		Combat.IsAttacking())
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0,
			TEXT("The vendor transaction is no longer available."));
		return;
	}
	if (Command.bClose)
	{
		{
			FScopeLock Lock(&UpdateMutex);
			CloseVendorLocked(AC_VENDOR_CLOSE_USER);
		}
		FinishInventory(AC_INVENTORY_OPERATION_SUCCEEDED, AC_INVENTORY_ERROR_NONE, 0);
		return;
	}
	const AcCore::EVendorRefusal Refusal = AcCore::CheckVendorOrder(WorldState, Command.Order,
		Command.Quote, Command.bSell, Command.bAllowEmptyOrder, Command.bSingleItem);
	if (Refusal != AcCore::EVendorRefusal::None)
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0,
			AcNativeVendorRefusalText(Refusal));
		return;
	}
	const auto Type = Command.bSell ? AcCore::EInventoryActionType::Sell : AcCore::EInventoryActionType::Buy;
	const uint32 Sequence = LastActionSequence.load() + 1u;
	std::vector<uint8> Bytes = AcCore::EncodeInventoryAction(Sequence, Type, Command.Order);
	if (Bytes.empty())
	{
		FinishInventory(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, 0,
			TEXT("That vendor order could not be encoded."));
		return;
	}
	PendingInventory = {AcCore::EInventoryRefusal::None, Type, Command.Order};
	PendingInventoryItem = VendorId;
	InventoryDeadline = Now + InventoryResponseSeconds;
	if (!Command.bSell)
	{
		// #8972: the profile that answers this purchase still counts its charge.
		FScopeLock Lock(&UpdateMutex);
		WorldState.SetPendingVendorCharge(Command.Quote);
	}
	const bool bSent = !bCloseRequested.load() && Send(GameQueue, std::move(Bytes));
	if (bSent)
	{
		LastActionSequence.store(Sequence);
	}
	if (Command.bSell && Command.bAllowEmptyOrder && Command.Order.Items.empty())
	{
		// Stock sends an empty sell but receives no VendorInfo: no item transfer needs an acknowledgement.
		FinishInventory(bSent ? AC_INVENTORY_OPERATION_SUCCEEDED : AC_INVENTORY_OPERATION_FAILED,
			bSent ? AC_INVENTORY_ERROR_NONE : AC_INVENTORY_ERROR_NATIVE_NOT_READY, 0);
	}
}

void FAcNativeSessionWorker::CloseVendorLocked(uint32 Reason)
{
	const uint32 VendorId = Vendor.Id;
	AcCloseNativeVendor(WorldState, Vendor, Reason);
	if (SelectedObjectId && !FindSelectionDescriptionLocked(SelectedObjectId))
	{
		ChangeSelectionLocked(0);
	}
	RecordDecalVendorClose(VendorId);
}

void FAcNativeSessionWorker::SendStopViewing(uint32 ContainerId)
{
	const uint32 Sequence = LastActionSequence.load() + 1u;
	SendGameAction(Sequence, AcCore::EncodeInventoryAction(Sequence,
		AcCore::EInventoryActionType::StopViewingContents, ContainerId));
}

void FAcNativeSessionWorker::TickApproachRanges(double Now)
{
	// re/wire/approach-bound-windows.md: check the approach-bound windows once a second while they are open.
	uint32 LeftContainer = 0;
	bool bLeftTrade = false;
	{
		FScopeLock Lock(&UpdateMutex);
		if (Update.Phase != EAcNativeSessionPhase::InWorld)
		{
			return;
		}
		if (VendorRange.HasLeft(Vendor.Id, AcNativeUseRadius(WorldState, Vendor.Id), WorldState, PlayerMovement,
			MovementSnapshot, Now))
		{
			CloseVendorLocked(AC_VENDOR_CLOSE_RANGE);
		}
		const uint32 ContainerId = ExternalContainer.GetOpenId();
		if (ExternalContainerRange.HasLeft(ContainerId, AcNativeUseRadius(WorldState, ContainerId), WorldState,
			PlayerMovement, MovementSnapshot, Now))
		{
			// A close the player already asked for has sent its Use.
			LeftContainer = ExternalContainer.CloseForRange() ? ContainerId : 0;
		}
		bLeftTrade = TradeRange.HasLeft(WorldState.GetTrade().PartnerId, TradeRangeMeters, WorldState, PlayerMovement,
			MovementSnapshot, Now);
		Book.CheckRange(WorldState, PlayerMovement, MovementSnapshot, Now);
	}
	if (LeftContainer)
	{
		// Retail uses the container again here. A Use also stops the server walking the player to whatever they
		// used on leaving (an NPC, a door, the next corpse), and its UseDone then ends that use (#9569). This
		// ends the viewing alone.
		SendStopViewing(LeftContainer);
	}
	if (bLeftTrade)
	{
		// Retail ends the negotiation (ClientTradeSystem::CloseTradeNegotiations); the server's close follows.
		const uint32 Sequence = LastActionSequence.load() + 1u;
		SendGameAction(Sequence, AcCore::EncodeInventoryAction(Sequence, AcCore::EInventoryActionType::CloseTrade, {}));
	}
}

void FAcNativeSessionWorker::SendTrade(const FAcNativeTradeCommand& Command, double Now)
{
	using AcCore::ETradeIntent;
	using AcCore::ETradeRefusal;
	ETradeRefusal Refusal = ETradeRefusal::UnknownOperation;
	bool bSent = false;
	if (Trade.bRequiresClose && Command.Operation != AC_TRADE_OP_CLOSE)
	{
		Refusal = ETradeRefusal::ResponseTimeout;
	}
	else if (Command.Operation >= AC_TRADE_OP_OPEN && Command.Operation <= AC_TRADE_OP_CLOSE)
	{
		const auto Intent = static_cast<ETradeIntent>(Command.Operation - AC_TRADE_OP_OPEN);
		const AcCore::FTradeDecision Choice = AcCore::PlanTradeAction(WorldState, Intent, Command.TargetId,
			Command.SessionGeneration, AcCore::MaxTradeItems);
		Refusal = Choice.Refusal;
		if (Refusal == ETradeRefusal::None)
		{
			const uint32 Sequence = LastActionSequence.load() + 1u;
			std::vector<uint8> Bytes = AcCore::EncodeInventoryAction(Sequence, Choice.Type, Choice.Payload);
			bSent = !Bytes.empty() && !bCloseRequested.load() && Send(GameQueue, std::move(Bytes));
			if (bSent)
			{
				LastActionSequence.store(Sequence);
			}
			else
			{
				Refusal = ETradeRefusal::Unavailable;
			}
		}
	}
	FScopeLock Lock(&UpdateMutex);
	if (bSent)
	{
		AcRecordNativeTradeSend(WorldState, Trade, Command, Now, TradeResponseSeconds);
	}
	else
	{
		AcResolveNativeTrade(Trade, Command, Refusal);
	}
}

bool FAcNativeSession::CopyVendor(uint32& InOutRevision, AcVendorSnapshot& Out) const
{
	return Worker && Worker->CopyVendor(InOutRevision, Out);
}

bool FAcNativeSession::CopyVendorStage(FAcNativeVendorStageView& InOut) const
{
	return Worker && Worker->CopyVendorStage(InOut);
}

uint64 FAcNativeSession::EditVendorStage(const FAcNativeVendorStageEdit& Edit)
{
	return Worker ? Worker->EditVendorStage(Edit) : 0;
}

bool FAcNativeSession::CopyExternalContainer(uint32& InOutRevision, AcExternalContainerSnapshot& Out) const
{
	return Worker && Worker->CopyExternalContainer(InOutRevision, Out);
}

bool FAcNativeSession::CopyTrade(uint32& InOutRevision, AcTradeSession& Out, TArray<AcInventoryNode>& OutSelfItems,
	TArray<AcInventoryNode>& OutPartnerItems, uint32& OutCompletionCount) const
{
	return Worker && Worker->CopyTrade(InOutRevision, Out, OutSelfItems, OutPartnerItems, OutCompletionCount);
}

bool FAcNativeSession::IsOtherPlayer(uint32 ObjectId) const
{
	return Worker && Worker->IsOtherPlayer(ObjectId);
}

bool FAcNativeSession::PlanWorldDrop(uint32 ItemId, uint32 TargetId, uint32 Quantity, AcCore::FWorldDropDecision& Out) const
{
	return Worker && Worker->PlanWorldDrop(ItemId, TargetId, Quantity, Out);
}

EAcNativeGameplayResult FAcNativeSession::RequestVendor(const FAcNativeVendorCommand& Command)
{
	return Worker ? Worker->RequestVendor(Command) : EAcNativeGameplayResult::Unavailable;
}

EAcNativeGameplayResult FAcNativeSession::RequestTrade(const FAcNativeTradeCommand& Command)
{
	return Worker ? Worker->RequestTrade(Command) : EAcNativeGameplayResult::Unavailable;
}
