#include "AcNativePresentationAudit.h"

#include "Misc/ScopeLock.h"

static const TCHAR* PresentationKindName(EAcNativePresentationKind Kind)
{
	static const TCHAR* Names[] = {TEXT("script"), TEXT("effect"), TEXT("particle-hook"), TEXT("sound"),
		TEXT("teleport"), TEXT("logout")};
	return Names[static_cast<uint8>(Kind)];
}

bool FAcNativePresentationReport::IsClean() const
{
	for (const FAcNativePresentationCounts& Counts : Families)
	{
		if (Counts.Unmatched || Counts.Pending)
		{
			return false;
		}
	}
	return true;
}

FString FAcNativePresentationReport::Describe() const
{
	FString Text;
	for (uint8 Index = 0; Index < static_cast<uint8>(EAcNativePresentationKind::Count); ++Index)
	{
		const FAcNativePresentationCounts& Counts = Families[Index];
		Text += FString::Printf(TEXT("%s received=%llu started=%llu skipped=%llu pending=%u unmatched=%llu\n"),
			PresentationKindName(static_cast<EAcNativePresentationKind>(Index)), Counts.Received,
			Counts.Started, Counts.Skipped, Counts.Pending, Counts.Unmatched);
	}
	for (const FString& Failure : Failures)
	{
		Text += Failure + TEXT("\n");
	}
	return Text;
}

uint64 FAcNativePresentationAudit::Expect(EAcNativePresentationKind Kind, uint32 ObjectId, uint32 Detail,
	double Now, uint64 Delivery)
{
	FScopeLock Lock(&Mutex);
	ExpireLocked(Now);
	if (Pending.Num() == 512)
	{
		FinishLocked(0, EAcNativePresentationResult::Failed, TEXT("pending overflow"));
	}
	const double Window = Kind == EAcNativePresentationKind::Teleport || Kind == EAcNativePresentationKind::Logout
		? 45.0 : 5.0;
	const uint64 Ticket = ++NextTicket;
	Pending.Add({Ticket, Delivery, Kind, ObjectId, Detail, Now + Window});
	++Report.Families[static_cast<uint8>(Kind)].Received;
	return Ticket;
}

void FAcNativePresentationAudit::BindDelivery(uint64 Ticket, uint64 Delivery)
{
	FScopeLock Lock(&Mutex);
	if (FPending* Entry = Pending.FindByPredicate([Ticket](const FPending& Row) { return Row.Ticket == Ticket; }))
	{
		Entry->Delivery = Delivery;
	}
}

void FAcNativePresentationAudit::Complete(uint64 Ticket, EAcNativePresentationResult Result,
	double Now, const TCHAR* Reason)
{
	FScopeLock Lock(&Mutex);
	ExpireLocked(Now);
	const int32 Index = Pending.IndexOfByPredicate([Ticket](const FPending& Row) { return Row.Ticket == Ticket; });
	if (Index != INDEX_NONE)
	{
		FinishLocked(Index, Result, Reason);
	}
}

void FAcNativePresentationAudit::CompleteDelivery(EAcNativePresentationKind Kind, uint64 Delivery,
	EAcNativePresentationResult Result, double Now, const TCHAR* Reason)
{
	FScopeLock Lock(&Mutex);
	ExpireLocked(Now);
	const int32 Index = Pending.IndexOfByPredicate([Kind, Delivery](const FPending& Row)
	{
		return Row.Kind == Kind && Row.Delivery != 0 && Row.Delivery == Delivery;
	});
	if (Index != INDEX_NONE)
	{
		FinishLocked(Index, Result, Reason);
	}
}

void FAcNativePresentationAudit::FinishLocked(int32 Index, EAcNativePresentationResult Result, const TCHAR* Reason)
{
	const FPending& Entry = Pending[Index];
	FAcNativePresentationCounts& Counts = Report.Families[static_cast<uint8>(Entry.Kind)];
	if (Result == EAcNativePresentationResult::Started)
	{
		++Counts.Started;
	}
	else if (Result == EAcNativePresentationResult::Skipped)
	{
		++Counts.Skipped;
	}
	else
	{
		++Counts.Unmatched;
		if (Report.Failures.Num() == 8)
		{
			Report.Failures.RemoveAt(0);
		}
		Report.Failures.Add(FString::Printf(TEXT("%s ticket=%llu object=%08X detail=%08X: %s"),
			PresentationKindName(Entry.Kind), Entry.Ticket, Entry.ObjectId, Entry.Detail, Reason));
	}
	Pending.RemoveAt(Index);
}

void FAcNativePresentationAudit::ExpireLocked(double Now)
{
	for (int32 Index = Pending.Num() - 1; Index >= 0; --Index)
	{
		if (Now >= Pending[Index].Deadline)
		{
			FinishLocked(Index, EAcNativePresentationResult::Failed, TEXT("consumer timeout"));
		}
	}
}

FAcNativePresentationReport FAcNativePresentationAudit::Snapshot(double Now)
{
	FScopeLock Lock(&Mutex);
	ExpireLocked(Now);
	FAcNativePresentationReport Copy = Report;
	for (const FPending& Entry : Pending)
	{
		++Copy.Families[static_cast<uint8>(Entry.Kind)].Pending;
	}
	return Copy;
}

void FAcNativePresentationAudit::Reset()
{
	FScopeLock Lock(&Mutex);
	Pending.Reset();
	Report = {};
	// Never reuse tickets: a delayed acknowledgement from before reset must not match a new request.
}
