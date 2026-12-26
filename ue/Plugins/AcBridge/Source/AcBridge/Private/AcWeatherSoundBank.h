#pragma once

#include "AcRuntimeSound.h" // FAcRuntimeSoundData
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

// The prepared weather recordings (issue #2851): one looping rain bed and thunder takes in a near and
// a far range, read from the Weather folder of prepared sounds (AcPreparedSounds.h).

enum class EAcThunderRange : uint8
{
	Close,
	Near,
	Far,
};

enum class EAcWindBed : uint8
{
	Breeze,
	Storm,
	Desert,
};

class FAcWeatherSoundBank
{
public:
	// The editor reads the tracked folder; a packaged build reads the staged copy.
	static TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe> LoadShipped(FString& OutError);
	static TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe> Load(const FString& Directory, FString& OutError);

	const FAcRuntimeSoundData& GetRain() const { return Rain; }
	const FAcRuntimeSoundData* GetWind(EAcWindBed Bed) const
	{
		const FAcRuntimeSoundData& Slot = Bed == EAcWindBed::Storm ? WindStorm
			: (Bed == EAcWindBed::Desert ? WindDesert : WindBreeze);
		return Slot.FrameCount > 0 ? &Slot : nullptr;
	}
	const TArray<FAcRuntimeSoundData>& GetThunder(EAcThunderRange Range) const
	{
		if (Range == EAcThunderRange::Close)
		{
			return ThunderClose;
		}
		return Range == EAcThunderRange::Near ? ThunderNear : ThunderFar;
	}

private:
	FAcRuntimeSoundData Rain;
	FAcRuntimeSoundData WindBreeze;
	FAcRuntimeSoundData WindStorm;
	FAcRuntimeSoundData WindDesert;
	TArray<FAcRuntimeSoundData> ThunderClose;
	TArray<FAcRuntimeSoundData> ThunderNear;
	TArray<FAcRuntimeSoundData> ThunderFar;
};

// Pure presentation rules for the renderer, kept here so automation can test them directly.
namespace AcWeatherAudio
{
	// Bolts land 300-1400 m away (AcWeatherMath::LightningDistanceMeters):
	// < CloseThunderMaxMeters -> explosive very-close takes (with < RareCloseMaxMeters unlocking the rare mega-strike)
	// < NearThunderMaxMeters  -> snappy near/mid-distance cracks
	// >= NearThunderMaxMeters -> long-distance rolling rumbles
	constexpr float RareCloseMaxMeters = 385.0f;
	constexpr float CloseThunderMaxMeters = 520.0f;
	constexpr float NearThunderMaxMeters = 960.0f;

	EAcThunderRange ClassifyThunder(float DistanceMeters);

	// The take for one strike: deterministic per (epoch, seq), so a replayed strike sounds the same.
	// Falls back to neighboring ranges when the requested tier has no takes; INDEX_NONE when empty.
	// In the Close tier, takes beyond index 0 are reserved for rare ultra-close strikes (< RareCloseMaxMeters).
	int32 PickThunderTake(uint32 Epoch, uint32 Seq, int32 CloseCount, int32 NearCount, int32 FarCount,
		EAcThunderRange Range, float DistanceMeters, EAcThunderRange& OutRange);

	// How one strike sounds: matched directly to strike kind and distance (#8958).
	// Cloud-to-ground strikes crack sharply when close and roll deeper at range; intracloud sheets
	// stay warmer rolling sky rumbles.
	struct FAcThunderVoice
	{
		bool bAudible = false;
		EAcThunderRange Range = EAcThunderRange::Far;
		float Volume = 0.0f;
		float LowPassHz = 20000.0f;
		float Pitch = 1.0f;
	};

	// Exposure is the strike's max(0.18, 1 - shelter); shelter muffles thunder as it does the rain bed.
	FAcThunderVoice ShapeThunder(uint32 Epoch, uint32 Seq, float DistanceMeters, float Exposure, bool bReduced,
		bool bIntracloud = false);

	// Trim leading near-silence from a thunder recording (with a short fade-in) so the acoustic
	// onset lands right on the scheduled arrival beat.
	FAcRuntimeSoundData TrimThunderLeadIn(const FAcRuntimeSoundData& Source, float PeakThreshold = 0.14f,
		float MaxTrimSeconds = 0.35f);

	// True when Remastered must not voice a client-dispatched sound because the Weather bus owns it:
	// retail's storm-sky scripts play their own rain and thunder (ADR 0025 section 10). Original View
	// still replays them. A typed sound at the listener outside the ambient path is the server's own thunder, not a
	// script's, so both views voice it (#9654).
	bool IsReplacedRetailWeather(uint32 SoundId, uint32 Flags, bool bOriginalView);

	// Rain bed volume and its shelter low-pass.
	float RainVolume(float RainIntensity);
	float RainLowPassHz(float Shelter);

	// Ambient wind soundscape inputs and crossfaded voice shaping (#8997).
	struct FAcWindMixInput
	{
		float WindStrength = 0.0f;         // 0..1 smoothed weather wind strength
		float GustAirSpeedCmPerSec = 0.0f; // AcWindGust::AirVelocity magnitude at the listener (0..500 cm/s)
		float Shelter = 0.0f;              // 0..1 roof/canopy shelter
		float RainIntensity = 0.0f;        // 0..1 active rain
		float SnowIntensity = 0.0f;        // 0..1 active snow
		float DustActivity = 0.0f;         // 0..1 desert dust haze/activity
		bool bDesertClimate = false;       // desert terrain climate
		bool bSnowClimate = false;         // snow terrain climate
		bool bStormCapable = false;        // storm-capable weather profile
		bool bWinterBedActive = false;     // UAcWinterAudio already owns the light snow breeze on Ambience
	};

	struct FAcWindVoiceMix
	{
		float BreezeVolume = 0.0f;
		float StormVolume = 0.0f;
		float DesertVolume = 0.0f;
		float LowPassHz = 20000.0f;
		float Pitch = 1.0f;
	};

	FAcWindVoiceMix ShapeWind(const FAcWindMixInput& Input);
}
