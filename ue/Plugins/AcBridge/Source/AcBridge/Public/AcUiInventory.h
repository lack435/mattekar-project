#pragma once

#include "AcDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcUiInventoryTypes.h"
#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcUiInventory.generated.h"

class UAcBridgeSubsystem;
class UAcInventoryDomain;
class UAcUiInventoryModel;
struct FAcUiInventoryOperationResult;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnContainerOpened, const FAcUiOpenContainer&, Container);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnContainerContentsChanged, const FAcUiOpenContainer&, Container);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnContainerClosed, const FAcUiContainerClosedEvent&, Event);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnItemActionFinished, const FAcUiItemActionResult&, Result);

/**
 * #10610, UiModelVersion 21: world container access and queued inventory actions for UI mods
 * (UAcUiModel::GetInventory). Published like UAcUiModel: additive only.
 *
 * All mod container and item requests share one bounded FIFO queue (MaxQueueSize = 64) paced at least
 * MinSpacingSeconds apart between sends (not added on top of server reply latency). The player's own
 * actions always go first: opening another container preempts waiting mod container requests with
 * Interrupted, and player inventory operations pause the mod queue until idle.
 *
 * A true return from a request function means only that the request was accepted into the queue;
 * OnActionFinished always follows, exactly once per accepted request, even when the owning mod panel
 * is collapsed or hidden (until the panel is destroyed).
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcUiInventory final : public UAcDomain
{
	GENERATED_BODY()

public:
	/** Maximum queued + in-flight mod requests in the shared FIFO queue. */
	static constexpr int32 MaxQueueSize = 64;
	/** Minimum seconds between consecutive mod dispatches (measured send-to-send). */
	static constexpr double MinSpacingSeconds = 0.25;
	/** Maximum seconds to wait for an inventory operation result or container load before timing out. */
	static constexpr double ActionTimeoutSeconds = 10.0;
	/** Seconds to yield after a player-initiated world use so the player's action lands first. */
	static constexpr double PlayerActionYieldSeconds = 0.5;

	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** True while in the world with a loaded inventory session. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Containers")
	bool IsLoaded() const;

	// Callable, not pure: Blueprint evaluates pure nodes repeatedly inside loops and branch chains.

	/**
	 * Read the currently open (or opening) external container in the world. Returns false when not loaded
	 * or no external container is opening or open. Check OutContainer.bLoading before reading contents.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Containers")
	bool GetOpenContainer(FAcUiOpenContainer& OutContainer) const;

	/**
	 * Read all items and sub-packs inside the currently open external container (including items inside
	 * sub-packs, in authoritative order). Returns false when not loaded, no container is open, or the
	 * container is still loading (bLoading is true).
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Containers")
	bool GetContainerContents(TArray<FAcUiContainerItem>& OutItems) const;

	/**
	 * Find one item or sub-pack inside the currently open external container. Returns false when not
	 * loaded, still loading, or ItemIid is not in the open container.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Containers")
	bool FindContainerItem(int64 ItemIid, FAcUiContainerItem& OutItem) const;

	/**
	 * Queue opening a corpse, chest, storage, or other openable world container without changing the
	 * player's target. Returns true (and sets OutRequestId) when queued; OnActionFinished always follows
	 * once (Done once contents finish loading, Refused, TimedOut, Gone, or Interrupted). Returns false
	 * out of world, during a portal transition, for an invalid id, when the queue is full, or on a
	 * backend that cannot open world containers without changing selection.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Containers", meta = (DefaultToSelf = "Owner"))
	bool OpenContainer(int64 ContainerIid, int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * Queue closing the currently open world container. Returns true (and sets OutRequestId) when queued;
	 * OnActionFinished always follows once (Done, Gone if none is open, Refused, TimedOut, or Interrupted).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Containers", meta = (DefaultToSelf = "Owner"))
	bool CloseContainer(int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * Queue taking an item (or Quantity of a stack) from the currently open world container.
	 * DestinationPackIid 0 places it in the backpack (main pack, auto-merge, or first side pack with room);
	 * a nonzero id targets the player's main pack (PlayerIid) or a named owned side pack.
	 * Quantity 0 takes the whole item or stack; a smaller positive value splits that part directly into the pack.
	 * Returns true (and sets OutRequestId) when queued; OnActionFinished always follows once.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Containers", meta = (DefaultToSelf = "Owner"))
	bool TakeItem(int64 ItemIid, int64 DestinationPackIid, int32 Quantity, int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * True when the player enabled "Allow Mods to Act on Protected Items" in Settings > Interface.
	 * Off (false) by default: DropItem and GiveItem refuse items marked Protected.
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Inventory")
	bool CanActOnProtectedItems() const;

	/**
	 * Queue moving an owned unequipped item (or side pack within the main pack) to DestinationPackIid
	 * (0 or PlayerIid = main pack, or an owned side pack's Iid) at SlotIndex (< 0 = first free slot).
	 * Returns true (and sets OutRequestId) when queued; OnActionFinished always follows once.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	bool MoveItem(int64 ItemIid, int64 DestinationPackIid, int32 SlotIndex, int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * Queue splitting Quantity (1..StackSize-1) off an owned stack into DestinationPackIid
	 * (0 = same pack as ItemIid, PlayerIid = main pack, or an owned side pack) at SlotIndex (< 0 = first free slot).
	 * Returns true (and sets OutRequestId) when queued; OnActionFinished always follows once.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	bool SplitStack(int64 ItemIid, int32 Quantity, int64 DestinationPackIid, int32 SlotIndex, int64& OutRequestId,
		UObject* Owner = nullptr);

	/**
	 * Queue merging Quantity (0 = as many as fit) from owned SourceItemIid into owned TargetItemIid.
	 * Returns true (and sets OutRequestId) when queued; OnActionFinished always follows once.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	bool MergeStacks(int64 SourceItemIid, int64 TargetItemIid, int32 Quantity, int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * Queue using an owned item (consumable, scroll, gem, wearable) without changing the player's target.
	 * Items whose use requires a target (kits, keys, salvage bags, dyes) finish Refused instead of arming
	 * target mode; call UseItemOnTarget for those. Returns true when queued; OnActionFinished always follows once.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	bool UseItem(int64 ItemIid, int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * Queue using an owned item (SourceItemIid) on TargetIid (an owned item, world object, corpse, creature,
	 * or self) without changing the player's target or arming target mode. Returns true when queued;
	 * OnActionFinished always follows once.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	bool UseItemOnTarget(int64 SourceItemIid, int64 TargetIid, int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * Queue dropping an owned item (or Quantity of a stack; 0 = whole item/stack) to the ground.
	 * Refuses protected items at enqueue (returning false) and at dispatch (Refused) unless the player
	 * enabled "Allow Mods to Act on Protected Items" in Settings > Interface; transfers that require
	 * first-party confirmation for other policy reasons (equipped, rare, high-value) still finish
	 * Refused. Returns true when queued; OnActionFinished always follows once.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	bool DropItem(int64 ItemIid, int32 Quantity, int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * Queue giving an owned item (or Quantity of a stack; 0 = whole item/stack) to RecipientIid (another
	 * player or NPC) without changing the player's target. Refuses protected items at enqueue (returning
	 * false) and at dispatch (Refused) unless the player enabled "Allow Mods to Act on Protected Items"
	 * in Settings > Interface; transfers that require first-party confirmation for other policy reasons
	 * (equipped, rare, high-value) still finish Refused. Returns true when queued; OnActionFinished
	 * always follows once.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	bool GiveItem(int64 ItemIid, int64 RecipientIid, int32 Quantity, int64& OutRequestId, UObject* Owner = nullptr);

	/**
	 * Cancel one pending request owned by Owner. Fires OnActionFinished with Interrupted if the request
	 * was still queued or in flight.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	void CancelRequest(int64 RequestId, UObject* Owner = nullptr);

	/**
	 * Cancel all pending requests owned by Owner. Fires OnActionFinished with Interrupted for each
	 * pending request.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Inventory", meta = (DefaultToSelf = "Owner"))
	void CancelAll(UObject* Owner = nullptr);

	/** Total requests currently queued or in flight in the shared mod inventory queue. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Inventory")
	int32 GetQueueCount() const;

	/** Fired when a world container starts opening or opens. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Containers")
	FAcUiOnContainerOpened OnContainerOpened;

	/** Fired when the open container finishes loading its contents or its items/counts change. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Containers")
	FAcUiOnContainerContentsChanged OnContainerContentsChanged;

	/** Fired when the open container closes, is replaced, or clears on portal/logoff. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Containers")
	FAcUiOnContainerClosed OnContainerClosed;

	/** Fired once per accepted request when it reaches a terminal status (Done, Refused, TimedOut, Gone, Interrupted). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Inventory")
	FAcUiOnItemActionFinished OnActionFinished;

	// --- Internal C++ seam (not UFUNCTION, not part of the mod contract) ---

	/** Unbind delegates and silently cancel pending requests owned by Object (called by UAcHudPanel::NativeDestruct). */
	void UnbindObject(const UObject* Object);

private:
	/** Automation tests drive this domain without a live bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	struct FQueueEntry
	{
		int64 RequestId = 0;
		EAcUiItemActionKind Kind = EAcUiItemActionKind::None;
		int64 ItemIid = 0;
		int64 TargetIid = 0;
		int32 Quantity = 0;
		int32 SlotIndex = -1;
		/** External container root that was open (or queued to open) when a TakeItem was queued; 0 if none yet. */
		int64 ExpectedContainerIid = 0;
		TWeakObjectPtr<const UObject> Owner;
		bool bHasOwner = false;
	};

	enum class EInFlightStage : uint8
	{
		None,
		AwaitingOperationResult,
		AwaitingContainerLoad
	};

	struct FInFlightRequest
	{
		FQueueEntry Entry;
		EInFlightStage Stage = EInFlightStage::None;
		int64 InventoryRequestId = 0;
		double Deadline = 0.0;
		/** External container session observed when this request was dispatched. */
		bool bHadOpenContainerAtDispatch = false;
		int64 DispatchContainerIid = 0;
		int32 DispatchSessionGen = 0;
		/** True once an in-flight OpenContainer's target container has been seen open or opening. */
		bool bTargetContainerSeen = false;
	};

	struct FTestTransport
	{
		bool bCanOpenWorldContainer = true;
		TFunction<EAcNativeOpenContainerCheck(uint32, FString&)> CheckOpenContainer;
		TFunction<bool(uint32)> CanOfferItemTo;
	};

	void Bind(UAcInventoryDomain* InInventoryDomain, UAcUiInventoryModel* InInventoryModel);
	void Unbind();

	UFUNCTION() void HandleExternalContainerChanged();
	UFUNCTION() void HandleOperationResult(const FAcUiInventoryOperationResult& Result);
	void HandlePlayerObjectUseRequested(uint32 ObjectId);
	void HandlePlayerObjectUseRequestedAt(uint32 ObjectId, double Now);

	void Step(double Now, bool bInWorldNow, uint32 BridgeEpoch, int64 PlayerIid, bool bHaveTeleport,
		bool bTeleportActive, uint32 TeleportSeq, uint32 NativeTeleportSeq);
	void RefreshExternalContainer(bool bInWorldNow);
	void PruneDeadOwners();
	void ProcessBufferedResults(double Now);
	void AdvanceInFlight(double Now);
	void TryDispatchNext(double Now);
	bool IsPlayerBusy(double Now) const;
	bool CanOpenWorldContainers() const;
	EAcNativeOpenContainerCheck CheckOpenContainer(int64 ContainerIid, FString& OutReason) const;
	bool EnqueueRequest(FQueueEntry&& Entry, int64& OutRequestId);
	void InterruptContainerRequestsForPlayer(int64 PlayerObjectId, const FString& Reason);
	void CancelEntriesForOwner(const UObject* Owner, int64 OnlyRequestId, bool bBroadcast);
	void FinishAllPending(EAcUiItemActionStatus Status, const FString& Reason);
	void FinishInFlight(EAcUiItemActionStatus Status, int32 ServerError = 0, const FString& Reason = FString());
	void BroadcastActionResult(const FQueueEntry& Entry, EAcUiItemActionStatus Status, int32 ServerError = 0,
		const FString& Reason = FString());

	bool DispatchOpenContainer(const FQueueEntry& Entry, double Now);
	bool DispatchCloseContainer(const FQueueEntry& Entry, double Now);
	bool DispatchTakeItem(const FQueueEntry& Entry, double Now);
	bool DispatchMoveItem(const FQueueEntry& Entry, double Now);
	bool DispatchSplitStack(const FQueueEntry& Entry, double Now);
	bool DispatchMergeStacks(const FQueueEntry& Entry, double Now);
	bool DispatchUseItem(const FQueueEntry& Entry, double Now);
	bool DispatchUseItemOnTarget(const FQueueEntry& Entry, double Now);
	bool DispatchDropItem(const FQueueEntry& Entry, double Now);
	bool DispatchGiveItem(const FQueueEntry& Entry, double Now);
	bool CanOfferItemTo(int64 RecipientIid) const;
	void BeginInFlightOperation(const FQueueEntry& Entry, double Now, int64 InventoryRequestId);
	bool FindAutoMergePack(const struct FAcUiInventoryItem& ExternalItem, int32 Quantity, int64 SpecificPackIid,
		int64& OutPackIid) const;
	bool FindPreferredPartialDestination(const struct FAcUiInventoryItem& ExternalItem, int32 Quantity,
		int64& OutPackIid, int32& OutOrdinal) const;

	static bool OwnerMatches(const FQueueEntry& Entry, const UObject* Owner);
	static bool IsEntryOwnerDead(const FQueueEntry& Entry);
	static FAcUiOpenContainer BuildOpenContainer(const struct FAcUiExternalContainer& Ext);
	static TArray<FAcUiContainerItem> BuildContainerContents(const UAcUiInventoryModel& Model);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> InventoryDomain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> InventoryModel = nullptr;

	bool bInWorld = false;
	bool bInPortal = false;
	uint32 LastBridgeEpoch = 0;
	int64 LastPlayerIid = 0;
	TOptional<uint32> LastTeleportSeq;
	uint32 LastNativeTeleportSeq = 0;
	bool bExternalDirty = true;

	bool bHasOpenContainer = false;
	int32 OpenContainerSessionGen = 0;
	FAcUiOpenContainer CurrentContainer;
	bool bContainerContentsLoaded = false;
	TArray<FAcUiContainerItem> ContainerContents;

	int64 NextRequestId = 1;
	double NextAllowedSendSeconds = 0.0;
	double PlayerYieldUntilSeconds = 0.0;
	double LastStepNow = 0.0;
	bool bHasStepNow = false;

	TArray<FQueueEntry> Queue;
	FInFlightRequest InFlight;
	/** Operation results buffered during UAcInventoryDomain::TickDomain and settled in our TickDomain. */
	TArray<FAcUiInventoryOperationResult> PendingResults;
	/** Inventory request ids of cancelled/interrupted in-flight ops whose late results must be ignored. */
	TArray<int64> SuppressedInventoryRequestIds;

	TUniquePtr<FTestTransport> TestTransport;
};
