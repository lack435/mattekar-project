#include "AcPreWorldDomain.h"

#include "AcCharacterScreens.h"
#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldNativeCreation.h"
#include "Containers/StringConv.h"

// ADR 0020's creator actions on the settled echo: Randomize, Create and Create with unused attributes, and
// (#2248) the one queued behind a draft still settling, so the actions never flicker while the player clicks
// through the choices.

bool UAcPreWorldDomain::CanActOnCreation() const
{
	return Model != nullptr && Model->IsValid() && !Model->IsStale() &&
		Model->GetMode() == EAcPreWorldPresentationMode::Creating && Model->HasCreationCatalog() &&
		Model->HasCreationState();
}

bool UAcPreWorldDomain::QueueCreationActionIfSettling(EAcPreWorldQueuedCreationAction Action,
	const FString& RequestedName)
{
	// Only the draft may be what is pending: its proposal in flight (or the terminal before the next send), an
	// unsent edit, or a Randomize or Create already queued. Any other operation refuses as before.
	const bool bDraftPending = !CreationDraft.IsSettled() || PendingAckPublishedSeq != 0u ||
		(PendingOperation.bActive && PendingOperation.Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL) ||
		QueuedCreationAction != EAcPreWorldQueuedCreationAction::None;
	const bool bOtherPending = (PendingOperation.bActive &&
		PendingOperation.Operation != AC_PREWORLD_OPERATION_APPLY_PROPOSAL) || bCancelCreationQueued ||
		Model->GetOperationStatus() == EAcPreWorldOperationStatus::Pending;
	if (!bDraftPending || bOtherPending)
	{
		return false;
	}
	if (Action == EAcPreWorldQueuedCreationAction::Randomize &&
		(!NativeCreation || RandomizeScope == EAcPreWorldCreationRandomScope::Character))
	{
		// Randomize replaces every choice, so the unsent draft is dropped (it would only be overwritten); the
		// proposal in flight still answers first, and Randomize then goes on the settled echo. A page's Random
		// (#6456) changes only its own choices, so the draft settles first and keeps the rest.
		CreationDraft.Reset();
	}
	QueuedCreationAction = Action;
	QueuedCreationName = RequestedName;
	QueuedCreationSubmitFailures = 0;
	Model->OnPreWorldChanged.Broadcast();
	return true;
}

void UAcPreWorldDomain::PumpQueuedCreationAction()
{
	if (QueuedCreationAction == EAcPreWorldQueuedCreationAction::None || PendingOperation.bActive ||
		PendingAckPublishedSeq != 0u || !CreationDraft.IsSettled())
	{
		return;
	}
	const EAcPreWorldQueuedCreationAction Action = QueuedCreationAction;
	QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	bool bSent = false;
	switch (Action)
	{
	case EAcPreWorldQueuedCreationAction::Randomize: bSent = RequestRandomizeCreation(RandomizeScope); break;
	case EAcPreWorldQueuedCreationAction::Submit: bSent = RequestSubmitCreation(QueuedCreationName); break;
	case EAcPreWorldQueuedCreationAction::ConfirmUnusedAttributes:
		bSent = RequestConfirmUnusedAttributes(QueuedCreationName);
		break;
	default: break;
	}
	if (bSent || !CanActOnCreation() || ++QueuedCreationSubmitFailures >= MaxCreationDraftSubmitFailures)
	{
		// Sent, the creator gone, or refused for good (its reason shows): done.
		QueuedCreationSubmitFailures = 0;
		Model->OnPreWorldChanged.Broadcast();
		return;
	}
	// The writer refuses until the bridge takes the last acknowledgement: try again next tick. The refusal may have
	// refreshed the screen while nothing was queued, so it refreshes again (the name holds while a Create waits).
	QueuedCreationAction = Action;
	Model->OnPreWorldChanged.Broadcast();
}

void UAcPreWorldDomain::DropQueuedCreateOnRefusal()
{
	if (QueuedCreationAction == EAcPreWorldQueuedCreationAction::Submit ||
		QueuedCreationAction == EAcPreWorldQueuedCreationAction::ConfirmUnusedAttributes)
	{
		QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	}
}

bool UAcPreWorldDomain::RequestRandomizeCreation(EAcPreWorldCreationRandomScope Scope)
{
	if (!CanActOnCreation())
	{
		return false;
	}
	RandomizeScope = Scope;
	if (Scope == EAcPreWorldCreationRandomScope::Character || Scope == EAcPreWorldCreationRandomScope::Heritage ||
		Scope == EAcPreWorldCreationRandomScope::Profession)
	{
		// A new profession or heritage applies a template's attributes, which frees every lock.
		ClearCreationAttributeLocks();
	}
	if (QueueCreationActionIfSettling(EAcPreWorldQueuedCreationAction::Randomize, FString()))
	{
		return true;
	}
	if (!CreationDraft.IsSettled())
	{
		return false;
	}
	return SubmitOperation(
		AC_PREWORLD_OPERATION_RANDOMIZE, 0u);
}

bool UAcPreWorldDomain::RequestSubmitCreation(
	const FString& RequestedName)
{
	if (!CanActOnCreation())
	{
		return false;
	}
	if (QueueCreationActionIfSettling(EAcPreWorldQueuedCreationAction::Submit, RequestedName))
	{
		return true;
	}
	if (!CreationDraft.IsSettled())
	{
		return false;
	}
	if (Model->GetCreationState().RemainingAttributeCredits > 0u)
	{
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Rejected,
			TEXT("Confirm the unused primary-attribute credits before creating this character."), true);
		return false;
	}
	FTCHARToUTF8 Encoded(*RequestedName.TrimStartAndEnd());
	if (Encoded.Length() <= 0 ||
		Encoded.Length() >=
			static_cast<int32>(AC_PREWORLD_NAME_MAX))
	{
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Rejected,
			TEXT("Enter a character name shorter than 64 UTF-8 bytes."), true);
		return false;
	}
	AcPreWorldCreationProposal Proposal =
		Model->GetCreationState().Echo;
	FMemory::Memzero(
		Proposal.requested_name,
		sizeof(Proposal.requested_name));
	FMemory::Memcpy(
		Proposal.requested_name, Encoded.Get(),
		Encoded.Length());
	return SubmitOperation(
		AC_PREWORLD_OPERATION_SUBMIT_CREATE, 0u, &Proposal);
}

bool UAcPreWorldDomain::RequestConfirmUnusedAttributes(
	const FString& RequestedName)
{
	if (!CanActOnCreation())
	{
		return false;
	}
	if (QueueCreationActionIfSettling(EAcPreWorldQueuedCreationAction::ConfirmUnusedAttributes, RequestedName))
	{
		return true;
	}
	if (!CreationDraft.IsSettled() ||
		Model->GetCreationState().RemainingAttributeCredits == 0u)
	{
		return false;
	}
	FTCHARToUTF8 Encoded(*RequestedName.TrimStartAndEnd());
	if (Encoded.Length() <= 0 ||
		Encoded.Length() >=
			static_cast<int32>(AC_PREWORLD_NAME_MAX))
	{
		return false;
	}
	AcPreWorldCreationProposal Proposal =
		Model->GetCreationState().Echo;
	FMemory::Memzero(
		Proposal.requested_name,
		sizeof(Proposal.requested_name));
	FMemory::Memcpy(
		Proposal.requested_name, Encoded.Get(),
		Encoded.Length());
	return SubmitOperation(
		AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES,
		0u, &Proposal);
}

uint8 UAcPreWorldDomain::GetCreationAttributeLocks() const
{
	if (NativeCreation)
	{
		return CreationAttributeLocks;
	}
	const AcPreWorldCreationProposal& Presented = GetPresentedCreation();
	return Presented.heritage_key == CreationLockHeritage && Presented.template_index == CreationLockTemplate ?
		CreationAttributeLocks : 0u;
}

bool UAcPreWorldDomain::IsCreationAttributeLocked(int32 Attribute) const
{
	return Attribute >= 0 && Attribute < 6 && (GetCreationAttributeLocks() & (1u << Attribute)) != 0u;
}

void UAcPreWorldDomain::ClearCreationAttributeLocks()
{
	CreationAttributeLocks = 0u;
	CreationBalanceNext = 0;
}

void UAcPreWorldDomain::ForgetStaleCreationAttributeLocks()
{
	if (NativeCreation)
	{
		// Native clears locks when it applies a build. A fitted display label can change on any edit.
		return;
	}
	// The locks and the balancing position belong to one heritage and profession. Any accepted change, from
	// either creator view, ends both for good: a return to the old pair starts unlocked and balances from
	// the first attribute, as in stock.
	const AcPreWorldCreationProposal& Presented = GetPresentedCreation();
	if (Presented.heritage_key != CreationLockHeritage || Presented.template_index != CreationLockTemplate)
	{
		ClearCreationAttributeLocks();
		CreationLockHeritage = Presented.heritage_key;
		CreationLockTemplate = Presented.template_index;
	}
}

void UAcPreWorldDomain::ToggleCreationAttributeLock(int32 Attribute)
{
	if (Attribute < 0 || Attribute >= 6)
	{
		return;
	}
	ForgetStaleCreationAttributeLocks();
	CreationAttributeLocks = static_cast<uint8>(CreationAttributeLocks ^ (1u << Attribute));
}

bool UAcPreWorldDomain::DragCreationAttribute(int32 Attribute, int32 Wanted, bool bHonorLocks)
{
	if (!Model)
	{
		return false;
	}
	ForgetStaleCreationAttributeLocks();
	const uint8 Locks = bHonorLocks ? CreationAttributeLocks : 0u;
	AcPreWorldCreationProposal Draft = GetPresentedCreation();
	int32 Next = CreationBalanceNext;
	if (!AcPreWorldCreationCredits::DragAttribute(Draft, GetPresentedTotalAttributeCredits(), Attribute, Wanted, Locks,
		Next) || !ApplyCreationDraft(Draft, true))
	{
		return false;
	}
	CreationBalanceNext = Next;
	return true;
}

int32 UAcPreWorldDomain::GetCreationAttributeCeiling(int32 Attribute) const
{
	return Model ? AcPreWorldCreationCredits::AttributeCeiling(GetPresentedCreation(),
		GetPresentedTotalAttributeCredits(), Attribute, 0u) : 0;
}

int32 UAcPreWorldDomain::GetPresentedTotalAttributeCredits() const
{
	const AcPreWorldCreationProposal& Presented = GetPresentedCreation();
	int64 Total = GetPresentedRemainingAttributeCredits();
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Total += Presented.attributes[Index];
	}
	return static_cast<int32>(FMath::Clamp<int64>(Total, 0, MAX_int32));
}

bool UAcPreWorldDomain::RequestCancelCreation(bool bKeepDraft)
{
	if (EnteringCreatedId)
	{
		return false;
	}
	bKeepNativeCreation = bKeepDraft;
	// Cancel is the recovery escape from an already-open native creator. It
	// remains available when a malformed catalog/state disables every action
	// that reads or submits that draft.
	if (Model == nullptr || !Model->IsValid() ||
		Model->IsStale() ||
		Model->GetMode() != EAcPreWorldPresentationMode::Creating)
	{
		return false;
	}
	if (bKeepDraft && NativeCreation && Model->HasCreationState())
	{
		if (bCreationDraftAppliedThisTick)
		{
			bCreationDraftAppliedThisTick = false;
			PublishNativeCreation(/*bAcknowledgeProposal=*/true);
		}
		// Flush unapplied native draft edits (and queued steps behind an identity edit) into NativeCreation before
		// CreationDraft.Reset() discards them so LeaveNativeCreation keeps what the player saw.
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			const AcPreWorldCreationProposal Echo = Model->GetCreationState().Echo;
			TOptional<AcPreWorldCreationProposal> Due = CreationDraft.TakeDue(Echo);
			if (!Due.IsSet())
			{
				if (!CreationDraft.ReplayQueued(Model->GetCreationCatalog(), Model->GetCreationState()))
				{
					break;
				}
				Due = CreationDraft.TakeDue(Model->GetCreationState().Echo);
				if (!Due.IsSet())
				{
					break;
				}
			}
			const bool bChooseProfession = Due->template_index != Echo.template_index;
			if (!NativeCreation->Apply(*Due, bChooseProfession, AcCharacterScreens::IsEnabled()))
			{
				break;
			}
			CreationDraft.MarkSent(*Due, Echo);
			PublishNativeCreation(/*bAcknowledgeProposal=*/true);
		}
	}
	CreationDraft.Reset();
	// Cancel wins over a Randomize or Create still waiting for the draft.
	QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	if (PendingOperation.bActive &&
		PendingOperation.Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
	{
		// A draft proposal is in flight: the draft is discarded now and Cancel goes when it answers. A new
		// queue starts its own retry count.
		bCancelCreationQueued = true;
		QueuedCancelSubmitFailures = 0;
		Model->OnPreWorldChanged.Broadcast();
		return true;
	}
	return SubmitOperation(
		AC_PREWORLD_OPERATION_CANCEL_CREATE, 0u);
}
