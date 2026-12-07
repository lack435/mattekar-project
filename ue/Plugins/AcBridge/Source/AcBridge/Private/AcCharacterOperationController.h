#pragma once

#include "UObject/Object.h"
#include "AcCharacterDomain.h" // UAcCharacterDomain + FAcCharacterPendingOperation/FAcCharacterTrainProposal + EAcCharacterAdvancementTarget
#include "AcCharacterOperationController.generated.h"

class UAcCharacterDomain;
struct FAcCharacterSnapshotState;
struct FAcCharacterOperationResultState;
struct FAcCharacterOperationRequest;

// Character advancement operation controller (extracted from the UAcCharacterDomain god-class). Owns
// the optimistic-local-op + server-reconcile state machine for raise/train: the pending + quarantined
// operations, the open train-confirmation proposal, the operation-result read cursor/ack bookkeeping,
// and the MCP diagnostic mirror of the last result. It reads and mutates the domain's owned character
// Model, the bridge input/reader, and the character-sheet widget live through the friend Owner
// back-pointer (identity/generation/epoch reconcile is inherently woven into the domain's snapshot and
// bridge lifecycle). The domain owns one instance; its public CanRequest*/Request*/Confirm/Cancel/
// Activate*/Is*/GetDiagnostic* methods are thin delegators, so every external caller (the character
// Model, the sheet widget, the MCP tool, the editor toolset, the legacy-view HUD) is untouched.
UCLASS()
class UAcCharacterOperationController : public UObject
{
	GENERATED_BODY()

public:
	// Bind the owning domain; called from UAcCharacterDomain::Initialize (after the Model exists). The
	// Model, Subsystem, and character-sheet widget stay owned by the domain and are read live via Owner.
	void Initialize(UAcCharacterDomain& InOwner);

	// Drop all advancement state (called from Deinitialize; reproduces the pre-extraction reset block).
	void Reset();

	// --- Advancement request surface (the domain's same-named methods delegate here) ---
	bool CanRequestRaise(
		EAcCharacterAdvancementTarget Target, int32 TargetId, bool bRaise10,
		FString& OutReason) const;
	bool RequestRaise(
		EAcCharacterAdvancementTarget Target, int32 TargetId, bool bRaise10);
	bool CanRequestTrain(int32 SkillId, FString& OutReason) const;
	bool RequestTrain(int32 SkillId);
	bool ConfirmTrainProposal();
	void CancelTrainProposal(const FString& Message, bool bSetOperationState = true);
	bool ActivateTrainConfirmationForDiagnostic(bool bConfirm);

	bool IsTrainConfirmationPending() const { return TrainProposal.bActive; }
	uint32 GetTrainProposalSkillId() const { return TrainProposal.SkillId; }
	bool HasDiagnosticOperationResult() const { return bHasDiagnosticOperationResult; }
	uint32 GetDiagnosticOperation() const { return DiagnosticOperation; }
	uint32 GetDiagnosticTerminalState() const { return DiagnosticTerminalState; }
	uint32 GetDiagnosticAfterValue() const { return DiagnosticAfterValue; }

	// --- Domain-lifecycle hooks (called from UAcCharacterDomain::TickDomain / ApplySnapshot /
	// OnBridgeLost). They reproduce, in order, the operation portions of those methods. ---
	// Expire an open train confirmation once its deadline passes (runs every tick, before the bridge
	// null-guard, exactly as the pre-extraction TickDomain did).
	void TickExpireProposal();
	// Consume the next authoritative operation-result record and acknowledge it (runs after the bridge
	// null-guard). Reads the reader/writer through Owner.
	void ProcessPendingResults();
	// Fold a pending/quarantined optimistic op into the freshly applied authoritative Model state.
	void ReconcileLocalOperation();
	// After replacing the model, clear local state on identity change; otherwise retain only an
	// unchanged training quote, bound to the replacement generation with its original deadline.
	void OnSnapshotApplied(bool bDifferentIdentity);
	// Quarantine a dispatched op and clear the result/proposal bookkeeping on bridge loss.
	void OnBridgeLost();
	// Each tick, last (after its results, snapshot and reconcile), with that tick's world state: when the world is
	// shown, the newest centre-screen line not yet said, and not replaced since, is posted now (#2559).
	void TickNotices(bool bInWorldNow);

private:
	/** Automation tests plant a training proposal without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	// The owning domain, read live for the Model, Subsystem, and character-sheet widget. A raw
	// back-pointer is safe: the domain owns this controller by UPROPERTY, so they are collected
	// together and the domain always outlives the controller.
	UAcCharacterDomain* Owner = nullptr;

	bool IsTrainProposalCurrent(FString& OutReason) const;
	bool HasOperationConnection() const;
	bool SubmitOperation(const FAcCharacterOperationRequest& Request, uint64 Cost, uint32& OutSequence);
	// Make Operation the one in flight; a request in flight says nothing (#2533).
	void BeginPendingOperation(const FAcCharacterPendingOperation& Operation);
	// Set the model's operation state; a message other than a pending one is also posted centre-screen.
	void SetOperationState(EAcCharacterOperationStatus Status, const FString& Message, bool bQuarantined);
	void ProcessOperationResult(const FAcCharacterOperationResultState& Result);
	void ClearLocalOperationForPlayerChange();

	uint32 LastCharacterResultSeq = 0;
	uint32 PendingResultAckSeq = 0;
	uint32 PendingResultRequestSeq = 0;
	uint64 PendingResultRequestId = 0;
	uint32 PendingResultTerminalState = 0;
	bool bHasDiagnosticOperationResult = false;
	uint32 DiagnosticOperation = 0;
	uint32 DiagnosticTerminalState = 0;
	uint32 DiagnosticAfterValue = 0;
	FAcCharacterPendingOperation PendingOperation;
	FAcCharacterPendingOperation QuarantinedOperation;
	FAcCharacterTrainProposal TrainProposal;
	// The newest centre-screen line not yet said, posted by TickNotices at the end of a tick that shows the world.
	FString DeferredNotice;
};
