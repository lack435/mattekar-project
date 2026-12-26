// The gamepad's use button (#9506) after its use has gone out: a busy server is asked again, and a step ends it.
#include "AcNativeSessionWorker.h"

#include "AcNativeInventory.h"
#include "Containers/Array.h"
#include "Misc/ScopeLock.h"

void FAcNativeSessionWorker::BreakOffFocusUse()
{
	FScopeLock Lock(&UpdateMutex);
	// Whatever it is used on: one the server is still to answer is not asked for again, and one held back is not sent.
	bFocusUsePending = false;
	const bool bHeld = DeferredItemUse && DeferredItemUse->bFocusUse;
	if (bHeld)
	{
		DeferredItemUse.Reset();
		bInventoryQueued = false;
	}
	if (!ExternalContainer.IsOpening(FocusUse.ItemId))
	{
		return;
	}
	ExternalContainer.ForgetOpening(FocusUse.ItemId);
	if (bHeld)
	{
		ExternalContainer.FailUse(FocusUse.ItemId, false);
	}
	FocusUse = {};
	FocusUseBrokenOffAt = MakeSelectionContextLocked().Player;
}

bool FAcNativeSessionWorker::RetryBusyFocusUse(double Now)
{
	if (!bFocusUsePending || PendingInventory.Type != AcCore::EInventoryActionType::Use ||
		PendingInventoryItem != FocusUse.ItemId || bPendingExternalClose || bUseDoneUncertain || SpellDeadline)
	{
		return false;
	}
	FScopeLock Lock(&UpdateMutex);
	// The character stands up from the last item for about a second, and the server refuses a use until then.
	constexpr double RetrySeconds = 2.0;
	const bool bRetry = Now < FocusUse.SentAt + RetrySeconds && SelectedObjectId == FocusUse.ItemId &&
		!bInventoryUseReplacementQueued && !DeferredItemUse && UnansweredUses.Num() <= 1; // else it may be another use's answer
	if (!bRetry)
	{
		ExternalContainer.ForgetOpening(FocusUse.ItemId);
		return false;
	}
	PendingInventory = {};
	PendingInventoryItem = 0;
	bInventoryUseAwaitingDone = false;
	bInventoryQueued = true;
	LastItemUse = Now;
	DeferredItemUse = FAcNativeInventoryCommand{.Intent = {AcCore::EInventoryIntent::Use, FocusUse.ItemId}, .bFocusUse = true};
	return true;
}

void FAcNativeSessionWorker::NoteUseSent(double Now)
{
	UnansweredUses.RemoveAll([Now](double SentAt) { return Now >= SentAt + InventoryResponseSeconds; });
	UnansweredUses.Add(Now);
}

void FAcNativeSessionWorker::NoteUseAnswered()
{
	if (!UnansweredUses.IsEmpty())
	{
		UnansweredUses.RemoveAt(0);
	}
}
