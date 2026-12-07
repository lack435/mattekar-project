#include "AcUiPresentation.h"

#include "AcSettingsModel.h"
#include "AcTextStyle.h"
#include "MattekarPlayerSettings.h"

#include "Engine/UserInterfaceSettings.h"

namespace
{
	TOptional<bool> GHighContrastOverride;
	TOptional<float> GTextScaleOverride;
	TOptional<float> GUiScaleOverride;
	/** The UI Scale in effect before the override, which its end puts back. */
	float GUiScaleBeforeOverride = 1.0f;

	/** End the UI Scale override, putting back the scale in effect before it. */
	void EndUiScaleOverride()
	{
		if (GUiScaleOverride.IsSet())
		{
			GUiScaleOverride.Reset();
			GetMutableDefault<UUserInterfaceSettings>()->ApplicationScale = GUiScaleBeforeOverride;
		}
	}
}

namespace AcUiPresentation
{
	bool IsHighContrast()
	{
		return GHighContrastOverride.IsSet() ? GHighContrastOverride.GetValue()
			: UMattekarPlayerSettings::Get()->GetHighContrastUi();
	}

	float GetTextScale()
	{
		return GTextScaleOverride.IsSet() ? GTextScaleOverride.GetValue()
			: UMattekarPlayerSettings::Get()->GetTextScale();
	}

	FSnapshot Capture()
	{
		FSnapshot Snapshot;
		Snapshot.TextScale = GetTextScale();
		Snapshot.bHighContrast = IsHighContrast();
		return Snapshot;
	}

	void RefreshIfChanged(const FSnapshot& Previous)
	{
		const FSnapshot Now = Capture();
		if (!FMath::IsNearlyEqual(Previous.TextScale, Now.TextScale) ||
			Previous.bHighContrast != Now.bHighContrast)
		{
			AcTextStyle::RefreshPresentation(Previous.TextScale, Previous.bHighContrast);
		}
	}

	void SetHighContrastOverride(TOptional<bool> Value)
	{
		const FSnapshot Previous = Capture();
		GHighContrastOverride = Value;
		RefreshIfChanged(Previous);
	}

	void SetTextScaleOverride(TOptional<float> Value)
	{
		const FSnapshot Previous = Capture();
		GTextScaleOverride.Reset();
		if (Value.IsSet())
		{
			GTextScaleOverride = FMath::Clamp(Value.GetValue(), FMattekarLocalSettingsValues::MinTextScale,
				FMattekarLocalSettingsValues::MaxTextScale);
		}
		RefreshIfChanged(Previous);
	}

	TOptional<bool> GetHighContrastOverride()
	{
		return GHighContrastOverride;
	}

	TOptional<float> GetTextScaleOverride()
	{
		return GTextScaleOverride;
	}

	float GetUiScale()
	{
		return GetDefault<UUserInterfaceSettings>()->ApplicationScale;
	}

	void SetUiScaleOverride(TOptional<float> Value)
	{
		if (!Value.IsSet())
		{
			EndUiScaleOverride();
			return;
		}
		UUserInterfaceSettings* Settings = GetMutableDefault<UUserInterfaceSettings>();
		if (!GUiScaleOverride.IsSet())
		{
			GUiScaleBeforeOverride = Settings->ApplicationScale;
		}
		GUiScaleOverride = FMath::Clamp(Value.GetValue(), FMattekarLocalSettingsValues::MinUiScale,
			FMattekarLocalSettingsValues::MaxUiScale);
		// In memory only (never SaveConfig): the game layer reads it on its next layout.
		Settings->ApplicationScale = GUiScaleOverride.GetValue();
	}

	TOptional<float> GetUiScaleOverride()
	{
		return GUiScaleOverride;
	}

	void ClearSessionOverride()
	{
		ApplyPlayerSettings([]() {});
	}

	void ApplyPlayerSettings(TFunctionRef<void()> Apply)
	{
		const FSnapshot Previous = Capture();
		GHighContrastOverride.Reset();
		GTextScaleOverride.Reset();
		// The scale in effect before the override; a Settings apply then writes the player's own.
		EndUiScaleOverride();
		Apply();
		RefreshIfChanged(Previous);
	}
}
