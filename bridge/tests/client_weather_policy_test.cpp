#include <cassert>
#include <cstdint>

#include "ac_bridge_protocol.h"
#include "client_weather_policy.h"

int main() {
    // Only Dereth's 20-group sky takes a pin, and only an index inside it.
    assert(AcClientWeather_CanPin(0u, 20u));
    assert(AcClientWeather_CanPin(19u, 20u));
    assert(!AcClientWeather_CanPin(20u, 20u));
    assert(!AcClientWeather_CanPin(AC_CLIENT_WEATHER_NO_PIN, 20u));
    assert(!AcClientWeather_CanPin(3u, 19u));
    assert(!AcClientWeather_CanPin(3u, 0u));

    // The representative groups the MCP tool and the Lighting menu send are pinnable.
    assert(AcClientWeather_CanPin(AC_WEATHER_DAY_GROUP_CLEAR, 20u));
    assert(AcClientWeather_CanPin(AC_WEATHER_DAY_GROUP_CLOUDY, 20u));
    assert(AcClientWeather_CanPin(AC_WEATHER_DAY_GROUP_RAIN, 20u));

    // A pin replaces the client's computed group; no pin leaves it alone.
    assert(AcClientWeather_EffectiveGroup(3u, 9u, 20u) == 3u);
    assert(AcClientWeather_EffectiveGroup(AC_CLIENT_WEATHER_NO_PIN, 9u, 20u) == 9u);
    // A pin that no longer fits the sky (another region's layout) yields to the client.
    assert(AcClientWeather_EffectiveGroup(12u, 4u, 8u) == 4u);
    assert(AcClientWeather_EffectiveGroup(25u, 4u, 20u) == 4u);
    return 0;
}
