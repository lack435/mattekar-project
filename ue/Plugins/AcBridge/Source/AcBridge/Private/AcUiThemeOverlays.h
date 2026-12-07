#pragma once

#include "CoreMinimal.h"

class UAcUiThemeOverlay;

/**
 * The theme overlays in effect (ADR 0046 P3): the settings list and a tooling session overlay,
 * loaded only at the theme's explicit load points (engine start, a reload, a settings edit) and
 * held for the theme to merge, so resolving the theme never loads an asset.
 */
namespace AcUiThemeOverlays
{
	/**
	 * Load UAcUiThemeSettings' list (left out while `ac.UiMods` is 0) and keep it. Only at an
	 * explicit load point: AcUiTheme::Reload calls it.
	 */
	void Load();

	/** The overlays to merge, in order: the settings list, then the session overlay. */
	TArray<const UAcUiThemeOverlay*> Get();

	/** "<path>: <why>" for each listed overlay the last Load could not use. */
	const TArray<FString>& GetLoadProblems();

	/** Whether `ac.UiMods` lets the settings list in. */
	bool AreModsEnabled();

	/** Let go of every overlay (module shutdown, while the object system is still up). */
	void Shutdown();

#if !UE_BUILD_SHIPPING
	/**
	 * Tooling (`ac_ui theme op=overlay`): an overlay for this session, merged after the settings
	 * list whatever `ac.UiMods` says, never saved. "none" clears it. The theme reloads either way;
	 * false, with the reason, when the path is not an overlay asset (the session overlay is kept).
	 */
	bool SetSessionOverlay(const FString& Path, FString& OutError);

	/** The session overlay's path, or empty. */
	FString GetSessionOverlayPath();

	/** End a session overlay with the play session, reloading the theme if one was set. */
	void ClearSessionOverlay();
#endif
}
