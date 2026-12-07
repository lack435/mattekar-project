#pragma once

#include "AcDomain.h"
#include "AcHousingModel.h"
#include "AcUiInventoryModel.h"
#include "Containers/ArrayView.h"
#include "Kit/AcUiKitTypes.h"
#include "AcHousingDomain.generated.h"

class UAcBridgeSubsystem;
class UAcHousingContextWidget;
class UAcInventoryDomain;
class UAcLobbyDomain;
class UAcSocialModel;
class UAcUiInventoryModel;
class UAcUiWindowManager;

/** What a pack's staging left out, counted (items that could pay but were not taken). */
struct FAcHousingStageSkips
{
	/** Payment items the house no longer needs (their row is covered, or a Trade Note worth more than is owed). */
	int32 NotNeeded = 0;
	/** Payment items past the most a payment holds. */
	int32 NoRoom = 0;

	bool IsEmpty() const { return NotNeeded == 0 && NoRoom == 0; }
};

/** What the player's close of the Housing window did (UAcHousingDomain::CloseForPlayer). */
enum class EAcHousingClose : uint8
{
	/** No marker's window was shown: nothing to close. */
	NothingOpen,
	/** The window closed until the marker's next profile, and its staged payment was let go. */
	Closed,
};

/**
 * ADR 0038 owner for authoritative property state, and (ADR 0046 P3-24) the Housing window's
 * payment staging by retail's accept rule (gmSlumlordUI::DragItemAcceptable) and its one close.
 */
UCLASS()
class ACBRIDGE_API UAcHousingDomain : public UAcDomain
{
	GENERATED_BODY()
public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	/** ADR 0046 P2: register the Housing window's close hook (Initialize calls it; public for tests). */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	UAcHousingModel* GetModel() const { return Model; }
	/** The Housing window, once made (tooling reaches it through here). */
	UAcHousingContextWidget* GetContextWidget() const { return ContextWidget; }
	/** The inventory the payment stages from (the bridge's, or a test's). */
	UAcUiInventoryModel* GetInventoryModel() const;
	/** The Inventory's domain (item art, drag verdict art); null without one. */
	UAcInventoryDomain* GetInventoryDomain() const;

	/** A marker's profile is active and the player has not closed its window since it arrived. */
	bool IsContextPresented() const;
	/** The marker's house has no owner: the window buys it (else it pays maintenance). */
	bool IsBuying() const;
	/** The window pays maintenance on a house another player owns (retail's proxy payment, asked first). */
	bool IsPayingForAnother() const;
	/** The existing confirmation for a landscape purchase or maintenance paid for another owner. */
	FText GetPaymentConfirmation() const;
	/** The AC_HOUSING_ACTION_* the window's commit sends (Buy or maintenance). */
	uint32 GetContextAction() const;
	/** A Buy or maintenance payment is in flight. */
	bool IsActionPending() const { return PendingRequestId != 0u; }
	/** The items the payment in flight sent, as they were when it went (empty with none in flight). */
	const TArray<FAcUiInventoryItem>& GetSubmittedItems() const { return SubmittedItems; }
	/**
	 * The player's close (the frame's close control, Escape, ac_ui): the window closes until the
	 * marker's next profile generation (keyed on the bridge epoch and the generation), and its staged
	 * payment is let go. A payment in flight never holds the close.
	 */
	EAcHousingClose CloseForPlayer();

	/** The staged payment, in staging order. */
	const TArray<int64>& GetStagedIids() const { return StagedIids; }
	/**
	 * Whether staging Iid now would add anything, by retail's rule: an item in the player's pack, not
	 * worn or already staged, that a requirement still needs (retail's HousePaymentList_NeedsMore: its
	 * row is not yet covered; on the pyreal row a Trade Note only when it is worth no more than is still
	 * owed); a pack (the main pack too) whose contents would add at least one. OutReason says why not.
	 */
	bool CanStage(int64 Iid, FString* OutReason = nullptr) const;
	/** Any of Iids would stage (a drag's verdict: the drop stages what it can). */
	bool CanStageAny(TConstArrayView<int64> Iids) const;
	/**
	 * Stage or unstage Iid. A pack stages its contents in pack order, each judged as a drop of it would
	 * be, until everything owed is covered or the payment is full (retail's AddContainer). False when
	 * nothing changed, with OutReason why; OutSkips counts what a pack left out.
	 */
	bool SetItemStaged(int64 Iid, bool bStaged, FString& OutReason, FAcHousingStageSkips* OutSkips = nullptr);
	/** "Nothing is left out" is empty; otherwise the sentences that say what was, for the footer. */
	static FText DescribeSkips(const FAcHousingStageSkips& Skips);
	void ClearStaging();
	/** Staged items gone from the pack (or now worn) leave the staging. */
	void PruneStaging();
	/** The staged payment could be sent now (bConfirmed: the landscape question was answered yes). */
	bool CanSubmitStaged(bool bConfirmed, FString& OutReason) const;
	/** Send the staged payment. False says why in OutReason (nothing was sent). */
	bool SubmitStaged(bool bConfirmed, FString& OutReason);
	/** The window's own line for its footer: a payment's progress or failure; empty says nothing. */
	const FText& GetContextStatus() const { return ContextStatus; }
	EAcUiTone GetContextStatusTone() const { return ContextStatusTone; }
	/** The window's context changed: the profile, the staging, the close or the status. */
	FSimpleMulticastDelegate& OnContextChanged() { return ContextChanged; }

	bool CanSubmitAction(uint32 Action, const TArray<int64>& ItemIids,
		bool bConfirmed, FString& OutReason) const;
	bool SubmitAction(uint32 Action, const TArray<int64>& ItemIids,
		bool bConfirmed, FString& OutReason);
	/**
	 * UI gallery fixtures (#2085), refused unless AC_BRIDGE_TEST_SECTION names a Harness section (whose
	 * input writer sends nothing): BeginFixtureAction puts the staged payment in flight as a confirmed
	 * SubmitStaged would, without sending it; SettleFixtureAction answers the payment in flight with an
	 * AC_HOUSING_ACTION_STATE_* as the game's result would. False with OutReason why.
	 */
	bool BeginFixtureAction(FString& OutReason);
	bool SettleFixtureAction(uint32 State, FString& OutReason);
	bool CanSubmitManagement(uint32 Action, bool bValue,
		const FString& Name, FString& OutReason) const;
	bool UsesNativeManagement() const;
	bool SubmitManagement(uint32 Action, bool bValue,
		const FString& Name, FString& OutReason);
	/**
	 * The Social model knows the player is in no allegiance: the game refuses allegiance access
	 * changes, grant or revoke. False while the allegiance is not known.
	 */
	bool IsKnownOutsideAllegiance() const;
	/** The Property tab's line for a management action that failed (the game refused it). */
	static FString ManagementFailureMessage(uint32 Action, uint32 ErrorCode, const FString& Name);
	/** True for retail's /house boot actions (one player by name, or everyone; v113). */
	static bool IsBootAction(uint32 Action);
	/** The Property tab's line once the game took a boot: the chat line carries the outcome. */
	static FString BootRequestedMessage(uint32 Action, const FString& Name);

private:
	/** Automation tests give the domain a model and an inventory without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	UFUNCTION() void HandleModelChanged();
	/** A new profile generation (or none) starts the staging over; the window hears of every change. */
	void ReconcileContext();
	void SetContextStatus(const FText& Text, EAcUiTone Tone);
	/** The staging that staging Iid would give, or false with OutReason; OutSkips counts what a pack left out. */
	bool PlanStaging(int64 Iid, TArray<int64>& OutStaging, FString& OutReason, FAcHousingStageSkips* OutSkips) const;
	/** Why the window can take no payment now (a payment pending), or empty. */
	FString StagingRefusal() const;
	const TArray<FAcHousingPaymentValue>& ContextRequirements() const;
	void ApplySnapshot(const struct FAcHousingSnapshotState& Snapshot);
	void ApplyProfile(const struct FAcHousingProfileState& Profile);
	void ApplyAccess(const struct FAcHousingAccessState& Access);
	bool ValidateAction(uint32 Action, const TArray<int64>& ItemIids,
		bool bConfirmed, FString& OutReason,
		TArray<int64>* OutNormalizedItemIids = nullptr) const;
	void PollActionResult();
	UAcLobbyDomain* GetNativeLobby() const;
	/** The next payment's request id (the player epoch over a counter; never zero). */
	uint64 MakeActionRequestId();
	/** A payment went (SubmitAction, or a fixture): it is in flight, and the window shows what it sent. */
	void BeginAction(uint32 Action, uint32 RequestSeq, uint64 RequestId, const TArray<int64>& ItemIids);
	/** The payment in flight ended in State (AC_HOUSING_ACTION_STATE_*): it is over, and the window and the Property tab say how. */
	void SettleActionResult(uint32 State, uint32 ErrorCode);
	void PollManagementResult();
	/** The game answered the pending management action: it is over, and the Property tab says how. */
	void CompleteManagement(uint32 State, uint32 ErrorCode);
	/** The bridge's Social model, or a test's. */
	UAcSocialModel* GetSocialModel() const;
	void EnsureContextWidget();
	void TeardownContextWidget();
	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcHousingModel> Model = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcHousingContextWidget> ContextWidget = nullptr;
	/** A test's inventory, in place of the bridge's (FAcUiModelTestAccess::SetHousingInventory). */
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> TestInventoryDomain = nullptr;
	/** A test's Social model, in place of the bridge's (FAcUiModelTestAccess::SetHousingSocial). */
	UPROPERTY(Transient) TObjectPtr<UAcSocialModel> TestSocialModel = nullptr;
	FSimpleMulticastDelegate ContextChanged;
	TArray<int64> StagedIids;
	TArray<FAcUiInventoryItem> SubmittedItems;
	/** The profile the staging belongs to (bridge epoch, generation). */
	uint32 StagedBridgeEpoch = 0;
	int64 StagedProfileGeneration = 0;
	/** The profile the player closed the window on: it stays closed until another arrives. */
	uint32 DismissedBridgeEpoch = 0;
	int64 DismissedProfileGeneration = 0;
	FText ContextStatus;
	EAcUiTone ContextStatusTone = EAcUiTone::Normal;
	uint32 LastHousingSeq = 0;
	uint32 LastProfileSeq = 0;
	uint32 LastAccessSeq = 0;
	uint32 NextRequestCounter = 1;
	uint32 PendingRequestSeq = 0;
	uint64 PendingRequestId = 0;
	uint32 PendingAction = 0;
	uint64 RetryBlockedProfileGeneration = 0;
	uint32 PendingManagementRequestSeq = 0;
	uint64 PendingManagementRequestId = 0;
	uint32 PendingManagementAction = 0;
	/** The player a pending guest action names, for its failure line. */
	FString PendingManagementName;
};
