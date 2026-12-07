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
	 * A creature the player looks at in the world (hovered, else selected) whose level no appraisal has given
	 * yet: the target frame and the world tooltip frame it; or (v163) a portal no appraisal has described, whose
	 * restrictions the world tooltip shows. Appraised once, after the hovered item.
	 */
	int64 WorldIid = 0;
};

/**
 * ADR 0046 P3-14b: the Inventory's slow background appraisal queue. It appraises owned items one
 * at a time without moving the player's selection, in the order the
 * player is likely to look: the hovered item (after the ADR 0017 section 11 hover delay), then a creature
 * the player looks at in the world for its level, then the selected item, each with the equipped items it
 * would replace (the tooltip compares them), then, while a vendor is open, the items it would buy (#2552),
 * then the open pack, then the rest; that sweep (from the selected item on) runs only while a window that
 * shows owned items' detail is up (#4783). It sends nothing while the snapshot is incomplete, input is
 * disabled, an operation is pending or the player has just issued a command, and it spaces its
 * requests. Mana is never pushed, so a hovered wielded item whose mana is older than
 * ManaRefreshSeconds is appraised again; nor is an enchantment wearing off, so a hovered item listing
 * one is appraised again once its detail is EnchantmentRefreshSeconds old. A hovered row of the open
 * vendor's goods is appraised too (#2321), and a hovered slot of the open external container's
 * (#2325), but only while hovered: the queue never sweeps a vendor's stock or a container. Plain logic on an explicit clock (world seconds), so
 * tests drive it directly; UAcInventoryDomain owns one and feeds it.
 */
class ACBRIDGE_API FAcBackgroundAppraisalQueue
{
public:
	static constexpr double HoverDelaySeconds = 0.35;
	static constexpr double SpacingSeconds = 0.75;
	static constexpr double AckTimeoutSeconds = 2.0;
	static constexpr double AnswerTimeoutSeconds = 5.0;
	static constexpr double PlayerCommandYieldSeconds = 1.5;
	static constexpr double AdminTargetHoldSeconds = 60.0;
	static constexpr double ManaRefreshSeconds = 5.0;
	/** ADR 0046 P3-14c: enchantments on an item expire unannounced, so its list goes stale. */
	static constexpr double EnchantmentRefreshSeconds = 60.0;
	/** Wait after the bridge sent nothing through no fault of the item (no player, an MCP hold). */
	static constexpr double RefusedRetrySeconds = 5.0;
	/** Unanswered attempts before an item is left to an explicit Inspect. */
	static constexpr int32 MaxAttempts = 2;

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
	/** The item under the pointer, 0 for none. The hover delay runs from the first call with an item. */
	void SetHovered(int64 Iid, double Now);
	/** The pointer left Iid (a no-op when another item is hovered by now). */
	void ClearHovered(int64 Iid);
	/** Retry the items left to an explicit Inspect (the player asked for one). */
	void ForgetUnanswered();
	/** Retry Iid alone (#2321, #2325: a fresh hover of an item with no Inspect, a vendor's or a container's). */
	void ForgetUnanswered(int64 Iid) { UnansweredAttempts.Remove(Iid); }
	/** Iid went unanswered MaxAttempts times: the queue asks no more until it is forgotten. */
	bool IsGivenUp(int64 Iid) const
	{
		const int32* Attempts = UnansweredAttempts.Find(Iid);
		return Attempts != nullptr && *Attempts >= MaxAttempts;
	}
	/**
	 * Decide this tick. With None and OutIid nonzero, send an appraisal for OutIid now and report it
	 * with NoteSent; with None and OutIid 0 there is nothing to do.
	 */
	EAcBackgroundAppraisalHold Next(const UAcUiInventoryModel& Model, const FAcBackgroundAppraisalGate& Gate,
		const FAcBackgroundAppraisalFocus& Focus, double Now, int64& OutIid);
	/** The request for Iid went out under channel sequence Seq; its ack is awaited. */
	void NoteSent(int64 Iid, uint32 Seq, double Now);
	/** The native session queued a request and will deliver a reply without a separate ack. */
	void NoteQueued(int64 Iid, double Now);
	/** The transport declined the submission. Pause retries, including for the hovered item. */
	void DeferSubmission(double Now);
	/** The bridge answered sequence Seq with an AcAppraisalAckResult. */
	void NoteAck(uint32 Seq, uint32 Result, double Now);
	/** An appraisal for Iid arrived (whoever asked for it). */
	void NoteAppraisal(int64 Iid, double Now);
	/** Give up on a request whose ack or answer is overdue. */
	void Tick(double Now);

	bool IsInFlight(int64 Iid) const { return Stage != EStage::Idle && Iid != 0 && InFlightIid == Iid; }
	/**
	 * A world creature (FAcBackgroundAppraisalFocus::WorldIid) may be asked about: not in flight nor given up. The
	 * caller passes only one whose level is unknown (UAcUiModel keeps every creature answer, a failed one too).
	 */
	bool IsWorldWanted(int64 Iid) const;
	/** The sequence whose ack is awaited, 0 when none is. */
	uint32 GetAwaitedAckSeq() const { return Stage == EStage::AwaitingAck ? InFlightSeq : 0u; }

private:
	enum class EStage : uint8
	{
		Idle,
		AwaitingAck,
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
	bool IsWanted(const UAcUiInventoryModel& Model, int64 Iid, bool bHovered, bool bAllowRefresh, double Now) const;
	int64 PickFocused(const UAcUiInventoryModel& Model, int64 Iid, bool bHovered, double Now) const;
	int64 PickRest(const UAcUiInventoryModel& Model, int64 OpenPackIid, double Now) const;
	void Finish(EOutcome Outcome, double Now);

	EStage Stage = EStage::Idle;
	int64 InFlightIid = 0;
	uint32 InFlightSeq = 0u;
	double Deadline = 0.0;
	double NextAllowedSeconds = 0.0;
	double NextSubmissionSeconds = 0.0;
	int64 HoveredIid = 0;
	double HoverSinceSeconds = 0.0;
	TMap<int64, int32> UnansweredAttempts;
};
