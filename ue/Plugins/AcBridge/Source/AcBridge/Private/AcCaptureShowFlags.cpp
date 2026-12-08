#include "AcCaptureShowFlags.h"

#include "Components/SceneCaptureComponent.h"

void AcSetCaptureShowFlags(USceneCaptureComponent& Capture, TConstArrayView<FAcCaptureShowFlag> Flags)
{
	TArray<FEngineShowFlagsSetting> Settings = Capture.GetShowFlagSettings();
	for (const FAcCaptureShowFlag& Flag : Flags)
	{
		FEngineShowFlagsSetting* Setting = Settings.FindByPredicate([&Flag](const FEngineShowFlagsSetting& Existing)
		{
			return Existing.ShowFlagName.Equals(Flag.Name, ESearchCase::IgnoreCase);
		});
		if (!Setting)
		{
			Setting = &Settings.AddDefaulted_GetRef();
			Setting->ShowFlagName = Flag.Name;
		}
		Setting->Enabled = Flag.bEnabled;
	}
	// Also applies them to ShowFlags now (UpdateShowFlags).
	Capture.SetShowFlagSettings(Settings);
}
