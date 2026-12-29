#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcCraftingModel.h"
#include "AcCraftingReconciliation.h"
#include "AcUiInventoryModel.h"
#include "Kit/AcUiKitTypes.h"
#include "AcCraftingDomain.generated.h"

class UAcBridgeSubsystem;
class UAcCraftingWidget;
class UAcInventoryDomain;
class UAcLobbyDomain;
class UAcUiWindowManager;

/** What a staging left out, counted (a pack's contents; one item that can't go counts once too). */
struct FAcCraftingStageSkips
{
	/** Items that can't be salvaged: no material, a full bag, marked, the Ust in use. */
	int32 Unsalvageable = 0;
	/** Items of another material while Salvage Multiple is off. */
	int32 OtherMaterial = 0;
	/** Items past the most a salvage holds. */
	int32 NoRoom = 0;

	bool IsEmpty() const { return Unsalvageable == 0 && OtherMaterial == 0 && NoRoom == 0; }
	FAcCraftingStageSkips& operator+=(const FAcCraftingStageSkips& Other)
	{
		Unsalvageable += Other.Unsalvageable;
		OtherMaterial += Other.OtherMaterial;
		NoRoom += Other.NoRoom;
		return *this;
	}
};

/** What the player's close of the salvage window did (UAcCraftingDomain::CloseForPlayer). */
enum class EAcCraftingClose : uint8
{
	/** No salvage session was open: nothing to close. */
	NothingOpen,
	/** The session's window closed and its staged items were let go. */
	Closed,
};

/** What a press of Salvage did (UAcCraftingDomain::SubmitSalvage). */
enum class EAcCraftingSubmit : uint8
{
	/** Nothing was sent; OutText says why. */
	Refused,
	/** Nothing was sent: the salvage destroys items, so it asks first; OutText is the question. */
	NeedsConfirmation,
	/** The salvage went to the game. */
	Submitted,
};

/** ADR 0040 owner for the client-authored UST session and ordered local staging. */
UCLASS()
class ACBRIDGE_API UAcCraftingDomain : public UAcDomain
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
	UAcCraftingModel* GetModel() const { return Model; }
	/** The salvage window, once made (tooling reaches its slots through it). */
	UAcCraftingWidget* GetWidget() const { return Widget; }
	/** The inventory the session stages from (the bridge's, or a test's). */
	UAcUiInventoryModel* GetInventoryModel() const;
	/** The Inventory's domain (item art, drag verdict art); null without one. */
	UAcInventoryDomain* GetInventoryDomain() const;
	/**
	 * Whether staging Iid now would add anything, by retail's rule (gmSalvageUI::DragItemAcceptable):
	 * an item of a known material that is not a full bag, not worn, marked or already staged, and (with
	 * Salvage Multiple off) of the staged material; a container whose contents would add at least one
	 * such item. OutReason says why not, for the player.
	 */
	bool CanStage(int64 Iid, FString* OutReason = nullptr) const;
	/** Any of Iids would stage (a drag's verdict: the drop stages what it can). */
	bool CanStageAny(TConstArrayView<int64> Iids) const;
	/**
	 * Stage or unstage Iid. A pack (the main pack too: the player's iid) stages its salvageable contents
	 * in pack order, as retail's gmSalvageUI::AddContainedItems does, up to the room a salvage has left.
	 * False when nothing changed, with OutReason why; OutSkips counts what a pack left out.
	 */
	bool SetItemStaged(int64 Iid, bool bStaged, FString& OutReason, FAcCraftingStageSkips* OutSkips = nullptr);
	/** "Nothing is left out" is empty; otherwise the sentences that say what was, for the footer. */
	static FText DescribeSkips(const FAcCraftingStageSkips& Skips);
	/**
	 * The rule that dims the Inventory's items while this window is open (the Inventory's options say which
	 * parts apply): another material than the staged one while Salvage Multiple is off, and items that
	 * can't be salvaged by the drop's own predicate. Unbound while the window is closed.
	 */
	TFunction<bool(const FAcUiInventoryItem&)> MakeInventoryDimRule() const;
	void ClearStaging();
	/**
	 * The player's close (the window's close control, Escape, ac_ui): the session's window closes and
	 * lets its staged items go. A salvage still in flight never holds the close; its result lands in
	 * the history.
	 */
	EAcCraftingClose CloseForPlayer();
	/**
	 * Salvage the staged items. bConfirmed false asks first (NeedsConfirmation, OutText the question);
	 * true sends it. Refused says why in OutText.
	 */
	EAcCraftingSubmit SubmitSalvage(bool bConfirmed, FText& OutText);
	/**
	 * UI gallery fixtures (#2010), refused unless AC_BRIDGE_TEST_SECTION names a Harness section (whose
	 * input writer sends nothing): BeginFixtureSalvage puts the staged salvage in flight as a confirmed
	 * SubmitSalvage would, without sending it; SettleFixtureSalvage answers it with a success of Units in
	 * the first staged item's material, delivered. False with OutText why.
	 */
	bool BeginFixtureSalvage(FText& OutText);
	bool SettleFixtureSalvage(int32 Units, FText& OutText);
	bool IsOperationPending() const
	{
		return PendingRequestId != 0u || LastTimedOutRequestId != 0u ||
			bReconciliationPending;
	}
	/**
	 * Whether a salvage in flight keeps other items from being used on a target. One the server has left unanswered
	 * past its timeout does not: its answer may never come (#10227), and a late one changes only the window.
	 */
	bool HoldsTargetedUse() const { return PendingRequestId != 0u || bReconciliationPending; }
	/** The most items one salvage takes: the bridge's request is a fixed array, a native session's has no limit. */
	int32 GetMaxStagedItems() const;
	/** The tone of the model's status line: a result that could not be confirmed is a warning. */
	EAcUiTone GetStatusTone() const { return StatusTone; }

private:
	/** Automation tests give the domain a model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	/**
	 * The staging that staging Iid would give (a container expands to its salvageable contents), or
	 * false with OutReason; OutNote says what an expansion skipped.
	 */
	bool PlanStaging(int64 Iid, TArray<int64>& OutStaging, FString& OutReason, FAcCraftingStageSkips* OutSkips) const;
	/** Salvage Multiple as committed (false while unknown: one material, conservatively). */
	bool ReadSalvageMultiple(bool& bOutSnapshotAvailable) const;
	UAcLobbyDomain* GetNativeLobby() const;
	void TickNative(UAcLobbyDomain& Lobby, const FAcFrameContextV2& Context);
	void SyncNativeStaging(const struct FAcNativeSalvagePanel& Panel);
	void DismissSession();
	void ApplySession(const struct FAcCraftingSessionState& Session);
	void ApplyOperationResult(const struct FAcCraftingOperationResultState& Result);
	/** SubmitSalvage's checks, sending nothing: Submitted means the staged items may go now. */
	EAcCraftingSubmit ValidateSalvage(bool bConfirmed, FText& OutText) const;
	/** The request a salvage of the staged items sends over Inventory's pack (it takes the next request id). */
	struct FAcCraftingOperationRequest MakeOperationRequest(const UAcUiInventoryModel& Inventory);
	/** A salvage went (SubmitSalvage, or a fixture): it is in flight over Inventory's pack as it is now. */
	void BeginOperation(const struct FAcCraftingOperationRequest& Request, const UAcUiInventoryModel& Inventory);
	/** The salvage is over: Summary is its result, in the footer (in Tone) and the history. */
	void SettleSalvage(FString Summary, EAcUiTone Tone);
	/** "Salvaged 3 items: 12 Steel.", and how many couldn't be salvaged. */
	static FText FormatSalvageSummary(int32 Salvaged, int32 Unsuitable, const TArray<AcCraftingResultRow>& Materials);
	void BeginReconciliation(const struct FAcCraftingOperationResultState& Result,
		const FString& ResultSummary);
	void TryFinishReconciliation();
	void ClearOperationTracking();
	void ClearReconciliation();
	void ReconcileStaging();
	void RecordSalvageResult(const FString& Status);
	void PublishStaging(const FString& Status = FString(), EAcUiTone Tone = EAcUiTone::Normal);
	void EnsureWidget();
	void TeardownWidget();
	bool IsEligible(const FAcUiInventoryItem& Item, FString* OutReason = nullptr) const;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCraftingModel> Model = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCraftingWidget> Widget = nullptr;
	/** A test's inventory, in place of the bridge's (FAcUiModelTestAccess::SetCraftingInventory). */
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> TestInventoryDomain = nullptr;
	TArray<int64> StagedIids;
	EAcUiTone StatusTone = EAcUiTone::Normal;
	uint32 LastSessionSeq = 0;
	uint32 PresentedSessionGeneration = 0;
	uint32 DismissedSessionGeneration = 0;
	int64 LastInventoryGeneration = 0;
	uint64 LastInventoryLocalRevision = 0;
	uint32 LastResultSeq = 0;
	uint32 NextRequestCounter = 1;
	uint64 PendingRequestId = 0;
	uint64 LastTimedOutRequestId = 0;
	uint32 OperationBridgeEpoch = 0;
	uint32 OperationPlayerEpoch = 0;
	int64 OperationInventoryGeneration = 0;
	/** How many items the salvage in flight sent (its result names how many were salvaged). */
	int32 OperationItemCount = 0;
	bool bOperationBaselineComplete = false;
	TArray<AcCraftingReconciliation::FBagObservation> OperationBagBaseline;
	bool bReconciliationPending = false;
	double ReconciliationDeadlineSeconds = 0.0;
	int64 ReconciliationObservedInventoryGeneration = 0;
	int64 LastReconciledInventoryGeneration = 0;
	bool bReconciliationSnapshotObserved = false;
	FString ReconciliationStatus;
	FString ReconciliationResultSummary;
	TArray<AcCraftingResultRow> ReconciliationExpected;
	AcCraftingReconciliation::FResult ReconciliationBest;
};
