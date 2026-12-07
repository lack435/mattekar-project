#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/** Element ids of retail's radar (layout 0x21000074; re/wire/ui-radar.md) that Mattekar drives. */
namespace AcRadarRetail
{
	inline constexpr uint32 LayoutId = 0x21000074u;
	inline constexpr uint32 RootKey = 0x100006D3u;
	/** The radar itself (gmRadarUI draws its blips over its children). */
	inline constexpr uint32 Radar = 0x100006D3u;
	/** The coordinates line under the disc. */
	inline constexpr uint32 Coordinates = 0x1000003Eu;
	/** The UI lock button and its states, and the move handle shown while unlocked. */
	inline constexpr uint32 LockButton = 0x10000619u;
	inline constexpr uint32 LockedState = 0x10000063u;
	inline constexpr uint32 UnlockedState = 0x10000064u;
	inline constexpr uint32 MoveHandle = 0x100006A3u;
	inline constexpr uint32 TooltipLayoutId = 0x21000041u;
	inline constexpr uint32 TooltipRootKey = 0x10000395u;
	inline constexpr uint32 TooltipText = 0x10000396u;

	/**
	 * gmRadarUI::UpdateCoordinates' line: north/south first, then east/west, a comma and no space ("42.1N,33.6E"); a
	 * value of exactly zero has no letter.
	 */
	FString FormatCoordinates(float EastWest, float NorthSouth);
}
