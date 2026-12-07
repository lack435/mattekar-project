// ADR 0025 P3 PR-E -- unit coverage for the section-8 rotating-cursor voice reconstruction
// (FAcFaithfulVoiceRing). Decide() is a pure, const decision over the slot occupancy+priority array
// (no audio device, no mutation); Commit() advances the cursor + occupies once a voice is confirmed
// playing. These cases script occupancy/priority directly and pin the retail rules: rotating scan
// from the cursor, free-slot-before-eviction (two passes), STRICT less-than eviction (equal priority
// DENIES), cursor advance to chosen+1 ONLY on commit, deny (cursor untouched) when nothing is
// admissible, and that age / timestamp plays no part (the struct records no timestamp; position is
// the only tiebreak).

#include "AcFaithfulVoiceRing.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Occupy a slot directly (bypassing the UAudioComponent path) so Decide can be exercised purely.
	void SetSlot(FAcFaithfulVoiceRing& Ring, int32 Index, float Priority)
	{
		Ring.Slots[Index].bOccupied = true;
		Ring.Slots[Index].Priority = Priority;
		Ring.Slots[Index].Comp = nullptr;
	}

	void FillAll(FAcFaithfulVoiceRing& Ring, float Priority)
	{
		for (int32 i = 0; i < FAcFaithfulVoiceRing::kSlots; ++i)
		{
			SetSlot(Ring, i, Priority);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFaithfulVoiceRingTest,
	"Mattekar.Audio.FaithfulVoiceRingReconstruction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFaithfulVoiceRingTest::RunTest(const FString& Parameters)
{
	// Case 1: an empty ring decides on the cursor slot; Commit advances the cursor to chosen+1.
	{
		FAcFaithfulVoiceRing Ring;
		bool bEvicted = true;
		const int32 Chosen = Ring.Decide(5.0f, bEvicted);
		TestEqual(TEXT("(1) empty ring -> cursor slot 0"), Chosen, 0);
		TestFalse(TEXT("(1) not an eviction (free slot)"), bEvicted);
		TestEqual(TEXT("(1) decide does not move the cursor"), Ring.Cursor, 0);
		Ring.Commit(Chosen, 5.0f, nullptr);
		TestEqual(TEXT("(1) commit advances cursor to 1"), Ring.Cursor, 1);
	}

	// Case 2: a free slot is preferred over evicting a lower-priority occupied one (pass 1 before pass 2).
	{
		FAcFaithfulVoiceRing Ring;
		SetSlot(Ring, 0, 1.0f); // occupied, low priority -- would be evictable, but slot 1 is free
		bool bEvicted = true;
		const int32 Chosen = Ring.Decide(10.0f, bEvicted);
		TestEqual(TEXT("(2) takes the free slot 1, not the low-pri slot 0"), Chosen, 1);
		TestFalse(TEXT("(2) free slot -> not an eviction"), bEvicted);
		Ring.Commit(Chosen, 10.0f, nullptr);
		TestEqual(TEXT("(2) cursor -> 2"), Ring.Cursor, 2);
	}

	// Case 3: fully occupied; evict the FIRST slot from the cursor whose priority is strictly lower.
	{
		FAcFaithfulVoiceRing Ring;
		FillAll(Ring, 10.0f);
		SetSlot(Ring, 3, 2.0f); // the first strictly-lower slot in cursor order
		SetSlot(Ring, 9, 2.0f); // another lower slot further along
		bool bEvicted = false;
		const int32 Chosen = Ring.Decide(5.0f, bEvicted);
		TestEqual(TEXT("(3) evicts the first strictly-lower slot (3), not 9"), Chosen, 3);
		TestTrue(TEXT("(3) is an eviction"), bEvicted);
		Ring.Commit(Chosen, 5.0f, nullptr);
		TestEqual(TEXT("(3) cursor -> 4"), Ring.Cursor, 4);
	}

	// Case 4: EQUAL priority denies (strict <). Fully occupied at exactly the incoming priority -> deny,
	// and the cursor is left untouched (retail moves the cursor only when it places a voice).
	{
		FAcFaithfulVoiceRing Ring;
		FillAll(Ring, 5.0f);
		bool bEvicted = true;
		const int32 Chosen = Ring.Decide(5.0f, bEvicted);
		TestEqual(TEXT("(4) equal priority everywhere -> DENY"), Chosen, (int32)INDEX_NONE);
		TestFalse(TEXT("(4) deny -> not an eviction"), bEvicted);
		TestEqual(TEXT("(4) cursor unchanged on deny"), Ring.Cursor, 0);
	}

	// Case 5: fully occupied, all strictly HIGHER -> deny (larger value wins, incoming loses).
	{
		FAcFaithfulVoiceRing Ring;
		FillAll(Ring, 100.0f);
		bool bEvicted = true;
		const int32 Chosen = Ring.Decide(50.0f, bEvicted);
		TestEqual(TEXT("(5) all higher -> DENY"), Chosen, (int32)INDEX_NONE);
		TestFalse(TEXT("(5) deny -> not an eviction"), bEvicted);
	}

	// Case 6: the scan is ROTATING -- it starts at the cursor and wraps. With the cursor at 14 and only
	// slot 1 free, admission wraps past 15/0 to land on 1.
	{
		FAcFaithfulVoiceRing Ring;
		FillAll(Ring, 10.0f);
		Ring.Slots[1].bOccupied = false; // the only free slot
		Ring.Cursor = 14;
		bool bEvicted = true;
		const int32 Chosen = Ring.Decide(1.0f, bEvicted);
		TestEqual(TEXT("(6) wraps from cursor 14 to the free slot 1"), Chosen, 1);
		TestFalse(TEXT("(6) free slot -> not an eviction"), bEvicted);
		Ring.Commit(Chosen, 1.0f, nullptr);
		TestEqual(TEXT("(6) cursor -> 2"), Ring.Cursor, 2);
	}

	// Case 7: eviction is also rotating -- from a mid-ring cursor, the first strictly-lower slot in
	// cursor order is chosen even though a lower-indexed slot is also evictable.
	{
		FAcFaithfulVoiceRing Ring;
		FillAll(Ring, 10.0f);
		SetSlot(Ring, 2, 1.0f);  // evictable, but BEHIND the cursor
		SetSlot(Ring, 12, 1.0f); // evictable, first in cursor order from 10
		Ring.Cursor = 10;
		bool bEvicted = false;
		const int32 Chosen = Ring.Decide(5.0f, bEvicted);
		TestEqual(TEXT("(7) evicts the first lower slot from cursor (12), not the earlier 2"), Chosen, 12);
		TestTrue(TEXT("(7) is an eviction"), bEvicted);
		Ring.Commit(Chosen, 5.0f, nullptr);
		TestEqual(TEXT("(7) cursor -> 13"), Ring.Cursor, 13);
	}

	// Case 8: cursor advance wraps modulo 16 when the chosen slot is the last one.
	{
		FAcFaithfulVoiceRing Ring;
		FillAll(Ring, 10.0f);
		Ring.Slots[15].bOccupied = false;
		Ring.Cursor = 15;
		bool bEvicted = true;
		const int32 Chosen = Ring.Decide(1.0f, bEvicted);
		TestEqual(TEXT("(8) takes free slot 15"), Chosen, 15);
		Ring.Commit(Chosen, 1.0f, nullptr);
		TestEqual(TEXT("(8) cursor wraps 15+1 -> 0"), Ring.Cursor, 0);
	}

	// Case 9: Reset clears occupancy and the cursor.
	{
		FAcFaithfulVoiceRing Ring;
		SetSlot(Ring, 4, 3.0f);
		Ring.Cursor = 7;
		Ring.Reset();
		TestEqual(TEXT("(9) reset clears occupancy"), Ring.OccupiedCount(), 0);
		TestEqual(TEXT("(9) reset zeroes the cursor"), Ring.Cursor, 0);
	}

	// Case 10: P5's frozen 20-voice equal-priority burst matches the P0 unsuppressed retail trace.
	// Retail admitted slots 0..15 and denied every equal-priority arrival once all 16 were playing.
	// Expiring two voices re-opens those exact slots in rotating order; expiration never re-voices a
	// denied arrival and a denied decision never advances the cursor.
	{
		FAcFaithfulVoiceRing Ring;
		for (int32 Arrival = 0; Arrival < 20; ++Arrival)
		{
			bool bEvicted = true;
			const int32 Chosen = Ring.Decide(0.0f, bEvicted);
			if (Arrival < FAcFaithfulVoiceRing::kSlots)
			{
				TestEqual(FString::Printf(TEXT("(10) arrival %d uses retail slot"), Arrival),
					Chosen, Arrival);
				TestFalse(FString::Printf(TEXT("(10) arrival %d is not eviction"), Arrival),
					bEvicted);
				Ring.Commit(Chosen, 0.0f, nullptr);
			}
			else
			{
				TestEqual(FString::Printf(TEXT("(10) arrival %d denied at equal priority"), Arrival),
					Chosen, (int32)INDEX_NONE);
				TestFalse(FString::Printf(TEXT("(10) denied arrival %d is not eviction"), Arrival),
					bEvicted);
			}
		}
		TestEqual(TEXT("(10) four denials leave cursor at zero"), Ring.Cursor, 0);

		Ring.Slots[3].bOccupied = false;
		Ring.Slots[7].bOccupied = false;
		bool bEvicted = true;
		int32 Chosen = Ring.Decide(0.0f, bEvicted);
		TestEqual(TEXT("(10) first post-expiration arrival uses slot 3"), Chosen, 3);
		TestFalse(TEXT("(10) expired slot 3 is free, not evicted"), bEvicted);
		Ring.Commit(Chosen, 0.0f, nullptr);
		Chosen = Ring.Decide(0.0f, bEvicted);
		TestEqual(TEXT("(10) next post-expiration arrival uses slot 7"), Chosen, 7);
		TestFalse(TEXT("(10) expired slot 7 is free, not evicted"), bEvicted);
		Ring.Commit(Chosen, 0.0f, nullptr);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
