#pragma once

#include "AcCreatureAppearance.h"
#include "ac_bridge_protocol.h"

// What extra lighting a mirrored object takes from where it stands
// (UAcWorldStreamer::ReapplyMirroredOccupantLighting). An occupant is a character, creature or
// corpse; a wielded or worn item has no cell or flags of its own here and follows its holder.
namespace AcOccupantLighting
{
	enum class ECell : uint8
	{
		Unknown,	// no cell, or its cell data is not resident: the object is not drawn
		Outdoor,	// a land cell
		Building,	// an EnvCell seen from outside
		Dungeon,	// an EnvCell never seen from outside
	};

	struct FTarget
	{
		/** The constant glow (custom primitive data 1); 0 clears it. */
		float Glow = 0.0f;
		/** Whether its pieces take the occupant channel set (AcDungeonAmbientChannels): their own dungeon
		 *  ambient underground, their own share of the traced ambient everywhere else. */
		bool bOccupantChannels = false;
		/** How strongly its worn metal reflects varied surroundings (custom primitive data WornReflection). */
		float WornReflection = 0.0f;
	};

	inline bool IsOccupant(const AcObject& Object)
	{
		return (Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) != 0 ||
			Object.weenie_class_id == AcCorpseWeenieClassId;
	}

	/** A building lights every object as retail did; outdoors only occupants take the night glow;
	 *  a dungeon gives occupants their own flat ambient instead of the room's. Wherever its cell is
	 *  known, an occupant takes the occupant channel set and its worn metal reflects its
	 *  surroundings, a room's less than the open sky's. */
	inline FTarget Resolve(ECell Cell, bool bOccupant, float InteriorObjectGlow, float NightCharacterGlow, float WornReflection = 0.0f)
	{
		FTarget Target;
		switch (Cell)
		{
		case ECell::Building: Target.Glow = InteriorObjectGlow; break;
		case ECell::Outdoor: Target.Glow = bOccupant ? NightCharacterGlow : 0.0f; break;
		case ECell::Dungeon: break;
		case ECell::Unknown: return Target;
		}
		Target.bOccupantChannels = bOccupant;
		constexpr float RoomShare = 0.6f;
		Target.WornReflection = bOccupant ? WornReflection * (Cell == ECell::Outdoor ? 1.0f : RoomShare) : 0.0f;
		return Target;
	}
}
