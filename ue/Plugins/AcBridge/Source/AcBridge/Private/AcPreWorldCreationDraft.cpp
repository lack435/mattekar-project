#include "AcPreWorldCreationDraft.h"

#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldCreationStep.h"

static_assert(sizeof(AcPreWorldCreationProposal) % sizeof(uint32) == 0,
	"the draft rebases a proposal word by word");

static bool PreWorldProposalsEqual(const AcPreWorldCreationProposal& Left, const AcPreWorldCreationProposal& Right)
{
	return FMemory::Memcmp(&Left, &Right, sizeof(AcPreWorldCreationProposal)) == 0;
}

/** Into, with From's heritage, gender and profession. */
static AcPreWorldCreationProposal PreWorldWithIdentity(
	const AcPreWorldCreationProposal& Into, const AcPreWorldCreationProposal& From)
{
	AcPreWorldCreationProposal Result = Into;
	Result.heritage_key = From.heritage_key;
	Result.gender_key = From.gender_key;
	Result.template_index = From.template_index;
	return Result;
}

void FAcPreWorldCreationDraft::Reset()
{
	Draft = AcPreWorldCreationProposal{};
	Base = AcPreWorldCreationProposal{};
	bHasDraft = false;
	bInFlight = false;
	bInFlightIdentity = false;
	QueuedSteps.Reset();
}

void FAcPreWorldCreationDraft::OnRefused()
{
	TArray<FQueuedStep> Kept = MoveTemp(QueuedSteps);
	Reset();
	QueuedSteps = MoveTemp(Kept);
}

bool FAcPreWorldCreationDraft::ReplayQueued(
	const FAcPreWorldCreationCatalogState& Catalog, const FAcPreWorldCreationStateState& State)
{
	if (QueuedSteps.IsEmpty() || IsIdentityPending(State.Echo))
	{
		return false;
	}
	const TArray<FQueuedStep> Steps = MoveTemp(QueuedSteps);
	QueuedSteps.Reset();
	bool bChanged = false;
	for (const FQueuedStep& Queued : Steps)
	{
		// In order, so the latest edit of a field wins; a value the refit no longer offers changes nothing.
		EAcPreWorldDraftEdit Edit = EAcPreWorldDraftEdit::Unchanged;
		if (Queued.Kind == FQueuedStep::EKind::Step)
		{
			Edit = Step(Catalog, State, Queued.Field, Queued.Index, Queued.Direction);
		}
		else if (AcPreWorldCreationStep::IsShade(Queued.Field))
		{
			Edit = ChooseShade(Catalog, State, Queued.Field, Queued.Shade);
		}
		else
		{
			Edit = Choose(Catalog, State, Queued.Field, Queued.Index);
		}
		bChanged |= Edit == EAcPreWorldDraftEdit::Applied;
	}
	return bChanged;
}

const AcPreWorldCreationProposal& FAcPreWorldCreationDraft::Present(const AcPreWorldCreationProposal& Echo) const
{
	return bHasDraft ? Draft : Echo;
}

bool FAcPreWorldCreationDraft::IsSameIdentity(
	const AcPreWorldCreationProposal& Left, const AcPreWorldCreationProposal& Right)
{
	return Left.heritage_key == Right.heritage_key && Left.gender_key == Right.gender_key &&
		Left.template_index == Right.template_index;
}

bool FAcPreWorldCreationDraft::IsIdentityPending(const AcPreWorldCreationProposal& Echo) const
{
	return (bInFlight && bInFlightIdentity) || (bHasDraft && !IsSameIdentity(Draft, Echo));
}

EAcPreWorldDraftEdit FAcPreWorldCreationDraft::Evaluate(const FAcPreWorldCreationCatalogState& Catalog,
	const FAcPreWorldCreationStateState& State, const TOptional<AcPreWorldCreationProposal>& Next,
	AcPreWorldCreationProposal& OutCandidate) const
{
	const AcPreWorldCreationProposal& Current = Present(State.Echo);
	if (!Next.IsSet() || PreWorldProposalsEqual(Next.GetValue(), Current))
	{
		return EAcPreWorldDraftEdit::Unchanged;
	}
	if (!IsSameIdentity(Next.GetValue(), Current))
	{
		// An identity edit goes alone: everything else stays as last sent (or echoed), and the client
		// refits the dependents. The credits follow the client's refit, so they are not predicted here.
		OutCandidate = PreWorldWithIdentity(bHasDraft ? Base : State.Echo, Next.GetValue());
		return EAcPreWorldDraftEdit::Applied;
	}
	if (IsIdentityPending(State.Echo))
	{
		return EAcPreWorldDraftEdit::Busy;
	}
	if (!AcPreWorldCreationCredits::IsAffordable(Catalog, State, Current, Next.GetValue()))
	{
		return EAcPreWorldDraftEdit::Unaffordable;
	}
	OutCandidate = Next.GetValue();
	return EAcPreWorldDraftEdit::Applied;
}

EAcPreWorldDraftEdit FAcPreWorldCreationDraft::Commit(const FAcPreWorldCreationCatalogState& Catalog,
	const FAcPreWorldCreationStateState& State, const TOptional<AcPreWorldCreationProposal>& Next)
{
	AcPreWorldCreationProposal Candidate{};
	const EAcPreWorldDraftEdit Verdict = Evaluate(Catalog, State, Next, Candidate);
	if (Verdict != EAcPreWorldDraftEdit::Applied)
	{
		return Verdict;
	}
	if (!bHasDraft)
	{
		Base = State.Echo;
		bHasDraft = true;
	}
	Draft = Candidate;
	return Verdict;
}

EAcPreWorldDraftEdit FAcPreWorldCreationDraft::CanStep(const FAcPreWorldCreationCatalogState& Catalog,
	const FAcPreWorldCreationStateState& State, EAcPreWorldCreationField Field, int32 Index, int32 Direction) const
{
	AcPreWorldCreationProposal Candidate{};
	return Evaluate(Catalog, State,
		AcPreWorldCreationStep::Step(Catalog, Present(State.Echo), Field, Index, Direction), Candidate);
}

EAcPreWorldDraftEdit FAcPreWorldCreationDraft::Step(const FAcPreWorldCreationCatalogState& Catalog,
	const FAcPreWorldCreationStateState& State, EAcPreWorldCreationField Field, int32 Index, int32 Direction)
{
	const bool bIdentityField = Field == EAcPreWorldCreationField::Heritage ||
		Field == EAcPreWorldCreationField::Gender || Field == EAcPreWorldCreationField::Template;
	if (!bIdentityField && Direction != 0 && IsIdentityPending(State.Echo))
	{
		// Kept, not lost: it is applied against the refit once the identity edit settles. A full queue
		// refuses the step instead of claiming to keep it.
		FQueuedStep Queued;
		Queued.Field = Field;
		Queued.Index = Index;
		Queued.Direction = Direction;
		return Queue(Queued);
	}
	if (Field == EAcPreWorldCreationField::Attribute && Direction > 1)
	{
		// A several-point raise (Shift) spends what is left when that is less; with nothing left it is one
		// point, which the credits then refuse.
		const int32 Remaining =
			AcPreWorldCreationCredits::PredictedRemainingAttributeCredits(State, Present(State.Echo));
		Direction = FMath::Clamp(Remaining, 1, Direction);
	}
	return Commit(Catalog, State, AcPreWorldCreationStep::Step(Catalog, Present(State.Echo), Field, Index, Direction));
}

EAcPreWorldDraftEdit FAcPreWorldCreationDraft::Queue(const FQueuedStep& Queued)
{
	// A full queue refuses the edit instead of claiming to keep it.
	if (QueuedSteps.Num() >= MaxQueuedSteps)
	{
		return EAcPreWorldDraftEdit::Busy;
	}
	QueuedSteps.Add(Queued);
	return EAcPreWorldDraftEdit::Queued;
}

EAcPreWorldDraftEdit FAcPreWorldCreationDraft::Choose(const FAcPreWorldCreationCatalogState& Catalog,
	const FAcPreWorldCreationStateState& State, EAcPreWorldCreationField Field, int32 Value)
{
	if (AcPreWorldCreationStep::ChoiceValues(Catalog, Present(State.Echo), Field).IsEmpty())
	{
		return EAcPreWorldDraftEdit::Unchanged;
	}
	const bool bIdentityField = Field == EAcPreWorldCreationField::Heritage ||
		Field == EAcPreWorldCreationField::Gender || Field == EAcPreWorldCreationField::Template;
	if (!bIdentityField && IsIdentityPending(State.Echo))
	{
		// The value, not a step: it is picked against the refit, so what the player clicked is what they get.
		FQueuedStep Queued;
		Queued.Kind = FQueuedStep::EKind::Choose;
		Queued.Field = Field;
		Queued.Index = Value;
		return Queue(Queued);
	}
	return Commit(Catalog, State, AcPreWorldCreationStep::Choose(Catalog, Present(State.Echo), Field, Value));
}

EAcPreWorldDraftEdit FAcPreWorldCreationDraft::ChooseShade(const FAcPreWorldCreationCatalogState& Catalog,
	const FAcPreWorldCreationStateState& State, EAcPreWorldCreationField Field, float Shade)
{
	if (!AcPreWorldCreationStep::IsShade(Field))
	{
		return EAcPreWorldDraftEdit::Unchanged;
	}
	if (IsIdentityPending(State.Echo))
	{
		FQueuedStep Queued;
		Queued.Kind = FQueuedStep::EKind::Choose;
		Queued.Field = Field;
		Queued.Shade = Shade;
		return Queue(Queued);
	}
	return Commit(Catalog, State, AcPreWorldCreationStep::ChooseShade(Present(State.Echo), Field, Shade));
}

EAcPreWorldDraftEdit FAcPreWorldCreationDraft::Propose(const FAcPreWorldCreationCatalogState& Catalog,
	const FAcPreWorldCreationStateState& State, const AcPreWorldCreationProposal& Next)
{
	return Commit(Catalog, State, TOptional<AcPreWorldCreationProposal>(Next));
}

TOptional<AcPreWorldCreationProposal> FAcPreWorldCreationDraft::TakeDue(const AcPreWorldCreationProposal& Echo)
{
	if (bInFlight || !bHasDraft)
	{
		return {};
	}
	if (PreWorldProposalsEqual(Draft, Echo))
	{
		bHasDraft = false;
		return {};
	}
	if (!IsSameIdentity(Draft, Echo))
	{
		return PreWorldWithIdentity(Echo, Draft);
	}
	return Draft;
}

void FAcPreWorldCreationDraft::MarkSent(const AcPreWorldCreationProposal& Sent, const AcPreWorldCreationProposal& Echo)
{
	bInFlight = true;
	bInFlightIdentity = !IsSameIdentity(Sent, Echo);
	Base = Sent;
}

void FAcPreWorldCreationDraft::OnApplied(const AcPreWorldCreationProposal& Echo)
{
	bInFlight = false;
	bInFlightIdentity = false;
	Rebase(Echo);
}

void FAcPreWorldCreationDraft::OnEcho(const AcPreWorldCreationProposal& Echo)
{
	if (!bInFlight)
	{
		Rebase(Echo);
	}
}

void FAcPreWorldCreationDraft::Rebase(const AcPreWorldCreationProposal& Echo)
{
	if (!bHasDraft)
	{
		return;
	}
	// A three-way merge, word by word (every proposal field is one or more whole 32-bit words): what the user
	// changed since Base keeps the user's value, the rest takes the echo's. The catalog generation is always
	// the echo's, so the next proposal names the catalog the client now holds.
	// The words are compared and copied as bytes: the proposal's floats and name are not uint32 objects.
	AcPreWorldCreationProposal Merged = Echo;
	const uint8* DraftBytes = reinterpret_cast<const uint8*>(&Draft);
	const uint8* BaseBytes = reinterpret_cast<const uint8*>(&Base);
	uint8* MergedBytes = reinterpret_cast<uint8*>(&Merged);
	for (SIZE_T Offset = 0; Offset < sizeof(AcPreWorldCreationProposal); Offset += sizeof(uint32))
	{
		if (FMemory::Memcmp(DraftBytes + Offset, BaseBytes + Offset, sizeof(uint32)) != 0)
		{
			FMemory::Memcpy(MergedBytes + Offset, DraftBytes + Offset, sizeof(uint32));
		}
	}
	Merged.catalog_generation_lo = Echo.catalog_generation_lo;
	Merged.catalog_generation_hi = Echo.catalog_generation_hi;
	Draft = Merged;
	Base = Echo;
	bHasDraft = !PreWorldProposalsEqual(Draft, Echo);
}
