#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"
#include "Misc/ScopeLock.h"
#include "ac_bridge_protocol.h"

using AcCore::ECharacterAdvanceAction;

AcDecal::EResult FAcNativeSessionWorker::SendDecalExperience(const AcDecal::FRequest& Request)
{
	using AcDecal::EAction;
	using AcDecal::EResult;
	if (Request.Third || Request.ConfirmationRecord || Request.Quantity || Request.AutoStack)
	{
		return EResult::InvalidArgument;
	}
	ECharacterAdvanceAction Action{};
	switch (Request.Action)
	{
	case EAction::AddAttributeExp:
		Action = ECharacterAdvanceAction::RaiseAttribute;
		break;
	case EAction::AddSkillExp:
		Action = ECharacterAdvanceAction::RaiseSkill;
		break;
	case EAction::AddVitalExp:
		if (Request.First < 1 || Request.First > 9)
		{
			return EResult::InvalidArgument;
		}
		Action = ECharacterAdvanceAction::RaiseVital;
		break;
	default:
		return EResult::InvalidArgument;
	}
	const uint32 Sequence = LastActionSequence.load() + 1u;
	return SendGameAction(Sequence, AcCore::EncodeCharacterAdvance(Sequence, Action, Request.First, Request.Second))
		? EResult::Succeeded : EResult::Unavailable;
}

static TOptional<ECharacterAdvanceAction> ResolveCharacterAdvanceAction(uint32 Operation)
{
	switch (Operation)
	{
	case AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1:
	case AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_10:
		return ECharacterAdvanceAction::RaiseAttribute;
	case AC_CHARACTER_OPERATION_RAISE_VITAL_1:
	case AC_CHARACTER_OPERATION_RAISE_VITAL_10:
		return ECharacterAdvanceAction::RaiseVital;
	case AC_CHARACTER_OPERATION_RAISE_SKILL_1:
	case AC_CHARACTER_OPERATION_RAISE_SKILL_10:
		return ECharacterAdvanceAction::RaiseSkill;
	case AC_CHARACTER_OPERATION_TRAIN_SKILL:
		return ECharacterAdvanceAction::TrainSkill;
	default:
		return {};
	}
}

static uint32 GetCharacterRequestedRanks(uint32 Operation)
{
	switch (Operation)
	{
	case AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_10:
	case AC_CHARACTER_OPERATION_RAISE_VITAL_10:
	case AC_CHARACTER_OPERATION_RAISE_SKILL_10:
		return 10;
	case AC_CHARACTER_OPERATION_TRAIN_SKILL:
		return 0;
	default:
		return 1;
	}
}

static uint64 GetCharacterAvailableXp(const AcCore::FPlayerDescriptionQualities& Qualities)
{
	const auto& Values = Qualities.Properties.LongIntegers.Entries;
	const auto Found = Values.find(2);
	return Found != Values.end() && Found->second >= 0 ? static_cast<uint64>(Found->second) : 0;
}

static uint32 GetCharacterAvailableCredits(const AcCore::FPlayerDescriptionQualities& Qualities)
{
	const auto& Values = Qualities.Properties.Integers.Entries;
	const auto Found = Values.find(24);
	return Found != Values.end() && Found->second >= 0 ? static_cast<uint32>(Found->second) : 0;
}

bool FAcNativeSession::RequestCharacterAdvance(const FAcNativeCharacterAdvanceRequest& Request, uint32& OutSequence)
{
	return Worker && Worker->RequestCharacterAdvance(Request, OutSequence);
}

bool FAcNativeSession::CopyCharacterAdvanceResult(uint32& InOutSequence, FAcNativeCharacterAdvanceResult& Out) const
{
	return Worker && Worker->CopyCharacterAdvanceResult(InOutSequence, Out);
}

bool FAcNativeSessionWorker::RequestCharacterAdvance(const FAcNativeCharacterAdvanceRequest& Request, uint32& OutSequence)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load() || PendingCharacterAdvance ||
		!Request.RequestId || !Request.TargetId || !Request.PlayerId || Request.PlayerId != WorldState.GetPlayerId() ||
		!ResolveCharacterAdvanceAction(Request.Operation))
	{
		return false;
	}
	if (++CharacterAdvanceSequence == 0)
	{
		++CharacterAdvanceSequence;
	}
	FPendingCharacterAdvance& Pending = PendingCharacterAdvance.Emplace();
	Pending.Request = Request;
	Pending.Sequence = CharacterAdvanceSequence;
	OutSequence = Pending.Sequence;
	return true;
}

bool FAcNativeSessionWorker::CopyCharacterAdvanceResult(uint32& InOutSequence, FAcNativeCharacterAdvanceResult& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (!CharacterAdvanceResult.Sequence || InOutSequence == CharacterAdvanceResult.Sequence)
	{
		return false;
	}
	Out = CharacterAdvanceResult;
	InOutSequence = Out.Sequence;
	return true;
}

void FAcNativeSessionWorker::FinishCharacterAdvanceLocked(uint32 TerminalState, uint32 ErrorCode)
{
	CharacterAdvanceResult = {PendingCharacterAdvance->Request, PendingCharacterAdvance->Sequence,
		CharacterRevision, TerminalState, ErrorCode};
	PendingCharacterAdvance.Reset();
}

static bool HasCharacterAdvanceApplied(const AcCore::FCharacterAdvanceProgress& After,
	const AcCore::FCharacterAdvanceQuote& Quote, ECharacterAdvanceAction Action, uint64 Xp, uint64 BeforeXp,
	uint32 Credits, uint32 BeforeCredits)
{
	if (Action == ECharacterAdvanceAction::TrainSkill)
	{
		return After.AdvancementClass == AC_CHARACTER_CLASS_TRAINED && After.InvestedXp == Quote.Before.InvestedXp &&
			Xp == BeforeXp && Credits == BeforeCredits - Quote.Cost;
	}
	return After.AdvancementClass == Quote.Before.AdvancementClass && After.Ranks == Quote.Before.Ranks + Quote.RankGain &&
		After.InvestedXp == Quote.Before.InvestedXp + Quote.Cost && Xp == BeforeXp - Quote.Cost &&
		Credits == BeforeCredits;
}

void FAcNativeSessionWorker::PumpCharacterAdvance(double Now)
{
	std::vector<uint8_t> Packet;
	const uint32 ActionSequence = LastActionSequence.load() + 1u;
	{
		FScopeLock Lock(&UpdateMutex);
		if (!PendingCharacterAdvance || bCloseRequested.load())
		{
			return;
		}
		FPendingCharacterAdvance& Pending = *PendingCharacterAdvance;
		const ECharacterAdvanceAction Action = ResolveCharacterAdvanceAction(Pending.Request.Operation).GetValue();
		const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = WorldState.GetQualities();
		if (!Qualities || !QualityTables || Pending.Request.PlayerId != WorldState.GetPlayerId())
		{
			FinishCharacterAdvanceLocked(Pending.SentQuote ? AC_CHARACTER_TERMINAL_INDETERMINATE :
				AC_CHARACTER_TERMINAL_UNAVAILABLE, AC_CHARACTER_ERROR_SNAPSHOT_UNAVAILABLE);
			return;
		}
		const uint64 Xp = GetCharacterAvailableXp(*Qualities);
		const uint32 Credits = GetCharacterAvailableCredits(*Qualities);
		if (Pending.SentQuote)
		{
			const std::optional<AcCore::FCharacterAdvanceProgress> After =
				AcCore::ReadCharacterAdvanceProgress(*Qualities, *QualityTables, Action, Pending.Request.TargetId);
			if (After && HasCharacterAdvanceApplied(*After, *Pending.SentQuote, Action, Xp, Pending.BeforeXp,
				Credits, Pending.BeforeCredits))
			{
				FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_SUCCEEDED, AC_CHARACTER_ERROR_NONE);
			}
			else if (Now >= Pending.Deadline)
			{
				FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_INDETERMINATE, AC_CHARACTER_ERROR_TIMEOUT);
			}
			return;
		}
		if (Pending.Request.Revision != CharacterRevision)
		{
			FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_REJECTED, AC_CHARACTER_ERROR_STALE_GENERATION);
			return;
		}
		const std::optional<AcCore::FCharacterAdvanceQuote> Quote = AcCore::QuoteCharacterAdvance(*Qualities, *QualityTables,
			Action, Pending.Request.TargetId, GetCharacterRequestedRanks(Pending.Request.Operation));
		if (!Quote || Quote->bCapped || Quote->Cost != Pending.Request.Cost)
		{
			FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_REJECTED, AC_CHARACTER_ERROR_STALE_VALUE);
			return;
		}
		if (Quote->Cost > (Action == ECharacterAdvanceAction::TrainSkill ? Credits : Xp))
		{
			FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_REJECTED, AC_CHARACTER_ERROR_NOT_AFFORDABLE);
			return;
		}
		Pending.SentQuote = Quote;
		Pending.BeforeXp = Xp;
		Pending.BeforeCredits = Credits;
		Pending.Deadline = Now + 10.0;
		Packet = AcCore::EncodeCharacterAdvance(ActionSequence, Action, Pending.Request.TargetId, Quote->Cost);
	}
	if (!SendGameAction(ActionSequence, std::move(Packet)))
	{
		FScopeLock Lock(&UpdateMutex);
		FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH, AC_CHARACTER_ERROR_NATIVE_NOT_READY);
	}
}
