#pragma once

#include "AcDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcUiAppraisalTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcUiAppraisals.generated.h"

class UAcBridgeSubsystem;
class UAcCharacterModel;
class UAcMagicModel;
class UAcUiInventoryModel;
class UAcUiModel;
struct FAcNativeAppraisal;
struct FAcUiInventoryDetail;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnAppraisalFinished, const FAcUiAppraisalResult&, Result);

/**
 * #10582, UiModelVersion 20: background object appraisal for UI mods (UAcUiModel::GetAppraisals). Published like UAcUiModel: additive only.
 *
 * Mods request appraisals without changing the player's target, opening a window, altering Target Details, or showing
 * busy notices. All mods share one bounded FIFO queue (duplicates joined), paced gently to the server and routed
 * through the native appraisal pacer on servers that require spacing (Classic GDL 1.17). The player's own Examine
 * always goes first. Every accepted request ends cleanly via OnAppraisalFinished (Succeeded, Failed, TimedOut, or Gone),
 * including across portals and logoff, and pending requests cancel automatically when their owning panel goes away.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcUiAppraisals final : public UAcDomain
{
	GENERATED_BODY()

public:
	/** Maximum unique objects allowed in the shared mod appraisal queue (including any in-flight entry). */
	static constexpr int32 MaxQueueSize = 64;
	/** Maximum cached appraisal results retained for GetCached (LRU eviction; dropped on leaving the world). */
	static constexpr int32 MaxCachedResults = 256;
	/** Minimum seconds between consecutive mod appraisal dispatches on servers without a stricter rule. */
	static constexpr double MinSpacingSeconds = 0.25;
	/** Seconds to wait for the server's appraisal reply after the request goes out on the wire. */
	static constexpr double AnswerTimeoutSeconds = 5.0;
	/** Seconds to wait for a retail bridge ack before timing out. */
	static constexpr double AckTimeoutSeconds = 2.0;
	/** Maximum seconds to wait for the native pacer to dispatch an awaiting-send request. */
	static constexpr double PacerWaitTimeoutSeconds = 30.0;
	/** Seconds to pause mod dispatches after the player triggers Examine while awaiting the player's reply. */
	static constexpr double PlayerExamineYieldSeconds = 2.5;
	/** Backoff seconds after the retail bridge defers an appraisal (e.g. during an MCP hold). */
	static constexpr double DeferredRetrySeconds = 1.0;

	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/**
	 * Queue a background appraisal for Iid without changing selection or opening any window. Duplicate requests for the
	 * same Iid join one entry in the shared queue. Returns false out of world, during a portal transition, for an
	 * invalid Iid, or when the shared queue is full (MaxQueueSize).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Appraisal", meta = (DefaultToSelf = "Owner"))
	bool Request(int64 Iid, UObject* Owner = nullptr);

	/**
	 * Cancel Owner's pending request for Iid. If another mod also asked for Iid, the request stays active for that mod;
	 * otherwise a queued entry is dropped before it reaches the server.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Appraisal", meta = (DefaultToSelf = "Owner"))
	void Cancel(int64 Iid, UObject* Owner = nullptr);

	/** Cancel all pending requests owned by Owner. Called automatically when a UAcHudPanel destructs. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Appraisal", meta = (DefaultToSelf = "Owner"))
	void CancelAll(UObject* Owner = nullptr);

	// Callable, not pure: Blueprint evaluates pure nodes repeatedly inside loops and branch chains.

	/**
	 * Read the last cached appraisal result for Iid (from any mod, player, or background appraisal in this world
	 * session). Returns false when not in world or no result is cached for Iid.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Appraisal")
	bool GetCached(int64 Iid, FAcUiAppraisalResult& OutResult) const;

	/** True when Iid is currently queued or in flight in the shared mod appraisal queue. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Appraisal")
	bool IsPending(int64 Iid) const;

	/** Total unique objects currently queued or in flight in the shared mod appraisal queue. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|UI|Appraisal")
	int32 GetQueueCount() const;

	/** Look up a raw 32-bit integer property (PropertyInt) by id; returns false when absent or raw properties are unavailable. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Appraisal")
	static bool FindIntProperty(const FAcUiAppraisalResult& Result, int32 PropertyId, int32& OutValue);

	/** Look up a raw 64-bit integer property (PropertyInt64) by id; returns false when absent or raw properties are unavailable. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Appraisal")
	static bool FindInt64Property(const FAcUiAppraisalResult& Result, int32 PropertyId, int64& OutValue);

	/** Look up a raw floating-point property (PropertyFloat) by id; returns false when absent or raw properties are unavailable. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Appraisal")
	static bool FindFloatProperty(const FAcUiAppraisalResult& Result, int32 PropertyId, float& OutValue);

	/** Look up a raw string property (PropertyString) by id; returns false when absent or raw properties are unavailable. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Appraisal")
	static bool FindStringProperty(const FAcUiAppraisalResult& Result, int32 PropertyId, FString& OutValue);

	/** Look up a raw boolean property (PropertyBool) by id; returns false when absent or raw properties are unavailable. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Appraisal")
	static bool FindBoolProperty(const FAcUiAppraisalResult& Result, int32 PropertyId, bool& OutValue);

	/** Fired once when a mod-requested appraisal finishes (Succeeded, Failed, TimedOut, or Gone). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Appraisal")
	FAcUiOnAppraisalFinished OnAppraisalFinished;

	// --- Internal C++ seams (not UFUNCTION, not part of the mod contract) ---

	/** Unbind delegates and cancel all pending requests owned by Object (called by UAcHudPanel::NativeDestruct). */
	void UnbindObject(const UObject* Object);
	/** True while awaiting a retail bridge appraisal_ack so UAcInventoryDomain does not overwrite the single-slot mailbox. */
	bool IsRetailAppraisalAckPending() const;
	/**
	 * Called by UAcUiModel::IngestAppraisal before updating LastAppraisal or broadcasting OnAppraisal.
	 * Returns true when Appraisal answers an in-flight mod-only request (neither a player examine nor an inventory
	 * background appraisal), consuming it here so the player's Target Details are never disturbed even when the mod
	 * appraises the currently selected target.
	 */
	bool TryConsumeModOnlyAppraisal(const FAcUiAppraisal& Appraisal);

private:
	/** Automation tests drive this domain without a live bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	struct FQueueEntry
	{
		int64 Iid = 0;
		TArray<TWeakObjectPtr<const UObject>> Owners;
		bool bHasUnownedRequester = false;

		bool HasAnyRequester() const { return bHasUnownedRequester || !Owners.IsEmpty(); }
	};

	enum class EInFlightStage : uint8
	{
		None,
		AwaitingAck,
		AwaitingSend,
		AwaitingAnswer
	};

	struct FInFlightRequest
	{
		FQueueEntry Entry;
		EInFlightStage Stage = EInFlightStage::None;
		uint32 RetailAckSeq = 0u;
		double QueuedPlatformSeconds = 0.0;
		double Deadline = 0.0;
		bool bCancelled = false;
		bool bModReplyConsumed = false;
	};

	struct FOrphanModSuppression
	{
		int64 Iid = 0;
		double Deadline = 0.0;
	};

	struct FCachedEntry
	{
		FAcUiAppraisalResult Result;
		uint64 Order = 0;
	};

	struct FTestTransport
	{
		TFunction<EAcNativeGameplayResult(uint32)> SendModAppraise;
		TFunction<bool(uint32)> IsObjectKnown;
		TFunction<bool()> HasSpacing;
		TFunction<EAcNativeAppraisalDispatch(uint32, double, double&)> GetDispatch;
		TFunction<TSharedPtr<const FAcNativeAppraisal, ESPMode::ThreadSafe>(uint32)> FindNativeAppraisal;
	};

	void Bind(UAcUiModel* InUiModel, UAcUiInventoryModel* InInventory, UAcMagicModel* InMagic, UAcCharacterModel* InCharacter);
	void Unbind();

	UFUNCTION() void HandleAppraisal(const FAcUiAppraisal& Appraisal);
	void HandleExamineRequested(uint32 ObjectId);
	void HandleExamineRequestedAt(uint32 ObjectId, double Now);

	void Step(double Now, bool bInWorldNow, uint32 BridgeEpoch, int64 PlayerIid, bool bHaveTeleport,
		bool bTeleportActive, uint32 TeleportSeq, uint32 NativeTeleportSeq);
	void PruneDeadOwners();
	void ProcessReceivedAppraisals(double Now);
	void AdvanceInFlight(double Now);
	void TryDispatchNext(double Now);
	void FinishPendingAsGone(bool bClearCache);
	void StoreCached(const FAcUiAppraisalResult& Result);
	void BroadcastResult(const FAcUiAppraisalResult& Result);
	bool IsInFlightConfirmedDispatched() const;
	bool CheckObjectKnown(uint32 ObjectId) const;
	bool IsObjectKnownInRetailState(uint32 ObjectId, const struct AcBridgeFrame* Frame) const;
	bool HasServerAppraisalSpacing() const;
	FAcUiAppraisalResult BuildResult(const FAcUiAppraisal& Appraisal) const;
	static bool AddOwnerToEntry(FQueueEntry& Entry, const UObject* Owner);
	static void RemoveOwnerFromEntry(FQueueEntry& Entry, const UObject* Owner);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> Inventory = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcMagicModel> Magic = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterModel> Character = nullptr;

	bool bInWorld = false;
	bool bInPortal = false;
	uint32 LastBridgeEpoch = 0;
	int64 LastPlayerIid = 0;
	TOptional<uint32> LastTeleportSeq;
	uint32 LastNativeTeleportSeq = 0;

	/** Player Examine currently in flight: mod dispatches wait until it answers or PlayerExamineDeadline passes. */
	int64 PendingPlayerExamineIid = 0;
	double PlayerExamineDeadline = 0.0;
	double NextAllowedSendSeconds = 0.0;
	double LastStepNow = 0.0;
	bool bHasStepNow = false;

	TArray<FQueueEntry> Queue;
	FInFlightRequest InFlight;
	/** Wire replies from already-dispatched mod requests whose in-flight slot closed before their reply arrived. */
	TArray<FOrphanModSuppression> OrphanModSuppressions;
	/** Appraisals received during UAcUiModel::TickDomain, processed in TickDomain after UAcInventoryDomain ingests details. */
	TArray<FAcUiAppraisal> PendingReceivedAppraisals;

	TMap<int64, FCachedEntry> CachedResults;
	uint64 CacheSequence = 0;

	TUniquePtr<FTestTransport> TestTransport;
};
