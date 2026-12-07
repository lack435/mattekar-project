#pragma once

#include "AcMusicParameters.h"
#include "Internationalization/Text.h"

// Session-only audition controls. Music Volume remains the ordinary saved setting.
struct FAcMusicLabControls
{
	bool bEnabled = true;
	bool bPreview = false;
	int32 BiomeOverride = -1;
	float DangerOverride = -1.0f;
	int32 CreatureOverride = -1;
	EAcMusicInstrument Instrument = EAcMusicInstrument::Off;
	int32 Melody = 0;
};

struct FAcMusicLabState
{
	FAcMusicLabControls Controls{};
	FAcMusicDiagnostics Diagnostics{};
	bool bActive = false;
	bool bSourceAvailable = false;
	bool bRecording = false;
	bool bSavingRecording = false;
	float RecordingSeconds = 0.0f;
	float Danger = 0.0f;
	float MusicVolume = 1.0f;
	float PresentationGain = 0.0f;
	int32 NearbyCreatures = 0;
	EAcMusicBiome Biome = EAcMusicBiome::Grassland;
	EAcMusicCreature Creature = EAcMusicCreature::None;
	FText StatusText{};
};
