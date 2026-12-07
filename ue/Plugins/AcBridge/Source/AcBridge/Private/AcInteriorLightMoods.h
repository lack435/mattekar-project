#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

// The mood of a building copy's interior lighting (#3091, ADR 0041 "Priority light slots"). The
// slot table is shared by every copy of a building family, but whether a copy is lived in or
// taken over is not: an abandoned town keeps the same buildings, full of monsters. A gloomy copy
// lights its rooms' gloomy slots to their gloomy minimum. Resources/Lighting/
// interior_light_moods_v1.json sets it statically: per landblock, or per building copy by any of
// its cells. A hand entry beats a generated one (tools/lighting seeds those from occupancy), then a
// cell entry beats a landblock entry, then the lowest cell. A copy no entry names is lived in.

enum class EAcInteriorLightMood : uint8
{
	Lived,
	Gloomy,
};

class FAcInteriorLightMoods
{
public:
	bool LoadFromString(const FString& Json, FString& OutError);

	/**
	 * The mood of the building copy in Landblock (0xXXYY). IsCopyCell says whether a full cell id
	 * of that landblock belongs to the copy.
	 */
	EAcInteriorLightMood Resolve(uint32 Landblock, TFunctionRef<bool(uint32 FullCellId)> IsCopyCell) const;

	int32 Num() const { return Entries.Num(); }

	/** The process-wide moods, loaded once on first use (none if the file is missing or bad). */
	static const FAcInteriorLightMoods& Shipped();
	/** Resources/Lighting/interior_light_moods_v1.json in the AcBridge plugin; empty if not found. */
	static FString ShippedPath();

private:
	struct FEntry
	{
		/** The full cell id of a cell entry; 0 for a landblock entry. */
		uint32 Cell = 0;
		EAcInteriorLightMood Mood = EAcInteriorLightMood::Lived;
		bool bHand = true;
	};
	/** Landblock (0xXXYY) -> its entries. */
	TMultiMap<uint32, FEntry> Entries;
};
