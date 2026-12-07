#pragma once

#include "CoreMinimal.h"
#include "Components/AudioComponent.h" // complete type: inline Occupy/Reset assign a TWeakObjectPtr<UAudioComponent>

/**
 * ADR 0025 P3 PR-E -- section 8 rotating-cursor voice reconstruction.
 *
 * The retail SoundManager funnel (acclient 0x550AD0) admits a play through a 16-slot voice ring
 * (0x870520) whose arbitration is a ROTATING-CURSOR SCAN, not a priority queue (ADR sec 8 /
 * re/offsets/sound.md). Suppression makes the client's ring stop denying, so the bridge event
 * stream is a SUPERSET of retail's admitted plays; the Faithful path turns that superset back into
 * the retail voice set by re-running the same arbitration over a UE-side ring keyed on UE's own
 * voice occupancy.
 *
 * The algorithm (ADR sec 8, verbatim):
 *   1. From a persistent cursor, take the first of 16 slots that is empty (or whose voice is done).
 *   2. Failing that, from the same cursor, take the first OCCUPIED slot whose recorded priority is
 *      STRICTLY LESS THAN the incoming priority (larger value wins; EQUAL priority DENIES).
 *   3. Failing that, DENY the play (no eviction).
 *   4. Set the cursor to the chosen slot plus one.
 * The slot timestamp is recorded but NEVER read by the eviction logic -- position in the rotating
 * scan is the only tiebreak, so age plays no part. Priority is the event's `ring_priority` (the
 * value the funnel STORED in the slot), NOT the caller's `priority`.
 *
 * `Decide()` is a PURE, const decision over the slot occupancy+priority array (no UAudioComponent
 * access, no mutation), so it is unit-testable against scripted priority/occupancy sequences. The
 * owner (UAcAudioDomain) calls Refresh() to free finished voices, Decide() to pick a slot, then --
 * only once the new voice is CONFIRMED playing -- Commit() to advance the cursor and occupy the slot
 * (so a failed spawn never advances the cursor or evicts, matching retail's "cursor moves when a
 * voice is placed"). Reset() drops all tracking (bridge reload / mode change).
 */
struct FAcFaithfulVoiceRing
{
	static constexpr int32 kSlots = 16; // retail's fixed ceiling; kSlots is a power of two so (x & kMask) wraps
	static constexpr int32 kMask = kSlots - 1;

	struct FSlot
	{
		bool  bOccupied = false;
		float Priority = 0.0f; // ring_priority stored when the slot was filled
		uint32 SoundId = 0;    // Wave DID in this slot, for targeted stop-by-DID (issue #1502); set by the owner
		TWeakObjectPtr<UAudioComponent> Comp;
	};

	FSlot Slots[kSlots];
	int32 Cursor = 0;

	/**
	 * Retail two-pass rotating-cursor decision. Returns the chosen slot index, or INDEX_NONE when the
	 * play is DENIED (all slots occupied by an equal-or-higher priority). bOutEvicted is set true when
	 * the chosen slot is occupied (a stop-and-replace) vs a free slot. PURE + const: reads only
	 * bOccupied/Priority and does NOT move the cursor -- the caller advances it via Commit() only after
	 * the voice is confirmed playing, so a failed spawn leaves the ring (cursor + occupancy) untouched.
	 */
	int32 Decide(float IncomingPriority, bool& bOutEvicted) const
	{
		// Pass 1: first empty/inactive slot from the cursor.
		for (int32 i = 0; i < kSlots; ++i)
		{
			const int32 s = (Cursor + i) & kMask;
			if (!Slots[s].bOccupied)
			{
				bOutEvicted = false;
				return s;
			}
		}
		// Pass 2: first OCCUPIED slot whose priority is STRICTLY less than the incoming (equal denies).
		for (int32 i = 0; i < kSlots; ++i)
		{
			const int32 s = (Cursor + i) & kMask;
			if (Slots[s].bOccupied && Slots[s].Priority < IncomingPriority)
			{
				bOutEvicted = true;
				return s;
			}
		}
		// Deny: no free slot and nothing strictly lower-priority to evict.
		bOutEvicted = false;
		return INDEX_NONE;
	}

	// Commit a placement AFTER the voice is confirmed playing: advance the cursor to chosen+1 (retail
	// step 4 -- the cursor moves only when a voice is placed) and record the voice in the slot.
	void Commit(int32 Slot, float Priority, UAudioComponent* Comp)
	{
		check(Slot >= 0 && Slot < kSlots);
		Cursor = (Slot + 1) & kMask;
		Occupy(Slot, Priority, Comp);
	}

	// Free any slot whose tracked voice has finished (weak ref stale, or no longer playing). The owner
	// calls this before Admit so the scan sees current occupancy. Defined in the .cpp (needs UAudioComponent).
	void Refresh();

	// Record a freshly spawned voice in a chosen slot.
	void Occupy(int32 Slot, float Priority, UAudioComponent* Comp)
	{
		check(Slot >= 0 && Slot < kSlots);
		Slots[Slot].bOccupied = true;
		Slots[Slot].Priority = Priority;
		Slots[Slot].Comp = Comp;
	}

	// Clear all tracking + reset the cursor (bridge reload / Faithful<->Modern switch / teardown).
	void Reset()
	{
		for (FSlot& S : Slots)
		{
			S.bOccupied = false;
			S.Priority = 0.0f;
			S.SoundId = 0;
			S.Comp = nullptr;
		}
		Cursor = 0;
	}

	// Count currently-occupied slots (diagnostics).
	int32 OccupiedCount() const
	{
		int32 N = 0;
		for (const FSlot& S : Slots)
		{
			if (S.bOccupied)
			{
				++N;
			}
		}
		return N;
	}
};
