// client_weather_policy.h -- the pure rules of the v137 weather day-group pin
// (AC_ACTION_OP_SET_WEATHER_DAY_GROUP), kept apart from the hook so a policy test can
// run them without a client.
#pragma once

#include <stdint.h>

// No pin: the client's own computed group stands.
constexpr uint32_t AC_CLIENT_WEATHER_NO_PIN = 0xFFFFFFFFu;
// Dereth's sky has exactly 20 day groups; the bridge's weather classification
// (object_walk_environment.cpp GatherWeather) is defined only for that layout.
constexpr uint32_t AC_CLIENT_WEATHER_DAY_GROUP_COUNT = 20u;

// A pin is accepted only on the 20-group sky the weather table describes.
inline bool AcClientWeather_CanPin(uint32_t Group, uint32_t DayGroupCount) {
    return DayGroupCount == AC_CLIENT_WEATHER_DAY_GROUP_COUNT && Group < DayGroupCount;
}

// The group the client uses this frame. A pin that does not fit the current sky (another
// region, a torn read) leaves the client's own choice in place rather than writing an index
// GetSky would read past.
inline uint32_t AcClientWeather_EffectiveGroup(uint32_t Pinned, uint32_t Computed,
                                               uint32_t DayGroupCount) {
    if (Pinned != AC_CLIENT_WEATHER_NO_PIN && AcClientWeather_CanPin(Pinned, DayGroupCount)) {
        return Pinned;
    }
    return Computed;
}
