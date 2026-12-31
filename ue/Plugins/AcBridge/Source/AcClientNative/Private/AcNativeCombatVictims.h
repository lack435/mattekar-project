#pragma once

#include "Containers/Array.h"

#include <string>
#include <string_view>

namespace AcCore { class FShadowState; }

/** Whom the player's combat lines are about (#10461). A hit and a killing blow carry only the creature's name, and by the
 *  time the HUD shows them the selection may be on a namesake, so the object is found as the message arrives. */
class FAcNativeCombatVictims final
{
public:
	/** The creatures a name most likely means, the likelier first; 0 for none. */
	struct FFocus
	{
		uint32 First = 0;
		uint32 Second = 0;
	};

	/** A creature died. An object that only went away did not: it may have left the player's range. */
	void NoteDeath(uint32 Id, std::string_view Name, double Now);
	/** The id is a living creature after all. */
	void Forget(uint32 Id);
	/** The id is a new object: nothing known of the one before is about it. */
	void NoteCreated(uint32 Id)
	{
		Forget(Id);
		if (WoundedId == Id)
		{
			WoundedId = 0;
		}
	}
	void Reset()
	{
		Fallen.Reset();
		WoundedId = 0;
	}

	/** The creature a killer's line is about, 0 when nothing decides. Each one is given to one line only. */
	uint32 TakeKill(std::string_view Line, const AcCore::FShadowState& World, uint32 PlayerId, const FFocus& Focus, double Now);
	/** The creature of the focus that a hit on Name struck, or 0. */
	uint32 FindStruck(std::string_view Name, const AcCore::FShadowState& World, const FFocus& Focus) const;
	/** The player's hit did damage. */
	void NoteWound(uint32 Id, double Now)
	{
		WoundedId = Id;
		WoundedSeconds = Now;
	}

private:
	struct FFallen
	{
		uint32 Id = 0;
		std::string Name;
		double Seconds = 0.0;
		/** A killer's line was about it. */
		bool bTaken = false;
	};

	bool HasFallen(uint32 Id) const { return Fallen.ContainsByPredicate([Id](const FFallen& Each) { return Each.Id == Id; }); }

	TArray<FFallen> Fallen; // Oldest first.
	/** The last creature the player hit, and when. */
	uint32 WoundedId = 0;
	double WoundedSeconds = 0.0;
};
