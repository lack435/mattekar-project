#pragma once

#include "AcMusicParameters.h"
#include "HAL/Platform.h"

enum class EAcTerrainFootingV1 : uint8;
struct FPresentationSourceEpochV1;

// Rings sampled around the player for the shore: eight directions each.
inline constexpr float AcMusicShoreRings[] = {24.0f, 48.0f, 72.0f};
// Water this close turns a sandy footing into the coast.
inline constexpr float AcMusicShoreEnterMeters = 48.0f;
// Once on the coast, water this close keeps it there, so walking the tideline never flips it.
inline constexpr float AcMusicShoreStayMeters = 72.0f;

// Whether the player is on the coast: sand or water underfoot with water within
// AcMusicShoreEnterMeters (a lake shore counts). Once there, it holds while water stays within
// AcMusicShoreStayMeters while the footing stays sand or water; any other footing ends it.
// NearestWaterMeters is the smallest ring with a water sample, or any larger value when none has one.
bool IsAcMusicCoast(EAcTerrainFootingV1 Underfoot, float NearestWaterMeters, bool bWasCoast);

// Whether the coast found last time may hold now (the bWasCoast of IsAcMusicCoast): only within
// the presentation epoch it was found in, so after a teleport or on a new character the coast
// must meet AcMusicShoreEnterMeters afresh.
bool IsAcMusicCoastHeld(EAcMusicBiome PreviousBiome, const FPresentationSourceEpochV1& PreviousEpoch,
	const FPresentationSourceEpochV1& Epoch);
