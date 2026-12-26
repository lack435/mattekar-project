#pragma once

#include "AcBridgeReaderTypes.h"
#include "AcDomain.h"
#include "Kit/AcUiKitTypes.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "AcTradeDomain.generated.h"

class UAcBridgeSubsystem;
class UAcInventoryDomain;
class UAcNotificationsDomain;
class UAcTradeWidget;
class UAcUiWindowManager;
struct FAcUiInventoryItem;
struct FAcNativeSessionUpdate;

/**
 * #3019 (protocol v144): secure trade. Retail's ClientTradeSystem holds the trade and the server opens it with no
 * question first (re/offsets/trade.md); the hidden client stays authoritative and the bridge publishes the session
 * (AcTradeSession). This domain puts the trade on the Inventory's model (UAcUiInventoryModel::ReplaceTrade, so a
 * partner's items are appraised on hover as a chest's), shows the Trade window (UAcTradeWidget) beside the
 * Inventory while a trade is open in world, and sends the player's requests through the trade request
 * (FAcBridgeInputWriter::SubmitTradeRequest): open a trade with a player (the target frame), add an item (a drop on
 * the window, an Inventory double-click), accept, withdraw the acceptance, clear both lists (retail's only way to
 * take something back) and close (the window's close, Escape, ac_ui).
 *
 * One request is in flight at a time; the rest wait in order. Every change shows when the server's echo reaches the
 * session, never before, as in retail's window. A refusal is said in the window's footer while it shows, else
 * centre-screen; a trade that completes (both accepted, then the lists emptied) says "Trade complete." in the footer.
 *
 * A trade the other side or the server ends leaves the window up, empty, saying so, as retail's does: a player
 * dragging an item at it as it vanished would drop the item on the ground for the other player to take. A drop on it
 * then is refused and kept. Only the player's own close (the frame, Escape, ac_ui) hides it, at once.
 *
 * Registered after the Inventory domain, whose model and window it uses, and after Notifications.
 */
UCLASS()
class ACBRIDGE_API UAcTradeDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** The window's close, Escape and ac_ui all close it through here (the registry's Trade row is close-only). */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);

	/** A trade is open, in world. */
	bool IsTradeOpen() const;
	/** The Trade window shows: a trade opened in world and the player has not closed its window since. */
	bool IsWindowShown() const;
	/** The Trade window is on screen: shown, and not hidden with the HUD (#4783: the background appraisal reads it). */
	bool IsWindowEffectivelyShown() const;
	/** The partner's name, kept after the trade ends while its window shows. */
	const FString& GetPartnerName() const { return PartnerName; }
	/** The Inventory domain the window's items and drops go through. */
	UAcInventoryDomain* GetInventoryDomain() const { return InventoryDomain; }

	/**
	 * The target frame's Trade: ask the server to open a trade with PlayerIid. False, saying why centre-screen, when
	 * a trade is already open or trading is unavailable.
	 */
	bool RequestOpen(int64 PlayerIid);
	/**
	 * An item dropped on PlayerIid with "Drag item on player opens secure trade" on: added to the trade open with them,
	 * or to the one this asks for once it opens.
	 */
	void OfferDroppedItem(int64 PlayerIid, int64 Iid, bool bPackDrag);
	/** Whether Iid can go on your list now; OutReason says why not (a drag's verdict, the footer's line). */
	bool CanAdd(int64 Iid, FText& OutReason) const;
	/** Add these of your items (a drop, an Inventory double-click), in order; a refusal is said once, in the footer. */
	void AddItems(const TArray<int64>& Iids);
	/** A hosted Trade drop may carry part of a single stack. Pack contents stay whole. */
	void AddDraggedItems(const TArray<int64>& Iids, bool bPackDrag);
	/** Accept the trade as it stands; refused, saying why, while a list holds more than the window can show. */
	void Accept();
	/** A list holds more items than the bridge publishes: the window cannot show everything that is offered. */
	bool IsOverflowing() const { return IsTradeOpen() && (Session.bSelfOverflow || Session.bPartnerOverflow); }
	/** The most items a side's list holds: retail's limit in a native session, else what the bridge publishes. */
	int32 GetMaxItems() const;
	/** Take back your acceptance. */
	void WithdrawAcceptance();
	/** Clear both lists (retail's only way to take an item back). */
	void Clear();
	/** The player closes the window: it hides at once, ending the trade if one is open. False when neither shows. */
	bool Close();
	/** A request is on its way to the game (the footer's buttons wait for it). */
	bool IsBusy() const { return InFlight.IsSet() || !Pending.IsEmpty() || PartialOffer.IsSet(); }

	/** The window's own line: a refusal, or that the trade completed; empty for none. */
	const FText& GetStatus() const { return Status; }
	EAcUiTone GetStatusTone() const { return StatusTone; }

#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: no bridge; requests go to RequestSink (false: the bridge is busy). Window and Inventory may be null. */
	void ConnectForTesting(UAcTradeWidget* InWindow, UAcInventoryDomain* InInventory,
		UAcNotificationsDomain* InNotifications,
		TFunction<bool(uint32 BridgeEpoch, uint32 SessionGeneration, uint32 Operation, uint32 TargetIid,
			uint32& OutPublishSeq)> RequestSink,
		TFunction<uint32(uint64 RequestId)> SplitReader = {});
	/** Tests: one tick as the bridge's publication would drive it (null: unchanged since the last read). */
	void ApplyForTesting(const FAcTradeSessionState* InSession, bool bInWorldNow, float Dt = 0.0f);
#endif

private:
	struct FTradeRequest
	{
		uint32 Operation = AC_TRADE_OP_NONE;
		uint32 TargetIid = 0;
		/** The trade it was asked for: it is sent for that one, so the bridge refuses it for any other. */
		uint32 BridgeEpoch = 0;
		uint32 SessionGeneration = 0;
		/** The request's publish_seq once sent, and seconds since. */
		uint32 Seq = 0;
		float Seconds = 0.0f;
	};

	struct FPartialOffer
	{
		int64 RequestId = 0;
		int64 SourceIid = 0;
		int64 ContainerIid = 0;
		int64 WeenieClassId = 0;
		int32 SourceRemainder = 0;
		int32 Quantity = 0;
		float Elapsed = 0.0f;
		bool bSplitConfirmed = false;
	};

	/** The item a drop on a player offers once the trade it asked for opens. */
	struct FDroppedOffer
	{
		int64 PlayerIid = 0;
		int64 Iid = 0;
		bool bPackDrag = false;
		float Elapsed = 0.0f;
	};

	/** Take this tick's session, move the requests on and show the outcome. */
	void Advance(const FAcTradeSessionState* InSession, float Dt);
	void ApplySession(const FAcTradeSessionState& InSession);
	/** The trade as the window shows it, on the Inventory's model. */
	void PublishToModel();
	void AddPartialStack(const FAcUiInventoryItem& Item, int32 Quantity);
	void AdvancePartialOffer(float DeltaSeconds);
	const FAcNativeSessionUpdate* GetNativeSplitUpdate() const;
	uint32 FindSplitFragment(uint64 RequestId) const;
	void ReportPartialOffer(const FText& Text);
	void Queue(uint32 Operation, uint32 TargetIid = 0);
	/** Resolve the request in flight, send what is due. */
	void Pump(float Dt);
	bool Send(FTradeRequest& Request);
	void Resolve(const FTradeRequest& Request, uint32 Result, uint32 Refusal);
	/** A refusal in the player's words; empty when the game says it itself. */
	static FText RefusalText(uint32 Operation, uint32 Refusal);
	/** The window's line while it shows, else centre-screen (a warning). */
	void Say(const FText& Text, EAcUiTone Tone);
	void SetStatus(const FText& Text, EAcUiTone Tone);
	void RefreshWindow();
	void EnsureWindow();
	void TeardownWindow();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> InventoryDomain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcTradeWidget> Window = nullptr;

	FAcTradeSessionState Session;
	bool bHaveSession = false;
	bool bInWorld = false;
	uint32 LastSessionSeq = 0u;
	uint32 NativeRequestSequence = 0;
	/** Requests not yet sent, oldest first. */
	TArray<FTradeRequest> Pending;
	/** The request the bridge has not answered yet. */
	TOptional<FTradeRequest> InFlight;
	TOptional<FPartialOffer> PartialOffer;
	TOptional<FDroppedOffer> DroppedOffer;
	FText Status;
	EAcUiTone StatusTone = EAcUiTone::Normal;
	/** The player's own Clear was asked since both sides last accepted: an emptied trade then is not a completed one. */
	bool bOwnClearSinceAcceptance = false;
	/** The window shows (IsWindowShown): set by a trade opening, cleared only by the player's close or leaving. */
	bool bWindowWanted = false;
	/** The player closed the window of an open trade; it stays hidden while the trade reads open until the server
	 * closes it (a refused or unanswered close clears this and shows the window again). */
	bool bPlayerClosing = false;
	/** Seconds since that close; past GAcTradeCloseWaitSeconds with the trade still open, the window comes back. */
	float PlayerClosingSeconds = 0.0f;
	FString PartnerName;

	/** Tests own the window: the domain neither creates nor removes it. */
	bool bWindowInjected = false;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<bool(uint32, uint32, uint32, uint32, uint32&)> RequestSinkForTesting;
	TFunction<uint32(uint64)> SplitReaderForTesting;
#endif
};
