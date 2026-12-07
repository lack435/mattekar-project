#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcJournalPageStore.h"
#include "AcJournalModel.h"
#include "AcJournalDomain.generated.h"

struct FAcJournalSnapshotState;

/** ADR 0037 authoritative Contracts state and Journal-window owner. */
class UAcUiWindowManager;

UCLASS()
class ACBRIDGE_API UAcJournalDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	/**
	 * ADR 0046 P2: register this domain's window hooks with the window manager (Initialize
	 * calls it; public so a test can register them without a bridge).
	 */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	UAcJournalModel* GetModel() const { return Model; }
	void ToggleJournalWindow();
	void ShowJournalTab(int32 Index);
	void SelectFirstContractForVerification();
#if WITH_EDITOR
	bool TriggerFirstContractAbandonForVerification();
#endif
	bool CanAbandonContract(int64 ContractId, FString& OutReason) const;
	bool AbandonContract(int64 ContractId);
	bool UpdateCurrentPage(const FString& Label, const FString& Title,
		const FString& Notes, int32 Days, int32 Hours, int32 Minutes);
	bool NewPage();
	bool GoToPage(int32 PageNumber);
	bool DeletePage(int32 PageNumber);
	bool TogglePageTimer();
	bool RecordPageLocation();
	bool ConfigurePageForVerification();

private:
	/** Automation tests give the domain a model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	/** Accept known rows only for the current in-world character, including an incremental-only table. */
	void ReceiveSnapshot(const FAcJournalSnapshotState& Snapshot, uint32 PlayerIid,
		TOptional<double> ClientNowSeconds);
	/**
	 * ClientNowSeconds: the client clock now (this frame's AcLighting.game_time), unset when unknown; with
	 * the snapshot's ClientTime (the same clock) it ages the contracts' timers (#2384). Unknown, they count
	 * from now.
	 */
	void ApplySnapshot(const FAcJournalSnapshotState& Snapshot, TOptional<double> ClientNowSeconds);
	/** A snapshot applied with no clock is aged once, by the first frame that brings one (#2384). */
	void AgeUnagedContracts(double ClientNowSeconds);
	void EnsureJournalWidget();
	void TeardownJournalWidget();
	void HandleToggleKey();
	void LoadPages(uint32 PlayerIid);
	void ClearPages();
	void PublishPages();
	bool SavePages();
	FAcJournalPageValue* CurrentPage();
	/**
	 * #5403: Abandon on the native session: Send (the contract id and the session epoch) once, then hold every other
	 * Abandon until the row leaves a snapshot of that epoch, the epoch or login ends, or NativeAbandonSeconds pass.
	 */
	bool SubmitNativeAbandon(int64 ContractId, TFunctionRef<bool(uint32, uint32)> Send, double NowSeconds);
	/** A snapshot settles the native Abandon: the row gone (done) or another epoch (unknown). */
	void ReconcileNativeAbandon(const FAcJournalSnapshotState& Snapshot);
	/** No row removal by NowSeconds: the native Abandon's outcome is unknown, and Abandon is free again. */
	void ExpireNativeAbandon(double NowSeconds);
	void ClearNativeAbandon(EAcContractOperationStatus Status, const FString& Message);
	void FinishAbandon(EAcContractOperationStatus Status,
		const FString& Message, uint32 TerminalState);
	void OrphanPendingAbandon(const FString& Message);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcJournalModel> Model;
	UPROPERTY(Transient) TObjectPtr<class UAcJournalWidget> JournalWidget;
	FAcJournalPageStore PageStore;
	TArray<FAcJournalPageValue> Pages;
	FString PageStatus;
	int32 CurrentPageNumber = 1;
	bool bCurrentLocationValid = false;
	double CurrentEastWest = 0.0;
	double CurrentNorthSouth = 0.0;
	uint32 LastSnapshotSeq = 0u;
	/** The ClientTime of a snapshot applied with no client clock, still to be aged; 0 when none. */
	double UnagedClientTime = 0.0;
	uint64 UnagedGeneration = 0u;
	uint32 LastPlayerIid = 0u;
	uint64 NextAbandonRequestId = 0u;
	uint64 PendingAbandonRequestId = 0u;
	uint32 PendingAbandonRequestSeq = 0u;
	int64 PendingAbandonContractId = 0;
	bool bAbandonPending = false;
	/** The native session's Abandon awaiting the server's row removal: its contract (0: none), epoch and deadline. */
	int64 NativeAbandonContractId = 0;
	uint32 NativeAbandonEpoch = 0u;
	double NativeAbandonDeadline = 0.0;
	bool bAbandonOrphanCleanupPending = true;
};
