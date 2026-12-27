#pragma once

#include "Containers/Map.h"
#include "HAL/Platform.h"

class UAcUiInventoryModel;
struct FAcUiInventoryDetail;
struct FAcUiInventoryItem;

/** Why the background appraisal queue holds back (ADR 0046 P3-14b); None when it may send. */
enum class EAcBackgroundAppraisalHold : uint8
{
	None,
	/** An appraisal is on its way and not yet answered. */
	InFlight,
	IncompleteSnapshot,
	InputDisabled,
	/** An inventory operation, a workflow, or an explicit Inspect is pending. */
	OperationPending,
	/** The player issued a command moments ago. */
	PlayerCommand,
	/**
	 * An admin command (@setproperty, @delete, ...) acts on the server's last-appraised object, which a background
	 * appraisal would replace: the native session holds the queue for AdminTargetHoldSeconds after one, as the bridge
	 * does after an MCP appraise or command (AC_APPRAISAL_MCP_HOLD_MS). It holds the sweep and the world focus, which
	 * the player does not see happen. A hovered owned item with no appraisal still goes (#7349): the player is reading
	 * it, as after an @ciloot, and its tooltip shows nothing more until it is appraised. Its refreshes, the equipped
	 * items it would replace and a hovered vendor, container or trade row wait.
	 */
	AdminTarget,
	/** Too soon after the last background appraisal. */
	Pacing,
};

/** What the rest of the game is doing, sampled by the inventory domain each tick. */
struct FAcBackgroundAppraisalGate
{
	bool bSnapshotComplete = false;
	bool bInputDisabled = false;
	bool bOperationPending = false;
	double SecondsSincePlayerCommand = 1.0e9;
	double SecondsSinceAdminTargetUse = 1.0e9;
};

/** What the Inventory shows besides the hovered item: the items the queue takes next. */
struct FAcBackgroundAppraisalFocus
{
	int64 SelectedIid = 0;
	int64 OpenPackIid = 0;
	/**
	 * #4783: a window that shows owned items' detail is up (the Inventory, a vendor, a trade, an external
	 * container). Only then does the queue sweep owned items (the selected item, a vendor's sell candidates, the
	 * open pack, the rest): each is a server round trip, and each becomes the server's last-appraised object,
	 * which admin commands act on. The hovered item and WorldIid go either way.
	 */
	bool bItemWindowShown = false;
	/**
	 * #8221: Color Items by Cantrip is on and the loot window is up: its magical items are swept too (after the
	 * selected item, before the rest), so each shows its tier without a hover. Only those: a plain item has no tier to
	 * learn, and a vendor's stock and a trade stay appraised on hover only.
	 */
	bool bSweepOpenContainer = false;
	/**
	 * #8746: the Character window's Cantrips page is up: sweep unappraised wielded/worn items once so their
	 * item cantrips populate without requiring a manual examine or opening the Inventory window.
	 */
	bool bSweepEquipped = false;
	/**
	 * A creature the player looks at in the world (hovered, else selected) whose level no appraisal has given
	 * yet: the target frame and the world tooltip frame it; or (v163) a portal no appraisal has described, whose
	 * restrictions the world tooltip shows. Appraised once, after the hovered item.
	 */
	int64 WorldIid = 0;
	/**
	 * #8646: the creature or character whose appraisal the target's Details show while the player is in a combat stance.
	 * It is appraised again every LiveRefreshSeconds, as retail's examination panel does (gmExaminationUI::UseTime), so
	 * its Health, Stamina and Mana follow the fight. It goes first, one request at a time, and only an incomplete
	 * snapshot or an admin command's target (the appraisal would replace it as the server's last-appraised object)
	 * holds it: retail asks whatever else the player is doing, so neither a player command (every attack is one),
	 * disabled input (chat entry, a modal, the window in the background) nor a pending inventory operation does. A
	 * refused (deferred) request waits out the queue's refusal backoff.
	 */
	int64 LiveIid = 0;
	/**
	 * #8650: the creature or character Original View's examination window shows, kept current the same way and under
	 * the same holds. When it differs from LiveIid the two take turns on the one LiveRefreshSeconds clock.
	 */
	int64 ExaminedLiveIid = 0;
};

/**
 * ADR 0046 P3-14b: the Inventory's slow background appraisal queue. It appraises owned items one
 * at a time without moving the player's selection, in the order the
 * player is likely to look (#8646: ahead of all of it, the creature the target's Details show during a fight,
 * LiveIid): the hovered item (after the ADR 0017 section 11 hover delay), then a creature
 * the player looks at in the world for its level, then the selected item, each with the equipped items it
 * would replace (the tooltip compares them), then, while a vendor is open, the items it would buy (#2552),
 * then the open pack, then the rest; that sweep (from the selected item on) runs only while a window that
 * shows owned items' detail is up (#4783). It sends nothing while the snapshot is incomplete, input is
 * disabled, an operation is pending or the player has just issued a command, and it spaces its
 * requests. Mana is never pushed, so a hovered wielded item whose mana is older than
 * ManaRefreshSeconds is appraised again; nor is an enchantment wearing off, so a hovered item listing
 * one is appraised again once its detail is EnchantmentRefreshSeconds old. A hovered row of the open
 * vendor's goods is appraised too (#2321), and a hovered slot of the open external container's
 * (#2325), but only while hovered: the queue never sweeps a vendor's stock, nor a container's but its magical items
 * while Color Items by Cantrip asks (#8221, bSweepOpenContainer). Plain logic on an explicit clock (world seconds), so
 * tests drive it directly; UAcInventoryDomain owns one and feeds it.
 */
class ACBRIDGE_API FAcBackgroundAppraisalQueue
{
public:
	static constexpr double HoverDelaySeconds = 0.35;
	static constexpr double SpacingSeconds = 0.75;
	/** #8646: retail's examination panel re-appraises its creature this often in a combat stance (gmExaminationUI::UseTime). */
	static constexpr double LiveRefreshSeconds = 0.75;
	static constexpr double AckTimeoutSeconds = 2.0;
	static constexpr double AnswerTimeoutSeconds = 5.0;
	static constexpr double PlayerCommandYieldSeconds = 1.5;
	static constexpr double AdminTargetHoldSeconds = 60.0;
	static constexpr double ManaRefreshSeconds = 5.0;
	/** ADR 0046 P3-14c: enchantments on an item expire unannounced, so its list goes stale. */
	static constexpr double EnchantmentRefreshSeconds = 60.0;
	/** Wait after the bridge sent nothing through no fault of the item (no player, an MCP hold). */
	static constexpr double RefusedRetrySeconds = 5.0;
	/**
	 * Unanswered attempts before an item is given up for a while (#7488: a lagging server is no verdict on the item):
	 * it is asked again after GiveUpRetrySeconds, doubling with each further miss up to GiveUpRetryMaxSeconds, or
	 * at once on a fresh hover or an Inspect of it.
	 */
	static constexpr int32 MaxAttempts = 2;
	static constexpr double GiveUpRetrySeconds = 15.0;
	static constexpr double GiveUpRetryMaxSeconds = 120.0;
	/**
	 * #7488: inventory work pending this long without a new request no longer holds the queue: a result lost on the
	 * way would otherwise hold it, and every hover with it, until the next login. Longer than any operation's own
	 * deadline (the bridge's 30 s confirmation).
	 */
	static constexpr double OperationPendingHoldLimitSeconds = 45.0;
	/** #7488: a hovered item kept waiting this long by the gate is logged with the reason. */
	static constexpr double LongHoldLogSeconds = 10.0;

	/** The hold's name, for the log. */
	static const TCHAR* HoldName(EAcBackgroundAppraisalHold Hold);
	/**
	 * A hold that can last (the gate's, not the queue's own spacing or one request in flight): a hovered item
	 * waiting on it is "waiting", not "appraising".
	 */
	static bool IsGateHold(EAcBackgroundAppraisalHold Hold);

	/** The first reason the gate holds the queue back, in the order listed; None when open. */
	static EAcBackgroundAppraisalHold GateHold(const FAcBackgroundAppraisalGate& Gate);
	/** An item needs an appraisal when its appraisal half is not Known (no record, unknown, stale, failed). */
	static bool NeedsAppraisal(const FAcUiInventoryDetail* Detail);
	/** A wielded item that holds mana, known, with a value older than ManaRefreshSeconds at Now. */
	static bool IsManaRefreshDue(const FAcUiInventoryItem& Item, const FAcUiInventoryDetail* Detail,
		double Now);
	/**
	 * A known item that lists an enchantment on it (a spell with the active flag), with a value older
	 * than EnchantmentRefreshSeconds at Now: the enchantment may have worn off since.
	 */
	static bool IsEnchantmentRefreshDue(const FAcUiInventoryDetail* Detail, double Now);

	/** Forget everything (a new player identity). */
	void Reset();
	/**
	 * The item under the pointer, 0 for none. The hover delay runs from the first call with an item. A fresh hover
	 * (#7488: any item, owned or not) forgets the item's unanswered attempts: the player is reading it now.
	 */
	void SetHovered(int64 Iid, double Now);
	/** The pointer left Iid (a no-op when another item is hovered by now). */
	void ClearHovered(int64 Iid);
	/** Retry Iid at once (an explicit Inspect of it, or a fresh hover). */
	void ForgetUnanswered(int64 Iid) { Unanswered.Remove(Iid); }
	/** Iid went unanswered MaxAttempts times or more and its retry time has not come: the queue does not ask. */
	bool IsGivenUp(int64 Iid, double Now) const;
	/**
	 * Decide this tick. With None and OutIid nonzero, send an appraisal for OutIid now and report it
	 * with NoteSent/NoteQueued/NoteAwaitingSend; with None and OutIid 0 there is nothing to do.
	 * When bOutHover is supplied, it is set true if OutIid is the hovered item (or an occupant it compares against).
	 */
	EAcBackgroundAppraisalHold Next(const UAcUiInventoryModel& Model, const FAcBackgroundAppraisalGate& Gate,
		const FAcBackgroundAppraisalFocus& Focus, double Now, int64& OutIid, bool* bOutHover = nullptr);
	/** The request for Iid went out under channel sequence Seq; its ack is awaited. */
	void NoteSent(int64 Iid, uint32 Seq, double Now);
	/** The native session queued a request and will deliver a reply without a separate ack. */
	void NoteQueued(int64 Iid, double Now);
	/**
	 * #9827: the native session's appraisal pacer accepted Iid, but has not put it on the wire yet. The answer timer
	 * does not start until NoteDispatched reports that it went out. bHover records whether Iid was submitted at hover
	 * priority (so a background item can still be promoted if hovered, while an already-hover item is not re-queued).
	 */
	void NoteAwaitingSend(int64 Iid, bool bHover = false);
	/** #9827: an awaiting-send request went out on the wire; start its answer timer from world time Now. */
	void NoteDispatched(int64 Iid, double Now);
	/** #9827: an awaiting-send request was dropped before reaching the wire; return to idle without penalizing the item. */
	void CancelAwaitingSend();
	/** The transport declined the submission. Pause retries, including for the hovered item. */
	void DeferSubmission(double Now);
	/** The bridge answered sequence Seq with an AcAppraisalAckResult. */
	void NoteAck(uint32 Seq, uint32 Result, double Now);
	/** An appraisal for Iid arrived (whoever asked for it). */
	void NoteAppraisal(int64 Iid, double Now);
	/** Give up on a request whose ack or answer is overdue. */
	void Tick(double Now);

	/** The item under the pointer (0: none), dwelling or not. */
	int64 GetHoveredIid() const { return HoveredIid; }
	/** World seconds when the current HoveredIid began hovering. */
	double GetHoverSinceSeconds() const { return HoverSinceSeconds; }
	bool IsInFlight(int64 Iid) const { return Stage != EStage::Idle && Iid != 0 && InFlightIid == Iid; }
	bool IsAwaitingSend() const { return Stage == EStage::AwaitingSend; }
	int64 GetInFlightIid() const { return Stage != EStage::Idle ? InFlightIid : 0; }
	/**
	 * A world creature (FAcBackgroundAppraisalFocus::WorldIid) may be asked about: not in flight nor given up. The
	 * caller passes only one whose level is unknown (UAcUiModel keeps every creature answer, a failed one too).
	 */
	bool IsWorldWanted(int64 Iid, double Now) const;
	/** The sequence whose ack is awaited, 0 when none is. */
	uint32 GetAwaitedAckSeq() const { return Stage == EStage::AwaitingAck ? InFlightSeq : 0u; }

private:
	enum class EStage : uint8
	{
		Idle,
		AwaitingAck,
		AwaitingSend,
		AwaitingAnswer,
	};
	enum class EOutcome : uint8
	{
		Answered,
		/** No answer, or the client could not send it: counts against the item. */
		Unanswered,
		/** Nothing was sent (no player in world, an MCP hold): does not count against the item. */
		Refused,
	};

	/** The hovered item once it has been hovered for the hover delay; 0 otherwise. */
	int64 GetDwellingHoveredIid(double Now) const;
	/** bAllowRefresh false: only an item with no current appraisal, never a hovered item's mana or enchantment refresh. */
	bool IsWanted(const UAcUiInventoryModel& Model, int64 Iid, bool bHovered, bool bAllowRefresh, double Now,
		bool bAllowPromote = false) const;
	int64 PickFocused(const UAcUiInventoryModel& Model, int64 Iid, bool bHovered, double Now,
		bool bAllowPromote = false) const;
	int64 PickRest(const UAcUiInventoryModel& Model, int64 OpenPackIid, double Now) const;
	/** #8221: the open external container's first magical item with no appraisal yet (never a pack), else 0. */
	int64 PickOpenContainerMagic(const UAcUiInventoryModel& Model, double Now) const;
	/** #8746: the first wielded/worn item (never a pack) with no appraisal yet, else 0. */
	int64 PickEquipped(const UAcUiInventoryModel& Model, double Now) const;
	void Finish(EOutcome Outcome, double Now);

	EStage Stage = EStage::Idle;
	int64 InFlightIid = 0;
	uint32 InFlightSeq = 0u;
	bool bInFlightHover = false;
	double Deadline = 0.0;
	double NextAllowedSeconds = 0.0;
	double NextSubmissionSeconds = 0.0;
	/** #8646: when FAcBackgroundAppraisalFocus::LiveIid may be appraised again. */
	double NextLiveSeconds = 0.0;
	/** #8650: the live object asked for last, so the Details' and the examination window's take turns. */
	int64 LastLiveIid = 0;
	int64 HoveredIid = 0;
	double HoverSinceSeconds = 0.0;
	struct FUnanswered
	{
		int32 Attempts = 0;
		/** From MaxAttempts on: when the item may be asked about again. */
		double RetryAfterSeconds = 0.0;
	};
	TMap<int64, FUnanswered> Unanswered;
};
