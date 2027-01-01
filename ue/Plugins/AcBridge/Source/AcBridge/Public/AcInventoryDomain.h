#pragma once

#include "CoreMinimal.h"
#include "AcBackgroundAppraisal.h"
#include "AcBridgeReaderTypes.h"
#include "AcInventoryBulkMovePolicy.h"
#include "AcInventoryCompactionPolicy.h"
#include "AcDomain.h"
#include "AcGamepadLoot.h"
#include "AcUiModel.h"
#include "AcUiInventoryModel.h"
#include "Templates/SharedPointer.h"
#include "Templates/PimplPtr.h"
#include "UObject/SoftObjectPath.h"
#include "Templates/SubclassOf.h"
#include "AcNotificationStack.h"
#include "AcInventoryDomain.generated.h"

enum class EAcUiItemSlotDrop : uint8;
enum class EAcUiLootTier : uint8;
enum class EAcNativeVendorStageEdit : uint8;

class UAcBridgeInput;
struct FStreamableHandle;
struct FStreamableManager;
struct FAcNativeVendorStageView;
struct FAcNativeVendorStageEdit;
class UAcCraftingDomain;
class UAcHousingDomain;
class UAcInventoryWidget;
class UAcExternalContainerWidget;
class UAcVendorWidget;
class UAcBridgeSubsystem;
class UAcUiInventoryModel;
class UTexture2D;
class UAcMagicDomain;
class UAcMagicModel;
class UAcCharacterDomain;
struct FPointerEvent;
class UAcCharacterModel;
class UAcTargetedUseDomain;
class UAcInscriptionDomain;
class UAcNotificationsDomain;
class UAcSettingsModel;
class UAcWorldTooltipDomain;
struct FAcWorldStackName;

UENUM(BlueprintType)
enum class EAcInventoryCompactionState : uint8
{
	Idle,
	Preview,
	Running,
	Cancelling,
	Completed,
	Cancelled,
	Failed,
};

USTRUCT(BlueprintType)
struct FAcInventoryCompactionStatus
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") EAcInventoryCompactionState State = EAcInventoryCompactionState::Idle;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 PlannedOperations = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 CompletedOperations = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 ExpectedFreedSlots = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SkippedProtected = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SkippedFavorites = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") TArray<FString> PreviewPairs;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") FString Message;
};

UENUM(BlueprintType)
enum class EAcInventoryLootAllState : uint8
{
	Idle,
	Running,
	Cancelling,
	Completed,
	Cancelled,
	Failed,
};

/** Why Loot All stopped, or was asked to (ADR 0046 P3-15: the loot window's footer says it). */
UENUM(BlueprintType)
enum class EAcInventoryLootAllStop : uint8
{
	None,
	/** The player stopped it (the Stop button, Escape). */
	Player,
	/** The player closed the container; it closes once the Take in flight settles. */
	Closing,
	/** The player began an attack. */
	Attack,
	/** The player took damage. */
	Damage,
	/** The container closed or changed under it. */
	ContainerClosed,
	/** The game refused a Take (StopError holds the AC_INVENTORY_ERROR_*). */
	Refused,
	/** The game never confirmed a Take either way. */
	Unconfirmed,
};

USTRUCT(BlueprintType)
struct FAcInventoryLootAllStatus
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") EAcInventoryLootAllState State = EAcInventoryLootAllState::Idle;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 TotalItems = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 CompletedItems = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 RemainingItems = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 CurrentItemIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") FString CurrentItemName;
	/** A diagnostic line for logs and tooling (ac_inventory loot_status), not player copy. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") FString Message;
	/** Set once a stop is asked for (Cancelling) or happens (Cancelled, Failed). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") EAcInventoryLootAllStop StopReason = EAcInventoryLootAllStop::None;

	/** Under way, or finishing its last Take. */
	bool IsRunning() const
	{
		return State == EAcInventoryLootAllState::Running || State == EAcInventoryLootAllState::Cancelling;
	}
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 StopError = 0;
};

/** What a request to close the external container did (UAcInventoryDomain::RequestExternalContainerClose). */
enum class EAcExternalCloseRequest : uint8
{
	/** Nothing to close, or the close could not be sent. */
	Refused,
	/** The close went to the game; the window follows its answer. */
	Submitted,
	/** Loot All is stopping: the close goes once the Take in flight settles. */
	Deferred,
	/** A close (or another request) is already on its way. */
	AlreadyPending,
};

/** What a request to end the vendor session did (UAcInventoryDomain::RequestVendorClose). */
enum class EAcVendorCloseRequest : uint8
{
	/** No vendor session is open. */
	Refused,
	/** The close went to the client; the window follows the session's end. */
	Submitted,
	/** The game's one inventory request is taken: the close goes as soon as it can (for a few seconds). */
	Deferred,
	/** This close is already on its way. */
	AlreadyPending,
	/** A trade with the vendor is running; the session cannot end until it finishes. */
	Blocked,
};

UENUM(BlueprintType)
enum class EAcInventoryBulkMoveState : uint8
{
	Idle,
	Preview,
	Running,
	Cancelling,
	Completed,
	Cancelled,
	Failed,
};

USTRUCT(BlueprintType)
struct FAcInventoryBulkMoveStatus
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") EAcInventoryBulkMoveState State = EAcInventoryBulkMoveState::Idle;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SelectedItems = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 PlannedOperations = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 CompletedOperations = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SkippedStale = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SkippedAlreadyThere = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SkippedInvalid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SkippedProtected = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int32 SkippedCapacity = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") int64 DestinationIid = 0;
	/** The destination is the open external container: each step stores an item (ADR 0017 s20, 2026-09-28). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") bool bStore = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") TArray<FString> PreviewMoves;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Inventory") FString Message;
};

/** Which staged lines a vendor commit sends: both lists (the Vendor window's trade), or one of them (retail's Buy All, Sell All). */
enum class EAcVendorCommitSides : uint8
{
	Both,
	BuyOnly,
	SellOnly,
};

UENUM(BlueprintType)
enum class EAcVendorTransactionState : uint8
{
	Idle,
	AwaitingConfirmation,
	Running,
	Completed,
	Failed,
};

USTRUCT(BlueprintType)
struct FAcVendorTransactionStatus
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") EAcVendorTransactionState State = EAcVendorTransactionState::Idle;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 CompletedSteps = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") int32 TotalSteps = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") FString Message;
	/** A Failed step that still went partly through (a sale the server only partly took): a warning, not a refusal. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Vendor") bool bPartly = false;
};

/** Stateful compaction behavior owned by the inventory domain. */
struct FAcInventoryCompactionBehavior
{
	friend class UAcInventoryDomain;

private:
	FAcInventoryCompactionStatus Status;
	TArray<AcInventoryCompactionStep> Steps;
	TArray<uint32> Scope;
	TSet<uint32> ProtectedIids;
	TSet<uint32> FavoriteIids;
	uint64 RequestId = 0u;
	uint64 SubmitGeneration = 0u;
	uint64 ExpectedGeneration = 0u;
	uint64 PreviewGeneration = 0u;
	uint32 PreviewBridgeEpoch = 0u;
	uint32 PreviewPlayerEpoch = 0u;
	bool bExcludeFavorites = true;
	bool bCancelRequested = false;
	bool bAwaitingSnapshot = false;
	bool bAwaitingSubmission = false;
	double SubmissionDeadline = 0.0;

	void Reset() { *this = FAcInventoryCompactionBehavior{}; }
	void ResetForDeinitialize()
	{
		Steps.Reset();
		Scope.Reset();
		ProtectedIids.Reset();
		FavoriteIids.Reset();
		RequestId = 0u;
		ExpectedGeneration = 0u;
		bCancelRequested = false;
		bAwaitingSnapshot = false;
		bAwaitingSubmission = false;
		SubmissionDeadline = 0.0;
	}
	void Stop(EAcInventoryCompactionState State, const FString& Message)
	{
		Status.State = State;
		Status.Message = Message;
		Steps.Reset();
		Scope.Reset();
		ProtectedIids.Reset();
		FavoriteIids.Reset();
		RequestId = 0u;
		ExpectedGeneration = 0u;
		PreviewGeneration = 0u;
		PreviewBridgeEpoch = 0u;
		PreviewPlayerEpoch = 0u;
		bAwaitingSnapshot = false;
		bCancelRequested = false;
		bAwaitingSubmission = false;
		SubmissionDeadline = 0.0;
	}
	bool IsOpen() const
	{
		return Status.State == EAcInventoryCompactionState::Preview ||
			Status.State == EAcInventoryCompactionState::Running ||
			Status.State == EAcInventoryCompactionState::Cancelling;
	}
};

/** Stateful bulk-move behavior owned by the inventory domain. */
struct FAcInventoryBulkMoveBehavior
{
	friend class UAcInventoryDomain;

private:
	FAcInventoryBulkMoveStatus Status;
	TArray<AcInventoryBulkMoveStep> Steps;
	TArray<uint32> RemainingIids;
	TSet<uint32> ProtectedIids;
	uint64 RequestId = 0u;
	uint64 SubmitGeneration = 0u;
	uint64 ExpectedGeneration = 0u;
	uint64 PreviewGeneration = 0u;
	uint32 PreviewBridgeEpoch = 0u;
	uint32 PreviewPlayerEpoch = 0u;
	uint32 ActiveSourceIid = 0u;
	/** The active step joins a stack in the destination (#10294): its source goes away when it is done. */
	bool bActiveJoins = false;
	/** ADR 0017 s20 (2026-09-28): the destination is the open external container's root (each step a store). */
	bool bExternalDestination = false;
	/** A store's container session, and the external generations a step waits for (the store changes both sides). */
	int32 ExternalSession = 0;
	/** The container's generation the store was previewed against (a change before Start expires it). */
	uint64 PreviewExternalGeneration = 0u;
	uint64 SubmitExternalGeneration = 0u;
	uint64 ExpectedExternalGeneration = 0u;
	bool bCancelRequested = false;
	bool bAwaitingSnapshot = false;
	bool bTimeoutReconciliation = false;
	bool bAwaitingSubmission = false;
	double SubmissionDeadline = 0.0;

	void Reset() { *this = FAcInventoryBulkMoveBehavior{}; }
	void Stop(EAcInventoryBulkMoveState State, const FString& Message)
	{
		Status.State = State;
		Status.Message = Message;
		Steps.Reset();
		RemainingIids.Reset();
		ProtectedIids.Reset();
		RequestId = 0u;
		SubmitGeneration = 0u;
		ExpectedGeneration = 0u;
		PreviewGeneration = 0u;
		PreviewBridgeEpoch = 0u;
		PreviewPlayerEpoch = 0u;
		ActiveSourceIid = 0u;
		bActiveJoins = false;
		bExternalDestination = false;
		ExternalSession = 0;
		PreviewExternalGeneration = 0u;
		SubmitExternalGeneration = 0u;
		ExpectedExternalGeneration = 0u;
		bCancelRequested = false;
		bAwaitingSnapshot = false;
		bTimeoutReconciliation = false;
		bAwaitingSubmission = false;
		SubmissionDeadline = 0.0;
	}
	bool IsOpen() const
	{
		return Status.State == EAcInventoryBulkMoveState::Preview ||
			Status.State == EAcInventoryBulkMoveState::Running ||
			Status.State == EAcInventoryBulkMoveState::Cancelling;
	}
};

/** Stateful Loot All behavior owned by the inventory domain. */
struct FAcInventoryLootAllBehavior
{
	friend class UAcInventoryDomain;
	friend struct FAcInventoryDomainTestAccess;

private:
	FAcInventoryLootAllStatus Status;
	uint64 RequestId = 0u;
	uint64 SubmitInventoryGeneration = 0u;
	uint64 SubmitExternalGeneration = 0u;
	uint64 ExpectedInventoryGeneration = 0u;
	uint64 ExpectedExternalGeneration = 0u;
	uint32 BridgeEpoch = 0u;
	uint32 PlayerEpoch = 0u;
	uint32 SessionGeneration = 0u;
	uint32 RootIid = 0u;
	bool bCancelRequested = false;
	bool bAwaitingSnapshot = false;
	bool bAwaitingSubmission = false;
	double SubmissionDeadline = 0.0;
	double NextSubmitSeconds = 0.0;
	/** A Take the game confirmed whose snapshots never arrive stops Loot All at this time. */
	double SnapshotDeadline = 0.0;
	FString StopMessage;

	void Reset() { *this = FAcInventoryLootAllBehavior{}; }
	void ResetForDeinitialize()
	{
		const double PreservedNextSubmitSeconds = NextSubmitSeconds;
		Reset();
		NextSubmitSeconds = PreservedNextSubmitSeconds;
	}
	void Stop(EAcInventoryLootAllState State, const FString& Message)
	{
		Status.State = State;
		Status.Message = Message;
		Status.CurrentItemIid = 0;
		Status.CurrentItemName.Reset();
		RequestId = 0u;
		SubmitInventoryGeneration = 0u;
		SubmitExternalGeneration = 0u;
		ExpectedInventoryGeneration = 0u;
		ExpectedExternalGeneration = 0u;
		bCancelRequested = false;
		bAwaitingSnapshot = false;
		bAwaitingSubmission = false;
		SubmissionDeadline = 0.0;
		NextSubmitSeconds = 0.0;
		SnapshotDeadline = 0.0;
		StopMessage.Reset();
	}
	bool IsActive() const
	{
		return Status.State == EAcInventoryLootAllState::Running ||
			Status.State == EAcInventoryLootAllState::Cancelling;
	}
};

/** Stateful vendor transaction behavior owned by the inventory domain. */
struct FAcInventoryVendorBehavior
{
	friend class UAcInventoryDomain;
	friend struct FAcInventoryDomainTestAccess;

private:
	FAcVendorTransactionStatus Status;
	uint64 RequestId = 0u;
	/** After a sale, the vendor and inventory generations its result observed; the purchase waits for both. */
	uint64 ExpectedGeneration = 0u;
	uint64 ExpectedInventoryGeneration = 0u;
	bool bCurrentStepSell = false;
	bool bBuyPending = false;
	bool bAwaitingSnapshot = false;
	/** The running step's lines as they were sent, and the purse then: what its outcome names and checks. */
	TArray<FAcUiVendorStageEntry> StepLines;
	int64 StepPurse = 0;
	/** The sale's summary while the purchase after it runs. */
	FString SaleSummary;
	/** The running commit sends only this staged line (retail's Buy Item, Sell Item); 0: every line of its sides. */
	int64 OnlyIid = 0;
	/** An unreported sale waiting for the snapshots its result saw (TickVendorFollowUp settles it). */
	bool bReconcilePending = false;
	FAcUiInventoryOperationResult ReconcileResult;
	double ReconcileDeadline = 0.0;
	/**
	 * Counts the commits that started (one commit, its sell and buy steps included, is one); Stop keeps
	 * it, so a running commit is known by it (the Vendor window's blocked close, ADR 0046 section 7).
	 */
	uint64 CommitSerial = 0u;
	// Native commits bind the confirmed stage. Its buy side can outlive the sale's refresh.
	uint64 ConfirmationStageRevision = 0;
	uint32 NativeTransactionGeneration = 0;
	TArray<FAcUiVendorStageEntry> ApprovedBuyLines;
	/**
	 * Part of a stack on its way to the sell list (#1968). As retail's VendorSellUI_AcceptDragObject does,
	 * the part is split off into its stack's own container; the new stack (the same weenie, the part's
	 * size, in that container, not owned before, with the source down by the part) is then staged whole
	 * once the snapshots show it. Clearing the list, or taking the source's line off, drops it.
	 */
	struct FSplitSale
	{
		uint64 RequestId = 0u;
		int64 SourceIid = 0;
		int64 Wcid = 0;
		int64 Quantity = 0;
		/** The source's container, where the split-off stack lands, and the source's size after the split. */
		int64 ContainerIid = 0;
		int64 SourceStackAfter = 0;
		/** The source's whole-stack line is on the sell list: the part's line takes its place. */
		bool bReplacesStaged = false;
		/** The split succeeded; the new stack is awaited until Deadline. */
		bool bSplit = false;
		double Deadline = 0.0;
		TSet<int64> KnownIids;
		bool IsActive() const { return SourceIid != 0; }
	};
	FSplitSale SplitSale;

	void Reset() { *this = FAcInventoryVendorBehavior{}; }
	void Stop(EAcVendorTransactionState State, const FString& Message)
	{
		Status.State = State;
		Status.Message = Message;
		Status.bPartly = false;
		bReconcilePending = false;
		RequestId = 0u;
		ExpectedGeneration = 0u;
		ExpectedInventoryGeneration = 0u;
		bCurrentStepSell = false;
		bBuyPending = false;
		bAwaitingSnapshot = false;
	}
};

/**
 * The player's ask to end one vendor session (ADR 0017 s19), held until the close goes through, the
 * session ends another way, or the ask lapses.
 */
struct FAcInventoryVendorCloseIntent
{
	int64 VendorIid = 0;
	int32 SessionGeneration = 0;
	/** The close on its way (0 while it waits for the request slot). */
	uint64 RequestId = 0u;
	/** The ask lapses here; the next close asks again. */
	double Deadline = 0.0;
	bool IsActive() const { return VendorIid != 0; }
};

/** An owned item dropped on a vendor that was not open: staged for sale once that vendor opens. */
struct FAcInventoryVendorDrop
{
	int64 VendorIid = 0;
	int64 Iid = 0;
	/** The vendor open at the drop, which does not count as another one opening. */
	int64 PriorVendorIid = 0;
	double Deadline = 0.0;
	bool IsActive() const { return VendorIid != 0; }
};

/**
 * #3031: the soft-path icon loads that failed, by icon DID. A failed path is not requested again until its
 * retry time, so the refreshes that resolve the icon again cannot re-request the same missing asset every
 * frame. Another path for the DID (a new provider) may load at once, and Reset (a provider change) forgets
 * every failure.
 */
struct FAcIconLoadFailures
{
	static constexpr double RetrySeconds = 30.0;

	/** Path may be requested for Did now: it never failed, a different path failed, or its retry is due. */
	bool CanRequest(uint32 Did, const FSoftObjectPath& Path, double NowSeconds) const
	{
		const FFailure* Failure = Failures.Find(Did);
		return !Failure || Failure->Path != Path || NowSeconds >= Failure->RetryAfterSeconds;
	}
	void NoteFailed(uint32 Did, const FSoftObjectPath& Path, double NowSeconds)
	{
		Failures.Add(Did, FFailure{Path, NowSeconds + RetrySeconds});
		NextDueSeconds = FMath::Min(NextDueSeconds, NowSeconds + RetrySeconds);
	}
	/** A failure's retry time has come since the last call, once per failure: the caller refreshes so it is asked for again. */
	bool TakeRetryDue(double NowSeconds)
	{
		if (NowSeconds < NextDueSeconds)
		{
			return false;
		}
		bool bDue = false;
		NextDueSeconds = TNumericLimits<double>::Max();
		for (TPair<uint32, FFailure>& Failure : Failures)
		{
			if (Failure.Value.bRetryTaken)
			{
				continue;
			}
			if (NowSeconds >= Failure.Value.RetryAfterSeconds)
			{
				Failure.Value.bRetryTaken = true;
				bDue = true;
			}
			else
			{
				NextDueSeconds = FMath::Min(NextDueSeconds, Failure.Value.RetryAfterSeconds);
			}
		}
		return bDue;
	}
	void Reset()
	{
		Failures.Reset();
		NextDueSeconds = TNumericLimits<double>::Max();
	}

private:
	friend struct FAcInventoryDomainTestAccess;
	struct FFailure
	{
		FSoftObjectPath Path;
		double RetryAfterSeconds = 0.0;
		bool bRetryTaken = false;
	};
	TMap<uint32, FFailure> Failures;
	/** The earliest retry time not yet taken, so TakeRetryDue costs nothing until then. */
	double NextDueSeconds = TNumericLimits<double>::Max();
};

/** ADR 0017 inventory orchestration, read model, P1 assets, and presentation domain. */
class UAcUiWindowManager;

UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UAcInventoryDomain : public UAcDomain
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

	UAcUiInventoryModel* GetModel() const { return Model; }
	UTexture2D* ResolveItemIcon(uint32 IconDid, bool bRequired);
	/**
	 * #3023: item art asked for may still land: an authored icon is streaming, a runtime icon build is
	 * queued, running or prepared, or one has committed that the icon widgets have not re-resolved yet. False once
	 * every request has landed or failed (a failed one waits out its retry time and is not loading).
	 */
	bool IsItemArtLoading() const;
	/**
	 * IconDid's art, not resolved yet, may still land: its authored icon is streaming or its runtime build is
	 * pending. A slot shows a throbber for it rather than the missing-art mark (FAcUiItemArt::bLoadingBase).
	 */
	bool IsItemIconLoading(uint32 IconDid) const;
	/** Which of IsItemArtLoading's conditions hold, for ac_inventory art_status (#3560). */
	FString DescribeItemArtLoading() const;
	/**
	 * Retail's art for a drag's Verdict on a slot (AcInventoryHelpers::DropVerdictArtDid: the accept ring,
	 * the drop-in arrow, the reject slash), from the player's item icons; null for another verdict or
	 * while it is not there (the slot shows the kit's own marks).
	 */
	UTexture2D* ResolveDropVerdictArt(EAcUiItemSlotDrop Verdict, bool bShortcut = false);
	/** #2682: retail's sell-state overlay (AcInventoryHelpers::SellStateArtDid); null while it loads. */
	UTexture2D* ResolveSellStateArt();
	/** Resolve the verdicts' art (a shortcut slot's accept too) as a drag starts, so the first slot it crosses shows it. */
	void PrewarmDropVerdictArt();
	/**
	 * ADR 0046 P3-14c: what an item's tooltip reads beyond the inventory -- its spells' names and
	 * effects (the Magic model), the player's skills for its requirements (the Character model), and
	 * a spell's icon. Null when the subsystem has no such domain yet.
	 */
	const UAcMagicModel* GetMagicModel() const;
	const UAcCharacterModel* GetCharacterModel() const;
	/** A spell's icon; for a Reversed spell without the red fill, OutReversedRim its red rim (#7821). */
	UTexture2D* ResolveSpellIcon(uint32 IconId, bool bReversed = false,
		class UMaterialInterface** OutReversedRim = nullptr) const;
	/**
	 * Item art may resolve differently now: an icon finished loading, a runtime icon build committed, or the
	 * Interface Art rendition or catalog changed. Every item slot outside the windows this domain refreshes itself
	 * (the item shortcuts, Salvage, Housing) re-resolves its art on it, so art that was not ready when the slot was
	 * filled (at login, the shortcuts' magenta "!") never sticks (#2525).
	 */
	FSimpleMulticastDelegate& OnItemIconsChanged() { return ItemIconsChanged; }
	/**
	 * #7752: the shared item-grid icon size (Small 32, Medium 48, Large 64) changed: the Inventory, loot window,
	 * Salvage, Trade and Housing grids reflow to GetItemIconSize().
	 */
	FSimpleMulticastDelegate& OnItemIconSizeChanged() { return ItemIconSizeChanged; }
	/**
	 * #2679: the player's running item cooldowns (v135), the one source every item tile reads: an item is cooling
	 * down while its CooldownId is listed (AcItemCooldownTiles::ApplyToSlot paints it). The item shortcuts, the
	 * Inventory's grid and paper doll, the loot window, Salvage and Housing all show the same cooldown from it; on
	 * Original View's retail UI host (AcInventoryRetail::MakeItemSlot) so do the toolbar's shortcuts, the Inventory, and
	 * the environment panel's loot, vendor sell list, trade strips, salvage strip and slumlord lists.
	 */
	const FAcItemCooldownsState& GetItemCooldowns() const { return ItemCooldowns; }
	/** The item cooldowns changed (every tick while one runs, as its time falls): each item tile repaints its own. */
	FSimpleMulticastDelegate& OnItemCooldownsChanged() { return ItemCooldownsChanged; }
	/**
	 * #8221: the tier Interface > Experimental's Color Items by Cantrip marks Item's slots and tooltip name with
	 * (AcCantripTier::Resolve: its best cantrip, Plain, or Unexamined before an appraisal says); None while the option
	 * is off and for a container. The one answer every item slot reads.
	 */
	EAcUiLootTier GetLootTier(const FAcUiInventoryItem& Item) const;
	/** The same for an item known by its parts (a vendor's goods, which carry no capacities). */
	EAcUiLootTier GetLootTier(int64 Iid, int64 UiEffects, bool bContainer) const;
	/** An item's tier may have changed (the option, an appraisal, a spell's name learned): at most once a tick. */
	FSimpleMulticastDelegate& OnLootTiersChanged() { return LootTiersChanged; }
	/** #8221: Color Items by Cantrip is on (the player's setting, or ac.UI.CantripColors for a capture). */
	static bool IsColorItemsByCantripOn();
	// ADR 0017 P9a: tab/grid rebuilds performed by the inventory widget. Exposed for
	// the ADR 0011 mirror status so the harness can assert it stays flat while idle.
	uint64 GetInventoryContentRebuildCount() const;
	uint64 GetInventoryContentApplyCount() const;
	// ADR 0017 P9b1: capture-queue drops reported by the bridge. Exposed so a lost
	// record is observable rather than looking like an appraisal that never happened.
	uint64 GetItemDetailOverflowCount() const { return ItemDetailOverflowCount; }
	bool RequestItemDetails(int64 Iid);
	/**
	 * #7127: examines any item a window shows (an owned one through RequestItemDetails; a loot, trade, vendor or
	 * staged one with the client's examine, which also selects it), and shows its details in the target panel (#10361).
	 */
	void ExamineItem(int64 Iid);
	/** Selects an item as the client's select does: a loot window's (#7127), or the player's own a click chose (#7487). */
	void SelectOtherItem(int64 Iid);
	// ADR 0017 P9b2: the single in-flight explicit detail request (0 if none). In-flight is tracked
	// here, NOT by a record's overall State.
	int64 GetPendingDetailIid() const { return PendingDetailIid; }
	/** Whether an appraisal of Iid is on its way: an explicit Inspect or the background queue's. */
	bool IsDetailRequestPending(int64 Iid) const
	{
		return (PendingDetailIid != 0 && PendingDetailIid == Iid) || BackgroundAppraisal.IsInFlight(Iid);
	}
	/**
	 * #2321: the background appraisal of Iid went unanswered and is given up for now (#7488: it is retried later,
	 * or at once on a fresh hover).
	 */
	bool IsDetailRequestAbandoned(int64 Iid) const;
	/**
	 * #7488: the background queue is held by the gate (an operation pending, a command just issued, an admin
	 * command's target, ...), so an appraisal of Iid, not in flight, waits; it is not being appraised.
	 */
	bool IsDetailRequestWaiting(int64 Iid) const;
	/** True while the retail background appraisal queue is awaiting an appraisal_ack on the single-slot mailbox. */
	bool IsRetailAppraisalAckPending() const { return BackgroundAppraisal.GetAwaitedAckSeq() != 0u; }
	/** Object id currently awaited by Inventory's own background appraisal, or 0. */
	int64 GetBackgroundAppraisalInFlightIid() const { return BackgroundAppraisal.GetInFlightIid(); }
	/**
	 * ADR 0046 P3-14b: the pointer entered (bHovered) or left an item's slot or row (an owned item's, #2321 a
	 * vendor's goods, #2325 a loot window's, #3019 a trade partner's). The background appraisal queue takes the
	 * hovered item first, once the hover delay has passed; a fresh hover retries one it gave up on (#7488).
	 */
	void NoteItemHovered(int64 Iid, bool bHovered);
	// ADR 0017 P9b2: the widget's current selection, for the ADR 0011 mirror's comparison sample.
	// Defined in the .cpp because it dereferences the widget (only forward-declared here).
	int64 GetSelectedItemIid() const;
	/** The Inventory's selection changed: the loot window's Store and Place follow it. */
	void RefreshStoreAction();
	// ADR 0017 P9b2 (harness): drive the production selection path. Returns false if no widget.
	bool SelectItemForDetails(int64 Iid);
	/**
	 * The client's Use of an owned item (a double-click, the item menu's Use, an item shortcut). An item
	 * whose use needs a target enters target mode instead (ADR 0040, UAcTargetedUseDomain), and while
	 * target mode is on, Iid is the target it picks. A salvage bag short of its units is refused before
	 * target mode, with the reason in the footer (handled: true, nothing sent).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool UseItem(int64 Iid);
	/**
	 * A double-click on an owned item: retail's ItemHolder::UseObject(Iid, 0, 0), as UseItem, except that an
	 * item the player wears is taken off whatever its useability (#2613: retail's ItemHolder_DetermineUseResult
	 * answers 2 for it before the targeted bits are read, so a wand's spell never aims). While target mode is
	 * on, Iid is still the target it picks.
	 */
	bool UseItemByDoubleClick(int64 Iid);
	/** Plain use of owned Iid without arming interactive target mode (for UAcUiInventory::UseItem). */
	bool UseItemWithoutTargetMode(int64 Iid);
	/** One use of the owned SourceIid on TargetIid (an item, a world object, the player): target mode's request. */
	bool UseSourceOnTarget(int64 SourceIid, int64 TargetIid);
	/**
	 * A name for Iid the player knows it by: an owned or loot item's, else the selected object's or a radar
	 * contact's (another character); empty when there is none (never an id).
	 */
	FString FindObjectName(int64 Iid) const;
	/** The player's settings (their gameplay options' committed values); null without a game instance. */
	UAcSettingsModel* GetSettingsModel() const;
	/**
	 * Ask the gameplay options' single owner (UAcSettingsDomain, ADR 0021) to set the client option Id; the
	 * Inventory menu's crafting-chance check is a second view of option 26. False when it can't now.
	 */
	bool RequestGameplayOption(FName Id, bool bValue);
	/** Target mode's owner, which registers itself here (null until it does, and in tests without one). */
	void SetTargetedUse(UAcTargetedUseDomain* InTargetedUse) { TargetedUse = InTargetedUse; }
	UAcTargetedUseDomain* GetTargetedUse() const { return TargetedUse; }
	/** #9506: asks which of a gamepad's buttons an item goes on; null in tests without a subsystem. */
	class UAcGamepadCrossDomain* GetGamepadCrosses() const;
	/** #4010: inscribing an item's owner, which registers itself here (null until it does, and in tests without one). */
	void SetInscription(UAcInscriptionDomain* InInscription) { Inscription = InInscription; }
	UAcInscriptionDomain* GetInscription() const { return Inscription; }
	/**
	 * F6b: the result of using an item goes centre-screen, not in the Inventory's footer (a window's
	 * footer carries only its own messages, ADR 0046 s4). A no-op with no Notifications domain.
	 */
	void Notify(const FText& Text, EAcNotificationSeverity Severity = EAcNotificationSeverity::Warning) const;
	/** Takes a line of Notify's off the screen. */
	void WithdrawNotice(const FText& Text) const;
	void SetNotificationsForTesting(UAcNotificationsDomain* InNotifications) { Notifications = InNotifications; }
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool EquipItemAutomatic(int64 Iid);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool EquipItemExact(int64 Iid, int64 WieldLocation);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool StowItem(int64 Iid);
	/** An owned item, worn or in a pack (not a pack), to Ordinal of the pack ContainerIid; a worn item leaves the doll for it. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool MoveItemExact(int64 Iid, int64 ContainerIid, int32 Ordinal);
	/**
	 * ADR 0017 s12 (P3-20a): the paper doll's drop of an owned item onto the slot at SlotLocation
	 * (one location bit, or the weapon slot's 0x3500000), as retail's doll does it. A weapon,
	 * jewellery, trinket, aetheria or body-armour slot swaps: the item there goes to the main pack
	 * and this one is wielded. A head, hands, feet, clothing or cloak slot wears it and refuses an
	 * overlapping piece. A melee weapon on the shield slot is dual wielded. False when the slot
	 * cannot take the item, the item is already there, or a request is running.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool EquipItemToSlot(int64 Iid, int64 SlotLocation);
	/** Whether the doll's slot at SlotLocation takes Item (EquipItemToSlot's rule, for a drop target). */
	static bool CanEquipToSlot(const FAcUiInventoryItem& Item, int64 SlotLocation);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool MergeItem(int64 SourceIid, int64 TargetIid, int32 Quantity);
	bool MergeGroundStack(int64 SourceIid, int64 TargetIid, int32 Quantity);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool SplitItem(int64 Iid, int64 ContainerIid, int32 Ordinal, int32 Quantity);
	/**
	 * #5403: the split of the selected stack Iid (retail's toolbar split box, re/wire/ui-toolbar.md): how many of it a
	 * drag carries. One split at a time; only Original View's retail toolbar sets it.
	 */
	void SetStackSplit(int64 Iid, int32 Quantity);
	void ClearStackSplit();
	/** How many of the stack Iid (StackSize of it) a drag carries: its split, within [1, StackSize], else all of it. */
	int32 GetDragQuantity(int64 Iid, int32 StackSize) const;
	/** The Original View purchase split of a vendor good, bounded by its displayed stack. */
	int32 GetRetailVendorPurchaseQuantity(const FAcUiVendorItem& Good, int32 DisplayedCount) const;
	/**
	 * #2290: take Quantity of the stack Iid into a pack, as retail's drag with a split quantity does
	 * (SPLIT_FROM_WORLD): the main pack, else the first side pack with room, at its end. Iid lies on the
	 * ground, or (#2300) is a stack in the open container (a chest or a corpse). StackSize is the count the
	 * player was shown; Quantity is at least 1 and at most the stack (#2942: all of it is retail's same drag
	 * without a split, the whole stack put in the pack). A refusal, before anything is sent or from the game,
	 * is said through Notifications. False when nothing was sent.
	 */
	bool TakePartOfStack(int64 Iid, int32 Quantity, int32 StackSize);
	/**
	 * #2300: TakePartOfStack for a stack the player was shown in the open container: refused (through
	 * Notifications) once it is no longer there, so a container that closed under the question never
	 * turns it into a ground take.
	 */
	bool TakePartOfContainerStack(int64 Iid, int32 Quantity, int32 StackSize);
	/** A partial external stack dragged into an exact owned pack/place; never falls back to another pack. */
	bool TakePartOfContainerStackExact(int64 Iid, int32 Quantity, int64 ContainerIid, int32 Ordinal);
	/**
	 * #2290: open the Inventory and have it ask how many of the stack Iid (StackCount of it, called Name)
	 * to take: the target frame's Take Some for a ground stack, the Loot window's for a container's (#2300).
	 * False without an Inventory, a stack of more than one, or a source TakePartOfStack takes from.
	 */
	bool AskTakePartOfStack(int64 Iid, int32 StackCount, const FString& Name);
	/** #2290: Iid is an object neither the player's inventory nor an open container holds, nor the player. */
	bool IsGroundObject(int64 Iid) const;
	/** #3491: Iid lies in the world: a ground object, or the open container itself (a pack on the ground). */
	bool IsWorldObject(int64 Iid) const;
	/**
	 * #3491: pick up the whole of a single object lying in the world into ContainerIid at Ordinal (a pack into one
	 * of the player's container slots), as retail's drag of it does. The server walks the character to it first.
	 * False when nothing was sent.
	 */
	bool PickUpWorldObject(int64 Iid, int64 ContainerIid, int32 Ordinal, int32 Quantity);
	/**
	 * #3490: a left press held on the world at PressPosition has moved past the camera-orbit threshold. When the
	 * press was on a loose object lying on the ground whose item type the bridge has named, the Inventory (open or
	 * not) starts a drag of it (retail's drag from the world into a pack or onto the character) and the camera does
	 * not orbit. Bound to UAcBridgeInput's world drag starter; false leaves the press to the camera.
	 */
	bool StartWorldObjectDrag(const FVector2D& PressPosition, const FPointerEvent& Event);
	/** #2300: Iid is a stack of more than one directly in the open container or one of its packs (not a pack). */
	bool IsExternalStack(int64 Iid) const;
	/**
	 * #2320: how many the stack Iid a Take Some question names holds now (bFromContainer: in the open
	 * container, else on the ground), so the question can follow it. 0 once it is gone: the container
	 * closed, a complete snapshot of it no longer holds it, it came into the player's pack, or a ground
	 * stack is no longer a known ground object. -1 when it cannot be told now (a container snapshot still
	 * arriving, a ground stack the world-name query has no current count for, its answer outdated by an
	 * inventory change and asked again). The bridge checks the live count again on a take.
	 */
	int32 FindTakeSourceCount(int64 Iid, bool bFromContainer) const;
	/**
	 * #2301: the client's plural for the stack Iid (the world-name query's NAME_APPROPRIATE name for a stack
	 * of more than one, "Pyreals"); empty until it has answered. A quantity prompt names its stack with it.
	 */
	FString FindStackPluralName(int64 Iid) const;
	/** A vendor stock object's displayed stack size and name as the client last reported them. */
	FAcWorldStackName FindStackName(int64 Iid) const;
	/** #2301: a quantity prompt names the stack Iid (0: none): the world-name query asks about it first. */
	void WantStackName(int64 Iid);
	/**
	 * #5403: the pointer rests on a retail item slot holding Iid (0: none). The world-name query asks about known
	 * stacks and vendor stock, whose displayed stack size is independent of catalog availability.
	 */
	void NoteRetailSlotHovered(int64 Iid);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory|Transfer")
	bool GiveItemToSelectedTarget(int64 Iid, int32 Quantity,
		bool bForceProtected = false, bool bConfirmed = false);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory|Transfer")
	bool DropItem(int64 Iid, int32 Quantity,
		bool bForceProtected = false, bool bConfirmed = false);
	FAcUiInventoryTransferDecision EvaluateTransferRequest(
		const FAcUiInventoryTransferRequest& Request) const;
	bool SubmitTransferRequest(const FAcUiInventoryTransferRequest& Request);
	/** The selection when it can be offered an item, else 0 (#10470: an item or a door selected is nobody to give to). */
	int64 GetSelectedGiveTargetIid() const;
	/** #9506: the player's input while a gamepad is what they play with, else null. */
	UAcBridgeInput* GetGamepadInUse() const;
	/** #9506: the selection when a gamepad offers it as someone to give to, else 0. */
	int64 GetGamepadGiveTarget() const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool TakeItemPreferred(int64 Iid);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool TakeItemExact(int64 Iid, int64 ContainerIid, int32 Ordinal);
	bool CanTakeItemExactToSelectedContainer() const;
	bool TakeItemExactToSelectedContainer(int64 Iid);
	/** The side pack Original View's Inventory has open, where a pick-up goes first (retail's open container); 0 otherwise. */
	uint32 FindOriginalViewOpenPack() const;
	/**
	 * ADR 0017 s17 (amended 2026-09-27, 2026-09-29): an owned item goes into any open external container
	 * that is not a housing hook (a hook takes Place), or into one of its packs (items only), as retail
	 * allows; the server decides the rest. DestinationIid 0 is the container itself.
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool CanStoreItem(int64 Iid, int64 DestinationIid = 0) const;
	/** A housing hook's one item: an owned, unworn item that is not a pack, while the hook holds nothing. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") bool CanPlaceItemOnHook(int64 Iid) const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool PlaceItemOnHook(int64 Iid);
	/** Quantity 0 stores the whole item; a smaller positive amount splits directly into the destination. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory")
	bool StoreItemInExternalContainer(int64 Iid, int64 DestinationIid = 0, int32 Quantity = 0);
	/** Iid is where a store may go: the open container (not a hook) or a pack directly inside it (#1800). */
	bool IsExternalStoreDestination(int64 Iid) const;
	/** The open external container is a housing hook (it takes Place, and one item). */
	bool IsExternalHookOpen() const;
	/** The open external container (complete, not closing): its root, or 0. */
	int64 GetOpenExternalRootIid() const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool CloseExternalContainer();
	/** #10610: open a world container on native without changing the player's target selection. */
	bool OpenExternalContainerWithoutSelect(int64 ContainerIid);
	/** #10610: true while a player-owned inventory workflow (Loot All, Bulk Move, Compaction, Vendor, Target Mode) runs. */
	bool IsPlayerWorkflowBusy() const;
	/**
	 * ADR 0046 P3-15: the loot window's close (its frame's close, Escape). While Loot All runs it
	 * stops first and, when a Take is still in flight, the close goes once that Take settles.
	 */
	EAcExternalCloseRequest RequestExternalContainerClose();
	/** #9506: looting with a gamepad (the presses waiting their turn, the close with the last item). */
	FAcGamepadLoot& GetGamepadLoot() { return GamepadLoot; }
	const FAcGamepadLoot& GetGamepadLoot() const { return GamepadLoot; }
	/** A close is waiting for Loot All's last Take (the footer says so). */
	bool IsExternalCloseDeferred() const { return bCloseExternalAfterLootAll; }
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool StartLootAll();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") void CancelLootAll();
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") FAcInventoryLootAllStatus GetLootAllStatus() const { return LootAll.Status; }
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool PreviewCompaction(int64 ContainerIid, bool bExcludeFavorites = true);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool StartCompaction();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") void CancelCompaction();
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory") FAcInventoryCompactionStatus GetCompactionStatus() const { return Compaction.Status; }
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory")
	bool PreviewBulkMove(const TArray<int64>& SelectedIids, int64 DestinationIid);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") bool StartBulkMove();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory") void CancelBulkMove();
	UFUNCTION(BlueprintPure, Category = "Mattekar|Inventory")
	FAcInventoryBulkMoveStatus GetBulkMoveStatus() const { return BulkMove.Status; }
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor")
	int32 StageVendorSellSelection(const TArray<int64>& SelectedIids);
	/** StageVendorSellSelection(SelectedIids) would stage at least one of them now (a drag's verdict). */
	bool CanStageVendorSellSelection(const TArray<int64>& SelectedIids) const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") bool StageVendorBuy(
		int64 Iid, int64 Quantity = 0);
	/** An item dropped on a vendor in the world: onto its sell list, opening the vendor first when it is not. */
	void SellDroppedItem(int64 VendorIid, int64 Iid);
	/** Local native command, applied after this domain's inventory and vendor snapshots. */
	void QueueComponentRestock(TSharedPtr<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe> Request);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") bool StageVendorSell(
		int64 Iid, int64 Quantity = 0);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") bool AdjustVendorStage(
		int64 Iid, bool bSell, int64 Quantity);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") bool UnstageVendorItem(
		int64 Iid, bool bSell);
	void RemoveRetailVendorLine(int64 Iid, bool bSell);
	bool HandleRetailStagedVendorShortcut(int64 Iid, bool bPickUp) const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor") void ClearVendorStage();
	void ClearVendorSide(bool bSell, const TArray<int64>& RetailLines);
	void BuyVendorItemNow(int64 Iid, int64 Quantity);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Vendor")
	bool CommitVendorTransaction(bool bConfirmed = false);
	UFUNCTION(BlueprintPure, Category = "Mattekar|Vendor")
	FAcVendorTransactionStatus GetVendorTransactionStatus() const { return Vendor.Status; }
	/**
	 * #5403: retail's vendor buttons on Original View's host (re/wire/ui-vendor.md): send one list (Buy All, Sell All)
	 * or one staged line of it (Buy Item, Sell Item; OnlyIid), as retail does: at once, with no question. The other
	 * list and lines stay staged.
	 */
	bool CommitVendorLines(EAcVendorCommitSides Sides, int64 OnlyIid = 0);
	/** Answer the commit's pending confirmation no (Escape); false when none was asked. */
	bool CancelVendorConfirmation();
	/** The commit running now, or the last one: a new commit counts on from it. */
	uint64 GetVendorCommitSerial() const { return Vendor.CommitSerial; }
	/** Part of a stack is being split off for the sell list; the commit waits for it (#1968). */
	bool IsVendorSplitSalePending() const { return Vendor.SplitSale.IsActive() || NativeVendorSplitSourceId != 0; }
	/**
	 * ADR 0017 s19 (P3-18a): end the vendor session through the client, as retail's close does (the
	 * Vendor window's close, Escape, ac_ui close). Nothing goes to the server. A close that cannot go
	 * yet (another request holds the game's one request slot) goes as soon as it can; while a trade
	 * runs the session cannot end (Blocked).
	 */
	EAcVendorCloseRequest RequestVendorClose();
	/** A close of the open vendor session is waiting or on its way. */
	bool IsVendorClosePending() const { return VendorClose.IsActive(); }
	EAcInventorySort GetViewSort(EAcInventoryView View) const;
	EAcInventoryFilter GetViewFilter(EAcInventoryView View) const;
	bool GetViewListStyle(EAcInventoryView View) const;
	int32 GetViewIconSize(EAcInventoryView View) const;
	/**
	 * #7752: the shared item-grid icon size (Small 32, Medium 48, Large 64) used by the Inventory, loot window,
	 * Salvage, Trade and Housing. Resolved from the layout profile's `panels.Inventory.options.icon_size` (with
	 * fallback from legacy `presentation-v1.json` until edited or reset in the profile), or a tooling override.
	 */
	int32 GetItemIconSize() const;
	/** Set and persist the shared item-grid icon size (in the layout profile when active, else legacy preferences). */
	void SetItemIconSize(int32 Size);
	/** Session-only tooling pose (0 Small, 1 Medium, 2 Large, anything else clears); never saved. Returns active size. */
	int32 SetToolingItemIconSize(int32 Index);
	EAcInventoryView GetSelectedView() const { return SelectedView; }
	void SetSelectedView(EAcInventoryView View);
	/**
	 * ADR 0046 P3-14: the Items tab shows every pack as one (the one-bag view) rather than a pack
	 * at a time. A setting of the window, saved with the view preferences ("one_bag"); a file
	 * without the field reads it from a saved one-bag view.
	 */
	bool IsOneBag() const { return bOneBag; }
	void SetOneBag(bool bInOneBag);
	/**
	 * ADR 0046 P3-20c: the paper-doll band above the grid is open (the default) or collapsed. The player's
	 * choice, per character, saved with the view preferences ("equipment_open"; a file without it: open).
	 */
	bool IsEquipmentOpen() const { return bEquipmentOpen; }
	void SetEquipmentOpen(bool bInEquipmentOpen);
	/**
	 * #2914, retail's Slots option on the paper doll: the doll shows explicit armour places instead of its figure.
	 * Kept per character ("doll_slots"); off (the figure) by default, as retail's.
	 */
	bool AreDollSlotsShown() const { return bDollSlotsShown; }
	void SetDollSlotsShown(bool bInDollSlotsShown);
	/**
	 * ADR 0046 P3-23: while the salvage window is open, the grid dims items of another material than the
	 * staged one (with Salvage Multiple off) and items that can't be salvaged. The player's choices in
	 * that window's options, per character, saved with the view preferences ("salvage_dim_other_materials",
	 * "salvage_dim_unsalvageable"; a file without them: on).
	 */
	bool IsSalvageDimOtherMaterials() const { return bSalvageDimOtherMaterials; }
	void SetSalvageDimOtherMaterials(bool bInDim);
	bool IsSalvageDimUnsalvageable() const { return bSalvageDimUnsalvageable; }
	void SetSalvageDimUnsalvageable(bool bInDim);
	/** The salvage session whose rule dims the grid (the Crafting domain registers itself); null: none. */
	void SetSalvageSource(UAcCraftingDomain* InSource);
	UAcCraftingDomain* GetSalvageSource() const;
	void SetViewPreferences(EAcInventoryView View, EAcInventorySort Sort,
		EAcInventoryFilter Filter, bool bListStyle, int32 IconSize);
	bool IsInventoryPresent() const { return InventoryWidget != nullptr; }
	UAcInventoryWidget* GetInventoryWidget() const { return InventoryWidget; }
	UAcExternalContainerWidget* GetExternalContainerWidget() const { return ExternalContainerWidget; }
	UAcVendorWidget* GetVendorWidget() const { return VendorWidget; }
	bool IsInventoryVisible() const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory")
	void SetInventoryVisible(bool bVisible);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Inventory")
	void ToggleInventory();
	FString GetResolvedInventoryClassPath() const;
#if WITH_DEV_AUTOMATION_TESTS
	void ConfigurePresentationScopeForTesting(const FString& Scope, uint32 WriterPid = 0u);
	FString GetPresentationScopeForTesting() const { return PresentationScope; }
	bool ArePresentationPreferencesWritableForTesting() const { return bPreferencesWritable; }
	/**
	 * A domain with no bridge for a window test: its model (filled by the test, as snapshots
	 * would), a UI model with nothing selected, Widget as its Inventory, and the Inventory's
	 * window hooks on WindowManager.
	 */
	void ConnectForTesting(UAcUiWindowManager& WindowManager, UAcInventoryWidget& Widget);
	/** Tests: bind or detach the window manager whose layout profile carries `Inventory.options.icon_size`. */
	void BindLayoutWindowManagerForTesting(UAcUiWindowManager* WindowManager);
#endif

private:
	friend struct FAcInventoryDomainTestAccess;
	friend class UAcUiInventoryModel;
	// TickDomain per-phase helpers (ADR 0017). Pure decomposition of the frame tick:
	// each runs in sequence and operates on the domain's own state; Reader/Writer are
	// the only per-tick locals, threaded in as pointers (as IngestItemDetails already is).
	void TickPresentationScope(const FAcFrameContextV2& Ctx);
	void TickPlayerDeath(const FAcFrameContextV2& Ctx);
	void TickInventoryLifecycle(const FAcFrameContextV2& Ctx);
	void TickIconRefresh();
	/**
	 * #5403: the world-name query's hovered stack follows the hovered retail slot's item (RetailHoveredIid): it is asked
	 * about while it is a stack of more than one. bForce sets it even when it has not changed (a new hover).
	 */
	void SyncRetailHoveredStack(bool bForce);
	void TickOperationResults(class FAcBridgeInputWriter* Writer);
	void TickOperationSubmission();
	void TickExternalContainerSnapshot(class FAcBridgeReader* Reader);
	void TickVendorSnapshot(class FAcBridgeReader* Reader);
	void TickInventorySnapshot(class FAcBridgeReader* Reader);
	/** #2679: read the v135 item cooldowns and announce a change. */
	void TickItemCooldowns(class FAcBridgeReader* Reader);
	/** Hold Next as the item cooldowns and announce it when it differs from what was held. */
	void SetItemCooldowns(FAcItemCooldownsState&& Next);
	/** A vendor snapshot TickVendorSnapshot accepted, into the model. */
	void ApplyVendorView(const FAcUiVendor& View, TArray<FAcUiVendorItem>&& Items);
	UAcBridgeInput* GetNativeVendorInput() const;
	bool ReadNativeVendorStage(const FAcUiVendor& View, FAcNativeVendorStageView& InOut) const;
	void RefreshNativeVendorStage();
	void AdoptNativeVendorStage(const FAcNativeVendorStageView& Stage);
	bool EditNativeVendorStage(EAcNativeVendorStageEdit Kind, int64 Iid = 0, bool bSell = false,
		int64 Quantity = 0, uint32 SplitSlot = 0);
	uint64 SendNativeVendorStageEdit(FAcNativeVendorStageEdit& InOutEdit);
	bool StageNativeVendorItem(int64 Iid, bool bSell, int64 Quantity);
	/** After a sale, the purchase once the model holds the vendor and inventory the sale left. */
	void TickVendorFollowUp();
	// bOneWindow: build at most one missing window (the entry tick's turn, AcEntryWidgetBuilds); else every one.
	void EnsureInventory(bool bOneWindow = false);
	// An open or toggle that arrives before the entry tick built the windows builds them now (#8357).
	void EnsureInventoryOnDemand();
	void TeardownInventory();
	void HandleToggleKey();
	/** Player's requested Interface Art rendition (drives per-icon Restored resolution). */
	uint8 GetRequestedInterfaceArtRendition() const;
	/** After an icon request marked IconDid pending: keep its Handle there for the callback to remove, unless
	 *  the callback already ran inside the request and removed the mark (no delegate delay) or no load started. */
	static void KeepPendingLoad(
		TMap<uint32, TSharedPtr<FStreamableHandle>>& PendingLoads, uint32 IconDid, TSharedPtr<FStreamableHandle> Handle);
	void HandleIconLoaded(uint32 IconDid);
	/** ResolveItemIcon's resolution itself; ResolveItemIcon adds the bookkeeping of AwaitingBuildIcons. */
	UTexture2D* ResolveItemIconArt(uint32 IconDid, bool bRequired);
	/** Refresh the inventory/container/vendor icon widgets and announce OnItemIconsChanged (cooked async
	 *  completion, runtime item-icon residency changes, a provider change). With ChangedIcons, the
	 *  Inventory re-resolves only the slots that draw one of them (#3560). */
	void RefreshItemIconWidgets(const TSet<uint32>* ChangedIcons = nullptr);
	/**
	 * #3483: ask for the icons of every item the player carries (in every pack, and worn), so a pack opened
	 * for the first time shows its art at once instead of popping it in. The DIDs are gathered again when a
	 * new inventory snapshot lands or the icon provider changes; those not resident yet are asked for again
	 * when bRetryPending (a runtime build committed, a failed load's retry came due). At most
	 * PrewarmResolvesPerFrame are asked for in a frame; the rest wait for the next.
	 */
	void PrewarmCarriedItemIcons(bool bRetryPending);
	/** #3504: ask for the art of the ground object the world tooltip names, once per object and icon. */
	void WarmHoveredGroundObjectArt();
	/** #3490: Iid as a world drag carries it, when it lies on the ground and the world tooltip has named its type. */
	bool FindNamedGroundObject(uint32 Iid, FAcUiInventoryItem& OutObject) const;
	/** Drain the v60 item-detail channel. TickDomain calls this BEFORE the
	 *  TickInventorySnapshot phase, whose own early return (on no new inventory read)
	 *  would otherwise strand appraisals: appraising does not change inventory
	 *  generation, so reading it after would mean details never arrive in the common
	 *  case. */
	void IngestItemDetails(class FAcBridgeReader* Reader);
	/** ADR 0046 P3-14b: feed the background appraisal queue and send what it picks (v98 channel). */
	void TickBackgroundAppraisal(class FAcBridgeInputWriter* Writer, const struct FAcFrameContextV2& Ctx);
	/** Anything the background appraisal must wait for: an operation, a workflow, an Inspect. */
	bool IsInventoryWorkPending() const;
	/** #7488: inventory work has pended past OperationPendingHoldLimitSeconds with no new request (logs it once). */
	bool HasInventoryWorkOverrun(double Now);
	/** #7488: keeps what held the background queue this tick, and logs a long hold of a hovered item. */
	void NoteBackgroundAppraisalHold(EAcBackgroundAppraisalHold Hold, double Now);
	/**
	 * A window that shows items' detail is on screen (open, and not hidden with the HUD): the Inventory, the Vendor,
	 * the loot window or the Trade window. Only
	 * then does a hover count, and (#4783) only then does the background appraisal sweep owned items.
	 */
	bool IsItemWindowShown() const;
	double GetWorldSeconds() const;
	void ClearPendingDetail(EAcUiInventoryDetailState State, int32 ErrorCode);
	void ResetPresentationPreferencesToDefaults();
	void BindLayoutWindowManager(UAcUiWindowManager* WindowManager);
	void HandleLayoutProfilePushed();
	void NotifyItemIconSizeIfChanged();
	void RefreshPresentationPreferenceScope(double NowSeconds, uint32 PlayerGuid);
	void DeactivatePresentationPreferenceScope();
	void LoadPresentationPreferences();
	void SavePresentationPreferences();
	void RebuildCompactionPlan();
	void SubmitNextCompactionStep();
	void HandleCompactionResult(const FAcUiInventoryOperationResult& Result);
	void StopCompaction(EAcInventoryCompactionState State, const FString& Message);
	void RebuildBulkMovePlan();
	/** The bulk move's destination capacity: a pack's, the main pack's, or the open external container's (0: none). */
	int32 BulkMoveDestinationCapacity(int64 DestinationIid, bool bExternal) const;
	void SubmitNextBulkMoveStep();
	void HandleBulkMoveResult(const FAcUiInventoryOperationResult& Result);
	/** The snapshots a bulk step waits for have arrived: the inventory's, and for a store the container's too. */
	bool IsBulkMoveReconciled() const;
	/** Continue (or settle) a bulk move waiting on its snapshots; run every snapshot tick. */
	void AdvanceBulkMoveAfterSnapshots();
	/** A bulk store's container is still the one open (same root and session). */
	bool IsBulkStoreDestinationOpen() const;
	void StopBulkMove(EAcInventoryBulkMoveState State, const FString& Message);
	void SubmitNextLootAllItem();
	void HandleLootAllResult(const FAcUiInventoryOperationResult& Result);
	bool SubmitVendorSide(bool bSell);
	bool CommitVendor(bool bConfirmed, EAcVendorCommitSides Sides, int64 OnlyIid);
	/** The model, vendor and trade let a sale be staged now (StageVendorSellSelection's gates). */
	bool CanStageVendorSellNow() const;
	/**
	 * Sell Quantity of Iid's larger stack: split that many off to stage as a stack of their own
	 * (Vendor.SplitSale); false, the footer saying why, when the split cannot go.
	 */
	bool BeginVendorSplitSale(int64 Iid, int64 Quantity, bool bReplacesStaged);
	void HandleVendorSplitResult(const FAcUiInventoryOperationResult& Result);
	/** #2290: a ground split the game refused says why through Notifications (unless the game said it). */
	void HandleGroundSplitResult(const FAcUiInventoryOperationResult& Result);
	/** After the snapshots: stage the split-off stack once it shows, or give up on it after a wait. */
	void TickVendorSplitSale();
	void StopVendorSplitSale(const FText& Message);
	void HandleVendorTransactionResult(const FAcUiInventoryOperationResult& Result);
	/**
	 * A sale nobody reported on, settled from the pack and the purse: true when it landed whole (the
	 * success path goes on) or partly (the transaction stopped, saying what sold); false to report it unknown.
	 */
	bool ReconcileVendorSale();
	/** A vendor commit step's end: the next step, the trade's summary, or what went wrong. */
	void FinishVendorStep(const FAcUiInventoryOperationResult& Result);
	void StopVendorTransaction(EAcVendorTransactionState State, const FString& Message);
	/** The Vendor window's Close hook (AcInventoryDomainPresentationVendor.cpp). */
	void RegisterVendorWindowHooks(UAcUiWindowManager& WindowManager);
	/** Send the close VendorClose holds; false when it cannot go now. */
	bool SubmitVendorClose();
	/** After the snapshots: send a close that waits, drop one whose session ended, end a session's status. */
	void TickVendorClose();
	void HandleVendorCloseResult(const FAcUiInventoryOperationResult& Result);
	void AdvanceLootAllAfterSnapshots();
	void RequestLootAllStop(const FString& Message, EAcInventoryLootAllStop Reason);
	void StopLootAll(EAcInventoryLootAllState State, const FString& Message,
		EAcInventoryLootAllStop Reason, int32 Error = 0);
	/** Send a close Loot All deferred once it has stopped and nothing is in flight (end of TickDomain). */
	void TickDeferredExternalClose();
	void ClearDeferredExternalClose();
	bool SubmitOperation(uint32 Action, int64 SourceIid, int64 TargetIid,
		int64 DestinationIid, uint32 OrdinalOrWieldLocation, uint32 Quantity, bool bMergeFromGround = false);
	TSubclassOf<UAcInventoryWidget> ResolveInventoryClass();
	UFUNCTION() void HandleAppraisal(const FAcUiAppraisal& Appraisal);
	UFUNCTION() void HandleCombatHit(const FAcUiCombatHit& Hit);

	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|UI")
	TSoftClassPtr<UAcInventoryWidget> InventoryWidgetClass;
	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	/** Automation tests stand these in for the subsystem's (FAcInventoryDomainTestAccess). */
	UPROPERTY(Transient) TObjectPtr<UAcMagicDomain> MagicDomainForTesting = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcBridgeInput> InputForTesting = nullptr;
	TFunction<bool(int64 TargetIid)> GiveTargetForTesting;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterDomain> CharacterDomainForTesting = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcHousingDomain> HousingDomainForTesting = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcWorldTooltipDomain> WorldTooltipForTesting = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSettingsModel> SettingsModelForTesting = nullptr;
	/** Tests: ExamineItem's and SelectOtherItem's client commands go here as (verb, iid) instead of the UI model. */
	TFunction<void(uint32 Verb, uint32 Iid)> ObjectCommandSinkForTesting;
	/** The client's object command (select or examine), or the test's sink. */
	void SendClientObjectCommand(uint32 Verb, int64 Iid);
	UAcMagicDomain* FindMagicDomain() const;
	UAcCharacterDomain* FindCharacterDomain() const;
	/** #2301: the world tooltip, whose name query names a stack in the plural (the subsystem's, or a test's). */
	UAcWorldTooltipDomain* FindWorldTooltipDomain() const;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> Model;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> UiModel;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryWidget> InventoryWidget;
	/** Each view keeps its own open Inventory (#5387): the other view's, kept while this one shows. */
	bool bInventoryRetailHosted = false;
	bool bMattekarInventoryOpen = false;
	/** In world with the inventory enabled: the windows belong to this session, built by the tick or on demand. */
	bool bInventoryWindowsWanted = false;
	bool bRetailInventoryOpen = false;
	uint32 VitalsPlayerGuid = 0u;
	bool bPlayerWasAlive = false;
	UPROPERTY(Transient) TObjectPtr<UAcTargetedUseDomain> TargetedUse = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInscriptionDomain> Inscription = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcExternalContainerWidget> ExternalContainerWidget;
	UPROPERTY(Transient) TObjectPtr<UAcVendorWidget> VendorWidget;
	UPROPERTY(Transient) TSubclassOf<UAcInventoryWidget> ResolvedInventoryClass;
	UPROPERTY(Transient) TMap<uint32, TObjectPtr<UTexture2D>> LoadedIcons;
	TMap<uint32, FSoftObjectPath> IconPaths;
	TMap<uint32, TSharedPtr<FStreamableHandle>> PendingIconLoads;
	TPimplPtr<FStreamableManager> IconStreamableManager; // pimpl: the header only forward-declares it
	TSet<uint32> LoggedMissingIcons;
	TSet<uint32> RequiredIconLoads;
	FAcIconLoadFailures FailedIconLoads;
	// ADR 0027 P3: the icon caches above are keyed by DID only, so a change in the resolved
	// provider would otherwise return a stale texture. Two things change the resolved
	// provider without touching a DID: the REQUESTED Interface Art rendition (Classic <->
	// Restored), and a CATALOG EPOCH bump (a catalog/Local-set replacement can swap the
	// provider with the rendition unchanged). Track both and drop the DID-keyed caches when
	// either changes. 0xFF / -1 = unset.
	uint8 LastResolvedInterfaceArtRendition = 0xFFu;
	int64 LastResolvedIconCatalogEpoch = -1;
	FSimpleMulticastDelegate ItemIconsChanged;
	FSimpleMulticastDelegate ItemIconSizeChanged;
	FAcItemCooldownsState ItemCooldowns;
	uint32 LastItemCooldownsSeq = ~0u;
	FSimpleMulticastDelegate ItemCooldownsChanged;
	/** #8221: what GetLootTier answered for an item, and what it answered from, so a change can be told apart. */
	struct FLootTierEntry
	{
		int64 UiEffects = 0;
		bool bContainer = false;
		EAcUiLootTier Tier{};
	};
	/** Re-resolves the answered tiers when the option, the details or the spell catalog changed; says so if any moved. */
	void TickLootTiers();
	mutable TMap<int64, FLootTierEntry> LootTiers;
	static constexpr int32 MaxLootTierEntries = 4096;
	bool bLootTiersOn = false;
	uint64 LootTiersDetailRevision = 0;
	int64 LootTiersMagicGeneration = -1;
	int32 LootTiersMagicSpellCount = -1;
	FSimpleMulticastDelegate LootTiersChanged;
	/** ADR 0033 P3 Interface Art: last-observed runtime item-icon residency generation; a change means
	 *  a runtime icon build committed, so the icon widgets re-resolve to pick it up. */
	uint64 LastRuntimeItemIconGeneration = 0u;
	/** #3560: icons last resolved while a runtime build for them was pending. A commit re-resolves only those whose
	 *  build has settled since: re-resolving every slot on each commit made a full pack's frames, and so its builds,
	 *  crawl (two commits a frame, every slot's art and tooltip re-applied each time). */
	TSet<uint32> AwaitingBuildIcons;
	/** ADR 0027 P3: last-observed icon-provider signature (requested Interface Art rendition +
	 *  catalog epoch). A change swaps the resolved provider without any DID changing, so the open
	 *  icon widgets are refreshed to re-resolve rather than linger on the previous provider.
	 *  0xFF / -1 = unset. */
	uint8 LastObservedInterfaceArtRendition = 0xFFu;
	int64 LastObservedIconCatalogEpoch = -1;
	/** #3483: the carried items' icon DIDs not resident yet, and those still to ask for in the frames ahead. */
	TSet<uint32> PrewarmPendingIcons;
	TArray<uint32> PrewarmQueue;
	/** #3504: the ground object (and its icon) whose art was last asked for (0: none). */
	uint32 WarmedGroundObjectIid = 0u;
	int64 WarmedGroundObjectIconDid = 0;
	/** The inventory snapshot and icon-provider signature they were gathered for (-1 / 0xFF: none yet). */
	int64 PrewarmedPlayerEpoch = -1;
	int64 PrewarmedGeneration = -1;
	uint8 PrewarmedInterfaceArtRendition = 0xFFu;
	int64 PrewarmedIconCatalogEpoch = -1;
	static constexpr int32 PrewarmResolvesPerFrame = 64;
	int64 PendingDetailIid = 0;
	uint32 PendingDetailEpoch = 0u;
	double PendingDetailDeadline = 0.0;
	double PendingDetailRequestedAt = 0.0;
	bool bPendingDetailAwaitingSend = false;
	// ADR 0017 P9b1: the detail generation observed when the request was submitted.
	// Correlating on iid + epoch alone is not enough -- an older queued or unsolicited
	// record for the same IID would satisfy it and wrongly complete a fresh request.
	uint32 PendingDetailBaselineGeneration = 0u;
	uint32 LastItemDetailSeq = ~0u;
	uint64 ItemDetailOverflowCount = 0u;
	FAcBackgroundAppraisalQueue BackgroundAppraisal;
	/** #9827: platform time when the currently awaiting-send background appraisal was queued into the native pacer. */
	double BackgroundAppraisalQueuedPlatformSeconds = 0.0;
	/** #5403: the item the hovered retail slot holds (0: none), and the stack the name query was last told about. */
	int64 RetailHoveredIid = 0;
	uint32 RetailHoveredStackWant = 0u;
	/** The player epoch the background queue's state belongs to. */
	uint32 BackgroundAppraisalEpoch = 0u;
	/** #7488: what held the background queue on the last tick, and since when (world seconds), for the log and tooltip. */
	EAcBackgroundAppraisalHold BackgroundAppraisalHold = EAcBackgroundAppraisalHold::None;
	double BackgroundAppraisalHoldSinceSeconds = 0.0;
	bool bBackgroundAppraisalLongHoldLogged = false;
	/**
	 * #7488: since when (world seconds, 0: none) inventory work has been pending with no new request, the request
	 * it was pending on, and whether its overrun was logged.
	 */
	double InventoryWorkPendingSinceSeconds = 0.0;
	int64 InventoryWorkPendingRequestId = 0;
	bool bInventoryWorkOverrunLogged = false;
	uint32 LastInventorySeq = ~0u;
	FAcInventoryBurdenState LastInventoryBurden;
	uint32 LastExternalSeq = ~0u;
	uint32 LastVendorSeq = ~0u;
	uint32 LastPresentedExternalSession = 0u;
	uint32 LastExternalBridgeEpoch = 0u;
	uint32 LastExternalPlayerEpoch = 0u;
	uint64 LastExternalGeneration = 0u;
	uint32 LastExternalSessionGeneration = 0u;
	uint32 LastExternalRootIid = 0u;
	bool bLastExternalTerminal = false;
	uint32 LastVendorBridgeEpoch = 0u;
	uint32 LastVendorPlayerEpoch = 0u;
	uint64 LastVendorGeneration = 0u;
	uint32 LastVendorSessionGeneration = 0u;
	bool bLastVendorTerminal = false;
	uint32 LastResultSeq = 0u;
	uint32 LastResultFlags = 0u;
	uint32 NextRequestCounter = 1u;
	/** #2290: the part-of-a-stack take in flight (0: none), whose refusal HandleGroundSplitResult says. */
	uint64 GroundSplitRequestId = 0u;
	/** #5403: the stack the toolbar's split is for (0: none) and the split. */
	int64 StackSplitIid = 0;
	int32 StackSplitQuantity = 0;
	EAcInventorySort ViewSorts[3] = {EAcInventorySort::Physical,
		EAcInventorySort::Manual, EAcInventorySort::Physical};
	EAcInventoryFilter ViewFilters[3] = {EAcInventoryFilter::All,
		EAcInventoryFilter::All, EAcInventoryFilter::All};
	bool ViewListStyles[3] = {false, false, true};
	int32 ViewIconSizes[3] = {48, 48, 48};
	TWeakObjectPtr<UAcUiWindowManager> LayoutWindowManager;
	FDelegateHandle LayoutPushedHandle;
	/** #7752: session-only tooling icon size (0: none), layout-profile icon size (0: absent), and reset tracking. */
	int32 ToolingItemIconSize = 0;
	int32 ProfileItemIconSize = 0;
	bool bProfileIconSizeReset = false;
	uint32 LastLayoutProfileGid = 0u;
	int32 LastLayoutProfileGeneration = INDEX_NONE;
	int32 LastBroadcastItemIconSize = 48;
	EAcInventoryView SelectedView = EAcInventoryView::PhysicalBags;
	bool bOneBag = false;
	bool bEquipmentOpen = true;
	bool bDollSlotsShown = false;
	bool bSalvageDimOtherMaterials = true;
	bool bSalvageDimUnsalvageable = true;
	TWeakObjectPtr<UAcCraftingDomain> SalvageSource;
	FString PresentationScope;
	FString LastPresentationScopeDiagnostic;
	uint32 PresentationScopeWriterPid = 0u;
	uint32 ActivePresentationPlayerGuid = 0u;
	double NextPresentationScopeResolveSeconds = 0.0;
	bool bPreferencesWritable = false;
	bool bPresentationPreferencesLoadFailed = false;
	bool bPresentationSaveDeferred = false;
	FAcInventoryCompactionBehavior Compaction;
	FAcInventoryBulkMoveBehavior BulkMove;
	FAcInventoryLootAllBehavior LootAll;
	FAcGamepadLoot GamepadLoot;
	FAcInventoryVendorBehavior Vendor;
	uint64 NativeVendorStageRevision = 0;
	uint32 NativeVendorSplitSourceId = 0;
	bool bNativeVendorSplitNotice = false;
	TArray<TSharedPtr<const AcCore::FComponentRestockRequest, ESPMode::ThreadSafe>> ComponentRestocks;
	void ApplyComponentRestocks();
	FAcInventoryVendorCloseIntent VendorClose;
	FAcInventoryVendorDrop VendorDrop;
	void TickVendorDrop();
	/** The player closed the container while Loot All's Take was in flight (DeferredCloseSession's). */
	bool bCloseExternalAfterLootAll = false;
	int32 DeferredCloseSession = 0;
	/** Once Loot All has stopped, the deferred close is retried until it goes or this time passes. */
	double DeferredCloseDeadline = 0.0;
	bool bInventoryClassResolved = false;
#if WITH_DEV_AUTOMATION_TESTS
	/** A window test's stand-in for the bridge's operation mailbox (SubmitOperation sends here). */
	TFunction<bool(const struct FAcInventoryOperationRequest&)> OperationSinkForTesting;
	/** A test's stand-in for the native session's vendor request: a commit takes the native path and sends here. */
	TFunction<bool(const struct FAcInventoryOperationRequest&, uint64 StageRevision)> NativeVendorSinkForTesting;
	/** A test's stand-in for the settings domain's option request (RequestGameplayOption goes here). */
	TFunction<bool(FName, bool)> GameplayOptionSinkForTesting;
#endif
};
