#pragma once

#include "Math/Color.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

class AActor;

/**
 * Exterior fixtures go dark by day and light at dusk (#3010). Retail leaves every setup light on
 * around the clock (SetLightHook state), so in Restored/Remastered an outdoor flame-coloured light
 * is scaled by its lamp's lit fraction of the night blend. Each lamp lights at its own point in
 * the dusk window, so a street comes on lamp by lamp; dawn runs in reverse.
 *
 * Interior lights never follow it: AC buildings have few windows, so interiors need their lights
 * by day. That includes the lamps retail lists among a landblock's statics but hangs inside a
 * building (landblock_object_cells.bin, #3080). Cool lights (portals, the Life Stone, magic) are
 * not fixtures and stay lit too. The Sanctuary guardian beacon (0200039C) and the stone braziers
 * (AcAuthoredProp::ERole::StoneBrazier, #4044) are open fires: they retain their continuous
 * retail fire and light rather than following the street-lamp schedule.
 */
namespace AcExteriorLightSchedule
{
	/** Component tag on a setup light that follows the schedule. */
	inline const FName LightTag(TEXT("MattekarExteriorSchedule"));

	/** Outdoor flame-coloured fixtures follow dusk; the guardian beacon and stone braziers burn continuously. */
	bool Follows(bool bOutdoor, const FLinearColor& Color, uint32 SetupId);

	/** True when the owner carries a light that follows the schedule. */
	bool OwnsScheduledLight(const AActor& Owner);

	/** ac.ExteriorLightsByNight, -1 = the Effects rendition decides (Classic keeps retail); never in a character
	 *  scene, whose lamps are always lit. */
	bool IsEnabled(uint8 EffectsRendition);

	/** Where in the dusk window this lamp lights (0 first .. 1 last), stable for its world position. */
	float DuskFraction(const AActor& Owner);
	float DuskFraction(const FVector& AbsoluteLocation);

	/** 0 dark .. 1 lit: a short fade upward from the lamp's point in [DuskStart, DuskEnd]. */
	float LitFraction(float NightBlend, float LampDuskFraction, float DuskStart, float DuskEnd);

	/** The lamp's lit fraction now, at the live night blend and window; 1 when the schedule is off. */
	float CurrentLitFraction(float LampDuskFraction, uint8 EffectsRendition);
}
