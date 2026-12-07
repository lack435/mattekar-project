// ============================================================================
// The vendor session's close (ADR 0017 s19, ADR 0046 P3-18a)
// ============================================================================
//
// Retail's close is the client's own: ClientUISystem::CloseVendor hides the vendor UI, whose teardown
// drops the session's state; nothing reaches the server, which ends its side when the player walks
// away. The Vendor window asks the bridge for that close (AC_INVENTORY_ACTION_VENDOR_CLOSE) and
// collapses when the vendor snapshot says the session ended.

#include "AcInventoryDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeSubsystem.h"
#include "AcInventoryHelpers.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "AcVendorWidget.h"
#include "HAL/PlatformTime.h"

namespace
{
	/** How long a close that cannot go yet keeps trying; after that the next close asks again. */
	constexpr double VendorCloseRetrySeconds = 10.0;

	/** A refusal that a moment's wait can clear: a refresh raced the request, or the game was busy. */
	bool IsVendorCloseRetryable(int32 Error)
	{
		return Error == AC_INVENTORY_ERROR_STALE_GENERATION ||
			Error == AC_INVENTORY_ERROR_SNAPSHOT_INCOMPLETE ||
			Error == AC_INVENTORY_ERROR_NATIVE_NOT_READY;
	}

	bool IsTerminalState(int32 State)
	{
		return State == AC_INVENTORY_OPERATION_SUCCEEDED || State == AC_INVENTORY_OPERATION_FAILED ||
			State == AC_INVENTORY_OPERATION_CANCELLED || State == AC_INVENTORY_OPERATION_TIMED_OUT ||
			State == AC_INVENTORY_OPERATION_INDETERMINATE;
	}
}

void UAcInventoryDomain::RegisterVendorWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Opened only by the vendor's own answer; closing ends the session through the client, and the
	// window collapses when the snapshot says it ended. A close that waits (the request slot is
	// taken) or is on its way keeps the Escape that asked for it. A running trade holds the close
	// back: Escape says why before it gets here (UAcVendorWidget::GetCloseBlockingOperation), and
	// the frame's close says so here.
	const TWeakObjectPtr<UAcInventoryDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcInventoryDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		const EAcVendorCloseRequest Request = Domain->RequestVendorClose();
		if (Request == EAcVendorCloseRequest::Blocked && Domain->VendorWidget != nullptr)
		{
			Domain->VendorWidget->ShowTradeBlocksClose();
		}
		Outcome.bHasSubmitted = true;
		Outcome.bSubmitted = Request == EAcVendorCloseRequest::Submitted;
		Outcome.bRequestPending = Request == EAcVendorCloseRequest::Deferred ||
			Request == EAcVendorCloseRequest::AlreadyPending || Request == EAcVendorCloseRequest::Blocked;
		Outcome.Via = TEXT("UAcInventoryDomain::RequestVendorClose");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("Vendor"), MoveTemp(Hooks));
}

EAcVendorCloseRequest UAcInventoryDomain::RequestVendorClose()
{
	const FAcUiVendor View = Model != nullptr ? Model->GetVendor() : FAcUiVendor{};
	if (!View.bActive || View.VendorIid <= 0 || View.VendorIid > UINT32_MAX || View.SessionGeneration <= 0)
	{
		return EAcVendorCloseRequest::Refused;
	}
	if (Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return EAcVendorCloseRequest::Blocked;
	}
	if (VendorClose.IsActive() && VendorClose.VendorIid == View.VendorIid)
	{
		return EAcVendorCloseRequest::AlreadyPending;
	}
	VendorClose = {};
	VendorClose.VendorIid = View.VendorIid;
	VendorClose.SessionGeneration = View.SessionGeneration;
	VendorClose.Deadline = FPlatformTime::Seconds() + VendorCloseRetrySeconds;
	return SubmitVendorClose() ? EAcVendorCloseRequest::Submitted : EAcVendorCloseRequest::Deferred;
}

bool UAcInventoryDomain::SubmitVendorClose()
{
#if WITH_DEV_AUTOMATION_TESTS
	const bool bTestSink = static_cast<bool>(OperationSinkForTesting);
#else
	constexpr bool bTestSink = false;
#endif
	if (!VendorClose.IsActive() || VendorClose.RequestId != 0u || Model == nullptr ||
		(Subsystem == nullptr && !bTestSink) || !Model->IsValid() || !Model->IsComplete() ||
		Model->IsOperationPending() || Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return false;
	}
	// The session the window shows now: a refresh since the ask (the answer to a buy or sell) is still
	// the window the player closed.
	const FAcUiVendor View = Model->GetVendor();
	if (!View.bActive || View.VendorIid != VendorClose.VendorIid || View.SessionGeneration <= 0)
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
	FAcInventoryOperationRequest Request;
	Request.RequestId = (static_cast<uint64>(Model->GetPlayerEpoch()) << 32) | Counter;
	Request.PlayerEpoch = Model->GetPlayerEpoch();
	Request.InventoryGeneration = static_cast<uint64>(Model->GetGeneration());
	Request.Action = AC_INVENTORY_ACTION_VENDOR_CLOSE;
	Request.SourceIid = static_cast<uint32>(View.VendorIid);
	Request.VendorSessionGeneration = static_cast<uint32>(View.SessionGeneration);
#if WITH_DEV_AUTOMATION_TESTS
	const bool bSent = bTestSink ? OperationSinkForTesting(Request) :
		bNative ? Input->RequestNativeVendor(Request) : Writer->SubmitInventoryOperation(Request);
#else
	const bool bSent = bNative ? Input->RequestNativeVendor(Request) : Writer->SubmitInventoryOperation(Request);
#endif
	if (!bSent)
	{
		return false;
	}
	VendorClose.RequestId = Request.RequestId;
	VendorClose.SessionGeneration = View.SessionGeneration;
	Model->MarkOperationSubmitted(Request.RequestId, Request.Action, Request.SourceIid);
	return true;
}

void UAcInventoryDomain::TickVendorClose()
{
	const FAcUiVendor View = Model != nullptr ? Model->GetVendor() : FAcUiVendor{};
	if (!View.bActive && Vendor.Status.State != EAcVendorTransactionState::Running)
	{
		// The session ended (the close, a walk away, the server): the next one starts clean.
		Vendor.Status = {};
	}
	if (!VendorClose.IsActive())
	{
		return;
	}
	if (!View.bActive || View.VendorIid != VendorClose.VendorIid)
	{
		// Ended, by this close or another way: nothing left to close.
		VendorClose = {};
		return;
	}
	if (VendorClose.RequestId != 0u)
	{
		return;
	}
	if (FPlatformTime::Seconds() >= VendorClose.Deadline)
	{
		VendorClose = {};
		return;
	}
	SubmitVendorClose();
}

void UAcInventoryDomain::HandleVendorCloseResult(const FAcUiInventoryOperationResult& Result)
{
	if (Result.Action != AC_INVENTORY_ACTION_VENDOR_CLOSE || !IsTerminalState(Result.State) ||
		!VendorClose.IsActive() || Result.RequestId != static_cast<int64>(VendorClose.RequestId))
	{
		return;
	}
	VendorClose.RequestId = 0u;
	if (Result.State == AC_INVENTORY_OPERATION_SUCCEEDED)
	{
		// The session ended in the client; the snapshot that says so collapses the window.
		VendorClose = {};
		return;
	}
	if (Result.State == AC_INVENTORY_OPERATION_FAILED && IsVendorCloseRetryable(Result.Error))
	{
		// TickVendorClose sends it again with the session the window shows then.
		return;
	}
	VendorClose = {};
	const FAcUiVendor View = Model != nullptr ? Model->GetVendor() : FAcUiVendor{};
	if (View.bActive && Vendor.Status.State != EAcVendorTransactionState::Running)
	{
		Vendor.Status.Message = FString::Printf(TEXT("Couldn't close the vendor: %s"),
			*AcInventoryHelpers::InventoryOperationErrorText(Result.Error));
	}
}
