#include "AcBrightnessCalibration.h"
#include "AcSettingsModel.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "MattekarPlayerSettings.h"

// Provisional tuning (#1961 part 2): the user tunes these live and the defaults follow.
static TAutoConsoleVariable<float> CVarBrightnessCalibrationDarkestLevel(
	TEXT("ac.BrightnessCalibration.DarkestLevel"), 0.002f,
	TEXT("Linear grey of the darkest calibration symbol at Brightness 0 (0..1). Provisional."),
	ECVF_Default);
static TAutoConsoleVariable<float> CVarBrightnessCalibrationSymbolRatio(
	TEXT("ac.BrightnessCalibration.SymbolRatio"), 2.5f,
	TEXT("Each calibration symbol is this many times brighter than the one before (1..16). Provisional."),
	ECVF_Default);
static TAutoConsoleVariable<float> CVarBrightnessCalibrationStopsPerEV(
	TEXT("ac.BrightnessCalibration.StopsPerEV"), 1.0f,
	TEXT("Stops the calibration symbols brighten per EV of Brightness (0..4). Provisional."),
	ECVF_Default);
static TAutoConsoleVariable<float> CVarBrightnessCalibrationGamma(
	TEXT("ac.BrightnessCalibration.Gamma"), 1.0f,
	TEXT("Gamma applied to the calibration symbols' levels, level^(1/Gamma) (0.1..4). Provisional."),
	ECVF_Default);

static float SanitizeValue(float Value, float Default, float Min, float Max)
{
	return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Default;
}

namespace AcBrightnessCalibration
{
	FTuning SanitizeTuning(const FTuning& Tuning)
	{
		const FTuning Defaults;
		FTuning Result;
		Result.DarkestLevel = SanitizeValue(Tuning.DarkestLevel, Defaults.DarkestLevel, 0.0f, 1.0f);
		Result.SymbolRatio = SanitizeValue(Tuning.SymbolRatio, Defaults.SymbolRatio, 1.0f, 16.0f);
		Result.StopsPerEV = SanitizeValue(Tuning.StopsPerEV, Defaults.StopsPerEV, 0.0f, 4.0f);
		Result.Gamma = SanitizeValue(Tuning.Gamma, Defaults.Gamma, 0.1f, 4.0f);
		return Result;
	}

	FTuning ReadTuning()
	{
		FTuning Tuning;
		Tuning.DarkestLevel = CVarBrightnessCalibrationDarkestLevel.GetValueOnGameThread();
		Tuning.SymbolRatio = CVarBrightnessCalibrationSymbolRatio.GetValueOnGameThread();
		Tuning.StopsPerEV = CVarBrightnessCalibrationStopsPerEV.GetValueOnGameThread();
		Tuning.Gamma = CVarBrightnessCalibrationGamma.GetValueOnGameThread();
		return SanitizeTuning(Tuning);
	}

	float SymbolLevel(int32 Index, float BrightnessEV, const FTuning& Tuning)
	{
		const FTuning Safe = SanitizeTuning(Tuning);
		const float EV = FMath::IsFinite(BrightnessEV)
			? FMath::Clamp(BrightnessEV, FMattekarLocalSettingsValues::MinBrightnessEV,
				FMattekarLocalSettingsValues::MaxBrightnessEV)
			: 0.0f;
		const int32 SafeIndex = FMath::Clamp(Index, 0, SymbolCount - 1);
		const float Linear = FMath::Clamp(Safe.DarkestLevel
			* FMath::Pow(Safe.SymbolRatio, static_cast<float>(SafeIndex))
			* FMath::Pow(2.0f, Safe.StopsPerEV * EV), 0.0f, 1.0f);
		return FMath::Pow(Linear, 1.0f / Safe.Gamma);
	}

	bool ShouldOffer(const FGate& Gate)
	{
		return Gate.Mode == EAcPreWorldPresentationMode::CharacterList && Gate.bRosterReady
			&& !Gate.bCalibrated && Gate.bSettingsIdle && Gate.bAutoOpenAllowed;
	}

	bool StageAnswer(UAcSettingsModel& Model, UMattekarPlayerSettings& Settings, bool bContinue,
		float BrightnessEV)
	{
		if (Model.IsDirty())
		{
			return false;
		}
		Settings.SetBrightnessCalibrated(true);
		if (bContinue)
		{
			FMattekarLocalSettingsValues& Draft = Model.EditDraft();
			Draft.BrightnessEV = FMath::IsFinite(BrightnessEV)
				? FMath::Clamp(BrightnessEV, FMattekarLocalSettingsValues::MinBrightnessEV,
					FMattekarLocalSettingsValues::MaxBrightnessEV)
				: Draft.BrightnessEV;
			Model.RefreshDirty();
		}
		return true;
	}
}
