#include "AcDungeonMode.h"

#include "HAL/IConsoleManager.h"

namespace AcDungeonMode
{
	static TAutoConsoleVariable<int32> CVarDungeonMode(TEXT("ac.DungeonMode"), -1,
		TEXT("Dungeon lighting mode override for tuning and captures (-1 = the player's Graphics setting,\n")
		TEXT("0 = Moody, 1 = Bright)."));

	// Bright's values: step cleanly above Moody's baseline (Bias 0.0, DarkenEV 0.5, ViewerLight
	// 100 / 13 m / 2.4) with a wider shadow-casting viewer light, higher per-channel ambient,
	// looser interior light falloff and a gentle shadow lift so dark halls read easily without
	// blowing out ambient-only rooms like Black Spawn Den.
	static TAutoConsoleVariable<float> CVarBrightDungeonAutoExposureBias(
		TEXT("ac.DungeonBright.DungeonAutoExposureBias"), 0.35f,
		TEXT("Dungeon mode Bright's ac.DungeonAutoExposureBias (Moody 0.0)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonAutoExposureRangeEV(
		TEXT("ac.DungeonBright.DungeonAutoExposureRangeEV"), 2.5f,
		TEXT("Dungeon mode Bright's ac.DungeonAutoExposureRangeEV (Moody 2.5)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonAutoExposureDarkenEV(
		TEXT("ac.DungeonBright.DungeonAutoExposureDarkenEV"), 0.5f,
		TEXT("Dungeon mode Bright's ac.DungeonAutoExposureDarkenEV (Moody 0.5)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonAmbientScale(
		TEXT("ac.DungeonBright.DungeonAmbientScale"), 50.0f,
		TEXT("Dungeon mode Bright's ac.DungeonAmbientScale for native/retail dungeon geometry (Moody 30)."));
	static TAutoConsoleVariable<float> CVarBrightRemasteredDungeonAmbientScale(
		TEXT("ac.DungeonBright.RemasteredDungeonAmbientScale"), 28.0f,
		TEXT("Dungeon mode Bright's ac.RemasteredDungeonAmbientScale for Remastered dungeon geometry (Moody 16)."));
	static TAutoConsoleVariable<float> CVarBrightRemasteredPropDungeonAmbientScale(
		TEXT("ac.DungeonBright.RemasteredPropDungeonAmbientScale"), 10.0f,
		TEXT("Dungeon mode Bright's ac.RemasteredPropDungeonAmbientScale for authored dungeon props (Moody 4)."));
	static TAutoConsoleVariable<float> CVarBrightCharacterDungeonAmbientScale(
		TEXT("ac.DungeonBright.CharacterDungeonAmbientScale"), 18.0f,
		TEXT("Dungeon mode Bright's ac.CharacterDungeonAmbientScale for dungeon occupants (Moody 12)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonLumenDiffuseBoost(
		TEXT("ac.DungeonBright.DungeonLumenDiffuseBoost"), 2.0f,
		TEXT("Dungeon mode Bright's ac.DungeonLumenDiffuseBoost (Moody 2.0)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonLightIntensityScale(
		TEXT("ac.DungeonBright.DungeonLightIntensityScale"), 3.35f,
		TEXT("Dungeon mode Bright's ac.DungeonLightIntensityScale for Remastered/profiled dungeon lights (Moody 3.35)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonLightFalloffExponent(
		TEXT("ac.DungeonBright.DungeonLightFalloffExponent"), 3.5f,
		TEXT("Dungeon mode Bright's ac.DungeonLightFalloffExponent (Moody 5.0)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonRetailLightLevel(
		TEXT("ac.DungeonBright.DungeonRetailLightLevel"), -1.0f,
		TEXT("Dungeon mode Bright's ac.DungeonRetailLightLevel for retail dungeon lights (Moody -1 = follows ac.RetailLightLevel 400)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonShadowGamma(
		TEXT("ac.DungeonBright.DungeonShadowGamma"), 1.08f,
		TEXT("Dungeon mode Bright's ac.DungeonShadowGamma (Moody 1.0)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonShadowMax(
		TEXT("ac.DungeonBright.DungeonShadowMax"), 0.08f,
		TEXT("Dungeon mode Bright's ac.DungeonShadowMax (Moody 0.09)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonLocalExposureShadowScale(
		TEXT("ac.DungeonBright.DungeonLocalExposureShadowScale"), 0.80f,
		TEXT("Dungeon mode Bright's ac.DungeonLocalExposureShadowScale (Moody 1.0)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonViewerLightIntensity(
		TEXT("ac.DungeonBright.DungeonViewerLightIntensity"), 260.0f,
		TEXT("Dungeon mode Bright's ac.DungeonViewerLightIntensity (Moody 100)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonViewerLightRadiusM(
		TEXT("ac.DungeonBright.DungeonViewerLightRadiusM"), 18.0f,
		TEXT("Dungeon mode Bright's ac.DungeonViewerLightRadiusM (Moody 13 m)."));
	static TAutoConsoleVariable<float> CVarBrightDungeonViewerLightFalloff(
		TEXT("ac.DungeonBright.DungeonViewerLightFalloff"), 1.8f,
		TEXT("Dungeon mode Bright's ac.DungeonViewerLightFalloff (Moody 2.4)."));

	struct FBrightControl
	{
		const TCHAR* Name = nullptr;
		TAutoConsoleVariable<float>* Tuning = nullptr;
	};

	static const FBrightControl BrightControls[] = {
		{TEXT("ac.DungeonAutoExposureBias"), &CVarBrightDungeonAutoExposureBias},
		{TEXT("ac.DungeonAutoExposureRangeEV"), &CVarBrightDungeonAutoExposureRangeEV},
		{TEXT("ac.DungeonAutoExposureDarkenEV"), &CVarBrightDungeonAutoExposureDarkenEV},
		{TEXT("ac.DungeonAmbientScale"), &CVarBrightDungeonAmbientScale},
		{TEXT("ac.RemasteredDungeonAmbientScale"), &CVarBrightRemasteredDungeonAmbientScale},
		{TEXT("ac.RemasteredPropDungeonAmbientScale"), &CVarBrightRemasteredPropDungeonAmbientScale},
		{TEXT("ac.CharacterDungeonAmbientScale"), &CVarBrightCharacterDungeonAmbientScale},
		{TEXT("ac.DungeonLumenDiffuseBoost"), &CVarBrightDungeonLumenDiffuseBoost},
		{TEXT("ac.DungeonLightIntensityScale"), &CVarBrightDungeonLightIntensityScale},
		{TEXT("ac.DungeonLightFalloffExponent"), &CVarBrightDungeonLightFalloffExponent},
		{TEXT("ac.DungeonRetailLightLevel"), &CVarBrightDungeonRetailLightLevel},
		{TEXT("ac.DungeonShadowGamma"), &CVarBrightDungeonShadowGamma},
		{TEXT("ac.DungeonShadowMax"), &CVarBrightDungeonShadowMax},
		{TEXT("ac.DungeonLocalExposureShadowScale"), &CVarBrightDungeonLocalExposureShadowScale},
		{TEXT("ac.DungeonViewerLightIntensity"), &CVarBrightDungeonViewerLightIntensity},
		{TEXT("ac.DungeonViewerLightRadiusM"), &CVarBrightDungeonViewerLightRadiusM},
		{TEXT("ac.DungeonViewerLightFalloff"), &CVarBrightDungeonViewerLightFalloff},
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

	EAcDungeonMode EffectiveMode(EAcDungeonMode PlayerMode)
	{
		switch (CVarDungeonMode.GetValueOnGameThread())
		{
		case 0:
			return EAcDungeonMode::Moody;
		case 1:
			return EAcDungeonMode::Bright;
		default:
			return PlayerMode;
		}
	}

	void ApplyPreset(TConstArrayView<FPresetValue> Values, EAcDungeonMode Mode)
	{
		for (const FPresetValue& Value : Values)
		{
			IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Value.Name);
			if (!Variable)
			{
				continue;
			}
			if (Mode == EAcDungeonMode::Bright)
			{
				Variable->Set(Value.Bright, ECVF_SetByGameOverride);
			}
			else
			{
				Variable->Unset(ECVF_SetByGameOverride);
			}
		}
	}

	bool Update(EAcDungeonMode Mode, TOptional<EAcDungeonMode>& InOutAppliedMode,
		TArray<float>& InOutAppliedBrightValues)
	{
		const bool bModeChanged = !InOutAppliedMode.IsSet() || InOutAppliedMode.GetValue() != Mode;
		// Moody reads none of Bright's values, so only a change of mode re-applies it.
		bool bBrightValuesChanged = false;
		if (Mode == EAcDungeonMode::Bright)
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
