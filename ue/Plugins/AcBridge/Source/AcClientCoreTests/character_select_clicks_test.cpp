#include "AcCore/AcCharacterSelectClicks.h"

#include <cassert>
#include <optional>

// The clicks ThwargFilter posts to retail's character select (#5956): it finds the named character in its own
// name-sorted list and clicks row (121, 209 + h / 2 + h * index), h = 323 / slots, then Enter (348, 389).

using AcCore::FCharacterIdentity;
using AcCore::FCharacterList;
using AcCore::FCharacterSelectClicks;

static FCharacterList MakeList(uint32_t Slots)
{
	FCharacterList List;
	List.ActiveCharacters = {
		FCharacterIdentity{0x50000003u, "Zed", 0},
		FCharacterIdentity{0x50000001u, "+Gaduzafa", 0},
		FCharacterIdentity{0x50000002u, "Bob", 0},
		FCharacterIdentity{0x50000004u, "alice", 0}, // Ordinal: after the capitals.
	};
	List.DeletedCharacters = {FCharacterIdentity{0x50000009u, "Aaron", 0}};
	List.WireAllowedCharacters = Slots;
	return List;
}

static int32_t FilterRowY(uint32_t Slots, int32_t Index)
{
	const float RowHeight = (532 - 209) / static_cast<float>(Slots);
	return static_cast<int32_t>(209 + RowHeight / 2 + RowHeight * Index);
}

int main()
{
	for (const uint32_t Slots : {4u, 11u, 20u})
	{
		FCharacterSelectClicks Clicks;
		Clicks.SetRoster(MakeList(Slots));
		const uint32_t Expected[] = {0x50000001u, 0x50000002u, 0x50000003u, 0x50000004u};
		for (int32_t Index = 0; Index < 4; ++Index)
		{
			Clicks.Release(350, 100); // The filter's intro-movie skips land nowhere.
			assert(!Clicks.Release(121, FilterRowY(Slots, Index)));
			assert(Clicks.GetSelected() == Expected[Index]);
			assert(!Clicks.Release(350, 100));
			assert(Clicks.Release(0x015C, 0x0185) == Expected[Index]);
			assert(!Clicks.Release(0x015C, 0x0185)); // Enter enters once.
		}
		// Each row's whole band selects it, never its neighbour.
		const float RowHeight = (532 - 209) / static_cast<float>(Slots);
		Clicks.Release(121, static_cast<int32_t>(209 + RowHeight * 2 + 1));
		assert(Clicks.GetSelected() == 0x50000003u);
		// An empty slot selects nothing; Enter then does nothing.
		if (Slots > 4)
		{
			Clicks.Release(121, FilterRowY(Slots, 4));
			assert(!Clicks.GetSelected() && !Clicks.Release(348, 389));
		}
	}

	FCharacterSelectClicks Unlimited;
	Unlimited.SetRoster(MakeList(0xFFFFFFFFu)); // The -1 sentinel lays out no rows.
	assert(!Unlimited.Release(121, 230) && !Unlimited.Release(348, 389) && !Unlimited.GetSelected());

	FCharacterSelectClicks Gone;
	Gone.SetRoster(MakeList(11));
	Gone.Release(121, FilterRowY(11, 0));
	Gone.Reset();
	assert(!Gone.GetSelected() && !Gone.Release(348, 389));
	return 0;
}
