#pragma once

#include "AcMusicParameters.h"
#include "HAL/Platform.h"

// The drive a named region's score brings into the pool, or None: war drums for the Tumerok
// and Viamontian lands (Marae Lassel, Aphus Lassel, the Halaetan Isles), tremolo dread for the
// Singularity Caul and the Dark Isle. It applies only while that region's own score plays.
EAcMusicDangerDrive GetAcMusicRegionalDrive(EAcMusicNamedRegion Region);

// Chooses each danger engagement's drive, once, when its arc starts. Outside a region with a
// drive of its own it plays the global pool round-robin through a shuffled bag, never the same
// drive twice in a row (across a reshuffle too); inside one, engagements alternate between
// the regional drive and the next global one. Deterministic from the seed.
class FAcMusicDangerDriveSelector final
{
public:
	EAcMusicDangerDrive Pick(EAcMusicDangerDrive Regional, uint32 Seed);

private:
	EAcMusicDangerDrive NextGlobal(uint32 Seed);

	EAcMusicDangerDrive Bag[3]{EAcMusicDangerDrive::None, EAcMusicDangerDrive::None, EAcMusicDangerDrive::None};
	int32 BagIndex = 3;
	uint32 Round = 0;
	EAcMusicDangerDrive LastGlobal = EAcMusicDangerDrive::None;
	EAcMusicDangerDrive LastRegional = EAcMusicDangerDrive::None;
	bool bGlobalTurn = false;
};
