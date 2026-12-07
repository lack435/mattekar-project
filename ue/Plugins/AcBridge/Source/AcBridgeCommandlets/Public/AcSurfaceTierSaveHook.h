#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

/**
 * Issue #4591: a tier-gated world master gets its four surface tier MICs and its
 * authored_surface_tiers.json entry whenever a running editor saves it, whichever importer or editor
 * action saved it. Importers used to call ue/Tools/authored_surface_tiers.py themselves, and the ones
 * that forgot shipped masters the WorldMaterialWeather sweep rejects. A commandlet cannot pass the
 * script's shader-map guard, so there the hook logs the editor command to run instead.
 */
namespace AcSurfaceTierSaveHook
{
	void Install();
	void Uninstall();

	/**
	 * Author the tier sets of the masters saved since the last flush. It runs at the end of every
	 * editor frame; the editor console also calls it right after a py command, so an importer run
	 * through the console reports the refresh (and fails with it) in the same call. Returns false when
	 * the refresh failed; OutLog carries the script's output either way, empty when nothing was pending.
	 */
	ACBRIDGECOMMANDLETS_API bool Flush(FString& OutLog);
}
