#pragma once

#include "AcMusicParameters.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

class FAcMusicInteriorTable;

// Who lives in each dungeon, from tools/music/build_dungeon_residents.py: the expected spawn
// slots per AC CreatureType in every dungeon-only landblock. Loading folds the types into
// music families and keeps a landblock's resident only when one family clearly dominates.
class FAcMusicResidentTable final
{
public:
	// A family needs this share of a dungeon's scored slots to be its resident.
	static constexpr double MinResidentShare = 0.67;
	// Fewer scored slots than this is too sparse a dungeon to have a resident.
	static constexpr double MinResidentSlots = 3.0;

	bool LoadShipped(const FAcMusicInteriorTable& Interiors, FString& OutError);
	// Hive landblocks never get a resident: their score already is the insects'.
	bool LoadFromString(const FString& Json, const FAcMusicInteriorTable& Interiors, FString& OutError);
	// The resident family of a landblock, or None.
	EAcMusicCreature Find(uint32 Landblock) const;
	int32 Num() const;

private:
	TMap<uint32, EAcMusicCreature> Residents;
};

// Whether an interior class can have a resident: the dungeon classes, not the friendly
// interiors and not the hive.
bool CanAcMusicInteriorHaveResident(EAcMusicInterior Interior);
