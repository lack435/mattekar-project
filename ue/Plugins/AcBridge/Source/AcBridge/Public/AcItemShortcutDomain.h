#pragma once

#include "CoreMinimal.h"
#include "AcBridgeReaderTypes.h"
#include "AcDomain.h"
#include "AcItemShortcutPolicy.h"
#include "AcUiInventoryModel.h"
#include "AcItemShortcutDomain.generated.h"

class FAcBridgeInputWriter;
class UAcBridgeSubsystem;
class UAcInventoryDomain;
class UAcNotificationsDomain;
class UAcItemShortcutWidget;
class UTexture2D;
struct FAcItemShortcutResultState;

enum class EAcItemShortcutMoveStage : uint8
{
	None,
	AwaitTargetResult,
	AwaitTargetSnapshot,
	AwaitSourceResult,
	AwaitSourceSnapshot,
	AwaitRollbackReady,
	AwaitRollbackResult,
	AwaitRollbackSnapshot,
};

/** ADR 0017 P8 client-authored retail item shortcut orchestration. */
UCLASS()
class ACBRIDGE_API UAcItemShortcutDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	const FAcItemShortcutState& GetState() const { return State; }
	UAcInventoryDomain* GetInventoryDomain() const { return InventoryDomain; }
	bool FindItem(uint32 Iid, struct FAcUiInventoryItem& OutItem) const;
	bool AssignItem(int32 SlotIndex, uint32 Iid);
	bool MoveOrSwapSlot(int32 SourceSlotIndex, int32 TargetSlotIndex);
	bool RemoveSlot(int32 SlotIndex);
	bool UseSlot(int32 SlotIndex);
	/**
	 * A shortcut edit is under way: an assignment or removal in flight, settling (its snapshot not read yet) or
	 * held behind another, or a move or its rollback.
	 */
	/**
	 * An edit submitted now goes at once (nothing under way or held, and the bridge's mailbox clear), so one more can
	 * wait behind it: the two edits of a retail toolbar drop that displaces an item.
	 */
	bool IsReadyForEdit() const { return !IsEditPending() && IsMailboxIdle(); }
	bool IsEditPending() const
	{
		return MoveStage != EAcItemShortcutMoveStage::None || IsSingleEditBusy() || HeldEdit.Action != 0u;
	}
	/**
	 * An assignment or removal is taken now (#2230): sent when nothing is under way, held when one single edit is
	 * and nothing waits behind it. A move is taken only when nothing is under way (IsEditPending).
	 */
	bool AcceptsSingleEdit() const
	{
		return MoveStage == EAcItemShortcutMoveStage::None && HeldEdit.Action == 0u;
	}
	/** The edit under way is about slot SlotIndex: its request's slot, or either end of a move. */
	bool IsSlotEditPending(int32 SlotIndex) const;
	/** The bar, while it is built (tooling poses it: ac.ItemShortcuts.Preview). */
	UAcItemShortcutWidget* GetWidget() const { return Widget; }
	/**
	 * The last refusal or interruption said centre-screen (P4-4, #2217), empty once a new edit begins or
	 * when the last one said nothing (progress and success are not said).
	 */
	const FText& GetLastReport() const { return LastReport; }
	void SetNotificationsForTesting(UAcNotificationsDomain* InNotifications) { Notifications = InNotifications; }

private:
	friend class FAcItemShortcutDomainTestAccess;

	/** Say Text centre-screen as a Warning (empty says nothing) and keep it as the last report. */
	void Report(const FText& Text);
	/** Read items from InInventory (null: none) and repaint the bar whenever its item art may have changed. */
	void ConnectInventory(UAcInventoryDomain* InInventory);
	/** #2687: an inventory request started or ended, so a slot's item may have begun or stopped its pending fade. */
	UFUNCTION()
	void HandleInventoryOperationResult(const FAcUiInventoryOperationResult& Result);
	void EnsureWidget();
	void TeardownWidget();
	bool Submit(uint32 Action, int32 SlotIndex, uint32 Iid);
	/** A single edit is in flight or settling: a new assignment or removal waits behind it. */
	bool IsSingleEditBusy() const { return PendingRequestId != 0u || bAwaitingSnapshot; }
	/** The bridge's mailbox would take a request now (it clears an answered one on its next tick). */
	bool IsMailboxIdle() const;
	/** Hold an assignment or removal behind the single edit under way (one deep), or refuse it. */
	bool HoldEdit(uint32 Action, int32 SlotIndex, uint32 Iid);
	/** Send the held edit once nothing is under way, validated against the snapshot then. */
	void DispatchHeldEdit();
	/** Drop the settling wait and the held edit (a new epoch, a lost bridge). */
	void ResetSingleEditQueue();
	/** A newly read snapshot: it may end the settling wait, and then the held edit goes. */
	void HandleSnapshot(FAcItemShortcutState&& Next);
	void HandleResult(const FAcItemShortcutResultState& Result);
	void ContinueMoveWorkflow();
	void HandleContextEpoch(const FAcFrameContextV2& Ctx);
	void CheckOperationTimeouts();
	void ApplyPendingRequestEvent(EAcItemShortcutPendingEvent Event);
	void ClearPendingRequest();
	void BeginRollback();
	void ScheduleRollbackRetry();
	void ResetMoveWorkflow();
	void HandleShortcutKeys();
	void RefreshWidget();
	/** Give the bar its slots' key labels when the committed bindings (or the bar) changed. */
	void RefreshHotkeyLabels();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> InventoryDomain;
	/** The inventory model whose request results repaint the bar (ConnectInventory binds it). */
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> InventoryModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcItemShortcutWidget> Widget;
	/** Where a refusal or interruption is said (registered before this domain). */
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;

	FAcItemShortcutState State;
	uint32 LastSnapshotSeq = ~0u;
	uint32 LastResultSeq = 0u;
	uint32 LastContextBridgeEpoch = 0u;
	uint32 LastContextPlayerGuid = 0u;
	uint32 NextRequestCounter = 1u;
	uint64 PendingRequestId = 0u;
	/** The slot the request in flight is about (INDEX_NONE: none). */
	int32 PendingSlotIndex = INDEX_NONE;
	/** The bindings the bar's key labels were read from (P4-3): relabel when either changes. */
	TWeakObjectPtr<const class UAcBridgeInput> LabelledInput;
	uint64 LabelledGeneration = 0u;
	uint32 PendingBridgeEpoch = 0u;
	uint32 PendingPlayerEpoch = 0u;
	double PendingRequestDeadline = 0.0;
	bool bPendingRequestReconciling = false;
	uint64 LastInventoryGeneration = 0u;
	EAcItemShortcutMoveStage MoveStage = EAcItemShortcutMoveStage::None;
	int32 MoveSourceSlot = INDEX_NONE;
	int32 MoveTargetSlot = INDEX_NONE;
	uint32 MoveSourceIid = 0u;
	uint32 MoveTargetIid = 0u;
	double MoveWorkflowDeadline = 0.0;
	double MoveNextRetryAt = 0.0;
	int32 MoveRetryAttempts = 0;
	FText LastReport;

	/** An assignment or removal taken while another single edit was under way (#2230). Action 0: none. */
	struct FHeldEdit
	{
		uint32 Action = 0u;
		int32 SlotIndex = INDEX_NONE;
		uint32 Iid = 0u;
	};
	FHeldEdit HeldEdit;
	/** When a held edit that never finds the mailbox free gives up (RequestTimeoutSeconds). */
	double HeldDeadline = 0.0;
	/**
	 * #2230: a single edit that changed its slot answers before the bridge regathers the snapshot, so the
	 * result's ObservedGeneration is the generation it replaced. Until a snapshot past it is read, the next
	 * request would carry that stale generation; the edit settles first (bounded by RequestTimeoutSeconds).
	 */
	bool bAwaitingSnapshot = false;
	int32 AwaitSlotIndex = INDEX_NONE;
	uint64 AwaitGeneration = 0u;
	double AwaitDeadline = 0.0;
	/** Tests send through this instead of the bridge's mailbox (no bridge in a test). */
	TFunction<bool(const struct FAcItemShortcutRequest&)> SubmitOverride;
	/** Tests say whether the mailbox is idle (unset with SubmitOverride: always). */
	TFunction<bool()> MailboxIdleOverride;
};
