#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/SoftObjectPath.h"

#include "AcUiThemeSettings.generated.h"

/**
 * ADR 0046 P3: the theme overlays mods add. The shipped list is empty; a mod's
 * overlay goes in user config, the same route as `ModWidgetClasses`:
 *
 *   [/Script/AcBridge.AcUiThemeSettings]
 *   +ThemeOverlays=/MyUiMod/UI/DA_MyTheme.DA_MyTheme
 *
 * The list is read at the theme's explicit load points (engine start, a theme reload, an edit
 * here), never while painting. `ac.UiMods 0` leaves it out.
 */
UCLASS(config = Game, defaultconfig, meta = (DisplayName = "Mattekar UI Theme"))
class ACBRIDGE_API UAcUiThemeSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Theme overlay assets (UAcUiThemeOverlay), merged over the shipped theme in list order: the last wins. */
	UPROPERTY(config, EditAnywhere, Category = "Theme", meta = (AllowedClasses = "/Script/AcBridge.AcUiThemeOverlay"))
	TArray<FSoftObjectPath> ThemeOverlays;

#if WITH_EDITOR
	/** An edit to the list reloads the theme at once. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
