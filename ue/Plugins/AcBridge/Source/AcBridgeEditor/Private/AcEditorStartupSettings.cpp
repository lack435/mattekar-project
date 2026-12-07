#include "AcEditorStartupSettings.h"

#include "Misc/ConfigCacheIni.h"

void UAcEditorStartupSettings::PostInitProperties()
{
	Super::PostInitProperties();
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}
	// The setting was bLaunchEditorMinimized before the editor launched shown in the background. A value a
	// user saved under that key still decides; move it to the new key so the engine reads it from the next launch.
	const FString Section = GetClass()->GetPathName();
	const TCHAR* const LegacyKey = TEXT("bLaunchEditorMinimized");
	bool bLegacyValue = false;
	if (GConfig->GetBool(*Section, LegacyKey, bLegacyValue, GEditorPerProjectIni))
	{
		bLaunchEditorInBackground = bLegacyValue;
		GConfig->RemoveKey(*Section, LegacyKey, GEditorPerProjectIni);
		SaveConfig();
	}
}
