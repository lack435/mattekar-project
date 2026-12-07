// client_weather.h -- force the retail client into one weather day group (protocol v137,
// AC_ACTION_OP_SET_WEATHER_DAY_GROUP; issue #2871).
//
// Retail picks SkyDesc.present_day_group itself and recomputes it at the top of every
// GameSky::UseTime (CRegionDesc::CalcDayGroup -> SkyDesc::CalcPresentDayGroup, a hash of the
// GameTime day), so a plain write is overwritten before CRegionDesc::GetSky reads it. The
// bridge hooks SkyDesc::CalcPresentDayGroup instead: the original runs, then a pinned group
// replaces its result, so the client's own storm sky and its PhysicsScripts (rain, thunder)
// run while the pin holds. Restore releases the pin; ejecting removes the hook, after which
// the client's next frame recomputes its own group.
#pragma once

#include <windows.h>
#include <stdint.h>

// Install the leaf hook at attach. False (prologue drift, MinHook refusal) leaves the client
// untouched and the action fails with AC_ACTION_ERROR_WEATHER_FAILED.
bool AcBridge_InstallClientWeatherHook();
// Remove it under the eject park. Refuses (false) while a call is in flight or when a thread
// other than the render thread was ever seen in it.
bool AcBridge_RemoveClientWeatherHook(DWORD renderThreadId);

struct AcClientWeatherApply {
    uint32_t day_group_count = 0;  // SkyDesc.day_groups.m_num
    uint32_t computed_group = 0;   // the group the client chose for itself
};

// Pin `group` until restore or eject. Main-thread only (the action mailbox's DoFrameSleep
// tick). False when the hook is not installed, there is no sky, the sky is not Dereth's
// 20-group layout, or the index is out of range; nothing is pinned then.
bool AcBridge_ApplyClientWeatherDayGroup(uintptr_t base, uint32_t group, AcClientWeatherApply* out);
// Release the pin (idempotent); the client's next GameSky::UseTime recomputes its own group.
void AcBridge_RestoreClientWeather();
