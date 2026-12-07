#pragma once

#include "Engine/DeveloperSettings.h"

#include "AcEditorStartupSettings.generated.h"

/**
 * The "Editor Startup" page in Editor Preferences, saved per user. Engine startup code in the fork
 * (LaunchEngineLoop.cpp for the splash, MainFrameModule.cpp for the main window) reads
 * bLaunchEditorInBackground from the ini by section and key name, because the splash shows before this
 * module loads. Renaming the class, the module or the property silently breaks that read.
 * The project default (on) is in Config/DefaultEditorPerProjectUserSettings.ini.
 */
UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "Editor Startup"))
class UAcEditorStartupSettings final : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	void PostInitProperties() override;

private:
	/** Start the editor with no splash screen and its main window shown behind other windows, without taking focus. PIE and immersive starts come to the front as usual. Takes effect on the next editor launch. */
	UPROPERTY(config, EditAnywhere, Category = "Startup", meta = (ConfigRestartRequired = true))
	bool bLaunchEditorInBackground = true;
};
