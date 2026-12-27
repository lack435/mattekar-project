#pragma once

#include "Components/PrimitiveComponent.h"
#include "UObject/Object.h"

// The lighting channels that pick a receiver's dungeon ambient (UAcLightingController::UpdateDungeonAmbient).
// The renderer gives each set of channels (bits 0-2) its own flat ambient. Channel 0 receives
// normal lights and channel 2 belongs to the portal rig, so native geometry is channel 0 alone,
// Remastered architecture adds channel 1, an authored prop is exactly channels 0 and 2, and an
// occupant (a character, creature or corpse and what it wields or wears) is all three.
namespace AcDungeonAmbientChannels
{
	inline constexpr uint32 NumChannelSets = 8;
	inline constexpr uint32 Native = 1u << 0;
	inline constexpr uint32 ArchitectureMask = 1u << 1;
	inline constexpr uint32 PropExact = (1u << 0) | (1u << 2);
	inline constexpr uint32 OccupantExact = (1u << 0) | (1u << 1) | (1u << 2);

	/** Which flat-ambient scale a receiver with these lighting channels takes. */
	enum class EReceiver : uint8 { Native, Architecture, Prop, Occupant };

	inline EReceiver ReceiverFor(uint32 Channels)
	{
		Channels &= NumChannelSets - 1;
		if (Channels == OccupantExact) { return EReceiver::Occupant; }
		if (Channels == PropExact) { return EReceiver::Prop; }
		return (Channels & ArchitectureMask) != 0 ? EReceiver::Architecture : EReceiver::Native;
	}

	/** The share of the outdoor sky light architecture takes now, day or night; 1 is all of it. Game thread. */
	float GetOutdoorArchitectureShare();

	/** Marks a static placed in a dungeon cell (an EnvCell never seen from outside). Dungeon cell
	 *  geometry carries MattekarDungeonShell instead; both keep the dungeon's own channel policy. */
	inline const FName DungeonCellTag(TEXT("MattekarDungeonCell"));
	inline const FName DungeonShellTag(TEXT("MattekarDungeonShell"));
	/** A presenter explicitly chose the shell's receiver for this addition to a placed static. */
	inline const FName ArchitecturePieceTag(TEXT("MattekarArchitecturePiece"));

	inline void SelectArchitecturePiece(UPrimitiveComponent& Component)
	{
		Component.ComponentTags.AddUnique(ArchitecturePieceTag);
		// Keeping the prop's channel 2 would select occupant ambient.
		Component.SetLightingChannels(true, true, false);
	}

	/** Whether a source stands in a dungeon cell, as its cell geometry or one of its statics. */
	inline bool IsInDungeonCell(const UActorComponent& Component)
	{
		return Component.ComponentHasTag(DungeonCellTag) || Component.ComponentHasTag(DungeonShellTag);
	}

	/** Gives Remastered architecture its own ambient (channel 1), keeping its other channels. */
	inline void SelectArchitecture(UPrimitiveComponent& Component)
	{
		Component.SetLightingChannels(Component.LightingChannels.bChannel0, true, Component.LightingChannels.bChannel2);
	}

	/** Gives a prop its own dungeon ambient, not the fill sized for retail cell shells (#3873). */
	inline void SelectProp(UPrimitiveComponent& Component)
	{
		Component.SetLightingChannels(true, false, true);
	}

	/** Marks an authored piece lit as a prop at rest and as its holder's while held (an item replacement). */
	inline const FName RestingPropTag(TEXT("MattekarRestingProp"));

	/** Moves an occupant's piece between the native default and its own dungeon ambient (#4221).
	 *  Only those two sets swap, so a piece with any other binding (a prop, the portal rig) keeps it;
	 *  a resting-prop piece moves between the prop and occupant sets instead. */
	inline void SelectOccupant(UPrimitiveComponent& Component, bool bOccupant)
	{
		if (Component.ComponentHasTag(RestingPropTag))
		{
			if (bOccupant) { Component.SetLightingChannels(true, true, true); }
			else { SelectProp(Component); }
			return;
		}
		const uint32 Channels = GetLightingChannelMaskForStruct(Component.LightingChannels);
		if (bOccupant && Channels == Native)
		{
			Component.SetLightingChannels(true, true, true);
		}
		else if (!bOccupant && Channels == OccupantExact)
		{
			Component.SetLightingChannels(true, false, false);
		}
	}

	/** Whether an asset is Mattekar-authored art rather than retail-derived geometry. */
	inline bool IsAuthoredArt(const UObject& Asset)
	{
		return Asset.GetPathName().StartsWith(TEXT("/Game/Mattekar/"));
	}

	/** Gives outdoor set dressing drawn from authored art (regional scenery, biome ground cover) the prop share
	 *  of the ambient (#8872); retail-derived art keeps the native share. */
	inline void SelectPropIfAuthored(UPrimitiveComponent& Component, const UObject& Asset)
	{
		if (IsAuthoredArt(Asset))
		{
			SelectProp(Component);
		}
	}
}
