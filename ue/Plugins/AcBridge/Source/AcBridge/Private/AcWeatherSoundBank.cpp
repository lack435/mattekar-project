#include "AcWeatherSoundBank.h"

#include "AcPreparedSounds.h"
#include "Math/UnrealMathUtility.h"
#include "Util/AcWeatherMath.h" // Mix32, the strike hash the weather domain already uses

TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe> FAcWeatherSoundBank::LoadShipped(FString& OutError)
{
	return Load(AcPreparedSounds::ShippedDirectory(TEXT("Weather")), OutError);
}

TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe> FAcWeatherSoundBank::Load(const FString& Directory,
	FString& OutError)
{
	TArray<AcPreparedSounds::FSound> Sounds;
	if (!AcPreparedSounds::Load(Directory, Sounds, OutError))
	{
		OutError = TEXT("weather: ") + OutError;
		return nullptr;
	}
	TSharedRef<FAcWeatherSoundBank, ESPMode::ThreadSafe> Bank = MakeShared<FAcWeatherSoundBank, ESPMode::ThreadSafe>();
	int32 RainCount = 0;
	for (AcPreparedSounds::FSound& Sound : Sounds)
	{
		if (Sound.Role == TEXT("rain"))
		{
			Bank->Rain = MoveTemp(Sound.Data);
			++RainCount;
		}
		else if (Sound.Role == TEXT("thunder_near"))
		{
			Bank->ThunderNear.Add(MoveTemp(Sound.Data));
		}
		else if (Sound.Role == TEXT("thunder_far"))
		{
			Bank->ThunderFar.Add(MoveTemp(Sound.Data));
		}
		else
		{
			OutError = FString::Printf(TEXT("unknown weather sound role: %s"), *Sound.Role);
			return nullptr;
		}
	}
	if (RainCount != 1 || (Bank->ThunderNear.IsEmpty() && Bank->ThunderFar.IsEmpty()))
	{
		OutError = TEXT("weather sound manifest needs exactly one rain bed and at least one thunder take");
		return nullptr;
	}
	return Bank;
}

namespace AcWeatherAudio
{
	// The authored bolt range (AcWeatherMath::LightningDistanceMeters).
	static constexpr float NearestBoltMeters = 300.0f;
	static constexpr float FarthestBoltMeters = 1400.0f;

	static float DistanceAlpha(float DistanceMeters)
	{
		return FMath::Clamp((DistanceMeters - NearestBoltMeters) / (FarthestBoltMeters - NearestBoltMeters),
			0.0f, 1.0f);
	}

	EAcThunderRange ClassifyThunder(float DistanceMeters)
	{
		return DistanceMeters < NearThunderMaxMeters ? EAcThunderRange::Near : EAcThunderRange::Far;
	}

	int32 PickThunderTake(uint32 Epoch, uint32 Seq, int32 NearCount, int32 FarCount, EAcThunderRange Range,
		EAcThunderRange& OutRange)
	{
		OutRange = Range;
		int32 Count = Range == EAcThunderRange::Near ? NearCount : FarCount;
		if (Count <= 0)
		{
			OutRange = Range == EAcThunderRange::Near ? EAcThunderRange::Far : EAcThunderRange::Near;
			Count = OutRange == EAcThunderRange::Near ? NearCount : FarCount;
		}
		if (Count <= 0)
		{
			return INDEX_NONE;
		}
		return static_cast<int32>(AcWeatherMath::Mix32(Epoch ^ (Seq * 0x9e3779b9u) ^ 0x54484e44u)
			% static_cast<uint32>(Count));
	}

	static float LogLerp(float From, float To, float Alpha)
	{
		return FMath::Exp(FMath::Lerp(FMath::Loge(From), FMath::Loge(To), Alpha));
	}

	FAcThunderVoice ShapeThunder(uint32 Epoch, uint32 Seq, float DistanceMeters, float Exposure, bool bReduced)
	{
		FAcThunderVoice Voice{};
		const float Draw = static_cast<float>(AcWeatherMath::Mix32(Epoch ^ (Seq * 0x9e3779b9u) ^ 0x4c4f5544u)
			& 0x00ffffffu) / static_cast<float>(0x01000000u);
		if (Draw < SilentThunderShare)
		{
			return Voice;
		}
		const float Alpha = DistanceAlpha(DistanceMeters);
		float AirHz = 0.0f;
		if (Draw < SilentThunderShare + DistantThunderShare)
		{
			Voice.Range = EAcThunderRange::Far;
			Voice.Volume = FMath::Lerp(0.22f, 0.10f, Alpha);
			AirHz = LogLerp(1800.0f, 900.0f, Alpha);
		}
		else
		{
			// Air absorbs a farther bolt's highs and it is quieter, but gentler than inverse distance.
			Voice.Range = ClassifyThunder(DistanceMeters);
			Voice.Volume = 0.48f * FMath::Lerp(1.0f, 0.45f, Alpha);
			AirHz = LogLerp(16000.0f, 2500.0f, Alpha);
		}
		const float Shelter = FMath::Clamp((1.0f - Exposure) / 0.82f, 0.0f, 1.0f);
		Voice.bAudible = true;
		Voice.Volume *= (bReduced ? 0.56f : 1.0f) * Exposure;
		Voice.LowPassHz = FMath::Min(AirHz, RainLowPassHz(Shelter));
		return Voice;
	}

	bool IsReplacedRetailWeather(uint32 SoundId, bool bOriginalView)
	{
		// The Waves the retail storm-sky PhysicsScripts play through SoundTweaked hooks (the rain sky
		// objects' PES, see weather_profiles.json source_pes_ids; dump them with
		// `datpipe probe-motion-hooks <id>`): 0x33000428/0x3300042C (and their ping-pong partners
		// 0x33000429/0x3300042D) repeat the rain sample every 2.8 s, and 0x33000453 scatters thunder
		// over a 30 s cycle. Retail DIDs are stable for the one supported client build.
		static constexpr uint32 SkyWeatherWaves[] =
		{
			0x0A00038Bu, // rain
			0x0A0004D0u, 0x0A0004D1u, 0x0A0004D2u, // thunder
		};
		if (bOriginalView)
		{
			return false;
		}
		for (const uint32 Wave : SkyWeatherWaves)
		{
			if (Wave == SoundId)
			{
				return true;
			}
		}
		return false;
	}

	float RainVolume(float RainIntensity)
	{
		// Retail rain is always the 0.95 storm profile; about 0.3 there keeps the bed under the
		// ambience and music for long sessions (listener sign-off, #2851).
		return FMath::Clamp(RainIntensity * 0.32f, 0.0f, 0.4f);
	}

	float RainLowPassHz(float Shelter)
	{
		return FMath::Lerp(1400.0f, 20000.0f, 1.0f - FMath::Clamp(Shelter, 0.0f, 1.0f));
	}
}
