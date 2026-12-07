#pragma once

#include "AcPreWorldModel.h"
#include "HAL/Platform.h"

class UAcSettingsModel;
class UMattekarPlayerSettings;
struct FAcInputBindingSet;

/**
 * The first-run keybind prompt's pure rules (#3699): when character select offers it, whether an account's bindings
 * are its own, and how an answer is staged into the settings draft. The layer (UAcKeybindPresetLayer) and the
 * settings subsystem call these; the tests call them directly.
 */
namespace AcKeybindPresetPrompt
{
	enum class EAnswer : uint8
	{
		Modern,
		Classic,
		/** Only offered to an account whose bindings are its own (IsCustomized). */
		Keep,
		/** #3700: only offered when the player has a retail keymap that parses (AcRetailKeymap). */
		Import,
	};

	struct FGate
	{
		EAcPreWorldPresentationMode Mode = EAcPreWorldPresentationMode::Disconnected;
		/** The roster is settled: not a waiting state and not stale. */
		bool bRosterReady = false;
		bool bChosen = false;
		/** The settings draft equals the committed values, nothing is pending, the System Menu is closed. */
		bool bSettingsIdle = false;
		/** Not the editor, not an unattended run. */
		bool bAutoOpenAllowed = false;
		/** The brightness calibration has been answered and is not open: the prompts come one after the other. */
		bool bBrightnessCalibrationDone = false;
	};

	/** Whether character select should open the prompt by itself now. */
	bool ShouldOffer(const FGate& Gate);

	/** Whether Bindings are neither preset's: the prompt then offers Keep, and Keep is its default. */
	bool IsCustomized(const FAcInputBindingSet& Bindings);

	/** The answer Escape and the first focus give: Keep for customized bindings, else Modern (today's keys). */
	EAnswer DefaultAnswer(bool bCustomized);

	/**
	 * Stage an answer: marks the prompt answered and, for Modern or Classic, makes it the machine's preset (the
	 * bindings an account with none saved starts from) and puts its bindings in the draft. Import puts Imported in
	 * the draft and makes Classic, the base it was imported over, the machine's preset. Refuses, changing nothing,
	 * while the draft holds unapplied edits. The caller saves through ApplyDraft, which writes the whole settings
	 * object, the flag included, and the account's bindings.
	 */
	bool StageAnswer(UAcSettingsModel& Model, UMattekarPlayerSettings& Settings, EAnswer Answer,
		const FAcInputBindingSet& Imported);
}
