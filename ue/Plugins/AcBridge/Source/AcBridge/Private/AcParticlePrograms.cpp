#include "AcParticlePrograms.h"

bool FAcParticleScriptQueue::Enqueue(uint32 ScriptId, double Now,
	const TMap<uint32, FAcParticleScript>& Programs, uint64 PresentationTicket)
{
	const FAcParticleScript* Program = Programs.Find(ScriptId);
	if (!Program || !FMath::IsFinite(Now)) { return false; }
	// ScriptManager::AddScriptInternal (0x51BE40): append after the LAST queued
	// script, not after the invoking hook and not after wall-clock Now.
	const double Start = Scripts.IsEmpty() ? Now : Scripts.Last().End;
	Scripts.Add({ScriptId, Start, Start + Program->Duration, 0, PresentationTicket});
	return true;
}

bool FAcParticleScriptQueue::Call(uint32 ScriptId, float Pause, double Now,
	const TMap<uint32, FAcParticleScript>& Programs, FRandomStream& Random)
{
	if (!Programs.Contains(ScriptId) || !FMath::IsFinite(Now) || !FMath::IsFinite(Pause) || Pause < 0.0f)
	{
		return false;
	}
	if (Pause < 0.0002f)
	{
		return Enqueue(ScriptId, Now, Programs);
	}
	Calls.Add({ScriptId, Now, static_cast<float>(Random.FRandRange(0.0f, Pause))});
	return true;
}

bool FAcParticleScriptQueue::AdvanceScripts(double Now,
	const TMap<uint32, FAcParticleScript>& Programs, FRandomStream& Random,
	TFunctionRef<void(const FAcParticleOperation&)> Execute, TFunction<void(uint64)> OnStarted)
{
	if (!FMath::IsFinite(Now)) { return false; }
	// A malformed zero-duration CallPES cycle must not hang the game thread. This
	// limits work, not the lifetime/repetition count of a valid cyclic program.
	constexpr int32 MaxStepsPerUpdate = 4096;
	// Authored owner queues are small; keep the contiguous representation. A large
	// branching catalog would warrant a head-index queue, not a higher step budget.
	for (int32 Step = 0; Step < MaxStepsPerUpdate && !Scripts.IsEmpty(); ++Step)
	{
		FQueuedScript& Current = Scripts[0];
		const FAcParticleScript* Program = Programs.Find(Current.Id);
		if (!Program) { Scripts.RemoveAt(0); continue; }
		if (Now < Current.Start) { return true; }
		if (Current.PresentationTicket && OnStarted)
		{
			const uint64 Ticket = Current.PresentationTicket;
			Current.PresentationTicket = 0;
			OnStarted(Ticket);
		}
		if (!Program->Operations.IsValidIndex(Current.NextOperation))
		{
			// Unsupported hooks still contribute to Duration. Do not release this
			// queue slot at the last particle operation if a later sound remains.
			if (Now < Current.End) { return true; }
			Scripts.RemoveAt(0);
			continue;
		}
		FAcParticleOperation Operation = Program->Operations[Current.NextOperation];
		Operation.SourceScriptId = Current.Id;
		if (Now < Current.Start + Operation.StartTime) { return true; }
		++Current.NextOperation;
		// Execute may append scripts; never retain Current across that reallocation.
		if (Operation.Kind != EAcParticleOperation::CallPES)
		{
			Execute(Operation);
			continue;
		}
		// CPhysicsObj::CallPES (0x5125C0): compare to a stored float threshold,
		// sample a FLOAT delay in [0,pause], and push the timed hook at the head.
		// The reconstructed source incorrectly casts the upper bound to an int.
		Call(Operation.ScriptId, Operation.Pause, Now, Programs, Random);
	}
	return Scripts.IsEmpty();
}

bool FAcParticleScriptQueue::GetNextDueTime(const TMap<uint32, FAcParticleScript>& Programs,
	double& OutDue) const
{
	bool bAny = false;
	double Due = 0.0;
	auto Consider = [&](double Time) { Due = bAny ? FMath::Min(Due, Time) : Time; bAny = true; };
	if (!Scripts.IsEmpty())
	{
		// Only the head script can progress; later entries start at its end at the earliest.
		const FQueuedScript& Current = Scripts[0];
		const FAcParticleScript* Program = Programs.Find(Current.Id);
		if (!Program) { Consider(Current.Start); } // Removed by the next AdvanceScripts.
		else if (Program->Operations.IsValidIndex(Current.NextOperation))
		{
			Consider(Current.Start + Program->Operations[Current.NextOperation].StartTime);
		}
		else { Consider(Current.End); }
	}
	for (const FDelayedCall& Call : Calls) { Consider(Call.Created + Call.Delay); }
	OutDue = Due;
	return bAny;
}

void FAcParticleScriptQueue::AdvanceCalls(double Now,
	const TMap<uint32, FAcParticleScript>& Programs)
{
	if (!FMath::IsFinite(Now)) { return; }
	// process_hooks traverses newest first. Preserve that order even when several
	// random waits complete in one update; sorting by due time changes the queue.
	for (int32 Index = Calls.Num() - 1; Index >= 0; --Index)
	{
		const FDelayedCall& Call = Calls[Index];
		const double Elapsed = Now - Call.Created;
		// FPHook::Execute (0x51C5D0) converts the interpolation fraction to float.
		// Even a zero sampled delay waits until elapsed > 0; float rounding to 1
		// can complete a positive delay just before its double-precision deadline.
		const float Fraction = Elapsed <= 0.0 ? 0.0f :
			(Elapsed < Call.Delay ? static_cast<float>(Elapsed / Call.Delay) : 1.0f);
		if (Fraction < 1.0f) { continue; }
		Enqueue(Call.Id, Now, Programs);
		Calls.RemoveAt(Index);
	}
}
