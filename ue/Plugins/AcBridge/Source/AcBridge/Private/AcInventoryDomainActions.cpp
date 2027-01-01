// ============================================================================
// Inventory single-item, transfer, and vendor transaction actions (issue #525)
// ============================================================================

#include "AcInventoryDomain.h"
#include "AcNotificationsDomain.h"
#include "AcExternalContainerWidget.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcGamepadCrossDomain.h"
#include "AcLobbyDomain.h"
#include "AcTargetedUse.h"
#include "AcTargetedUseDomain.h"
#include "AcInventory.h"
#include "AcInventoryHelpers.h"
#include "AcLobbyDomain.h"
#include "AcInventoryTransferPolicy.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcSettingsDomain.h"
#include "Engine/GameInstance.h"
#include "MattekarSettingsSubsystem.h"
#include "AcBridgeLog.h"
#include "AcCore/AcInventoryEvents.h"
#include "AcInventoryDragOperation.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryWidget.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"


static TAutoConsoleVariable<int32> CVarInventoryDropConfirmationLevel(
	TEXT("ac.Inventory.DropConfirmationLevel"), 2,
	TEXT("Drop confirmation: 0 ordinary off, 1 risky items, 2 every drop (default)."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarInventoryHighValueThreshold(
	TEXT("ac.Inventory.HighValueThreshold"), 250000,
	TEXT("Base-value threshold that marks Give/Drop as high value (default 250000)."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarInventoryRareIdThreshold(
	TEXT("ac.Inventory.RareIdThreshold"), 1,
	TEXT("Minimum known retail Rare ID that marks Give/Drop as rare (default 1)."),
	ECVF_Default);

bool UAcInventoryDomain::CancelVendorConfirmation()
{
	if (Vendor.Status.State != EAcVendorTransactionState::AwaitingConfirmation)
	{
		return false;
	}
	// The staged lines stay; only the question is answered.
	Vendor.Status = {};
	return true;
}

bool UAcInventoryDomain::CommitVendorTransaction(bool bConfirmed)
{
	return CommitVendor(bConfirmed, EAcVendorCommitSides::Both, 0);
}

bool UAcInventoryDomain::CommitVendorLines(EAcVendorCommitSides Sides, int64 OnlyIid)
{
	return CommitVendor(true, Sides, OnlyIid);
}

bool UAcInventoryDomain::CommitVendor(bool bConfirmed, EAcVendorCommitSides Sides, int64 OnlyIid)
{
#if WITH_DEV_AUTOMATION_TESTS
	const bool bNativeTestSink = static_cast<bool>(NativeVendorSinkForTesting);
	const bool bTestSink = static_cast<bool>(OperationSinkForTesting) || bNativeTestSink;
#else
	constexpr bool bNativeTestSink = false;
	constexpr bool bTestSink = false;
#endif
	// A part of a stack still being split off for the sell list goes with the trade, not after it.
	if (Model == nullptr || (Subsystem == nullptr && !bTestSink) || Model->IsOperationPending() ||
		IsVendorSplitSalePending() ||
		Vendor.Status.State == EAcVendorTransactionState::Running ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Preview ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Running ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Cancelling)
	{
		return false;
	}
	const bool bNative = bNativeTestSink || GetNativeVendorInput() != nullptr;
	const FAcUiVendor VendorView = Model->GetVendor();
	const TArray<FAcUiVendorStageEntry> Stage = Model->GetVendorStage();
	if (!Model->IsValid() || !Model->IsComplete() || !VendorView.bActive ||
		!VendorView.bValid || !VendorView.bComplete || Stage.Num() == 0 ||
		(bNative && (!NativeVendorStageRevision ||
			(Vendor.Status.State == EAcVendorTransactionState::AwaitingConfirmation && bConfirmed &&
			 Vendor.ConfirmationStageRevision != NativeVendorStageRevision))))
	{
		StopVendorTransaction(EAcVendorTransactionState::Failed, NSLOCTEXT("MattekarVendor", "TradeStale",
			"The vendor's goods changed first. Check your lists and try again.").ToString());
		return false;
	}
	const TArray<FString> Reasons = Model->GetVendorConfirmationReasons();
	if (Reasons.Num() != 0 && !bConfirmed)
	{
		Vendor.Status.State =
			EAcVendorTransactionState::AwaitingConfirmation;
		Vendor.ConfirmationStageRevision = NativeVendorStageRevision;
		// The question the window asks (vendor_status reads the same words).
		Vendor.Status.Message = AcInventoryHelpers::VendorConfirmationQuestion(
			VendorView, Stage, Model->GetVendorBuyTotal()).ToString();
		return true;
	}
	bool bHasSell = false;
	bool bHasBuy = false;
	for (const FAcUiVendorStageEntry& Entry : Stage)
	{
		if (OnlyIid != 0 && Entry.Iid != OnlyIid)
		{
			continue;
		}
		bHasSell |= Entry.bSell && Sides != EAcVendorCommitSides::BuyOnly;
		bHasBuy |= !Entry.bSell && Sides != EAcVendorCommitSides::SellOnly;
	}
	if (!bHasSell && !bHasBuy)
	{
		return false;
	}
	Vendor.Status = {};
	Vendor.OnlyIid = OnlyIid;
	Vendor.SaleSummary.Reset();
	Vendor.Status.State = EAcVendorTransactionState::Running;
	++Vendor.CommitSerial;
	Vendor.Status.TotalSteps = (bHasSell ? 1 : 0) + (bHasBuy ? 1 : 0);
	Vendor.bBuyPending = bHasBuy && bHasSell;
	Vendor.ApprovedBuyLines.Reset();
	if (bNative)
	{
		Vendor.NativeTransactionGeneration = static_cast<uint32>(VendorView.SessionGeneration);
		if (Vendor.bBuyPending)
		{
			Vendor.ApprovedBuyLines = Stage.FilterByPredicate([OnlyIid](const FAcUiVendorStageEntry& Entry)
			{
				return !Entry.bSell && (!OnlyIid || Entry.Iid == OnlyIid);
			});
		}
	}
	if (!SubmitVendorSide(bHasSell))
	{
		StopVendorTransaction(EAcVendorTransactionState::Failed, NSLOCTEXT("MattekarVendor", "TradeNotSent",
			"The trade couldn't start. Check your lists and try again.").ToString());
		return false;
	}
	return true;
}

bool UAcInventoryDomain::SubmitVendorSide(bool bSell)
{
#if WITH_DEV_AUTOMATION_TESTS
	const bool bNativeTestSink = static_cast<bool>(NativeVendorSinkForTesting);
	const bool bTestSink = static_cast<bool>(OperationSinkForTesting) || bNativeTestSink;
#else
	constexpr bool bNativeTestSink = false;
	constexpr bool bTestSink = false;
#endif
	// #7812: the window says only that the trade couldn't start, so the log names the check that stopped it.
	const auto NotSent = [bSell](const TCHAR* Reason, int64 Iid = 0)
	{
		UE_LOG(LogAcInventory, Warning, TEXT("Vendor: the %s was not sent: %s (item 0x%08llX)"),
			bSell ? TEXT("sale") : TEXT("purchase"), Reason, static_cast<unsigned long long>(Iid));
		return false;
	};
	if (Model == nullptr || (Subsystem == nullptr && !bTestSink))
	{
		return NotSent(TEXT("no inventory model or subsystem"));
	}
	if (Model->IsOperationPending())
	{
		return NotSent(TEXT("another inventory operation is pending"));
	}
	const FAcUiVendor VendorView = Model->GetVendor();
	UAcBridgeInput* Input = !bTestSink ? Subsystem->GetInputSource() : nullptr;
	const bool bNative = bNativeTestSink || (Input && Input->UsesNativeGameplayInput());
	if (!VendorView.bActive || !VendorView.bValid || !VendorView.bComplete ||
		VendorView.VendorIid <= 0 || VendorView.VendorIid > UINT32_MAX ||
		VendorView.CurrencyWcid <= 0 || VendorView.CurrencyWcid > UINT32_MAX ||
		VendorView.Generation <= 0 || VendorView.SessionGeneration <= 0)
	{
		return NotSent(TEXT("the vendor view is not an active, complete session"));
	}
	if (bNative && (!NativeVendorStageRevision ||
		static_cast<uint32>(VendorView.SessionGeneration) != Vendor.NativeTransactionGeneration))
	{
		return NotSent(TEXT("the native stage revision or session changed"));
	}
	FAcInventoryOperationRequest Request;
	TArray<FAcUiVendorStageEntry> StepLines;
	uint64 Total = 0u;
	for (const FAcUiVendorStageEntry& Entry : Model->GetVendorStage())
	{
		if (Entry.bSell != bSell || (Vendor.OnlyIid != 0 && Entry.Iid != Vendor.OnlyIid))
		{
			continue;
		}
		StepLines.Add(Entry);
		if (Entry.Iid <= 0 || Entry.Iid > UINT32_MAX ||
			Entry.Wcid <= 0 || Entry.Wcid > UINT32_MAX ||
			Entry.Quantity <= 0 || Entry.Quantity > (bSell && bNative ? AcCore::MaxVendorOrderAmount : AcVendorMaxLineQuantity) ||
			Entry.UnitPrice <= 0 || Entry.UnitPrice > UINT32_MAX)
		{
			return NotSent(TEXT("a line's id, class, quantity or unit price is out of range"), Entry.Iid);
		}
		if (!bSell && Entry.TotalPrice <= 0)
		{
			return NotSent(TEXT("a purchase line has no price"), Entry.Iid);
		}
		// A native sale is of the whole stack the shared stage holds. That line passed retail's own acceptance
		// when it was staged and passes it again before it is sent; the window's sellability guess from an
		// appraisal (#2552) only dims the item, as Original View sends it and the server decides (#7812).
		if (bNative && bSell && Entry.Quantity != Entry.MaximumQuantity)
		{
			return NotSent(TEXT("a sale line is no longer the whole stack"), Entry.Iid);
		}
		const uint64 LineTotal = bSell && !bNative
			? static_cast<uint64>(Entry.Quantity) * static_cast<uint64>(Entry.UnitPrice)
			: static_cast<uint64>(Entry.TotalPrice);
		if (LineTotal > UINT32_MAX || Total > UINT32_MAX - LineTotal)
		{
			return NotSent(TEXT("the total is out of range"), Entry.Iid);
		}
		AcVendorTransactionLine& Line = Request.VendorLines.AddDefaulted_GetRef();
		Line.iid = static_cast<uint32>(Entry.Iid);
		Line.wcid = static_cast<uint32>(Entry.Wcid);
		Line.quantity = static_cast<uint32>(Entry.Quantity);
		Line.unit_price = static_cast<uint32>(Entry.UnitPrice);
		Total += LineTotal;
	}
	if (Request.VendorLines.Num() == 0 || Total == 0u)
	{
		return NotSent(TEXT("no lines or a zero total"));
	}
	if (bNative && !bSell && !Vendor.ApprovedBuyLines.IsEmpty() &&
		(Vendor.ApprovedBuyLines.Num() != StepLines.Num() ||
		 StepLines.ContainsByPredicate([this](const FAcUiVendorStageEntry& Line)
		 {
			 return !Vendor.ApprovedBuyLines.ContainsByPredicate([&Line](const FAcUiVendorStageEntry& Approved)
			 {
				 return Approved.Iid == Line.Iid && Approved.Wcid == Line.Wcid && Approved.Quantity == Line.Quantity;
			 });
		 })))
	{
		return NotSent(TEXT("the purchase lines changed after they were approved"));
	}
	if (!bSell && Total > static_cast<uint64>(VendorView.AvailableCurrency))
	{
		if (UiModel)
		{
			UiModel->ShowLocalNotice(TEXT("You don't have enough money"));
		}
		return NotSent(TEXT("not enough money"));
	}
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	if (!bTestSink && !bNative && (!Writer || !Writer->EnsureOpen()))
	{
		return NotSent(TEXT("the bridge input writer is not open"));
	}
	uint32 Counter = NextRequestCounter++;
	if (Counter == 0u)
	{
		Counter = NextRequestCounter++;
	}
	Request.RequestId =
		(static_cast<uint64>(Model->GetPlayerEpoch()) << 32) | Counter;
	Request.PlayerEpoch = Model->GetPlayerEpoch();
	Request.InventoryGeneration = static_cast<uint64>(Model->GetGeneration());
	Request.VendorGeneration = static_cast<uint64>(VendorView.Generation);
	Request.Action = AC_INVENTORY_ACTION_VENDOR_COMMIT;
	Request.Flags = bSell
		? AC_INVENTORY_REQUEST_VENDOR_SELL
		: AC_INVENTORY_REQUEST_VENDOR_BUY;
	Request.SourceIid = static_cast<uint32>(VendorView.VendorIid);
	Request.VendorSessionGeneration =
		static_cast<uint32>(VendorView.SessionGeneration);
	Request.VendorCurrencyWcid = static_cast<uint32>(VendorView.CurrencyWcid);
	Request.VendorTotal = static_cast<uint32>(Total);
#if WITH_DEV_AUTOMATION_TESTS
	const bool bSent = bNativeTestSink ? NativeVendorSinkForTesting(Request, NativeVendorStageRevision) :
		bTestSink ? OperationSinkForTesting(Request) :
		bNative ? Input->RequestNativeVendor(Request, NativeVendorStageRevision, !Vendor.OnlyIid) :
		Writer->SubmitInventoryOperation(Request);
#else
	const bool bSent = bNative ? Input->RequestNativeVendor(Request, NativeVendorStageRevision, !Vendor.OnlyIid) :
		Writer->SubmitInventoryOperation(Request);
#endif
	if (!bSent)
	{
		return NotSent(bNative ? TEXT("the native session refused the request") : TEXT("the request could not be queued"));
	}
	// #2687: the items being sold fade with their sell mark until the sale lands; a purchase's lines are the
	// vendor's goods, which no item tile shows.
	TArray<int64> SoldIids;
	if (bSell)
	{
		for (const FAcUiVendorStageEntry& Line : StepLines)
		{
			SoldIids.Add(Line.Iid);
		}
	}
	Vendor.RequestId = Request.RequestId;
	Vendor.bCurrentStepSell = bSell;
	Vendor.StepLines = MoveTemp(StepLines);
	Vendor.StepPurse = VendorView.AvailableCurrency;
	Vendor.Status.Message = bSell
		? NSLOCTEXT("MattekarVendor", "Selling", "Selling your sell list.").ToString()
		: NSLOCTEXT("MattekarVendor", "Buying", "Buying your buy list.").ToString();
	Model->MarkOperationSubmitted(
		Request.RequestId, Request.Action, Request.SourceIid, MoveTemp(SoldIids));
	return true;
}

/** How long an unreported sale waits for the snapshots its result saw before it is settled anyway. */
static constexpr double VendorReconcileWaitSeconds = 2.0;

void UAcInventoryDomain::HandleVendorTransactionResult(
	const FAcUiInventoryOperationResult& Result)
{
	if (Vendor.Status.State != EAcVendorTransactionState::Running ||
		Result.RequestId != static_cast<int64>(Vendor.RequestId) ||
		Result.Action != AC_INVENTORY_ACTION_VENDOR_COMMIT)
	{
		return;
	}
	const bool bTerminal =
		Result.State == AC_INVENTORY_OPERATION_SUCCEEDED ||
		Result.State == AC_INVENTORY_OPERATION_FAILED ||
		Result.State == AC_INVENTORY_OPERATION_CANCELLED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		Result.State == AC_INVENTORY_OPERATION_INDETERMINATE;
	if (!bTerminal)
	{
		return;
	}
	Vendor.RequestId = 0u;
	const bool bUnknownSale = Vendor.bCurrentStepSell && !Vendor.StepLines.IsEmpty() &&
		(Result.State == AC_INVENTORY_OPERATION_INDETERMINATE || Result.State == AC_INVENTORY_OPERATION_TIMED_OUT);
	if (bUnknownSale)
	{
		// Nobody said: the pack and the purse will, once the snapshots the bridge saw at the end have
		// arrived (results are read before the frame's snapshots). TickVendorFollowUp settles it.
		Vendor.bReconcilePending = true;
		Vendor.ReconcileResult = Result;
		Vendor.ReconcileDeadline = FPlatformTime::Seconds() + VendorReconcileWaitSeconds;
		return;
	}
	FinishVendorStep(Result);
}

void UAcInventoryDomain::FinishVendorStep(const FAcUiInventoryOperationResult& Result)
{
	if (Result.State != AC_INVENTORY_OPERATION_SUCCEEDED && !ReconcileVendorSale())
	{
		// What stays staged is what did not go: the failed step's lines (a refused sale names them).
		StopVendorTransaction(EAcVendorTransactionState::Failed, AcInventoryHelpers::VendorRefusalText(
			Result.State, Result.Error, Vendor.bCurrentStepSell, Vendor.Status.CompletedSteps > 0,
			Vendor.StepLines).ToString());
		return;
	}
	if (Vendor.Status.State != EAcVendorTransactionState::Running)
	{
		// The reconcile settled it (a partial sale).
		return;
	}
	const FString StepSummary = AcInventoryHelpers::VendorTradeSummary(
		Model->GetVendor(), Vendor.StepLines, Vendor.bCurrentStepSell).ToString();
	// The lines the step sent leave the list; the rest stay staged.
	if (!GetNativeVendorInput())
	{
		for (const FAcUiVendorStageEntry& Line : Vendor.StepLines)
		{
			Model->UnstageVendorItem(Line.Iid, Line.bSell);
		}
	}
	++Vendor.Status.CompletedSteps;
	if (Vendor.bCurrentStepSell && Vendor.bBuyPending)
	{
		Vendor.bBuyPending = false;
		Vendor.bAwaitingSnapshot = true;
		if (Result.State != AC_INVENTORY_OPERATION_SUCCEEDED)
		{
			// Settled from the snapshots the model holds now (ReconcileVendorSale): the purchase goes
			// against those.
			Vendor.ExpectedGeneration = static_cast<uint64>(FMath::Max<int64>(Model->GetVendor().Generation, 0));
			Vendor.ExpectedInventoryGeneration = static_cast<uint64>(FMath::Max<int64>(Model->GetGeneration(), 0));
		}
		else
		{
			Vendor.ExpectedGeneration =
				Result.ObservedVendorGeneration > 0
					? static_cast<uint64>(Result.ObservedVendorGeneration)
					: LastVendorGeneration + 1u;
			// The sale moved items and coins too: the purchase names the inventory generation the
			// bridge validates against, so it waits for the inventory the sale left as well.
			Vendor.ExpectedInventoryGeneration =
				Result.ObservedInventoryGeneration > 0
					? static_cast<uint64>(Result.ObservedInventoryGeneration) : 0u;
		}
		Vendor.SaleSummary = StepSummary;
		Vendor.Status.Message = NSLOCTEXT("MattekarVendor", "SoldRefreshing",
			"Sold. Waiting for the vendor's new prices before buying.").ToString();
		return;
	}
	// The game says nothing of a sale (ACE sends no notice): the footer names the whole trade.
	StopVendorTransaction(EAcVendorTransactionState::Completed, Vendor.SaleSummary.IsEmpty() ? StepSummary
		: FString::Printf(TEXT("%s %s"), *Vendor.SaleSummary, *StepSummary));
}

bool UAcInventoryDomain::ReconcileVendorSale()
{
	if (!Vendor.bCurrentStepSell || Vendor.StepLines.IsEmpty() || !Model)
	{
		return false;
	}
	// Nobody said: the pack and the purse do. An item no longer owned was sold; with none gone yet, a
	// purse that rose by the whole payout says the sale landed before the pack caught up (not at a
	// vendor that takes another currency: its purse counts that currency, and a sale pays pyreals).
	TArray<FAcUiVendorStageEntry> Sold;
	TArray<FAcUiVendorStageEntry> Unsold;
	int64 Payout = 0;
	for (const FAcUiVendorStageEntry& Line : Vendor.StepLines)
	{
		FAcUiInventoryItem Owned;
		if (Model->FindItem(Line.Iid, Owned))
		{
			Unsold.Add(Line);
		}
		else
		{
			Sold.Add(Line);
		}
		Payout += Line.TotalPrice;
	}
	const FAcUiVendor VendorView = Model->GetVendor();
	const bool bPaidInFull = !VendorView.bAlternateCurrency && Payout > 0 &&
		VendorView.AvailableCurrency - Vendor.StepPurse == Payout;
	if (Sold.Num() == Vendor.StepLines.Num() || (Sold.IsEmpty() && bPaidInFull))
	{
		// The whole sale landed: the success path carries on (and to the purchase after it).
		return true;
	}
	if (Sold.IsEmpty())
	{
		return false;
	}
	int64 SoldAmount = 0;
	for (const FAcUiVendorStageEntry& Line : Sold)
	{
		SoldAmount += Line.TotalPrice;
		if (!GetNativeVendorInput())
		{
			Model->UnstageVendorItem(Line.Iid, true);
		}
	}
	// Part of it: what went is said and unstaged, the rest stays on the sell list.
	StopVendorTransaction(EAcVendorTransactionState::Failed, AcInventoryHelpers::VendorPartialSaleText(
		Sold.Num(), Vendor.StepLines.Num(), SoldAmount, Unsold).ToString());
	Vendor.Status.bPartly = true;
	return true;
}

void UAcInventoryDomain::StopVendorTransaction(
	EAcVendorTransactionState State, const FString& Message)
{
	Vendor.Stop(State, Message);
}

bool UAcInventoryDomain::SubmitOperation(uint32 Action, int64 SourceIid,
	int64 TargetIid, int64 DestinationIid, uint32 OrdinalOrWieldLocation,
	uint32 Quantity, bool bMergeFromGround)
{
#if WITH_DEV_AUTOMATION_TESTS
	const bool bTestSink = static_cast<bool>(OperationSinkForTesting);
#else
	constexpr bool bTestSink = false;
#endif
	if (Model == nullptr || (Subsystem == nullptr && !bTestSink) || !Model->IsValid() ||
		!Model->IsComplete() || Model->IsOperationPending() || SourceIid <= 0 ||
		SourceIid > 0xFFFFFFFFll || TargetIid < 0 || TargetIid > 0xFFFFFFFFll ||
		DestinationIid < 0 || DestinationIid > 0xFFFFFFFFll)
	{
		return false;
	}
	FAcUiInventoryItem Source;
	const bool bExternalClose = Action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL;
	const bool bExternalTake = Action == AC_INVENTORY_ACTION_TAKE_PREFERRED ||
		Action == AC_INVENTORY_ACTION_TAKE_EXACT;
	const bool bExternalStore = Action == AC_INVENTORY_ACTION_STORE_EXACT;
	const bool bExternalHookPlacement = Action == AC_INVENTORY_ACTION_PLACE_HOOK_EXACT;
	const bool bExternalSplit = Action == AC_INVENTORY_ACTION_SPLIT && IsExternalStoreDestination(DestinationIid);
	const bool bExternalDeposit = bExternalStore || bExternalHookPlacement || bExternalSplit;
	const bool bExternalSource = bExternalClose || bExternalTake;
	// #2290: a ground split's source is in neither snapshot (the bridge reads its weenie); #2300: or it is a
	// stack in the open container, whose session the request names as a Take's does; #3491: or the open
	// container itself, lying on the ground.
	const bool bPartOfStack = Action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD;
	const bool bPartFromContainer = bPartOfStack && IsExternalStack(SourceIid);
	bool bHasSource = false;
	if (bMergeFromGround)
	{
		bHasSource = IsGroundObject(SourceIid);
	}
	else if (bPartOfStack)
	{
		bHasSource = bPartFromContainer || IsWorldObject(SourceIid);
	}
	else
	{
		bHasSource = bExternalSource ? Model->FindExternalItem(SourceIid, Source) : Model->FindItem(SourceIid, Source);
	}
	if (!bHasSource)
	{
		return false;
	}
	UAcBridgeInput* Input = !bTestSink ? Subsystem->GetInputSource() : nullptr;
	const bool bNative = Input && Input->UsesNativeGameplayInput();
	FAcBridgeInputWriter* Writer = Input ? Input->GetWriter() : nullptr;
	if (!bTestSink && !bNative && (!Writer || !Writer->EnsureOpen()))
	{
		return false;
	}
	uint32 Counter = NextRequestCounter++;
	if (Counter == 0u)
	{
		Counter = NextRequestCounter++;
	}
	const uint64 RequestId = (static_cast<uint64>(Model->GetPlayerEpoch()) << 32) |
		Counter;
	FAcInventoryOperationRequest Request;
	Request.RequestId = RequestId;
	Request.PlayerEpoch = Model->GetPlayerEpoch();
	Request.InventoryGeneration = static_cast<uint64>(Model->GetGeneration());
	if (bExternalSource || bExternalDeposit || bPartFromContainer)
	{
		const FAcUiExternalContainer Container = Model->GetExternalContainer();
		if (!Container.bActive || !Container.bValid || !Container.bComplete ||
			Container.RootIid <= 0 || Container.Generation <= 0 ||
			(bExternalClose && Container.RootIid != SourceIid) ||
			(bExternalTake && Container.RootIid != TargetIid) ||
			(bExternalStore && (Container.RootIid != TargetIid || !IsExternalStoreDestination(DestinationIid))) ||
			(bExternalHookPlacement && (Container.RootIid != TargetIid ||
				Container.RootIid != DestinationIid || !Container.bHouseHook)))
		{
			return false;
		}
		Request.ExternalGeneration = static_cast<uint64>(Container.Generation);
	}
	Request.Action = Action;
	Request.Flags = bMergeFromGround && !bNative
		? AC_INVENTORY_REQUEST_MERGE_FROM_GROUND : AC_INVENTORY_REQUEST_NONE;
	Request.SourceIid = static_cast<uint32>(SourceIid);
	Request.TargetIid = static_cast<uint32>(TargetIid);
	Request.DestinationIid = static_cast<uint32>(DestinationIid);
	Request.OrdinalOrWieldLocation = OrdinalOrWieldLocation;
	Request.Quantity = Quantity;
	// Stock reads its own slider. Native carries the amount for a direct equip or Use that can wield.
	if (bNative && !Source.bWielded && !Source.bContainerSlot && Source.StackSize > 1 &&
		(Action == AC_INVENTORY_ACTION_EQUIP_AUTOMATIC || Action == AC_INVENTORY_ACTION_EQUIP_EXACT ||
			Action == AC_INVENTORY_ACTION_EQUIP_SLOT ||
			(Action == AC_INVENTORY_ACTION_USE && Source.ValidWieldLocations != 0)))
	{
		const int32 SelectedAmount = GetDragQuantity(SourceIid, Source.StackSize);
		if (SelectedAmount < Source.StackSize)
		{
			Request.Quantity = static_cast<uint32>(SelectedAmount);
		}
	}
	const bool bSent =
#if WITH_DEV_AUTOMATION_TESTS
		bTestSink ? OperationSinkForTesting(Request) :
#endif
		(bNative ? Input->RequestNativeInventory(Request, bMergeFromGround) : Writer->SubmitInventoryOperation(Request));
	if (!bSent)
	{
		return false;
	}
	Model->MarkOperationSubmitted(RequestId, Action, Request.SourceIid, {}, Request.TargetIid);
	// The loot window shows the request at once: a Take's item fades (#2036), Loot all waits.
	RefreshStoreAction();
	return true;
}

bool UAcInventoryDomain::UseItem(int64 Iid)
{
	if (TargetedUse != nullptr)
	{
		// Retail's ItemHolder::UseObject: in target mode the item is the target; an owned item whose use
		// needs one (a salvage bag, a healing kit, a key) enters target mode instead of being used.
		if (TargetedUse->IsArmed())
		{
			return TargetedUse->Acquire(Iid);
		}
		// Its Protected question or its use is still out: nothing else is used meanwhile.
		if (TargetedUse->IsBusy())
		{
			return false;
		}
		FAcUiInventoryItem Item;
		if (Model != nullptr && Model->FindItem(Iid, Item) && AcTargetedUse::NeedsTarget(Item))
		{
			return TargetedUse->Begin(Iid);
		}
	}
	return SubmitOperation(AC_INVENTORY_ACTION_USE, Iid, 0, 0, 0u, 0u);
}

bool UAcInventoryDomain::UseItemByDoubleClick(int64 Iid)
{
	// Retail's double-click (ItemHolder_UseObject(iid, 0, 0)) asks ItemHolder_DetermineUseResult first: an item the
	// player wears answers 2, an unworn wieldable 3 or 4, and every such answer goes to CPlayerSystem::UsingItem,
	// which takes it off or puts it on. Only an item with none of them reaches the useability's targeted bits.
	// UseItem already wields an unworn wieldable; a worn one is the client's plain Use here, never target mode.
	FAcUiInventoryItem Item;
	const bool bTargetModeFirst = TargetedUse != nullptr && (TargetedUse->IsArmed() || TargetedUse->IsBusy());
	if (!bTargetModeFirst && Model != nullptr && Model->FindItem(Iid, Item) && Item.bWielded)
	{
		return SubmitOperation(AC_INVENTORY_ACTION_USE, Iid, 0, 0, 0u, 0u);
	}
	return UseItem(Iid);
}

bool UAcInventoryDomain::UseItemWithoutTargetMode(int64 Iid)
{
	return SubmitOperation(AC_INVENTORY_ACTION_USE, Iid, 0, 0, 0u, 0u);
}

bool UAcInventoryDomain::UseSourceOnTarget(int64 SourceIid, int64 TargetIid)
{
	return SubmitOperation(AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET,
		SourceIid, TargetIid, 0, 0u, 0u);
}

UAcGamepadCrossDomain* UAcInventoryDomain::GetGamepadCrosses() const
{
	return Subsystem ? Subsystem->GetDomain<UAcGamepadCrossDomain>() : nullptr;
}

UAcSettingsModel* UAcInventoryDomain::GetSettingsModel() const
{
	if (SettingsModelForTesting != nullptr)
	{
		return SettingsModelForTesting;
	}
	const UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	const UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	const UMattekarSettingsSubsystem* Settings = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	return Settings != nullptr ? Settings->GetSettingsModel() : nullptr;
}

bool UAcInventoryDomain::RequestGameplayOption(FName Id, bool bValue)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (GameplayOptionSinkForTesting)
	{
		return GameplayOptionSinkForTesting(Id, bValue);
	}
#endif
	UAcSettingsDomain* SettingsDomain = Subsystem != nullptr ? Subsystem->GetDomain<UAcSettingsDomain>() : nullptr;
	return SettingsDomain != nullptr && SettingsDomain->RequestGameplayOption(Id, bValue);
}

void UAcInventoryDomain::Notify(const FText& Text, EAcNotificationSeverity Severity) const
{
	if (Notifications != nullptr)
	{
		Notifications->Post(Text, Severity);
	}
}

void UAcInventoryDomain::WithdrawNotice(const FText& Text) const
{
	if (Notifications)
	{
		Notifications->Withdraw(Text);
	}
}

FString UAcInventoryDomain::FindObjectName(int64 Iid) const
{
	FAcUiInventoryItem Item;
	if (Iid == 0)
	{
		return FString();
	}
	if (Model != nullptr && (Model->FindItem(Iid, Item) || Model->FindExternalItem(Iid, Item)) && !Item.Name.IsEmpty())
	{
		return Item.Name;
	}
	if (UiModel == nullptr)
	{
		return FString();
	}
	if (const FAcUiSelection& Selection = UiModel->GetSelection(); Selection.SelectedIid == Iid && !Selection.Name.IsEmpty())
	{
		return Selection.Name;
	}
	for (const FAcUiRadarContact& Contact : UiModel->GetRadar().Contacts)
	{
		if (Contact.ObjectIid == Iid && !Contact.Name.IsEmpty())
		{
			return Contact.Name;
		}
	}
	return FString();
}

bool UAcInventoryDomain::EquipItemAutomatic(int64 Iid)
{
	return SubmitOperation(AC_INVENTORY_ACTION_EQUIP_AUTOMATIC, Iid, 0, 0, 0u, 0u);
}

bool UAcInventoryDomain::EquipItemExact(int64 Iid, int64 WieldLocation)
{
	if (WieldLocation <= 0 || WieldLocation > 0xFFFFFFFFll)
	{
		return false;
	}
	return SubmitOperation(AC_INVENTORY_ACTION_EQUIP_EXACT, Iid, 0, 0,
		static_cast<uint32>(WieldLocation), 0u);
}

bool UAcInventoryDomain::StowItem(int64 Iid)
{
	return SubmitOperation(AC_INVENTORY_ACTION_STOW, Iid, 0, 0, 0u, 0u);
}

bool UAcInventoryDomain::MoveItemExact(int64 Iid, int64 ContainerIid, int32 Ordinal)
{
	// A worn item too: the server unequips it into that place (retail's drag from the doll to a pack;
	// live-verified on ACE, P3-20a). A side pack (one directly in the player) moves only between the player's
	// container slots (#3487).
	FAcUiInventoryItem Item;
	const int64 PlayerIid = Model != nullptr ? static_cast<int64>(Model->GetPlayerIid()) : 0;
	return Ordinal >= 0 && Model != nullptr && Model->FindItem(Iid, Item) &&
		(!Item.bContainerSlot || (ContainerIid == PlayerIid && Item.ParentIid == PlayerIid)) &&
		SubmitOperation(AC_INVENTORY_ACTION_MOVE_EXACT, Iid, 0, ContainerIid,
			static_cast<uint32>(Ordinal), 0u);
}

bool UAcInventoryDomain::CanEquipToSlot(const FAcUiInventoryItem& Item, int64 SlotLocation)
{
	// The doll's slots: one location bit each, and the weapon slot (melee, missile, held, two-handed).
	constexpr int64 MeleeWeapon = 0x00100000;
	constexpr int64 Shield = 0x00200000;
	constexpr int64 WeaponSlot = 0x03500000;
	if (Item.bContainerSlot || SlotLocation <= 0 || SlotLocation > 0xFFFFFFFFll ||
		(SlotLocation != WeaponSlot && (SlotLocation & (SlotLocation - 1)) != 0))
	{
		return false;
	}
	// A melee weapon goes on the shield slot too: dual wield (gmPaperDollUI::AcceptDragObject).
	const bool bDualWield = SlotLocation == Shield && (Item.ValidWieldLocations & MeleeWeapon) != 0;
	return bDualWield || (Item.ValidWieldLocations & SlotLocation) != 0;
}

bool UAcInventoryDomain::EquipItemToSlot(int64 Iid, int64 SlotLocation)
{
	FAcUiInventoryItem Item;
	if (Model == nullptr || !Model->FindItem(Iid, Item) || !CanEquipToSlot(Item, SlotLocation) ||
		(Item.bWielded && (Item.CurrentWieldLocation & SlotLocation) != 0))
	{
		return false;
	}
	// A sigil slot the player has not unlocked (its aetheria bit known and clear: 1 blue, 2 yellow, 4 red)
	// is never asked about; retail's doll hides it. Unknown bits leave it to the server.
	const uint32 SigilBit = SlotLocation == 0x10000000 ? 1u : SlotLocation == 0x20000000 ? 2u : SlotLocation == 0x40000000 ? 4u : 0u;
	if (SigilBit != 0u && Model->IsAetheriaKnown() && (static_cast<uint32>(Model->GetAetheriaBitfield()) & SigilBit) == 0u)
	{
		return false;
	}
	return SubmitOperation(AC_INVENTORY_ACTION_EQUIP_SLOT, Iid, 0, 0, static_cast<uint32>(SlotLocation), 0u);
}

bool UAcInventoryDomain::MergeItem(int64 SourceIid, int64 TargetIid, int32 Quantity)
{
	return Quantity > 0 && SubmitOperation(AC_INVENTORY_ACTION_MERGE,
		SourceIid, TargetIid, 0, 0u, static_cast<uint32>(Quantity));
}

bool UAcInventoryDomain::MergeGroundStack(int64 SourceIid, int64 TargetIid, int32 Quantity)
{
	return Quantity > 0 && SubmitOperation(AC_INVENTORY_ACTION_MERGE,
		SourceIid, TargetIid, 0, 0u, static_cast<uint32>(Quantity), true);
}

bool UAcInventoryDomain::SplitItem(int64 Iid, int64 ContainerIid, int32 Ordinal,
	int32 Quantity)
{
	return Ordinal >= 0 && Quantity > 0 && SubmitOperation(
		AC_INVENTORY_ACTION_SPLIT, Iid, 0, ContainerIid,
		static_cast<uint32>(Ordinal), static_cast<uint32>(Quantity));
}

void UAcInventoryDomain::SetStackSplit(int64 Iid, int32 Quantity)
{
	StackSplitIid = Iid;
	StackSplitQuantity = Quantity;
}

void UAcInventoryDomain::ClearStackSplit()
{
	StackSplitIid = 0;
	StackSplitQuantity = 0;
}

int32 UAcInventoryDomain::GetDragQuantity(int64 Iid, int32 StackSize) const
{
	return Iid != 0 && Iid == StackSplitIid ? FMath::Clamp(StackSplitQuantity, 1, FMath::Max(1, StackSize)) : StackSize;
}

int32 UAcInventoryDomain::GetRetailVendorPurchaseQuantity(const FAcUiVendorItem& Good, int32 DisplayedCount) const
{
	// Retail's toolbar starts these vendor item types at one (re/wire/ui-toolbar.md, "Selected-object display").
	constexpr uint32 SingleUnitVendorTypes = 0x0DC41CB0u;
	if ((static_cast<uint32>(Good.ItemType) & SingleUnitVendorTypes) != 0u && Good.Iid != StackSplitIid)
	{
		return 1;
	}
	return GetDragQuantity(Good.Iid, DisplayedCount);
}

FAcUiInventoryTransferDecision UAcInventoryDomain::EvaluateTransferRequest(
	const FAcUiInventoryTransferRequest& Request) const
{
	FAcUiInventoryTransferDecision Result;
	if (Model == nullptr || !Model->IsValid() || !Model->IsComplete())
	{
		Result.Error = 10;
		Result.Message = TEXT("A complete authoritative inventory is required.");
		return Result;
	}
	if (Model->IsOperationPending())
	{
		Result.Error = 8;
		Result.Message = TEXT("Another inventory request is still active.");
		return Result;
	}
	if (Request.ExpectedBridgeEpoch != Model->GetBridgeEpochForRequest() ||
		Request.ExpectedPlayerEpoch != Model->GetPlayerEpochForRequest() ||
		Request.ExpectedInventoryGeneration != Model->GetGeneration())
	{
		Result.Error = 7;
		Result.Message = TEXT("The inventory changed; reopen the action and review it again.");
		return Result;
	}
	FAcUiInventoryItem Item;
	if (!Model->FindItem(Request.SourceIid, Item))
	{
		Result.Error = 9;
		Result.Message = TEXT("The source item is no longer owned.");
		return Result;
	}

	AcInventoryTransferPolicyInput Input;
	Input.action = Request.Action == EAcInventoryTransferAction::Give
		? AC_INVENTORY_TRANSFER_POLICY_GIVE
		: Request.Action == EAcInventoryTransferAction::Drop
			? AC_INVENTORY_TRANSFER_POLICY_DROP : 0u;
	Input.source_iid = Request.SourceIid > 0 &&
		Request.SourceIid <= 0xFFFFFFFFll
			? static_cast<uint32>(Request.SourceIid) : 0u;
	Input.target_iid = Request.TargetIid > 0 &&
		Request.TargetIid <= 0xFFFFFFFFll
			? static_cast<uint32>(Request.TargetIid) : 0u;
	Input.player_iid = Model->GetPlayerIid();
	Input.quantity = Request.Quantity > 0
		? static_cast<uint32>(Request.Quantity) : 0u;
	Input.stack_size = Item.StackSize > 0
		? static_cast<uint32>(Item.StackSize) : 1u;
	Input.rare_id = Item.RareId > 0 ? static_cast<uint32>(Item.RareId) : 0u;
	Input.rare_id_threshold = static_cast<uint32>(FMath::Max(
		0, CVarInventoryRareIdThreshold.GetValueOnGameThread()));
	Input.base_value = Item.BaseValue > 0
		? static_cast<uint32>(Item.BaseValue) : 0u;
	Input.high_value_threshold = static_cast<uint32>(FMath::Max(
		0, CVarInventoryHighValueThreshold.GetValueOnGameThread()));
	Input.drop_confirmation_level = static_cast<uint32>(FMath::Clamp(
		CVarInventoryDropConfirmationLevel.GetValueOnGameThread(), 0, 2));
	Input.rarity_known =
		(Item.MetadataFlags & AC_INVENTORY_META_RARITY) != 0;
	Input.value_known =
		(Item.MetadataFlags & AC_INVENTORY_META_BURDEN_VALUE) != 0;
	Input.equipped = Item.bWielded;
	Input.protected_item = Item.bProtected;
	Input.force_protected = Request.bForceProtected;
	Input.confirmed = Request.bConfirmed;
	const AcInventoryTransferPolicyDecision Decision =
		AcInventoryEvaluateTransfer(Input);
	Result.bAllowed = Decision.allowed;
	Result.bRequiresProtectedForce = Decision.requires_force;
	Result.bRequiresConfirmation = Decision.requires_confirmation;
	Result.ReasonFlags = static_cast<int64>(Decision.reasons);
	Result.Error = static_cast<int32>(Decision.error);

	if (Decision.allowed)
	{
		Result.Message = TEXT("Ready.");
		return Result;
	}
	if (Decision.error == AC_INVENTORY_TRANSFER_POLICY_PROTECTED)
	{
		Result.Message =
			TEXT("Protected item: explicit force override and confirmation are required.");
		return Result;
	}
	if (Decision.error == AC_INVENTORY_TRANSFER_POLICY_CONFIRMATION_REQUIRED)
	{
		TArray<FString> Reasons;
		if ((Decision.reasons & AC_INVENTORY_TRANSFER_REASON_PROTECTED) != 0u)
			Reasons.Add(TEXT("Protected override"));
		if ((Decision.reasons & AC_INVENTORY_TRANSFER_REASON_EQUIPPED) != 0u)
			Reasons.Add(TEXT("equipped item"));
		if ((Decision.reasons & AC_INVENTORY_TRANSFER_REASON_RARE) != 0u)
			Reasons.Add(TEXT("rare item"));
		if ((Decision.reasons & AC_INVENTORY_TRANSFER_REASON_HIGH_VALUE) != 0u)
			Reasons.Add(TEXT("high-value item"));
		if ((Decision.reasons & AC_INVENTORY_TRANSFER_REASON_EVERY_DROP) != 0u)
			Reasons.Add(TEXT("drop confirmation policy"));
		Result.Message = FString::Printf(TEXT("Confirmation required: %s."),
			*FString::Join(Reasons, TEXT(", ")));
		return Result;
	}
	switch (Decision.error)
	{
	case AC_INVENTORY_TRANSFER_POLICY_INVALID_TARGET:
		Result.Message = TEXT("Give requires a non-self player or NPC target.");
		break;
	case AC_INVENTORY_TRANSFER_POLICY_INVALID_QUANTITY:
		Result.Message = TEXT("Quantity must be between one and the owned stack size.");
		break;
	default:
		Result.Message = TEXT("The transfer request is invalid.");
		break;
	}
	return Result;
}

bool UAcInventoryDomain::SubmitTransferRequest(
	const FAcUiInventoryTransferRequest& Request)
{
	const FAcUiInventoryTransferDecision Decision =
		EvaluateTransferRequest(Request);
	if (!Decision.bAllowed)
	{
		return false;
	}
	const uint32 Action = Request.Action == EAcInventoryTransferAction::Give
		? AC_INVENTORY_ACTION_GIVE : AC_INVENTORY_ACTION_DROP;
	return SubmitOperation(Action, Request.SourceIid, Request.TargetIid, 0,
		0u, static_cast<uint32>(Request.Quantity));
}

bool UAcInventoryDomain::GiveItemToSelectedTarget(int64 Iid, int32 Quantity,
	bool bForceProtected, bool bConfirmed)
{
	if (Model == nullptr || UiModel == nullptr)
	{
		return false;
	}
	const int64 TargetIid = GetSelectedGiveTargetIid();
	if (TargetIid == 0)
	{
		return false;
	}
	FAcUiInventoryTransferRequest Request = Model->MakeTransferRequest(
		EAcInventoryTransferAction::Give, Iid, TargetIid, Quantity);
	Request.bForceProtected = bForceProtected;
	Request.bConfirmed = bConfirmed;
	return SubmitTransferRequest(Request);
}

bool UAcInventoryDomain::DropItem(int64 Iid, int32 Quantity,
	bool bForceProtected, bool bConfirmed)
{
	if (Model == nullptr)
	{
		return false;
	}
	FAcUiInventoryTransferRequest Request = Model->MakeTransferRequest(
		EAcInventoryTransferAction::Drop, Iid, 0, Quantity);
	Request.bForceProtected = bForceProtected;
	Request.bConfirmed = bConfirmed;
	return SubmitTransferRequest(Request);
}

int64 UAcInventoryDomain::GetSelectedGiveTargetIid() const
{
	if (UiModel == nullptr)
	{
		return 0;
	}
	const FAcUiSelection& Selection = UiModel->GetSelection();
	if (!Selection.bValid || !Selection.bHasTarget)
	{
		return 0;
	}
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	const bool bNobody = Lobby && Lobby->IsNativeBackend() &&
		!Lobby->CanNativeBeOfferedItems(static_cast<uint32>(Selection.SelectedIid));
	return bNobody ? 0 : Selection.SelectedIid;
}

UAcBridgeInput* UAcInventoryDomain::GetGamepadInUse() const
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
#if WITH_DEV_AUTOMATION_TESTS
	Input = InputForTesting ? InputForTesting.Get() : Input;
#endif
	return Input ? Input->IfGamepadInUse() : nullptr;
}

int64 UAcInventoryDomain::GetGamepadGiveTarget() const
{
	const int64 TargetIid = GetSelectedGiveTargetIid();
#if WITH_DEV_AUTOMATION_TESTS
	if (GiveTargetForTesting)
	{
		return GiveTargetForTesting(TargetIid) ? TargetIid : 0;
	}
#endif
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeGiveTarget(static_cast<uint32>(TargetIid)) ? TargetIid : 0;
}

bool UAcInventoryDomain::TakeItemPreferred(int64 Iid)
{
	if (Model == nullptr)
	{
		return false;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	return Container.bActive && Container.bValid && Container.bComplete &&
		SubmitOperation(AC_INVENTORY_ACTION_TAKE_PREFERRED, Iid,
			Container.RootIid, 0, 0u, 0u);
}

bool UAcInventoryDomain::TakeItemExact(int64 Iid, int64 ContainerIid, int32 Ordinal)
{
	if (Model == nullptr || Ordinal < 0 || ContainerIid <= 0)
	{
		return false;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	return Container.bActive && Container.bValid && Container.bComplete &&
		SubmitOperation(AC_INVENTORY_ACTION_TAKE_EXACT, Iid,
			Container.RootIid, ContainerIid, static_cast<uint32>(Ordinal), 0u);
}

bool UAcInventoryDomain::TakeItemExactToSelectedContainer(int64 Iid)
{
	return CanTakeItemExactToSelectedContainer() &&
		InventoryWidget->TakeExternalItemToContainer(
			Iid, InventoryWidget->GetSelectedContainerIid());
}

uint32 UAcInventoryDomain::FindOriginalViewOpenPack() const
{
	// Only retail's window takes pick-ups into the pack it shows; the Remastered inventory keeps them in the main pack.
	const int64 Iid = InventoryWidget && InventoryWidget->IsRetailWindowMode() ?
		InventoryWidget->GetSelectedContainerIid() : 0;
	return Iid > 0 && Iid <= static_cast<int64>(MAX_uint32) ? static_cast<uint32>(Iid) : 0u;
}

bool UAcInventoryDomain::CanTakeItemExactToSelectedContainer() const
{
	return Model != nullptr && Model->IsValid() && Model->IsComplete() &&
		!Model->IsOperationPending() && InventoryWidget != nullptr &&
		InventoryWidget->IsInventoryOpen() &&
		InventoryWidget->GetSelectedContainerIid() > 0;
}

/**
 * The first ordinal of DestinationIid (the open container's root, or one of its packs) that holds nothing
 * of Item's kind (item or pack), or -1. A pack takes only items (#1800).
 */
static int32 FindFreeExternalOrdinal(const UAcUiInventoryModel& Model, const FAcUiExternalContainer& Container,
	int64 DestinationIid, const FAcUiInventoryItem& Item)
{
	int64 Capacity = Item.bContainerSlot ? Container.ContainerCapacity : Container.ItemCapacity;
	if (DestinationIid != Container.RootIid)
	{
		FAcUiInventoryItem Pack;
		if (Item.bContainerSlot || !Model.FindExternalItem(DestinationIid, Pack))
		{
			return -1;
		}
		Capacity = Pack.ItemCapacity;
	}
	TSet<int32> Occupied;
	for (const FAcUiInventoryItem& Child : Model.GetExternalChildren(DestinationIid))
	{
		if (Child.bContainerSlot == Item.bContainerSlot)
		{
			Occupied.Add(Child.Ordinal);
		}
	}
	for (int32 Ordinal = 0; Ordinal < Capacity && Ordinal < MAX_int32; ++Ordinal)
	{
		if (!Occupied.Contains(Ordinal))
		{
			return Ordinal;
		}
	}
	return -1;
}

int64 UAcInventoryDomain::GetOpenExternalRootIid() const
{
	if (Model == nullptr)
	{
		return 0;
	}
	// While Loot All runs the container is Loot All's: an item stored now could be taken straight back.
	if (LootAll.Status.State == EAcInventoryLootAllState::Running || LootAll.Status.State == EAcInventoryLootAllState::Cancelling)
	{
		return 0;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	return Container.bActive && Container.bValid && Container.bComplete && Container.RootIid > 0 ? Container.RootIid : 0;
}

bool UAcInventoryDomain::IsExternalHookOpen() const
{
	return GetOpenExternalRootIid() > 0 && Model->GetExternalContainer().bHouseHook;
}

/** A bulk move or store is under way (it may be waiting for snapshots with no request out). */
static bool IsBulkMoveBusy(const FAcInventoryBulkMoveStatus& Status)
{
	return Status.State == EAcInventoryBulkMoveState::Running || Status.State == EAcInventoryBulkMoveState::Cancelling;
}

bool UAcInventoryDomain::IsExternalStoreDestination(int64 Iid) const
{
	const int64 RootIid = GetOpenExternalRootIid();
	if (RootIid <= 0 || Iid <= 0 || IsExternalHookOpen())
	{
		return false;
	}
	// Retail's container list: the root's own packs, never a pack further down.
	FAcUiInventoryItem Pack;
	return Iid == RootIid || (Model->FindExternalItem(Iid, Pack) && Pack.bContainerSlot && Pack.ParentIid == RootIid);
}

bool UAcInventoryDomain::CanStoreItem(int64 Iid, int64 DestinationIid) const
{
	FAcUiInventoryItem Item;
	const int64 Destination = DestinationIid > 0 ? DestinationIid : GetOpenExternalRootIid();
	if (Iid <= 0 || Model == nullptr || !Model->IsValid() || !Model->IsComplete() ||
		Model->IsOperationPending() || IsBulkMoveBusy(BulkMove.Status) || !Model->FindItem(Iid, Item) || Item.bWielded ||
		!IsExternalStoreDestination(Destination))
	{
		return false;
	}
	return FindFreeExternalOrdinal(*Model, Model->GetExternalContainer(), Destination, Item) >= 0;
}

bool UAcInventoryDomain::StoreItemInExternalContainer(int64 Iid, int64 DestinationIid, int32 Quantity)
{
	FAcUiInventoryItem Item;
	const int64 Destination = DestinationIid > 0 ? DestinationIid : GetOpenExternalRootIid();
	if (Model == nullptr || Iid <= 0 || !Model->FindItem(Iid, Item) || Item.bWielded || IsBulkMoveBusy(BulkMove.Status) ||
		!IsExternalStoreDestination(Destination) || Quantity < 0 || Quantity > FMath::Max(1, Item.StackSize))
	{
		return false;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	const int32 Ordinal = FindFreeExternalOrdinal(*Model, Container, Destination, Item);
	if (Ordinal >= 0 && !Item.bContainerSlot && Quantity > 0 && Quantity < Item.StackSize)
	{
		// Retail splits straight into the destination, without first creating a part in the player's pack.
		return SubmitOperation(AC_INVENTORY_ACTION_SPLIT, Iid, 0, Destination,
			static_cast<uint32>(Ordinal), static_cast<uint32>(Quantity));
	}
	return Ordinal >= 0 && SubmitOperation(AC_INVENTORY_ACTION_STORE_EXACT, Iid,
		Container.RootIid, Destination, static_cast<uint32>(Ordinal), 0u);
}

bool UAcInventoryDomain::CanPlaceItemOnHook(int64 Iid) const
{
	FAcUiInventoryItem Item;
	if (Iid <= 0 || Model == nullptr || !Model->IsValid() || !Model->IsComplete() ||
		Model->IsOperationPending() || IsBulkMoveBusy(BulkMove.Status) || !Model->FindItem(Iid, Item) || Item.bWielded ||
		Item.bContainerSlot || !IsExternalHookOpen())
	{
		return false;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	return Container.ItemCapacity > 0 && Model->GetExternalChildren(Container.RootIid).Num() == 0;
}

bool UAcInventoryDomain::PlaceItemOnHook(int64 Iid)
{
	if (!CanPlaceItemOnHook(Iid))
	{
		return false;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	return SubmitOperation(AC_INVENTORY_ACTION_PLACE_HOOK_EXACT, Iid, Container.RootIid, Container.RootIid, 0u, 0u);
}

bool UAcInventoryDomain::CloseExternalContainer()
{
	if (Model == nullptr)
	{
		return false;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	return Container.bActive && Container.RootIid > 0 &&
		SubmitOperation(AC_INVENTORY_ACTION_CLOSE_EXTERNAL,
			Container.RootIid, 0, 0, 0u, 0u);
}

bool UAcInventoryDomain::OpenExternalContainerWithoutSelect(int64 ContainerIid)
{
#if WITH_DEV_AUTOMATION_TESTS
	const bool bTestSink = static_cast<bool>(OperationSinkForTesting);
#else
	constexpr bool bTestSink = false;
#endif
	if (Model == nullptr || (Subsystem == nullptr && !bTestSink) || !Model->IsValid() ||
		!Model->IsComplete() || Model->IsOperationPending() ||
		ContainerIid <= 0 || ContainerIid > 0xFFFFFFFFll)
	{
		return false;
	}
	UAcBridgeInput* Input = !bTestSink ? Subsystem->GetInputSource() : nullptr;
	const bool bNative = Input && Input->UsesNativeGameplayInput();
	if (!bTestSink && !bNative)
	{
		return false;
	}
	uint32 Counter = NextRequestCounter++;
	if (Counter == 0u)
	{
		Counter = NextRequestCounter++;
	}
	const uint64 RequestId = (static_cast<uint64>(Model->GetPlayerEpoch()) << 32) | Counter;
	bool bSent = false;
#if WITH_DEV_AUTOMATION_TESTS
	if (bTestSink)
	{
		FAcInventoryOperationRequest Request;
		Request.RequestId = RequestId;
		Request.PlayerEpoch = Model->GetPlayerEpoch();
		Request.InventoryGeneration = static_cast<uint64>(Model->GetGeneration());
		Request.Action = AC_INVENTORY_ACTION_USE;
		Request.SourceIid = static_cast<uint32>(ContainerIid);
		bSent = OperationSinkForTesting(Request);
	}
	else
#endif
	{
		bSent = Input->RequestNativeOpenContainer(static_cast<uint32>(ContainerIid), RequestId);
	}
	if (!bSent)
	{
		return false;
	}
	Model->MarkOperationSubmitted(RequestId, AC_INVENTORY_ACTION_USE, static_cast<uint32>(ContainerIid), {},
		static_cast<uint32>(ContainerIid));
	return true;
}

bool UAcInventoryDomain::IsPlayerWorkflowBusy() const
{
	const bool bLootRunning = LootAll.Status.State == EAcInventoryLootAllState::Running ||
		LootAll.Status.State == EAcInventoryLootAllState::Cancelling;
	const bool bCompactionRunning = Compaction.Status.State == EAcInventoryCompactionState::Running ||
		Compaction.Status.State == EAcInventoryCompactionState::Cancelling;
	const bool bVendorRunning = Vendor.Status.State == EAcVendorTransactionState::Running ||
		IsVendorSplitSalePending() || IsVendorClosePending();
	const bool bTargetBusy = TargetedUse != nullptr && (TargetedUse->IsArmed() || TargetedUse->IsBusy());
	return bLootRunning || bCompactionRunning || IsBulkMoveBusy(BulkMove.Status) || bVendorRunning || bTargetBusy;
}

// Live certification of the P3-20a equip mechanics (ADR 0017 s12). ac_ui cannot start an inventory
// drag or reach an item slot's button, so these drive the same entry points a drop and a
// double-click do: the Inventory's drop on a pack or an item, its double-click, the doll's slot drop.
namespace
{
	UAcInventoryDomain* FindLiveInventoryDomain(UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Bridge != nullptr ? Bridge->GetInventoryDomain() : nullptr;
	}

	int64 ParseLiveInventoryId(const TArray<FString>& Args, int32 Index)
	{
		return Args.IsValidIndex(Index) ? static_cast<int64>(FCString::Strtoui64(*Args[Index], nullptr, 0)) : 0;
	}
}

static FAutoConsoleCommandWithWorldAndArgs GInventoryEquipSlotCmd(
	TEXT("ac.Inventory.EquipSlot"),
	TEXT("Live certification: the paper doll's drop of an owned item onto a slot (retail's swap). Args: <iid> <slot location, e.g. 0x3500000>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcInventoryDomain* Inventory = FindLiveInventoryDomain(World);
		const int64 Iid = ParseLiveInventoryId(Args, 0);
		const int64 Slot = ParseLiveInventoryId(Args, 1);
		const bool bSubmitted = Inventory != nullptr && Inventory->EquipItemToSlot(Iid, Slot);
		UE_LOG(LogAcInventory, Display, TEXT("AC_INVENTORY_EQUIP_SLOT submitted=%d iid=0x%08llX slot=0x%08llX"),
			bSubmitted ? 1 : 0, static_cast<unsigned long long>(Iid), static_cast<unsigned long long>(Slot));
	}));

static FAutoConsoleCommandWithWorldAndArgs GInventoryDropOnCmd(
	TEXT("ac.Inventory.DropOn"),
	TEXT("Live certification: one item dropped as a drag would (an owned item, or one in the open container), on a pack's slot (a pack or the player), on an item's leading half ('after': its trailing half), on the grid's empty slots ('empty'), or on the paper doll's place a drop on which asks for a location ('slot=0x200'). Args: <iid> <pack or item iid, empty, or slot=<location>> [after]."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcInventoryDomain* Inventory = FindLiveInventoryDomain(World);
		UAcInventoryWidget* Widget = Inventory != nullptr ? Inventory->GetInventoryWidget() : nullptr;
		UAcUiInventoryModel* Model = Inventory != nullptr ? Inventory->GetModel() : nullptr;
		const int64 Iid = ParseLiveInventoryId(Args, 0);
		const bool bEmptyCell = Args.IsValidIndex(1) && Args[1].Equals(TEXT("empty"), ESearchCase::IgnoreCase);
		const bool bDollPlace = Args.IsValidIndex(1) && Args[1].StartsWith(TEXT("slot="), ESearchCase::IgnoreCase);
		const int64 DollLocation = bDollPlace ? AcInventoryHelpers::ParseDollTarget(Args[1]) : 0;
		const int64 Target = bEmptyCell || bDollPlace ? 0 : ParseLiveInventoryId(Args, 1);
		const bool bAfter = Args.IsValidIndex(2) && Args[2].Equals(TEXT("after"), ESearchCase::IgnoreCase);
		bool bHandled = false;
		FAcUiInventoryItem Source;
		if (Widget != nullptr && Model != nullptr && Iid > 0 && (Target > 0 || bEmptyCell || DollLocation > 0))
		{
			// The drag a pointer would start: an owned item's, or a loot item's from the open container.
			UDragDropOperation* Operation = nullptr;
			if (Model->FindExternalItem(Iid, Source))
			{
				UAcExternalInventoryDragOperation* External = NewObject<UAcExternalInventoryDragOperation>(Widget);
				const FAcUiExternalContainer Container = Model->GetExternalContainer();
				External->SourceIid = Iid;
				External->SourceRootIid = Container.RootIid;
				External->SourceSessionGeneration = Container.SessionGeneration;
				Operation = External;
			}
			else
			{
				UAcInventoryDragOperation* Owned = NewObject<UAcInventoryDragOperation>(Widget);
				Owned->PrimaryIid = Iid;
				Owned->SourceIids = {Iid};
				Operation = Owned;
			}
			FAcUiInventoryItem TargetItem;
			const bool bPack = !bEmptyCell && !bDollPlace && (Target == static_cast<int64>(Model->GetPlayerIid()) ||
				(Model->FindItem(Target, TargetItem) && TargetItem.bContainerSlot));
			// On an item, what its slot does; left unhandled, Slate hands it on to the window's ground.
			bHandled = bDollPlace ? Widget->DropOnDollLocation(Operation, DollLocation)
				: bEmptyCell ? Widget->DropOnEmptyCell(Operation)
				: bPack ? Widget->DropInventoryOperation(Operation, Target)
				: Widget->DropOntoItem(Operation, Target, bAfter) ||
					Widget->DropInventoryOperation(Operation, Widget->GetSelectedContainerIid());
		}
		UE_LOG(LogAcInventory, Display, TEXT("AC_INVENTORY_DROP_ON handled=%d iid=0x%08llX target=%s after=%d"),
			bHandled ? 1 : 0, static_cast<unsigned long long>(Iid),
			*(bEmptyCell ? FString(TEXT("empty")) : bDollPlace
				? FString::Printf(TEXT("slot=0x%08llX"), static_cast<unsigned long long>(DollLocation))
				: FString::Printf(TEXT("0x%08llX"), static_cast<unsigned long long>(Target))),
			bAfter ? 1 : 0);
	}));

static FAutoConsoleCommandWithWorldAndArgs GInventoryDropOnContainerCmd(
	TEXT("ac.Inventory.DropOnContainer"),
	TEXT("Live certification: owned items dropped on the loot window as a drag of them would (one is stored, or placed on a hook; several are stored one at a time). Args: <iid> [<iid> ...]."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcInventoryDomain* Inventory = FindLiveInventoryDomain(World);
		UAcExternalContainerWidget* Loot = Inventory != nullptr ? Inventory->GetExternalContainerWidget() : nullptr;
		TArray<int64> Iids;
		for (int32 Index = 0; Index < Args.Num(); ++Index)
		{
			const int64 Iid = ParseLiveInventoryId(Args, Index);
			if (Iid > 0)
			{
				Iids.Add(Iid);
			}
		}
		const bool bHandled = Loot != nullptr && Loot->DropOwnedItemsForTooling(Iids);
		UE_LOG(LogAcInventory, Display, TEXT("AC_INVENTORY_DROP_ON_CONTAINER handled=%d items=%d"), bHandled ? 1 : 0, Iids.Num());
	}));

static FAutoConsoleCommandWithWorldAndArgs GInventoryDoubleClickCmd(
	TEXT("ac.Inventory.DoubleClick"),
	TEXT("Live certification: a double-click on an owned item (the client's Use). Args: <iid>."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
	{
		UAcInventoryDomain* Inventory = FindLiveInventoryDomain(World);
		UAcInventoryWidget* Widget = Inventory != nullptr ? Inventory->GetInventoryWidget() : nullptr;
		const int64 Iid = ParseLiveInventoryId(Args, 0);
		if (Widget != nullptr && Iid > 0)
		{
			Widget->UseItemFromDoubleClick(Iid);
		}
		UE_LOG(LogAcInventory, Display, TEXT("AC_INVENTORY_DOUBLE_CLICK widget=%d iid=0x%08llX"),
			Widget != nullptr ? 1 : 0, static_cast<unsigned long long>(Iid));
	}));
