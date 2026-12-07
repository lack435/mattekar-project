#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * Where the Lighting menu's weather buttons go (#7210): on retail, the bridge SET_WEATHER_DAY_GROUP action the menu
 * publishes itself; on native, the session's day-group pin (ac.Native.CaptureDayGroup), which the native lighting, sky
 * rows, rain and thunder scripts and the published weather frame all read. The clock buttons go the same way (#7305):
 * the bridge SET_LIGHTING_PHASE action on retail, the session's day-phase hold (ac.Native.CaptureDayPhase) on native.
 */
namespace AcLightingMenuWeather
{
	/** True when the buttons drive a native session: a running play world's backend, else the one the next PIE uses. */
	bool IsNativeActive();

	/** Pins the native day group, or with INDEX_NONE follows the server calendar again. False when the build has no pin. */
	bool PinNative(int32 DayGroup);

	/** The native pin's day group, or INDEX_NONE while it follows the server calendar (or the build has no pin). */
	int32 GetNativePin();

	/**
	 * Routes one button press. On native it pins (or releases) now, says so in OutStatus and returns true; on retail it
	 * returns false and leaves OutStatus alone, and the caller publishes the bridge action.
	 */
	bool RequestNative(int32 DayGroup, FString& OutStatus);

	/** Holds the native day phase in [0,1), or with a negative phase follows the server clock again. False when the build has no hold. */
	bool HoldNativePhase(float Phase);

	/** The native hold's phase, or a negative value while it follows the server clock (or the build has no hold). */
	float GetNativePhase();

	/** Routes one clock request as RequestNative does: on native it holds Phase (or with bRestore releases) now. */
	bool RequestNativeClock(float Phase, bool bRestore, FString& OutStatus);
}
