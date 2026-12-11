#pragma once

#include "AcMusicParameters.h"
#include "HAL/Platform.h"

// The drive a named region's score brings into the pool, or None: war drums for the Tumerok
// and Viamontian lands (Marae Lassel, Aphus Lassel, the Halaetan Isles), tremolo dread for the
// Singularity Caul and the Dark Isle, and Spanish compas for the Northern Direlands canyon.
// It applies only while that region's own score plays.
EAcMusicDangerDrive GetAcMusicRegionalDrive(EAcMusicNamedRegion Region);

// Whether a region keeps its own regional drive exclusively instead of alternating with the
// orchestral global pool (whose fixed D-Eb-F-A bass and dark brass clash with moving Spanish
// Andalusian and Phrygian Dominant harmonies).
bool IsAcMusicRegionalDriveExclusive(EAcMusicNamedRegion Region);

// The active chord (three guitar tones and bass, relative to D3 = 50, dark-shifted when bDark)
// for Northern Direlands track (0 Arroyo, 1 Trail, 2 Wash) at Bar and EighthOfBar.
void GetAcNorthernDirelandsHarmony(int32 Track, uint64 Bar, int32 EighthOfBar, bool bDark,
	int32 (&OutTones)[3], int32& OutBass);

// Extracts a Spanish trumpet call pair (lower -> upper, relative to RootMidi) from Tones, folded
// into MIDI 60..71 so calls stay inside TrumpetStaccato's recorded band at any allowed RootMidi.
void GetAcSpanishCallTones(int32 RootMidi, const int32 (&Tones)[3], int32& OutLow, int32& OutHigh);

// Folds a guitar chord tone (relative to RootMidi) into ClassicalGuitar's recorded band (MIDI 40..77)
// while preserving its pitch class, so low or high roots never drop voices in samples-only playback.
int32 FoldAcSpanishGuitarTone(int32 RootMidi, int32 Tone);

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
