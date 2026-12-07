#pragma once

#include "ac_bridge_protocol.h"

constexpr uint32_t AcDerethWeatherDayGroupCount = 20;

inline bool AcIsStormCapableDayGroup(uint32_t DayGroup)
{
    return DayGroup == 3 || DayGroup == 7 || DayGroup == 9 ||
        (DayGroup >= 15 && DayGroup < AcDerethWeatherDayGroupCount);
}

inline bool AcIsVisibleRetailRain(uint32_t GfxId, float Transparency)
{
    switch (GfxId)
    {
    case 0x01004c42u:
    case 0x01004c44u:
    case 0x02000588u:
    case 0x02000589u:
    case 0x02000ba6u:
        return Transparency == -1.0f || (Transparency >= 0.0f && Transparency < 99.0f);
    default:
        return false;
    }
}

// The bridge and native projection share Dereth's presentation profile and
// epoch. Each backend supplies whether its current sky sample contains rain.
class AcWeatherPublication final
{
public:
    bool WasRaining(uint32_t DayGroup, bool bEnabled) const
    {
        return Last.day_group_index == DayGroup &&
            ((Last.flags & AC_WEATHER_ENABLED) != 0) == bEnabled &&
            Last.kind == AC_WEATHER_KIND_RAIN;
    }

    AcWeather Publish(uint32_t DayGroup, bool bEnabled, bool bRain)
    {
        if (DayGroup >= AcDerethWeatherDayGroupCount)
        {
            return {};
        }
        const bool bStormCapable = AcIsStormCapableDayGroup(DayGroup);
        const bool bCloudy = DayGroup >= 12 && DayGroup <= 14;
        const bool bHazy = DayGroup == 10 || DayGroup == 11;
        bRain = bRain && bStormCapable && bEnabled;

        AcWeather Result{};
        Result.flags = AC_WEATHER_VALID | (bEnabled ? AC_WEATHER_ENABLED : 0u) |
            (bStormCapable ? AC_WEATHER_STORM_CAPABLE : 0u);
        Result.day_group_index = DayGroup;
        Result.kind = bRain ? AC_WEATHER_KIND_RAIN :
            (bCloudy || bStormCapable ? AC_WEATHER_KIND_CLOUDY : AC_WEATHER_KIND_CLEAR);
        Result.weather_epoch = Last.weather_epoch;
        if (Result.flags != Last.flags || Result.day_group_index != Last.day_group_index ||
            Result.kind != Last.kind)
        {
            if (++Result.weather_epoch == 0)
            {
                ++Result.weather_epoch;
            }
        }
        Result.rain_intensity = bRain ? 0.95f : 0.0f;
        Result.cloud_coverage = bStormCapable ? 0.90f :
            (bCloudy ? 0.70f : (DayGroup <= 6 ? 0.20f : 0.35f));
        if (bStormCapable)
        {
            Result.wind_x = DayGroup >= 18 ? 0.004f : 0.003333333f;
            Result.wind_y = DayGroup >= 18 ? -0.37f : -0.308333333f;
        }
        Result.fog_far = bStormCapable || bCloudy ? 1500.0f : (bHazy ? 2200.0f : 2400.0f);
        Result.fog_color = bHazy ? 0xFF7891C3u : 0xFFC3C8DCu;
        Last = Result;
        return Result;
    }

private:
    AcWeather Last{};
};
