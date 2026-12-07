#pragma once

#include "AcOlthoiWideRoomGeneratorBridgeHall.h"

/**
 * The hall-wide dressing of the Vault bridge hall (#4432): IncunabulaBridge/bridge_hall.py's spine
 * network between the three forks, then tools/world_art/olthoi_bridge_floor.py's chitin fans
 * (platform_fan.py over platform_fans.json, #4430) at the timber feet and pit lips.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** bridge_hall.dress over every owner of the hall; false where Python raises. */
	bool DressBridgeHall(FOwners& Owners, TConstArrayView<FBridgeRow> Rows, TConstArrayView<FBridgeCarrier> Carriers, const FBridgeHall& Hall,
		FString& OutError);
	/** olthoi_bridge_floor.dress: the platform growth, each blade clipped at the landing seams it crosses. */
	bool DressBridgeFloor(FOwners& Owners, const FBridgeHall& Hall, const FFitInputs& Inputs, FString& OutError);

	/** platform_fan.surface: one authored blade (a platform_fans.json entry) as one detail level, in centimetres from its root. */
	bool PlatformFan(const FJsonObject& Blade, const FString& Kind, bool bStripe, int32 Level, FMesh& OutMesh, FString& OutError);
}
