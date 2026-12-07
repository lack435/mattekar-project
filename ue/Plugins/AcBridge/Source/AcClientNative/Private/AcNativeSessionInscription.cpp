#include "AcNativeSessionWorker.h"

#include "AcNativeSession.h"
#include "Misc/ScopeLock.h"
#include "combat_text_wire.h"

void FAcNativeSessionWorker::ClearInscriptionLocked()
{
	if (!RetainedAppraisals.IsEmpty())
	{
		++MagicRevision;
	}
	RetainedAppraisals.Reset();
	++AppraisalRevision;
	bInscriptionQueued = false;
	InscriptionResult = {};
}

bool FAcNativeSession::CopyAppraisals(uint32& InOutRevision, TArray<FAcNativeAppraisalRef>& Out) const
{
	return Worker && Worker->CopyAppraisals(InOutRevision, Out);
}

bool FAcNativeSession::RequestInscription(FAcNativeInscriptionCommand Command, uint32& OutSequence)
{
	return Worker && Worker->RequestInscription(MoveTemp(Command), OutSequence);
}

bool FAcNativeSession::CopyInscriptionResult(FAcNativeInscriptionResult& Out) const
{
	return Worker && Worker->CopyInscriptionResult(Out);
}

bool FAcNativeSessionWorker::CopyAppraisals(uint32& InOutRevision, TArray<FAcNativeAppraisalRef>& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	// The published phase: the transport thread's own Phase changes outside UpdateMutex (#6502).
	if (InOutRevision == AppraisalRevision || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return false;
	}
	InOutRevision = AppraisalRevision;
	RetainedAppraisals.GenerateValueArray(Out);
	return true;
}

bool FAcNativeSessionWorker::RequestInscription(FAcNativeInscriptionCommand Command, uint32& OutSequence)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load() || bInscriptionQueued ||
		Command.PlayerId != PlayerId)
	{
		return false;
	}
	Command.Sequence = ++NextInscriptionSequence;
	OutSequence = Command.Sequence;
	if (GameplayCommands.Enqueue(MoveTemp(Command)) != EAcNativeGameplayResult::Queued)
	{
		return false;
	}
	bInscriptionQueued = true;
	return true;
}

bool FAcNativeSessionWorker::CopyInscriptionResult(FAcNativeInscriptionResult& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (!InscriptionResult.Sequence)
	{
		return false;
	}
	Out = InscriptionResult;
	return true;
}

static uint32 InscriptionRefusal(AcCore::EInscriptionRefusal Refusal)
{
	switch (Refusal)
	{
	case AcCore::EInscriptionRefusal::None: return AC_INSCRIPTION_REFUSAL_NONE;
	case AcCore::EInscriptionRefusal::BadText: return AC_INSCRIPTION_REFUSAL_BAD_TEXT;
	case AcCore::EInscriptionRefusal::NoItem: return AC_INSCRIPTION_REFUSAL_NO_ITEM;
	case AcCore::EInscriptionRefusal::NotOwned: return AC_INSCRIPTION_REFUSAL_NOT_OWNED;
	case AcCore::EInscriptionRefusal::NotInscribable: return AC_INSCRIPTION_REFUSAL_NOT_INSCRIBABLE;
	case AcCore::EInscriptionRefusal::OtherScribe: return AC_INSCRIPTION_REFUSAL_OTHER_SCRIBE;
	default: return AC_INSCRIPTION_REFUSAL_STALE;
	}
}

void FAcNativeSessionWorker::SendInscription(const FAcNativeInscriptionCommand& Command)
{
	uint32 Refusal = AC_INSCRIPTION_REFUSAL_STALE;
	{
		FScopeLock Lock(&UpdateMutex);
		if (Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load())
		{
			if (const FAcNativeAppraisalRef* Appraisal = RetainedAppraisals.Find(Command.ItemId))
			{
				Refusal = InscriptionRefusal(AcCore::CheckInscriptionRequest(WorldState, (*Appraisal)->Inscription,
					Command.PlayerId, Command.AppraisalGeneration, Command.Text));
			}
		}
	}
	if (Command.Text.size() >= AC_INSCRIPTION_TEXT_MAX || AcCombatTextWire::Cp1252Utf8Length(Command.Text.data(),
		static_cast<uint32>(Command.Text.size())) >= AC_INSCRIPTION_TEXT_MAX)
	{
		Refusal = AC_INSCRIPTION_REFUSAL_BAD_TEXT;
	}
	bool bSent = false;
	if (Refusal == AC_INSCRIPTION_REFUSAL_NONE)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		bSent = SendGameAction(Sequence, AcCore::EncodeInscriptionAction(Sequence, Command.ItemId, Command.Text));
		if (!bSent)
		{
			Refusal = AC_INSCRIPTION_REFUSAL_UNAVAILABLE;
		}
	}
	FScopeLock Lock(&UpdateMutex);
	bInscriptionQueued = false;
	InscriptionResult = {Command.Sequence, Command.ItemId,
		static_cast<uint32>(bSent ? AC_INSCRIPTION_RESULT_SENT : AC_INSCRIPTION_RESULT_REFUSED), Refusal};
}
