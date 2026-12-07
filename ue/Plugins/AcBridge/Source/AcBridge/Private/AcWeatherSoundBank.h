#pragma once

#include "AcRuntimeSound.h" // FAcRuntimeSoundData
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

// The prepared weather recordings (issue #2851): one looping rain bed and thunder takes in a near and
// a far range, read from the Weather folder of prepared sounds (AcPreparedSounds.h).

enum class EAcThunderRange : uint8
{
	Near,
	Far,
};

class FAcWeatherSoundBank
{
public:
	// The editor reads the tracked folder; a packaged build reads the staged copy.
	static TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe> LoadShipped(FString& OutError);
	static TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe> Load(const FString& Directory, FString& OutError);

	const FAcRuntimeSoundData& GetRain() const { return Rain; }
	const TArray<FAcRuntimeSoundData>& GetThunder(EAcThunderRange Range) const
	{
		return Range == EAcThunderRange::Near ? ThunderNear : ThunderFar;
	}

private:
	FAcRuntimeSoundData Rain;
	TArray<FAcRuntimeSoundData> ThunderNear;
	TArray<FAcRuntimeSoundData> ThunderFar;
};

// Pure presentation rules for the renderer, kept here so automation can test them directly.
namespace AcWeatherAudio
{
	// Bolts land 300-1400 m away (AcWeatherMath::LightningDistanceMeters); a near take has a sharp crack.
	constexpr float NearThunderMaxMeters = 750.0f;

	EAcThunderRange ClassifyThunder(float DistanceMeters);

	// The take for one strike: deterministic per (epoch, seq), so a replayed strike sounds the same.
	// Falls back to the other range when this range has no takes; INDEX_NONE when the bank has none.
	int32 PickThunderTake(uint32 Epoch, uint32 Seq, int32 NearCount, int32 FarCount, EAcThunderRange Range,
		EAcThunderRange& OutRange);

	// How one strike sounds. Most lightning is heard faintly or not at all; a loud strike is the
	// occasional event (listener direction, #2851). Deterministic per (epoch, seq).
	struct FAcThunderVoice
	{
		bool bAudible = false;
		EAcThunderRange Range = EAcThunderRange::Far;
		float Volume = 0.0f;
		float LowPassHz = 20000.0f;
	};
	// About one strike in three is heard at all (halved after a longer listen, #2851).
	constexpr float SilentThunderShare = 0.675f; // too far away to hear: a flash only
	constexpr float DistantThunderShare = 0.25f; // a faint, dull rumble; the rest are the loud ones

	// Exposure is the strike's max(0.18, 1 - shelter); shelter muffles thunder as it does the rain bed.
	FAcThunderVoice ShapeThunder(uint32 Epoch, uint32 Seq, float DistanceMeters, float Exposure, bool bReduced);

	// True when Remastered must not voice a client-dispatched sound because the Weather bus owns it:
	// retail's storm-sky scripts play their own rain and thunder (ADR 0025 section 10). Original View
	// still replays them.
	bool IsReplacedRetailWeather(uint32 SoundId, bool bOriginalView);

	// Rain bed volume and its shelter low-pass.
	float RainVolume(float RainIntensity);
	float RainLowPassHz(float Shelter);
}
