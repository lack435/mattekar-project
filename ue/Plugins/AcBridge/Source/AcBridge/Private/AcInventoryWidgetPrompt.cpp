// ADR 0046 P3-14: the Inventory's one question under the body (give or drop how many, force a
// protected item, combine stacks, move a selection) and its footer line, which says only what
// the game does not: a refusal, and a long move's progress and outcome.

#include "AcInventoryWidget.h"
#include "AcInventoryDomain.h"
#include "AcInscriptionDomain.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryTransferPolicy.h"
#include "AcTargetHud.h"
#include "AcTargetedUse.h"
#include "AcTargetedUseDomain.h"
#include "AcUiModel.h"
#include "AcInventoryWidgetParts.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace InvParts = AcInventoryWidgetParts;

namespace AcInventoryPrompt
{
	FText ItemName(const UAcUiInventoryModel* Model, int64 Iid)
	{
		FAcUiInventoryItem Item;
		return Model != nullptr && Model->FindItem(Iid, Item) && !Item.Name.IsEmpty()
			? FText::FromString(Item.Name) : LOCTEXT("ThatItem", "that item");
	}

	/** Why a give or drop asks first, in a sentence ("It's wielded and rare."); empty when no reason is worth saying. */
	FText ConfirmationReasons(int64 ReasonFlags)
	{
		TArray<FText> Reasons;
		if ((ReasonFlags & AC_INVENTORY_TRANSFER_REASON_EQUIPPED) != 0) Reasons.Add(LOCTEXT("ReasonWielded", "wielded"));
		if ((ReasonFlags & AC_INVENTORY_TRANSFER_REASON_RARE) != 0) Reasons.Add(LOCTEXT("ReasonRare", "rare"));
		if ((ReasonFlags & AC_INVENTORY_TRANSFER_REASON_HIGH_VALUE) != 0) Reasons.Add(LOCTEXT("ReasonValuable", "valuable"));
		if (Reasons.IsEmpty())
		{
			return FText::GetEmpty();
		}
		FText Joined = Reasons[0];
		for (int32 Index = 1; Index < Reasons.Num(); ++Index)
		{
			Joined = FText::Format(Index + 1 == Reasons.Num() ? LOCTEXT("ReasonLast", "{0} and {1}")
				: LOCTEXT("ReasonNext", "{0}, {1}"), Joined, Reasons[Index]);
		}
		return FText::Format(LOCTEXT("ReasonSentence", " It's {0}."), Joined);
	}

	/** A give or drop that can't go now, named: "Can't drop the Pyreal right now." */
	FText TransferRefused(bool bGive, const FText& Name)
	{
		return FText::Format(bGive ? LOCTEXT("GiveRefused", "Can't give {0} right now.")
			: LOCTEXT("DropRefused", "Can't drop {0} right now."), Name);
	}
}

void UAcInventoryWidget::SetFooter(const FText& Text, EAcUiTone Tone)
{
	bBatchFailureShown = false;
	if (WindowChrome != nullptr)
	{
		const bool bWasEmpty = WindowChrome->GetStatus().IsEmpty();
		WindowChrome->SetStatus(Text, Tone);
		if (bWasEmpty != Text.IsEmpty())
		{
			RequestLayoutSettle();
		}
	}
}

void UAcInventoryWidget::ClearRefusal()
{
	if (WindowChrome && !bBatchFailureShown && WindowChrome->GetStatusTone() == EAcUiTone::Warning)
	{
		SetFooter(FText::GetEmpty(), EAcUiTone::Normal);
	}
}

bool UAcInventoryWidget::IsPromptPending(EPrompt Kind) const
{
	if (Prompt == nullptr || !Prompt->IsPending())
	{
		return false;
	}
	const FName Key = Prompt->GetPayload().Key;
	switch (Kind)
	{
	case EPrompt::Transfer: return Key == InvParts::TransferPromptKey;
	case EPrompt::ForceProtected: return Key == InvParts::ForceProtectedPromptKey;
	case EPrompt::Compaction: return Key == InvParts::CompactionPromptKey;
	case EPrompt::BulkMove: return Key == InvParts::BulkMovePromptKey;
	default: return true;
	}
}

void UAcInventoryWidget::ClearPrompt()
{
	if (Prompt != nullptr && Prompt->IsPending())
	{
		// Answering no also withdraws a previewed compaction or move (HandlePromptDismissed).
		Prompt->Dismiss();
	}
	if (Prompt != nullptr)
	{
		// Target mode's questions read "Keep"; everything else asks with "Cancel".
		Prompt->SetCancelLabel(FText::GetEmpty());
	}
	PendingTransferRequest = {};
	ForgetAskedStack();
}

void UAcInventoryWidget::ForgetAskedStack()
{
	if (AskedStack.Kind == EStackQuestion::None)
	{
		return;
	}
	AskedStack = {};
	// The question is answered or replaced: the name query no longer asks about its stack first.
	if (Domain)
	{
		Domain->WantStackName(0);
	}
}

FText UAcInventoryWidget::MakeStackQuestion(EStackQuestion Kind, int64 Iid, const FString& Fallback) const
{
	const FString Plural = Domain ? Domain->FindStackPluralName(Iid) : FString();
	const FString& Name = !Plural.IsEmpty() ? Plural : Fallback;
	if (Name.IsEmpty())
	{
		switch (Kind)
		{
		case EStackQuestion::Give: return LOCTEXT("GiveHowManyUnnamed", "Give how many of that stack?");
		case EStackQuestion::Drop: return LOCTEXT("DropHowManyUnnamed", "Drop how many of that stack?");
		default: return LOCTEXT("TakeHowManyUnnamed", "Take how many of that stack?");
		}
	}
	const FText NameText = FText::FromString(Name);
	switch (Kind)
	{
	case EStackQuestion::Give: return FText::Format(LOCTEXT("GiveHowMany", "Give how many {0}?"), NameText);
	case EStackQuestion::Drop: return FText::Format(LOCTEXT("DropHowMany", "Drop how many {0}?"), NameText);
	default: return FText::Format(LOCTEXT("TakeHowMany", "Take how many {0}?"), NameText);
	}
}

void UAcInventoryWidget::WatchAskedStackSource()
{
	if (AskedStack.Kind == EStackQuestion::None || !Prompt || !Prompt->IsPending() || !Prompt->IsAskingQuantity() ||
		Prompt->GetPayload().Id != AskedStack.Iid || !BoundModel || !Domain)
	{
		return;
	}
	// Give and Drop how many need nothing here: any change to the inventory closes them (ApplyModel).
	const FName Key = Prompt->GetPayload().Key;
	const bool bFromContainer = Key == InvParts::ContainerTakePromptKey;
	if (!bFromContainer && Key != InvParts::GroundTakePromptKey)
	{
		return;
	}
	const int32 Count = Domain->FindTakeSourceCount(AskedStack.Iid, bFromContainer);
	if (Count < 0)
	{
		// Nothing can be told now (a container snapshot still arriving, a ground stack the name query has no
		// current count for): leave the question be.
		return;
	}
	AskedStack.bSourceCounted = true;
	// The most the question may ask now (all but one); 0 when its stack is gone.
	const AcTargetHud::FGroundTakeOffer Offer = AcTargetHud::MakeGroundTakeOffer(Count);
	const int32 Maximum = Offer.bOffered ? Offer.Maximum : 0;
	if (Maximum < 1)
	{
		// The player took it, or it went: answering no sends nothing (HandlePromptDismissed).
		Prompt->Dismiss();
		return;
	}
	UAcUiStepper* Stepper = Prompt->GetQuantityStepper();
	if (Stepper && Maximum < Stepper->GetMaximum())
	{
		Stepper->SetRange(Stepper->GetMinimum(), Maximum);
	}
}

void UAcInventoryWidget::RefreshStackQuestion()
{
	WatchAskedStackSource();
	if (AskedStack.Kind == EStackQuestion::None || !Prompt || !Prompt->IsPending() || !Prompt->IsAskingQuantity() ||
		Prompt->GetPayload().Id != AskedStack.Iid)
	{
		return;
	}
	const FText Question = MakeStackQuestion(AskedStack.Kind, AskedStack.Iid, AskedStack.Fallback);
	if (!Prompt->GetQuestion().EqualTo(Question))
	{
		Prompt->Reword(Question);
	}
}

void UAcInventoryWidget::AskTargetedUse(FName Key, int64 SourceIid, const FText& Question, const FText& ConfirmLabel,
	bool bDestructive)
{
	if (Prompt == nullptr)
	{
		return;
	}
	ClearPrompt();
	FAcUiPayload Payload;
	Payload.Key = Key;
	Payload.Id = SourceIid;
	Prompt->SetCancelLabel(LOCTEXT("TargetUseKeep", "Keep"));
	Prompt->Ask(Question, ConfirmLabel, bDestructive ? EAcUiButtonRole::Destructive : EAcUiButtonRole::Primary, Payload);
}

void UAcInventoryWidget::WithdrawTargetedUseQuestion(FName Key)
{
	if (Prompt != nullptr && Prompt->IsPending() && Prompt->GetPayload().Key == Key)
	{
		Prompt->Dismiss();
	}
}

void UAcInventoryWidget::BeginTransfer(EAcInventoryTransferAction Action, bool bEditQuantity, int64 ExplicitTargetIid)
{
	ClearPrompt();
	if (Domain == nullptr || BoundModel == nullptr)
	{
		return;
	}
	FAcUiInventoryItem Item;
	if (!BoundModel->FindItem(SelectedItemIid, Item))
	{
		return;
	}
	const int32 StackSize = FMath::Max(1, Item.StackSize);
	const bool bAskQuantity = bEditQuantity && StackSize > 1;
	// The question starts at the retail toolbar's split when it is part of the stack (#5403).
	const int32 Split = DragQuantity(Item);
	const int32 Quantity = bAskQuantity && Split < StackSize ? Split
		: bAskQuantity && Action == EAcInventoryTransferAction::Drop ? FMath::Max(1, StackSize / 2) : StackSize;
	const int64 TargetIid = Action == EAcInventoryTransferAction::Give
		? (ExplicitTargetIid > 0 ? ExplicitTargetIid : Domain->GetSelectedGiveTargetIid()) : 0;
	PendingTransferRequest = BoundModel->MakeTransferRequest(Action, Item.Iid, TargetIid, Quantity);
	const FAcUiInventoryTransferDecision Decision = BoundModel->EvaluateTransfer(PendingTransferRequest);
	if (!bAskQuantity && Decision.bAllowed)
	{
		BoundModel->SubmitTransfer(PendingTransferRequest);
		PendingTransferRequest = {};
		return;
	}
	if (!Decision.bAllowed && !Decision.bRequiresProtectedForce && !Decision.bRequiresConfirmation)
	{
		// Refused outright (no target to give to, a request already running): say why and stop,
		// before asking how many, since no quantity would change the answer.
		SetFooter(Action == EAcInventoryTransferAction::Give && Decision.Error == AC_INVENTORY_TRANSFER_POLICY_INVALID_TARGET
			? LOCTEXT("GiveNoTarget", "Select someone to give it to first.")
			: AcInventoryPrompt::TransferRefused(Action == EAcInventoryTransferAction::Give,
				AcInventoryPrompt::ItemName(BoundModel, Item.Iid)),
			EAcUiTone::Warning);
		PendingTransferRequest = {};
		return;
	}
	AskTransfer(!bAskQuantity && Decision.bRequiresProtectedForce);
}

void UAcInventoryWidget::AskTransfer(bool bForceProtected)
{
	if (Prompt == nullptr || BoundModel == nullptr)
	{
		return;
	}
	FAcUiInventoryItem Item;
	if (!BoundModel->FindItem(PendingTransferRequest.SourceIid, Item))
	{
		return;
	}
	ForgetAskedStack();
	const bool bGive = PendingTransferRequest.Action == EAcInventoryTransferAction::Give;
	const FText Name = AcInventoryPrompt::ItemName(BoundModel, Item.Iid);
	FAcUiPayload Payload;
	Payload.Id = Item.Iid;
	if (bForceProtected)
	{
		Payload.Key = InvParts::ForceProtectedPromptKey;
		Prompt->Ask(FText::Format(bGive ? LOCTEXT("ForceGive", "{0} is protected. Give it anyway?")
			: LOCTEXT("ForceDrop", "{0} is protected. Drop it anyway?"), Name),
			bGive ? LOCTEXT("GiveAnyway", "Give Anyway") : LOCTEXT("DropAnyway", "Drop Anyway"),
			EAcUiButtonRole::Destructive, Payload);
		return;
	}
	Payload.Key = InvParts::TransferPromptKey;
	const int32 StackSize = FMath::Max(1, Item.StackSize);
	if (StackSize > 1)
	{
		// #2301: the stack's plural (the client's), once the world-name query has it.
		AskedStack = {bGive ? EStackQuestion::Give : EStackQuestion::Drop, Item.Iid, Item.Name};
		if (Domain)
		{
			Domain->WantStackName(Item.Iid);
		}
		Prompt->AskQuantity(MakeStackQuestion(AskedStack.Kind, AskedStack.Iid, AskedStack.Fallback),
			bGive ? LOCTEXT("GiveVerb", "Give") : LOCTEXT("DropVerb", "Drop"),
			1, StackSize, FMath::Clamp(PendingTransferRequest.Quantity, 1, StackSize),
			LOCTEXT("QuantityName", "quantity"), EAcUiButtonRole::Primary, Payload);
		return;
	}
	const FAcUiInventoryTransferDecision Decision = BoundModel->EvaluateTransfer(PendingTransferRequest);
	Prompt->Ask(FText::Format(bGive ? LOCTEXT("GiveConfirm", "Give {0}?{1}") : LOCTEXT("DropConfirm", "Drop {0}?{1}"),
		Name, AcInventoryPrompt::ConfirmationReasons(Decision.ReasonFlags)),
		bGive ? LOCTEXT("GiveVerb", "Give") : LOCTEXT("DropVerb", "Drop"), EAcUiButtonRole::Primary, Payload);
}

void UAcInventoryWidget::AskTakePartOfStack(int64 Iid, int32 StackCount, const FString& Name)
{
	const AcTargetHud::FGroundTakeOffer Offer = AcTargetHud::MakeGroundTakeOffer(StackCount);
	if (Prompt == nullptr || !Offer.bOffered)
	{
		return;
	}
	ClearPrompt();
	FAcUiPayload Payload;
	Payload.Key = Domain && Domain->IsExternalStack(Iid) ? InvParts::ContainerTakePromptKey
		: InvParts::GroundTakePromptKey;
	Payload.Id = Iid;
	Payload.Aux = StackCount;
	// #2301: the stack's plural (the client's), once the world-name query has it; Name until then.
	AskedStack = {EStackQuestion::Take, Iid, Name};
	if (Domain)
	{
		Domain->WantStackName(Iid);
	}
	Prompt->AskQuantity(MakeStackQuestion(AskedStack.Kind, AskedStack.Iid, AskedStack.Fallback),
		LOCTEXT("TakeVerb", "Take"), 1, Offer.Maximum, Offer.Initial, LOCTEXT("QuantityName", "quantity"),
		EAcUiButtonRole::Primary, Payload);
}

void UAcInventoryWidget::AskCompaction()
{
	if (Domain == nullptr || Prompt == nullptr)
	{
		return;
	}
	ClearPrompt();
	const bool bThisPack = CurrentView == EAcInventoryView::PhysicalBags;
	if (!Domain->PreviewCompaction(bThisPack ? SelectedContainerIid : 0, true))
	{
		SetFooter(LOCTEXT("CompactUnavailable", "Stacks can't be combined right now."), EAcUiTone::Warning);
		return;
	}
	const FAcInventoryCompactionStatus Status = Domain->GetCompactionStatus();
	if (Status.PlannedOperations <= 0)
	{
		Domain->CancelCompaction();
		SetFooter(bThisPack ? LOCTEXT("CompactNothingPack", "Nothing in this pack to combine.")
			: LOCTEXT("CompactNothing", "Nothing to combine."), EAcUiTone::Muted);
		return;
	}
	FAcUiPayload Payload;
	Payload.Key = InvParts::CompactionPromptKey;
	Prompt->Ask(FText::Format(LOCTEXT("CompactAsk",
		"Combine partial stacks to free {0}|plural(one=a slot,other={0} slots)? Protected and favorite items stay put."),
		Status.ExpectedFreedSlots), LOCTEXT("CompactVerb", "Combine"), EAcUiButtonRole::Primary, Payload);
}

void UAcInventoryWidget::AskBulkMove()
{
	if (Domain == nullptr || Prompt == nullptr || BulkSelectedIids.IsEmpty() || SelectedContainerIid <= 0)
	{
		return;
	}
	ClearPrompt();
	if (!Domain->PreviewBulkMove(GetBulkSelectionArray(), SelectedContainerIid))
	{
		SetFooter(LOCTEXT("MoveUnavailable", "Those items can't be moved right now."), EAcUiTone::Warning);
		return;
	}
	const FAcInventoryBulkMoveStatus Status = Domain->GetBulkMoveStatus();
	if (Status.PlannedOperations <= 0)
	{
		Domain->CancelBulkMove();
		SetFooter(LOCTEXT("MoveNothing", "None of the selected items can move there."), EAcUiTone::Warning);
		return;
	}
	const int32 Skipped = FMath::Max(0, Status.SelectedItems - Status.PlannedOperations);
	FAcUiPayload Payload;
	Payload.Key = InvParts::BulkMovePromptKey;
	Prompt->Ask(Skipped > 0
		? FText::Format(LOCTEXT("MoveAskSome", "Move {0} of the {1} selected items here? The rest can't go."),
			Status.PlannedOperations, Status.SelectedItems)
		: FText::Format(LOCTEXT("MoveAsk", "Move {0}|plural(one=the selected item,other=the {0} selected items) here?"),
			Status.PlannedOperations),
		LOCTEXT("MoveVerb", "Move"), EAcUiButtonRole::Primary, Payload);
}

void UAcInventoryWidget::AskInscription(int64 Iid)
{
	UAcInscriptionDomain* Inscription = Domain != nullptr ? Domain->GetInscription() : nullptr;
	if (Prompt == nullptr || Inscription == nullptr)
	{
		return;
	}
	ClearPrompt();
	FAcUiPayload Payload;
	Payload.Key = InvParts::InscribePromptKey;
	Payload.Id = Iid;
	Prompt->AskText(FText::Format(LOCTEXT("InscribeAsk", "Inscribe {0}:"), AcInventoryPrompt::ItemName(BoundModel, Iid)),
		LOCTEXT("InscribeConfirm", "Inscribe"), Inscription->GetInscription(Iid), EAcUiButtonRole::Primary, Payload);
	if (UAcUiTextArea* Area = Prompt->GetTextArea())
	{
		// #8714: ACUI's examine inscription area wears the chain scroll bar.
		Area->SetUseChainScrollBar(true);
		Area->OnTextChanged.AddUniqueDynamic(this, &UAcInventoryWidget::HandleInscriptionTyped);
	}
}

void UAcInventoryWidget::HandleInscriptionTyped(const FText& Text)
{
	UAcUiTextArea* Area = Prompt != nullptr && Prompt->IsAskingText() ? Prompt->GetTextArea() : nullptr;
	if (Area == nullptr)
	{
		return;
	}
	// The area shows what an inscription keeps, the caret where the player is typing (MATTEKAR-2F: the area's
	// own CRLF line ends never count as a change). Setting the text comes back here with the kept text, which stands.
	Area->SetTextKeepingCursor(FText::FromString(UAcInscriptionDomain::FilterText(Text.ToString())));
}

void UAcInventoryWidget::HandlePromptConfirmed(UAcUiConfirmation& Question, const FAcUiPayload& Payload)
{
	// #2320: what the question knew of its stack, before it is forgotten (a Take on an outdated count waits).
	const FAskedStack Asked = AskedStack;
	ForgetAskedStack();
	if (BoundModel == nullptr || Domain == nullptr)
	{
		return;
	}
	if (UAcTargetedUseDomain* TargetedUse = Domain->GetTargetedUse();
		TargetedUse != nullptr && (Payload.Key == InvParts::TargetUseForcePromptKey || Payload.Key == InvParts::TargetUseQuestionPromptKey))
	{
		Prompt->SetCancelLabel(FText::GetEmpty());
		if (Payload.Key == InvParts::TargetUseForcePromptKey)
		{
			TargetedUse->AnswerProtected(true);
		}
		else
		{
			TargetedUse->AnswerClientQuestion(true);
		}
		return;
	}
	if (Payload.Key == InvParts::InscribePromptKey)
	{
		// Unchanged words send nothing (retail's rule); a refusal says why centre-screen (UAcInscriptionDomain).
		if (UAcInscriptionDomain* Inscription = Domain->GetInscription())
		{
			Inscription->Inscribe(Payload.Id, Question.GetText());
		}
		return;
	}
	if (Payload.Key == InvParts::CompactionPromptKey)
	{
		Domain->StartCompaction();
		ApplyOperationStatus();
		return;
	}
	if (Payload.Key == InvParts::BulkMovePromptKey)
	{
		Domain->StartBulkMove();
		ApplyOperationStatus();
		return;
	}
	if (Payload.Key == InvParts::GroundTakePromptKey)
	{
		if (Asked.Iid == Payload.Id && Asked.bSourceCounted && Domain->FindTakeSourceCount(Payload.Id, false) < 0)
		{
			// #2320: counted while asked, and its count is being asked again (an inventory change outdated it):
			// send nothing yet. The question stays, with the player's quantity, until the count is back (the
			// watch then follows it, or closes it once the stack is gone).
			const int32 Quantity = Question.GetQuantity();
			AskTakePartOfStack(Payload.Id, static_cast<int32>(Payload.Aux), Asked.Fallback);
			if (UAcUiStepper* Stepper = Prompt ? Prompt->GetQuantityStepper() : nullptr)
			{
				Stepper->SetValue(Quantity);
			}
			AskedStack.bSourceCounted = true;
			return;
		}
		// The stack the question was asked about, with the count the player was shown; a refusal says why
		// through Notifications (UAcInventoryDomain::TakePartOfStack).
		Domain->TakePartOfStack(Payload.Id, Question.GetQuantity(), Payload.Aux);
		return;
	}
	if (Payload.Key == InvParts::ContainerTakePromptKey)
	{
		// #2300: a stack of the open container; refused if the container closed under the question.
		Domain->TakePartOfContainerStack(Payload.Id, Question.GetQuantity(), Payload.Aux);
		return;
	}
	if (Payload.Key != InvParts::TransferPromptKey && Payload.Key != InvParts::ForceProtectedPromptKey)
	{
		return;
	}
	if (Question.IsAskingQuantity())
	{
		PendingTransferRequest.Quantity = Question.GetQuantity();
	}
	if (Payload.Key == InvParts::ForceProtectedPromptKey)
	{
		PendingTransferRequest.bForceProtected = true;
	}
	FAcUiInventoryTransferDecision Decision = BoundModel->EvaluateTransfer(PendingTransferRequest);
	if (Decision.bRequiresProtectedForce && !PendingTransferRequest.bForceProtected)
	{
		// The quantity was chosen; the item is protected: ask that too, as its own question.
		AskTransfer(true);
		return;
	}
	// Answering yes is the confirmation a rare, valuable or wielded item asks for.
	PendingTransferRequest.bConfirmed = true;
	Decision = BoundModel->EvaluateTransfer(PendingTransferRequest);
	if (!Decision.bAllowed || !BoundModel->SubmitTransfer(PendingTransferRequest))
	{
		SetFooter(AcInventoryPrompt::TransferRefused(PendingTransferRequest.Action == EAcInventoryTransferAction::Give,
			AcInventoryPrompt::ItemName(BoundModel, PendingTransferRequest.SourceIid)), EAcUiTone::Warning);
	}
	PendingTransferRequest = {};
}

void UAcInventoryWidget::HandlePromptDismissed(UAcUiConfirmation& Question, const FAcUiPayload& Payload)
{
	(void)Question;
	ForgetAskedStack();
	// Keep, Escape or the window closing: target mode's questions are answered no.
	if (UAcTargetedUseDomain* TargetedUse = Domain != nullptr ? Domain->GetTargetedUse() : nullptr)
	{
		if (Payload.Key == InvParts::TargetUseForcePromptKey)
		{
			TargetedUse->AnswerProtected(false);
		}
		else if (Payload.Key == InvParts::TargetUseQuestionPromptKey)
		{
			TargetedUse->AnswerClientQuestion(false);
		}
	}
	if (Domain != nullptr && Payload.Key == InvParts::CompactionPromptKey &&
		Domain->GetCompactionStatus().State == EAcInventoryCompactionState::Preview)
	{
		Domain->CancelCompaction();
	}
	else if (Domain != nullptr && Payload.Key == InvParts::BulkMovePromptKey &&
		Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Preview)
	{
		Domain->CancelBulkMove();
	}
	if (Payload.Key == InvParts::TransferPromptKey || Payload.Key == InvParts::ForceProtectedPromptKey)
	{
		PendingTransferRequest = {};
	}
}

void UAcInventoryWidget::ApplyOperationStatus()
{
	if (Domain == nullptr)
	{
		return;
	}
	// Progress while a combine or a move runs; its outcome once, when it ends. Anything else the
	// footer says (a refusal) stays until something newer replaces it.
	const FAcInventoryCompactionStatus Compaction = Domain->GetCompactionStatus();
	const FAcInventoryBulkMoveStatus Bulk = Domain->GetBulkMoveStatus();
	switch (Compaction.State)
	{
	case EAcInventoryCompactionState::Running:
		SetFooter(FText::Format(LOCTEXT("CompactProgress", "Combining stacks: {0} of {1}"),
			Compaction.CompletedOperations, Compaction.PlannedOperations), EAcUiTone::Muted);
		break;
	case EAcInventoryCompactionState::Cancelling:
		SetFooter(LOCTEXT("CompactStopping", "Stopping after this stack..."), EAcUiTone::Muted);
		break;
	case EAcInventoryCompactionState::Completed:
	case EAcInventoryCompactionState::Cancelled:
	case EAcInventoryCompactionState::Failed:
		if (static_cast<uint8>(Compaction.State) != LastCompactionState)
		{
			SetFooter(Compaction.State == EAcInventoryCompactionState::Completed
				? FText::Format(LOCTEXT("CompactDone", "Stacks combined: {0}|plural(one=a slot,other={0} slots) freed."),
					Compaction.ExpectedFreedSlots)
				: Compaction.State == EAcInventoryCompactionState::Cancelled
					? LOCTEXT("CompactCancelled", "Stopped combining stacks.")
					: LOCTEXT("CompactFailed", "Combining stacks stopped: the game didn't confirm a merge."),
				Compaction.State == EAcInventoryCompactionState::Failed ? EAcUiTone::Warning : EAcUiTone::Muted);
			bBatchFailureShown = Compaction.State == EAcInventoryCompactionState::Failed;
		}
		break;
	default:
		break;
	}
	LastCompactionState = static_cast<uint8>(Compaction.State);
	switch (Bulk.State)
	{
	case EAcInventoryBulkMoveState::Running:
		SetFooter(FText::Format(Bulk.bStore ? LOCTEXT("StoreProgress", "Storing items: {0} of {1}")
			: LOCTEXT("MoveProgress", "Moving items: {0} of {1}"), Bulk.CompletedOperations, Bulk.PlannedOperations), EAcUiTone::Muted);
		break;
	case EAcInventoryBulkMoveState::Cancelling:
		SetFooter(LOCTEXT("MoveStopping", "Stopping after this item..."), EAcUiTone::Muted);
		break;
	case EAcInventoryBulkMoveState::Completed:
	case EAcInventoryBulkMoveState::Cancelled:
	case EAcInventoryBulkMoveState::Failed:
		if (static_cast<uint8>(Bulk.State) != LastBulkMoveState)
		{
			SetFooter(Bulk.State == EAcInventoryBulkMoveState::Completed
				? (Bulk.bStore ? FText::Format(LOCTEXT("StoreDone", "Stored {0}|plural(one=the item,other={0} items)."), Bulk.CompletedOperations)
					: FText::Format(LOCTEXT("MoveDone", "Moved {0}|plural(one=the item,other={0} items)."), Bulk.CompletedOperations))
				: Bulk.State == EAcInventoryBulkMoveState::Cancelled
					? (Bulk.bStore ? LOCTEXT("StoreCancelled", "Stopped storing items.") : LOCTEXT("MoveCancelled", "Stopped moving items."))
					: (Bulk.bStore ? LOCTEXT("StoreFailed", "Storing items stopped: the game didn't confirm a store.")
						: LOCTEXT("MoveFailed", "Moving items stopped: the game didn't confirm a move.")),
				Bulk.State == EAcInventoryBulkMoveState::Failed ? EAcUiTone::Warning : EAcUiTone::Muted);
			bBatchFailureShown = Bulk.State == EAcInventoryBulkMoveState::Failed;
		}
		break;
	default:
		break;
	}
	LastBulkMoveState = static_cast<uint8>(Bulk.State);
	ApplyMenuState();
	RefreshSelectionPresentation();
}

void UAcInventoryWidget::HandleOperationResult(const FAcUiInventoryOperationResult& Result)
{
	// Only the window's own requests reach its footer. The bridge also reports the game's own
	// notices (no request, flagged foreign: a refusal of something no Mattekar request asked for,
	// the native path readying), which never complete or fail a request (ADR 0017), and the loot
	// window, the vendor and crafting report their own actions.
	const bool bOwnRequest = Result.RequestId != 0 && (Result.Flags & AC_INVENTORY_RESULT_FOREIGN_NATIVE) == 0 &&
		AcInventoryHelpers::IsInventoryWindowAction(Result.Action);
	const bool bBatchRunning = Domain != nullptr &&
		(Domain->GetCompactionStatus().State == EAcInventoryCompactionState::Running ||
		 Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Running);
	const bool bFailed = Result.State == AC_INVENTORY_OPERATION_FAILED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		Result.State == AC_INVENTORY_OPERATION_INDETERMINATE;
	// A running combine or move reports its own outcome; a player's single action says only
	// when it failed (the game says nothing of its own for that), and clears an old refusal once
	// the next one goes through.
	// Using an item says its result centre-screen, never in the footer (F6b; a use on something is target
	// mode's to say), and only when the game showed no line of its own for it.
	const bool bMine = Result.RequestId != 0 && (Result.Flags & AC_INVENTORY_RESULT_FOREIGN_NATIVE) == 0;
	const bool bUse = Result.Action == AC_INVENTORY_ACTION_USE || Result.Action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET;
	const bool bExamined = AcInventoryHelpers::IsGiftExamined(Result);
	if (bOwnRequest && !bBatchRunning && bFailed && !bExamined)
	{
		SetFooter(RefusalText(Result), EAcUiTone::Warning);
	}
	else if (bMine && Result.Action == AC_INVENTORY_ACTION_USE && bFailed &&
		(Result.Flags & AC_INVENTORY_RESULT_GAME_SCREEN_TEXT) == 0 && Domain != nullptr)
	{
		Domain->Notify(AcInventoryHelpers::InventoryRefusalText(Result.Action, Result.Error));
	}
	else if ((bOwnRequest || (bMine && bUse)) && !bBatchRunning &&
		(Result.State == AC_INVENTORY_OPERATION_SUCCEEDED || bExamined))
	{
		// Any of the player's own actions going through, a use included, clears an old refusal; only a success
		// clears how a combine or a move ended too.
		bBatchFailureShown &= bExamined;
		ClearRefusal();
	}
	PlayOperationCue(Result);
	RefreshSelectionPresentation();
}

FText UAcInventoryWidget::RefusalText(const FAcUiInventoryOperationResult& Result) const
{
	const UAcUiModel* UiModel = GetUiModel();
	const bool bTargetIsPlayer = UiModel && UiModel->IsOtherPlayer(static_cast<uint32>(Result.TargetIid));
	return BoundModel != nullptr ? AcInventoryHelpers::InventoryResultRefusalText(*BoundModel, Result, bTargetIsPlayer)
		: AcInventoryHelpers::InventoryRefusalText(Result.Action, Result.Error);
}

bool UAcInventoryWidget::DismissForEscape()
{
	if (!bInventoryOpen)
	{
		return false;
	}
	// The window's own things first, innermost out; with none left the window closes (its Close hook). Its
	// menus closed before this (Escape's DismissMenus step comes before every window).
	if (Prompt != nullptr && Prompt->IsPending())
	{
		Prompt->Dismiss();
		return true;
	}
	if (bSelectionMode)
	{
		SetSelectionMode(false);
		return true;
	}
	if (Domain != nullptr && Domain->GetCompactionStatus().State == EAcInventoryCompactionState::Running)
	{
		Domain->CancelCompaction();
		return true;
	}
	if (Domain != nullptr && Domain->GetBulkMoveStatus().State == EAcInventoryBulkMoveState::Running)
	{
		Domain->CancelBulkMove();
		return true;
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
