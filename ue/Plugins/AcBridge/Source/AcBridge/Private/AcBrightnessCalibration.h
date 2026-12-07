#pragma once

#include "AcPreWorldModel.h"
#include "HAL/Platform.h"

class UAcSettingsModel;
class UMattekarPlayerSettings;

/**
 * The first-run brightness calibration's pure rules (#1961 part 2): when character select offers
 * it, the grey each symbol paints at a brightness, and how an answer is staged into the settings
 * draft. The layer (UAcBrightnessCalibrationLayer) and the settings subsystem call these; the
 * tests call them directly.
 */
namespace AcBrightnessCalibration
{
	inline constexpr int32 SymbolCount = 6;
	/** The keyboard step, the same 0.05 EV the Settings Brightness row steps by. */
	inline constexpr float StepEV = 0.05f;

	/** The symbol ramp, read from the provisional ac.BrightnessCalibration.* cvars. */
	struct FTuning
	{
		float DarkestLevel = 0.002f;
		float SymbolRatio = 2.5f;
		float StopsPerEV = 1.0f;
		float Gamma = 1.0f;
	};

	/** The cvars, sanitized: a non-finite value is its default, the rest clamped to a sane range. */
	FTuning ReadTuning();
	FTuning SanitizeTuning(const FTuning& Tuning);

	/**
	 * The linear grey (0..1) symbol Index paints at BrightnessEV:
	 * DarkestLevel * SymbolRatio^Index * 2^(StopsPerEV * EV), clamped to 0..1, then ^(1/Gamma).
	 * EV is clamped to the Brightness range; a non-finite EV reads as 0.
	 */
	float SymbolLevel(int32 Index, float BrightnessEV, const FTuning& Tuning);

	struct FGate
	{
		EAcPreWorldPresentationMode Mode = EAcPreWorldPresentationMode::Disconnected;
		/** The roster is settled: not a waiting state and not stale. */
		bool bRosterReady = false;
		bool bCalibrated = false;
		/** The settings draft equals the committed values, nothing is pending, the System Menu is closed. */
		bool bSettingsIdle = false;
		/** Not the editor, not an unattended run. */
		bool bAutoOpenAllowed = false;
	};

	/** Whether character select should open the calibration by itself now. */
	bool ShouldOffer(const FGate& Gate);

	/**
	 * Stage an answer: marks Settings calibrated and, for Continue, puts the (clamped) EV in the
	 * draft. Refuses, changing nothing, while the draft holds unapplied edits. The caller saves
	 * through ApplyDraft, which writes the whole settings object, the flag included.
	 */
	bool StageAnswer(UAcSettingsModel& Model, UMattekarPlayerSettings& Settings, bool bContinue,
		float BrightnessEV);
}
