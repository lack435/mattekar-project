#include "AcRuntimeContentCacheDomain.h"

// Failure bookkeeping for the runtime content cache: the bounded failed-request ring, the
// currency test that lets a budget/pin refusal retry once the budget or pins move, and the
// read-side queries. Split from AcRuntimeContentCacheDomain.cpp (source-hygiene size ceiling).

namespace
{
	constexpr int32 MaximumFailedRequests = 4096;
}

bool UAcRuntimeContentCacheDomain::GetRequestError(
	uint32 SourceId, uint32 Variant, FString& OutError) const
{
	check(IsInGameThread());
	if (const FAcRuntimeContentFailureRecord* Failure =
			FailedRequests.Find(MakeKey(SourceId, Variant));
		Failure != nullptr && IsFailureCurrent(*Failure))
	{
		OutError = Failure->Error;
		return true;
	}
	OutError.Reset();
	return false;
}

bool UAcRuntimeContentCacheDomain::GetRequestFailure(
	uint32 SourceId,
	uint32 Variant,
	EAcRuntimeContentRequestFailure& OutFailure,
	FString& OutError) const
{
	check(IsInGameThread());
	if (const FAcRuntimeContentFailureRecord* Failure =
			FailedRequests.Find(MakeKey(SourceId, Variant));
		Failure != nullptr && IsFailureCurrent(*Failure))
	{
		OutFailure = Failure->Failure;
		OutError = Failure->Error;
		return true;
	}
	OutFailure = EAcRuntimeContentRequestFailure::None;
	OutError.Reset();
	return false;
}

bool UAcRuntimeContentCacheDomain::AwaitBoundStaticMesh(
	uint32 SourceId,
	uint32 Variant,
	EAcRuntimeContentRequestFailure& OutFailure,
	FString& OutError)
{
	if (GetRequestFailure(SourceId, Variant, OutFailure, OutError))
	{
		return false;
	}
	if (IsRequestPending(SourceId, Variant) || RequestBoundStaticMesh(SourceId, Variant))
	{
		return true;
	}
	// Without a recorded failure the queue was only full: ask again next time.
	return !GetRequestFailure(SourceId, Variant, OutFailure, OutError);
}

void UAcRuntimeContentCacheDomain::RecordFailure(
	uint64 Key, const FString& Error, bool bBudgetFailure, bool bPinFailure,
	EAcRuntimeContentRequestFailure FailureType)
{
	const uint64 Sequence = ++FailureSequence;
	FAcRuntimeContentFailureSlot Slot{Key, Sequence};
	if (FailureRing.Num() < MaximumFailedRequests)
	{
		FailureRing.Add(Slot);
	}
	else
	{
		const FAcRuntimeContentFailureSlot& Evicted = FailureRing[NextFailureSlot];
		if (const FAcRuntimeContentFailureRecord* Existing = FailedRequests.Find(Evicted.Key);
			Existing != nullptr && Existing->Sequence == Evicted.Sequence)
		{
			FailedRequests.Remove(Evicted.Key);
		}
		FailureRing[NextFailureSlot] = Slot;
		NextFailureSlot = (NextFailureSlot + 1) % MaximumFailedRequests;
	}
	FAcRuntimeContentFailureRecord Failure;
	Failure.Error = Error;
	Failure.Sequence = Sequence;
	Failure.BudgetGeneration = BudgetGeneration;
	Failure.PinGeneration = PinGeneration;
	Failure.bBudgetFailure = bBudgetFailure;
	Failure.bPinFailure = bPinFailure;
	Failure.Failure = bBudgetFailure || bPinFailure
		? EAcRuntimeContentRequestFailure::BudgetPressure : FailureType;
	FailedRequests.Add(Key, MoveTemp(Failure));
	// A consumer waiting on this key can now classify it (terminal or retryable) instead of pending.
	++ResidentRevision;
}

bool UAcRuntimeContentCacheDomain::IsFailureCurrent(
	const FAcRuntimeContentFailureRecord& Failure) const
{
	return (!Failure.bBudgetFailure || Failure.BudgetGeneration == BudgetGeneration) &&
		(!Failure.bPinFailure ||
			(Failure.PinGeneration == PinGeneration &&
				Failure.BudgetGeneration == BudgetGeneration));
}
