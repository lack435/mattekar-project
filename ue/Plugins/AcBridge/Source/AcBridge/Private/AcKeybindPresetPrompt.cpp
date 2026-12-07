#include "AcKeybindPresetPrompt.h"

#include "AcInputActionCatalog.h"
#include "AcSettingsModel.h"
#include "MattekarPlayerSettings.h"

namespace AcKeybindPresetPrompt
{
	bool ShouldOffer(const FGate& Gate)
	{
		return Gate.Mode == EAcPreWorldPresentationMode::CharacterList && Gate.bRosterReady && !Gate.bChosen
			&& Gate.bSettingsIdle && Gate.bAutoOpenAllowed && Gate.bBrightnessCalibrationDone;
	}

	bool IsCustomized(const FAcInputBindingSet& Bindings)
	{
		for (const EAcInputPreset Preset : {EAcInputPreset::Modern, EAcInputPreset::Classic})
		{
			FAcInputBindingSet PresetBindings;
			PresetBindings.ResetToPreset(Preset);
			if (Bindings.Equals(PresetBindings))
			{
				return false;
			}
		}
		return true;
	}

	EAnswer DefaultAnswer(bool bCustomized)
	{
		return bCustomized ? EAnswer::Keep : EAnswer::Modern;
	}

	bool StageAnswer(UAcSettingsModel& Model, UMattekarPlayerSettings& Settings, EAnswer Answer,
		const FAcInputBindingSet& Imported)
	{
		if (Model.IsDirty())
		{
			return false;
		}
		Settings.SetKeybindPresetChosen(true);
		if (Answer == EAnswer::Import)
		{
			Settings.SetDefaultKeybindPreset(EAcInputPreset::Classic);
			Model.EditDraftBindings([&Imported](FAcInputBindingSet& Bindings) { Bindings = Imported; });
			Model.RefreshDirty();
		}
		else if (Answer != EAnswer::Keep)
		{
			const EAcInputPreset Preset = Answer == EAnswer::Classic ? EAcInputPreset::Classic : EAcInputPreset::Modern;
			Settings.SetDefaultKeybindPreset(Preset);
			Model.EditDraftBindings([Preset](FAcInputBindingSet& Bindings) { Bindings.ResetToPreset(Preset); });
			Model.RefreshDirty();
		}
		return true;
	}
}
