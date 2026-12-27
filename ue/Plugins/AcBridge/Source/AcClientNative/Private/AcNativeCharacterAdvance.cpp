#include "AcNativeSession.h"
#include "AcNativeSessionWorker.h"
#include "AcCore/AcRynthLink.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "ac_bridge_protocol.h"

using AcCore::ECharacterAdvanceAction;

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

// How long a sent advance may take to show, in seconds.
static constexpr double CharacterAdvanceWaitSeconds = 10.0;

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

static bool CanAffordCharacterAdvance(const AcCore::FPlayerDescriptionQualities& Qualities, ECharacterAdvanceAction Action,
	uint32 Cost)
{
	return Cost <= (Action == ECharacterAdvanceAction::TrainSkill ? GetCharacterAvailableCredits(Qualities)
		: GetCharacterAvailableXp(Qualities));
}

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
	if (!SendGameAction(Sequence, AcCore::EncodeCharacterAdvance(Sequence, Action, Request.First, Request.Second)))
	{
		return EResult::Unavailable;
	}
	FScopeLock Lock(&UpdateMutex);
	const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = WorldState.GetQualities();
	const std::optional<AcCore::FCharacterAdvanceProgress> Current = Qualities && QualityTables ?
		AcCore::ReadCharacterAdvanceProgress(*Qualities, *QualityTables, Action, Request.First) : std::nullopt;
	const std::optional<AcCore::FCharacterAdvanceQuote> Quote = Qualities && QualityTables ?
		AcCore::QuoteCharacterAdvance(*Qualities, *QualityTables, Action, Request.First, 1) : std::nullopt;
	const double Now = FPlatformTime::Seconds();
	uint64 UnreflectedDecalXp = 0;
	if (Qualities && QualityTables)
	{
		for (const TPair<TPair<uint32, uint32>, FDecalAdvance>& Entry : DecalAdvances)
		{
			if (Now >= Entry.Value.SentAt + CharacterAdvanceWaitSeconds)
			{
				continue;
			}
			const ECharacterAdvanceAction EntryAction = static_cast<ECharacterAdvanceAction>(Entry.Key.Key);
			const std::optional<AcCore::FCharacterAdvanceProgress> EntryCurrent =
				AcCore::ReadCharacterAdvanceProgress(*Qualities, *QualityTables, EntryAction, Entry.Key.Value);
			if (!EntryCurrent)
			{
				continue;
			}
			const bool bEntryLandedFree = EntryCurrent->Ranks > Entry.Value.Before.Ranks &&
				EntryCurrent->InvestedXp == Entry.Value.Before.InvestedXp;
			if (!bEntryLandedFree && Entry.Value.ExpectedXp > EntryCurrent->InvestedXp)
			{
				UnreflectedDecalXp += Entry.Value.ExpectedXp - EntryCurrent->InvestedXp;
			}
		}
	}
	const uint64 AvailableXp = Qualities ? GetCharacterAvailableXp(*Qualities) : 0;
	const bool bAffordable = UnreflectedDecalXp <= AvailableXp && Request.Second <= AvailableXp - UnreflectedDecalXp;
	// Only track raises the server can actually apply; an ignored Decal request must not mask a concurrent sheet/Rynth raise.
	const bool bCanApply = Current && Request.Second > 0 && Request.Second <= static_cast<uint32>(MAX_int32) &&
		Quote && !Quote->bCapped &&
		(Action != ECharacterAdvanceAction::RaiseSkill || Current->AdvancementClass >= AC_CHARACTER_CLASS_TRAINED) &&
		bAffordable;
	if (bCanApply)
	{
		FDecalAdvance& Advance = DecalAdvances.FindOrAdd({static_cast<uint32>(Action), Request.First});
		const uint64 InFlight = Now < Advance.SentAt + CharacterAdvanceWaitSeconds ? Advance.ExpectedXp : 0;
		Advance = {FMath::Max<uint64>(InFlight, Current->InvestedXp) + Request.Second, Now, *Current};
	}
	return EResult::Succeeded;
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
	if (PendingCharacterAdvance->Request.RequestId)
	{
		CharacterAdvanceResult = {PendingCharacterAdvance->Request, PendingCharacterAdvance->Sequence,
			CharacterRevision, TerminalState, ErrorCode};
	}
	PendingCharacterAdvance.Reset();
}

// The target advanced. A custom server's costs, ranks and starting XP can differ from the DAT quote, and its skills can
// be free, so neither the quoted figures nor the balance is compared (#9040, #8679). Retail ends its wait on any change
// to the target (InfoRegion_OnQualityChanged 0x4F1B40). A Decal plugin's raise of the same target can land meanwhile, so
// with one in flight only XP beyond what it leads to (DecalXp, else 0) is this request's.
static bool HasCharacterAdvanceApplied(const AcCore::FCharacterAdvanceProgress& After,
	const AcCore::FCharacterAdvanceProgress& Before, ECharacterAdvanceAction Action, uint64 DecalXp)
{
	return Action == ECharacterAdvanceAction::TrainSkill ? After.AdvancementClass > Before.AdvancementClass
		: After.InvestedXp > FMath::Max<uint64>(Before.InvestedXp, DecalXp) || (!DecalXp && After.Ranks > Before.Ranks);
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
		if (Pending.SentQuote)
		{
			const std::optional<AcCore::FCharacterAdvanceProgress> After =
				AcCore::ReadCharacterAdvanceProgress(*Qualities, *QualityTables, Action, Pending.Request.TargetId);
			// A Decal raise counts from one wait before this request went, when it could still have been in flight.
			const FDecalAdvance* DecalRaise = DecalAdvances.Find({static_cast<uint32>(Action), Pending.Request.TargetId});
			const AcCore::FCharacterAdvanceProgress& Before = Pending.SentQuote->Before;
			// On a server whose raises are free it lands as ranks alone, and its XP never comes.
			const bool bDecalLandedFree = DecalRaise && Before.Ranks > DecalRaise->Before.Ranks &&
				Before.InvestedXp == DecalRaise->Before.InvestedXp;
			const uint64 DecalXp = DecalRaise && !bDecalLandedFree &&
				DecalRaise->SentAt >= Pending.Deadline - 2.0 * CharacterAdvanceWaitSeconds &&
				DecalRaise->ExpectedXp > Before.InvestedXp ? DecalRaise->ExpectedXp : 0;
			if (After && HasCharacterAdvanceApplied(*After, Before, Action, DecalXp))
			{
				FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_SUCCEEDED, AC_CHARACTER_ERROR_NONE);
			}
			else if (Now >= Pending.Deadline)
			{
				// Unresolved: the action may still be on its way, so the sheet holds it until its values or its bounded
				// pause settle it.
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
		if (!CanAffordCharacterAdvance(*Qualities, Action, Quote->Cost))
		{
			FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_REJECTED, AC_CHARACTER_ERROR_NOT_AFFORDABLE);
			return;
		}
		Pending.SentQuote = Quote;
		Pending.Deadline = Now + CharacterAdvanceWaitSeconds;
		Packet = AcCore::EncodeCharacterAdvance(ActionSequence, Action, Pending.Request.TargetId, Quote->Cost);
	}
	if (!SendGameAction(ActionSequence, std::move(Packet)))
	{
		FScopeLock Lock(&UpdateMutex);
		FinishCharacterAdvanceLocked(AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH, AC_CHARACTER_ERROR_NATIVE_NOT_READY);
	}
}

AcCore::RynthLink::EActionStatus FAcNativeSessionWorker::RunRynthAdvance(const AcCore::RynthLink::FAction& Request,
	double Now)
{
	using EStatus = AcCore::RynthLink::EActionStatus;
	// Rynth's action types are the game's own.
	const ECharacterAdvanceAction Action = static_cast<ECharacterAdvanceAction>(Request.Type);
	const uint32 ActionSequence = LastActionSequence.load() + 1u;
	{
		FScopeLock Lock(&UpdateMutex);
		if (PendingCharacterAdvance)
		{
			return EStatus::Busy;
		}
		const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = WorldState.GetQualities();
		if (!Qualities || !QualityTables)
		{
			return EStatus::Refused;
		}
		const std::optional<AcCore::FCharacterAdvanceProgress> Before =
			AcCore::ReadCharacterAdvanceProgress(*Qualities, *QualityTables, Action, Request.Object);
		if (!Before || !CanAffordCharacterAdvance(*Qualities, Action, Request.Second))
		{
			return EStatus::Refused;
		}
		uint32 Operation = AC_CHARACTER_OPERATION_TRAIN_SKILL;
		if (Action == ECharacterAdvanceAction::TrainSkill)
		{
			if (Before->AdvancementClass != AC_CHARACTER_CLASS_UNTRAINED)
			{
				return EStatus::Refused;
			}
		}
		else
		{
			// Any amount may go, as in retail: more than one point's cost raises several, less is kept toward the next.
			const std::optional<AcCore::FCharacterAdvanceQuote> Quote =
				AcCore::QuoteCharacterAdvance(*Qualities, *QualityTables, Action, Request.Object, 1);
			if ((Quote && Quote->bCapped) || (Action == ECharacterAdvanceAction::RaiseSkill
				&& Before->AdvancementClass < AC_CHARACTER_CLASS_TRAINED))
			{
				return EStatus::Refused;
			}
			Operation = Action == ECharacterAdvanceAction::RaiseAttribute ? AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1
				: Action == ECharacterAdvanceAction::RaiseVital ? AC_CHARACTER_OPERATION_RAISE_VITAL_1
				: AC_CHARACTER_OPERATION_RAISE_SKILL_1;
		}
		// The sheet's own slot, so only one raise is ever in flight. PumpCharacterAdvance frees it.
		FPendingCharacterAdvance& Pending = PendingCharacterAdvance.Emplace();
		Pending.Request.PlayerId = WorldState.GetPlayerId();
		Pending.Request.Revision = CharacterRevision;
		Pending.Request.Operation = Operation;
		Pending.Request.TargetId = Request.Object;
		Pending.Request.Cost = Request.Second;
		Pending.SentQuote = AcCore::FCharacterAdvanceQuote{*Before, 0, Request.Second};
		Pending.Deadline = Now + CharacterAdvanceWaitSeconds;
	}
	if (SendGameAction(ActionSequence, AcCore::EncodeCharacterAdvance(ActionSequence, Action, Request.Object, Request.Second)))
	{
		return EStatus::Accepted;
	}
	FScopeLock Lock(&UpdateMutex);
	PendingCharacterAdvance.Reset();
	return EStatus::Refused;
}
