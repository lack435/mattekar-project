#include "AcNightMode.h"

#include "HAL/IConsoleManager.h"

namespace AcNightMode
{
	static TAutoConsoleVariable<int32> CVarNightMode(TEXT("ac.NightMode"), -1,
		TEXT("Night mode override for tuning and captures (-1 = the player's Graphics setting, 0 = Moody,\n")
		TEXT("1 = Bright)."));

	// Bright's values, tuned over the #5352 night baseline (Holtburg woods and Shoushi rain):
	// stronger directional moonlight plus deeper shadow-only local exposure and shadow gamma,
	// with less flat ambient/exposure wash so bright night still reads as moonlit night.
	static TAutoConsoleVariable<float> CVarBrightAutoExposureNightOffsetEV(
		TEXT("ac.NightBright.AutoExposureNightOffsetEV"), -0.1f,
		TEXT("Night mode Bright's ac.AutoExposureNightOffsetEV (Moody -0.3)."));
	static TAutoConsoleVariable<float> CVarBrightWorldAmbientScaleNight(
		TEXT("ac.NightBright.WorldAmbientScaleNight"), 36.0f,
		TEXT("Night mode Bright's ac.WorldAmbientScaleNight (Moody 32)."));
	static TAutoConsoleVariable<float> CVarBrightMoonLux(
		TEXT("ac.NightBright.MoonLux"), 90.0f,
		TEXT("Night mode Bright's ac.MoonLux (Moody 60)."));
	static TAutoConsoleVariable<float> CVarBrightLumenSkylightLeakNight(
		TEXT("ac.NightBright.LumenSkylightLeakNight"), 0.80f,
		TEXT("Night mode Bright's ac.LumenSkylightLeakNight (Moody 0.65)."));
	static TAutoConsoleVariable<float> CVarBrightNightGrassBrightness(
		TEXT("ac.NightBright.NightGrassBrightness"), 0.40f,
		TEXT("Night mode Bright's ac.NightGrassBrightness (Moody 0.3)."));
	static TAutoConsoleVariable<float> CVarBrightNightCharacterAmbient(
		TEXT("ac.NightBright.NightCharacterAmbient"), 14.0f,
		TEXT("Night mode Bright's ac.NightCharacterAmbient (Moody 10)."));
	static TAutoConsoleVariable<float> CVarBrightNightFogDensity(
		TEXT("ac.NightBright.weather.NightFogDensity"), 0.04f,
		TEXT("Night mode Bright's ac.weather.NightFogDensity (Moody 0.1)."));
	static TAutoConsoleVariable<float> CVarBrightNightMistBrightness(
		TEXT("ac.NightBright.weather.NightMistBrightness"), 0.0f,
		TEXT("Night mode Bright's ac.weather.NightMistBrightness (Moody 0). Any value above 0 turns the night\n")
		TEXT("haze from absorbing to scattering, which lets the sky light it into a lavender veil."));
	static TAutoConsoleVariable<float> CVarBrightNightShadowGamma(
		TEXT("ac.NightBright.NightShadowGamma"), 1.12f,
		TEXT("Night mode Bright's ac.NightShadowGamma (Moody 1.08)."));
	static TAutoConsoleVariable<float> CVarBrightNightShadowMax(
		TEXT("ac.NightBright.NightShadowMax"), 0.05f,
		TEXT("Night mode Bright's ac.NightShadowMax (Moody 0.04)."));
	static TAutoConsoleVariable<float> CVarBrightNightLocalExposureShadowScale(
		TEXT("ac.NightBright.NightLocalExposureShadowScale"), 0.68f,
		TEXT("Night mode Bright's ac.NightLocalExposureShadowScale (Moody 0.80)."));

	struct FBrightControl
	{
		const TCHAR* Name = nullptr;
		TAutoConsoleVariable<float>* Tuning = nullptr;
	};

	static const FBrightControl BrightControls[] = {
		{TEXT("ac.AutoExposureNightOffsetEV"), &CVarBrightAutoExposureNightOffsetEV},
		{TEXT("ac.WorldAmbientScaleNight"), &CVarBrightWorldAmbientScaleNight},
		{TEXT("ac.MoonLux"), &CVarBrightMoonLux},
		{TEXT("ac.LumenSkylightLeakNight"), &CVarBrightLumenSkylightLeakNight},
		{TEXT("ac.NightGrassBrightness"), &CVarBrightNightGrassBrightness},
		{TEXT("ac.NightCharacterAmbient"), &CVarBrightNightCharacterAmbient},
		{TEXT("ac.weather.NightFogDensity"), &CVarBrightNightFogDensity},
		{TEXT("ac.weather.NightMistBrightness"), &CVarBrightNightMistBrightness},
		{TEXT("ac.NightShadowGamma"), &CVarBrightNightShadowGamma},
		{TEXT("ac.NightShadowMax"), &CVarBrightNightShadowMax},
		{TEXT("ac.NightLocalExposureShadowScale"), &CVarBrightNightLocalExposureShadowScale},
	};

	static float BrightValue(const FBrightControl& Control)
	{
		// A typed NaN would otherwise reach the control and re-apply every frame (NaN != NaN).
		const float Value = Control.Tuning->GetValueOnGameThread();
		return FMath::IsFinite(Value) ? Value : FCString::Atof(*Control.Tuning->AsVariable()->GetDefaultValue());
	}

	TArray<FPresetValue> BrightPreset()
	{
		TArray<FPresetValue> Values;
		Values.Reserve(UE_ARRAY_COUNT(BrightControls));
		for (const FBrightControl& Control : BrightControls)
		{
			Values.Add({Control.Name, BrightValue(Control)});
		}
		return Values;
	}

	EAcNightMode EffectiveMode(EAcNightMode PlayerMode)
	{
		switch (CVarNightMode.GetValueOnGameThread())
		{
		case 0:
			return EAcNightMode::Moody;
		case 1:
			return EAcNightMode::Bright;
		default:
			return PlayerMode;
		}
	}

	void ApplyPreset(TConstArrayView<FPresetValue> Values, EAcNightMode Mode)
	{
		for (const FPresetValue& Value : Values)
		{
			IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Value.Name);
			if (!Variable)
			{
				continue;
			}
			if (Mode == EAcNightMode::Bright)
			{
				Variable->Set(Value.Bright, ECVF_SetByGameOverride);
			}
			else
			{
				Variable->Unset(ECVF_SetByGameOverride);
			}
		}
	}

	bool Update(EAcNightMode Mode, TOptional<EAcNightMode>& InOutAppliedMode, TArray<float>& InOutAppliedBrightValues)
	{
		const bool bModeChanged = !InOutAppliedMode.IsSet() || InOutAppliedMode.GetValue() != Mode;
		// Moody reads none of Bright's values, so only a change of mode re-applies it.
		bool bBrightValuesChanged = false;
		if (Mode == EAcNightMode::Bright)
		{
			bBrightValuesChanged = InOutAppliedBrightValues.Num() != UE_ARRAY_COUNT(BrightControls);
			for (int32 Index = 0; !bBrightValuesChanged && Index < InOutAppliedBrightValues.Num(); ++Index)
			{
				bBrightValuesChanged = InOutAppliedBrightValues[Index] != BrightValue(BrightControls[Index]);
			}
		}
		if (!bModeChanged && !bBrightValuesChanged)
		{
			return false;
		}
		const TArray<FPresetValue> Preset = BrightPreset();
		ApplyPreset(Preset, Mode);
		InOutAppliedMode = Mode;
		InOutAppliedBrightValues.Reset();
		for (const FPresetValue& Value : Preset)
		{
			InOutAppliedBrightValues.Add(Value.Bright);
		}
		return true;
	}
}
