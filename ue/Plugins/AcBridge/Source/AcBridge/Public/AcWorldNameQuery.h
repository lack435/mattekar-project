#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "ac_bridge_protocol.h"

/** #2199 (v115): the bridge's answer to one world-name request (AcWorldNameAck, read through its seqlock). */
struct FAcWorldNameAckState
{
	uint32 BridgeEpoch = 0u;
	uint32 RequestSeq = 0u;
	uint32 Iid = 0u;
	uint32 Result = AC_WORLD_NAME_NONE;
	/** The weenie's ITEM_TYPE mask (0 without a weenie). */
	uint32 ItemType = 0u;
	/** v122 (#2290): the weenie's stack count and its class's largest stack (0 without a weenie). */
	uint32 StackSize = 0u;
	uint32 MaxStackSize = 0u;
	/** v152 (#3490): the weenie's icon DIDs, from the art written for this same request (0 without one). */
	uint32 IconDid = 0u;
	uint32 UnderlayIconDid = 0u;
	uint32 OverlayIconDid = 0u;
	/** v153 (#3516): the weenie's PublicWeenieDesc._bitfield, from the same art (0 without one). */
	uint32 WeenieBitfield = 0u;
	FString Name;
	/** Native template identity (0 when the world-name reply has no template identity). */
	uint32 Wcid = 0u;
};

/** What the world-name query learned about one object. */
struct FAcWorldNameEntry
{
	/** The client's name; empty when the bridge did not name it. */
	FString Name;
	/** The weenie's ITEM_TYPE mask (0: unknown). */
	uint32 ItemType = 0u;
	/** #2290: its stack count and largest stack as the named answer gave them (0: unknown). */
	uint32 StackSize = 0u;
	uint32 MaxStackSize = 0u;
	/** #3490: its icon, underlay and overlay DIDs as the named answer gave them (0: unknown). */
	uint32 IconDid = 0u;
	uint32 UnderlayIconDid = 0u;
	uint32 OverlayIconDid = 0u;
	/** #3516: its PublicWeenieDesc._bitfield as the answer gave it (0: unknown). */
	uint32 WeenieBitfield = 0u;
	/** When the answer (or the timeout standing in for one) arrived. */
	double AnsweredSeconds = 0.0;
	/** #2214: a named answer the stack signal outdated: still shown, asked again once. */
	bool bStale = false;
	uint32 Wcid = 0u;

	bool IsNamed() const { return !Name.IsEmpty(); }
	/** #2290: a named stack of more than one, so part of it can be taken (the count may be stale). */
	bool IsSplittableStack() const { return IsNamed() && MaxStackSize > 1u && StackSize > 1u; }
	/** #3516: an object that never leaves its place (a portal, a chest): no drag starts on it. */
	bool IsStuck() const { return (WeenieBitfield & AC_WEENIE_BITFIELD_STUCK) != 0u; }
};

/** Stack data from the same world-name answer as the plural. Zero counts mean unknown. */
struct FAcWorldStackName
{
	uint32 StackSize = 0u;
	uint32 MaxStackSize = 0u;
	FString PluralName;
};

/**
 * #2199 (WT-2): the world tooltip's name query, pure on an explicit clock (seconds) so the tests drive
 * it with plain values. It caches the bridge's answers by iid and keeps one request in flight:
 *
 * - an ack counts only when its sequence, iid and bridge epoch all match the request in flight;
 * - a request unanswered after TimeoutSeconds is given up and counts as UNKNOWN;
 * - UNKNOWN (no weenie yet, or no name) is cached and asked again after UnknownRetrySeconds;
 * - UNAVAILABLE or FAULTED (the bridge turned its query off) stops asking until the epoch changes;
 * - PruneToFrame forgets named objects that left the world, so one that returns is asked again;
 * - ObserveStackSignal (#2214) marks every named answer stale when the player's inventory changes:
 *   the stale name still shows and is asked again once, so a ground stack split into a pack (2
 *   Pyreals -> 1 Pyreal) is renamed; a stale re-ask that times out keeps its name; an answer to a
 *   request sent before the latest change stays stale (asked once more);
 * - a new bridge epoch, or Reset (the bridge lost), clears everything.
 *
 * The domain asks for names no local source (the Inventory, the selection, the radar, the player's
 * own remembered name) has, and for any object the frame does not call a creature, player or door
 * (a possible stack), whose NAME_APPROPRIATE answer then wins over a local name.
 */
class ACBRIDGE_API FAcWorldNameQuery
{
public:
	static constexpr double TimeoutSeconds = 0.5;
	static constexpr double UnknownRetrySeconds = 1.0;

	/** The bridge epoch this frame; a change (to another nonzero epoch, or to 0) clears everything. */
	void SetEpoch(uint32 BridgeEpoch);
	void Reset();

	/** The cached answer for Iid (named or not), or null when none. */
	const FAcWorldNameEntry* Find(uint32 Iid) const;
	/** Whether to ask the bridge for Iid now: no answer cached (or an UNKNOWN past its retry, or a stale name), nothing in flight. */
	bool ShouldRequest(uint32 Iid, double Now) const;
	/** The request for Iid went out with Seq (nonzero). */
	void NoteRequested(uint32 Iid, uint32 Seq, double Now);
	/** Record the matching ack. Retail's world snapshot supplies the class ID omitted by its name reply. */
	bool ObserveAck(const FAcWorldNameAckState& Ack, double Now, TConstArrayView<AcObject> WorldObjects = {});
	/** Give up on a request in flight longer than TimeoutSeconds (it counts as UNKNOWN). */
	void Tick(double Now);
	/**
	 * Forget the named objects IsPresent says are no longer in the world, so one that returns is asked
	 * again. An UNKNOWN answer is kept until its retry is due at Now, so an absent object is asked at
	 * the retry interval, not at every prune.
	 */
	void PruneToFrame(TFunctionRef<bool(uint32)> IsPresent, double Now);
	/**
	 * #2214: the player's inventory generation this frame (0: no snapshot, ignored). A change from the
	 * last nonzero one marks every named answer stale: a stack's count (and so its singular or plural
	 * name) changes as part of it is picked up, and the client has no per-object count UE can watch.
	 */
	void ObserveStackSignal(uint64 InventoryGeneration);

	uint32 GetInFlightIid() const { return InFlightIid; }
	uint32 GetInFlightSeq() const { return InFlightSeq; }
	bool IsUnavailable() const { return bUnavailable; }
	int32 Num() const { return Entries.Num(); }

private:
	void RecordUnknown(uint32 Iid, uint32 ItemType, double Now);
	/** The answer's art (icon DIDs and weenie bitfield) onto Iid's entry (zero ones too). */
	void KeepArt(uint32 Iid, const FAcWorldNameAckState& Ack);
	void ClearInFlight();
	/** Whether the stack signal changed after the request in flight went out (its answer may predate it). */
	bool HasStackSignalMovedSinceRequest() const;

	TMap<uint32, FAcWorldNameEntry> Entries;
	uint32 Epoch = 0u;
	uint32 InFlightIid = 0u;
	uint32 InFlightSeq = 0u;
	double InFlightSince = 0.0;
	uint64 LastStackSignal = 0u;
	/** Bumped at each stack-signal change (not at the first baseline); Reset zeroes it. */
	uint32 StackRevision = 0u;
	/** StackRevision when the request in flight went out. */
	uint32 InFlightStackRevision = 0u;
	bool bUnavailable = false;
};
