#include "AcNativeCombatVictims.h"

#include "AcCore/AcShadowState.h"

// The death and its killer's line come together, in either order. A longer wait would give a line to a namesake that
// someone else killed.
static constexpr double UnclaimedDeathSeconds = 2.0;
// How long the dead are told from their living namesakes, while the body is still the creature's object.
static constexpr double FallenSeconds = 30.0;
// How long a wound may still kill a creature the player has turned from.
static constexpr double WoundSeconds = 5.0;

static std::string_view FindCreatureName(const AcCore::FShadowState& World, uint32 Id)
{
	constexpr uint32 CreatureItemType = 0x10u;
	const auto Object = World.GetObjects().find(Id);
	if (Object == World.GetObjects().end() || !(Object->second.Description.Weenie.ItemType & CreatureItemType))
	{
		return {};
	}
	return Object->second.Description.Weenie.Name.Text;
}

void FAcNativeCombatVictims::NoteDeath(uint32 Id, std::string_view Name, double Now)
{
	if (!Id || Name.empty() || HasFallen(Id))
	{
		return;
	}
	Fallen.Add({Id, std::string(Name), Now, false});
}

void FAcNativeCombatVictims::Forget(uint32 Id)
{
	Fallen.RemoveAll([Id](const FFallen& Each) { return Each.Id == Id; });
}

uint32 FAcNativeCombatVictims::TakeKill(std::string_view Line, const AcCore::FShadowState& World, uint32 PlayerId,
	const FFocus& Focus, double Now)
{
	Fallen.RemoveAll([Now](const FFallen& Each) { return Now - Each.Seconds > FallenSeconds; });

	// The longest name in the line decides: a "Drudge Skulker" over a "Drudge".
	uint32 Victim = 0;
	size_t Length = 0;
	constexpr int32 FallenRank = 3;
	int32 Rank = 0;
	bool bTie = false;
	const auto Consider = [&](uint32 Id, std::string_view Name, int32 BaseRank)
	{
		if (Id == PlayerId || Name.empty() || Name.size() < Length || Line.find(Name) == std::string_view::npos)
		{
			return;
		}
		const int32 NewRank = BaseRank + (Id == Focus.First ? 2 : Id == Focus.Second ? 1 : 0);
		if (Name.size() > Length || NewRank > Rank)
		{
			Victim = Id;
			Length = Name.size();
			Rank = NewRank;
			bTie = false;
		}
		else if (NewRank == Rank)
		{
			bTie = NewRank < FallenRank; // Of two that fell, the first; between two alive nothing tells.
		}
	};

	for (const FFallen& Each : Fallen)
	{
		if (!Each.bTaken && Now - Each.Seconds <= UnclaimedDeathSeconds)
		{
			Consider(Each.Id, Each.Name, FallenRank);
		}
	}
	for (const auto& [Id, Object] : World.GetObjects())
	{
		if (!HasFallen(Id))
		{
			Consider(Id, FindCreatureName(World, Id), 0);
		}
	}
	if (!Victim || bTie)
	{
		return 0;
	}
	// Fighting one, with a living namesake just wounded: either may have died of it.
	if (Rank < FallenRank && WoundedId != Victim && Now - WoundedSeconds <= WoundSeconds && !HasFallen(WoundedId) &&
		FindCreatureName(World, WoundedId) == FindCreatureName(World, Victim))
	{
		return 0;
	}

	FFallen* Known = Fallen.FindByPredicate([Victim](const FFallen& Each) { return Each.Id == Victim; });
	if (!Known)
	{
		Known = &Fallen.Add_GetRef({Victim, std::string(FindCreatureName(World, Victim)), Now, false});
	}
	Known->bTaken = true;
	return Victim;
}

uint32 FAcNativeCombatVictims::FindStruck(std::string_view Name, const AcCore::FShadowState& World, const FFocus& Focus) const
{
	if (Name.empty())
	{
		return 0;
	}
	for (const uint32 Id : {Focus.First, Focus.Second})
	{
		const FFallen* Gone = Fallen.FindByPredicate([Id](const FFallen& Each) { return Each.Id == Id; });
		if (Id && (FindCreatureName(World, Id) == Name || (Gone && Gone->Name == Name)))
		{
			return Id;
		}
	}
	return 0;
}
