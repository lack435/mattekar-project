#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcPreWorldCreationField.h"
#include "Misc/Optional.h"

/** What one creator edit did (or would do) to the draft. */
enum class EAcPreWorldDraftEdit : uint8
{
	/** The draft took the edit; it shows at once and is sent when the mailbox is free. */
	Applied,
	/** The edit changes nothing (a bound, a one-option list, the same value). */
	Unchanged,
	/** The credits cannot pay for it (AcPreWorldCreationCredits::IsAffordable). */
	Unaffordable,
	/** A heritage, gender or profession edit is still settling, and this edit depends on it. */
	Busy,
	/** Busy, so the step was kept: it is applied once the identity edit settles (ReplayQueued). */
	Queued,
};

/**
 * The character creator's optimistic draft (ADR 0020 "Optimistic draft"): a click steps the draft and shows
 * at once, while the client stays the authority. One proposal is in flight at a time; edits made meanwhile
 * coalesce into the draft (latest wins) and go as the next proposal. When the client answers, the draft is
 * rebased onto its echo: a field the user changed since that proposal was sent keeps the user's value, every
 * other field takes the echo's (so the client's refit of dependents wins). A refusal snaps the draft back to
 * the echo. Heritage, gender and profession edits go alone, because the client refits everything that
 * depends on them; until they settle, the dependent fields cannot be edited.
 *
 * Pure: no bridge, no UObject. The domain owns one and does the sending.
 */
class FAcPreWorldCreationDraft
{
public:
	/** Forget the draft and anything in flight (the creator closed, the client restarted, a refusal). */
	void Reset();

	/** What the screen shows: the draft while there is one, else the echo. */
	const AcPreWorldCreationProposal& Present(const AcPreWorldCreationProposal& Echo) const;

	/** True when nothing is pending: no unsent edit and no proposal in flight, so the screen shows the echo. */
	bool IsSettled() const { return !bHasDraft && !bInFlight; }

	/** True when a proposal is in flight. */
	bool IsInFlight() const { return bInFlight; }

	/** True while a heritage, gender or profession edit is unsent or in flight. */
	bool IsIdentityPending(const AcPreWorldCreationProposal& Echo) const;

	/** Whether the two proposals name the same heritage, gender and profession. */
	static bool IsSameIdentity(const AcPreWorldCreationProposal& Left, const AcPreWorldCreationProposal& Right);

	/** What one arrow of Field (Index: the attribute or skill) in Direction would do, without doing it. */
	EAcPreWorldDraftEdit CanStep(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, EAcPreWorldCreationField Field, int32 Index,
		int32 Direction) const;

	/**
	 * Step Field in Direction (AcPreWorldCreationStep::Step), checking the credits. An attribute steps by
	 * Direction's points; a raise of several stops at the credits left. While a heritage, gender or
	 * profession edit settles, a step of anything that depends on it is kept (Queued), not lost; an
	 * identity step coalesces into the identity edit (latest wins).
	 */
	EAcPreWorldDraftEdit Step(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, EAcPreWorldCreationField Field, int32 Index, int32 Direction);

	/**
	 * Pick Value for an appearance choice (#2156: a swatch click; AcPreWorldCreationStep::Choose). While a
	 * heritage, gender or profession edit settles, the value is kept (Queued) and picked against the refit,
	 * or dropped when the refit no longer offers it.
	 */
	EAcPreWorldDraftEdit Choose(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, EAcPreWorldCreationField Field, int32 Value);

	/** Set a shade field to Shade (#2156: a shade stop's click), queued by value as Choose is. */
	EAcPreWorldDraftEdit ChooseShade(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, EAcPreWorldCreationField Field, float Shade);

	/** Take a whole proposal as the next draft (a start-town marker, tooling), checking the credits. */
	EAcPreWorldDraftEdit Propose(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, const AcPreWorldCreationProposal& Next);

	/**
	 * The proposal to send now, or unset when nothing is due (one is in flight, or the draft equals the
	 * echo, which also settles it). An identity edit is sent alone, on the echo.
	 */
	TOptional<AcPreWorldCreationProposal> TakeDue(const AcPreWorldCreationProposal& Echo);

	/** Sent was published: it is in flight until the client answers. */
	void MarkSent(const AcPreWorldCreationProposal& Sent, const AcPreWorldCreationProposal& Echo);

	/** The in-flight proposal succeeded and Echo is the client's answer: rebase the draft onto it. */
	void OnApplied(const AcPreWorldCreationProposal& Echo);

	/** The in-flight proposal failed or its outcome is unknown: snap back to the echo (queued steps stay). */
	void OnRefused();

	/**
	 * Once no identity edit is pending, apply the steps queued behind one, in order, against the refit
	 * echo; a step that no longer applies (a bound, the credits, an option the refit removed) is dropped
	 * silently. True when one changed the draft.
	 */
	bool ReplayQueued(const FAcPreWorldCreationCatalogState& Catalog, const FAcPreWorldCreationStateState& State);

	/** True while steps wait for an identity edit to settle. */
	bool HasQueuedSteps() const { return !QueuedSteps.IsEmpty(); }

	/** A new echo arrived with nothing in flight (Randomize, a late publication): rebase onto it. */
	void OnEcho(const AcPreWorldCreationProposal& Echo);

private:
	/** The draft Next would make, or an edit verdict other than Applied. */
	EAcPreWorldDraftEdit Evaluate(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, const TOptional<AcPreWorldCreationProposal>& Next,
		AcPreWorldCreationProposal& OutCandidate) const;
	EAcPreWorldDraftEdit Commit(const FAcPreWorldCreationCatalogState& Catalog,
		const FAcPreWorldCreationStateState& State, const TOptional<AcPreWorldCreationProposal>& Next);
	void Rebase(const AcPreWorldCreationProposal& Echo);

	/** What the user sees, valid while bHasDraft. */
	AcPreWorldCreationProposal Draft{};
	/** What the draft was edited from: the echo, or the proposal in flight (the rebase's base). */
	AcPreWorldCreationProposal Base{};
	bool bHasDraft = false;
	bool bInFlight = false;
	bool bInFlightIdentity = false;

	/** An edit kept while an identity edit settles: an arrow's step, or a picked value (a choice's or a shade's). */
	struct FQueuedStep
	{
		enum class EKind : uint8
		{
			Step,
			Choose,
		};
		EKind Kind = EKind::Step;
		EAcPreWorldCreationField Field = EAcPreWorldCreationField::Heritage;
		/** A step's attribute or skill; a choice's value. */
		int32 Index = 0;
		int32 Direction = 0;
		/** A shade's value. */
		float Shade = 0.0f;
	};
	/** Keep Queued if there is room: Queued, else Busy. */
	EAcPreWorldDraftEdit Queue(const FQueuedStep& Queued);
	/** At most this many edits wait (a burst of clicks within a frame or two); past it an edit is Busy. */
	static constexpr int32 MaxQueuedSteps = 32;
	TArray<FQueuedStep> QueuedSteps;
};
