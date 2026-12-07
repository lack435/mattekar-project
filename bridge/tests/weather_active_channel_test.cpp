#include "weather_capture.h"

#include <assert.h>
#include <limits>

int main() {
    AcClientCelestialPosition position{};
    position.properties = 0x4u;
    position.gfx_id = 0x01004c42u;
    position.transparent = -1.0f;
    assert(AcBridge_HasVisibleRetailRain(&position, 1));

    position.transparent = 100.0f;
    assert(!AcBridge_HasVisibleRetailRain(&position, 1));
    position.transparent = -2.0f;
    assert(!AcBridge_HasVisibleRetailRain(&position, 1));
    position.transparent = std::numeric_limits<float>::quiet_NaN();
    assert(!AcBridge_HasVisibleRetailRain(&position, 1));

    position.transparent = 0.0f;
    position.properties = 0;
    assert(!AcBridge_HasVisibleRetailRain(&position, 1));
    position.properties = 0x4u;
    position.gfx_id = 0x01004c35u;
    assert(!AcBridge_HasVisibleRetailRain(&position, 1));
    assert(!AcBridge_HasVisibleRetailRain(nullptr, 1));

    bool raining = true;
    assert(AcBridge_TryGetActiveRain(nullptr, 0, 0, &raining));
    assert(!raining);
    assert(!AcBridge_TryGetActiveRain(nullptr, 1, 1, &raining));
    assert(!AcBridge_TryGetActiveRain(&position, 1, 2, &raining));
    assert(!AcBridge_TryGetActiveRain(
        &position, AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS + 1,
        AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS + 1, &raining));

    AcWeatherPublication publication;
    const AcWeather clear = publication.Publish(0, true, false);
    assert(clear.flags == (AC_WEATHER_VALID | AC_WEATHER_ENABLED));
    assert(clear.kind == AC_WEATHER_KIND_CLEAR && clear.weather_epoch != 0 && clear.fog_far == 2400.0f);
    const AcWeather dry = publication.Publish(7, true, false);
    assert(dry.kind == AC_WEATHER_KIND_CLOUDY && dry.weather_epoch != clear.weather_epoch);
    assert(dry.fog_far == 1500.0f && dry.rain_intensity == 0.0f && dry.cloud_coverage == 0.9f);
    const AcWeather wet = publication.Publish(7, true, true);
    assert(wet.kind == AC_WEATHER_KIND_RAIN && wet.weather_epoch != dry.weather_epoch);
    assert(wet.flags == (AC_WEATHER_VALID | AC_WEATHER_ENABLED | AC_WEATHER_STORM_CAPABLE));
    assert(publication.WasRaining(7, true) && !publication.WasRaining(9, true));
    assert(publication.Publish(7, true, true).weather_epoch == wet.weather_epoch);
    const AcWeather disabled = publication.Publish(7, false, true);
    assert(disabled.flags == (AC_WEATHER_VALID | AC_WEATHER_STORM_CAPABLE));
    assert(disabled.weather_epoch != wet.weather_epoch && disabled.rain_intensity == 0.0f);
    assert(!publication.WasRaining(7, false));
    assert(publication.Publish(20, true, false).flags == 0);

    // --- Celestial-body fill (v94, issue #1437) --------------------------------
    // A realized array: two moons (non-weather), a cloud PES row, a rain layer, and
    // an empty slot. Only the two moons are celestial and must be published, with
    // arc_angle from the client 'rotation' field and transparent carried through.
    AcClientCelestialPosition sky_rows[5]{};
    sky_rows[0].gfx_id = 0x01001f67u;    // Rez'arel
    sky_rows[0].heading = 12.0f;
    sky_rows[0].rotation = 9.0f;         // arc angle
    sky_rows[0].transparent = -1.0f;     // opaque
    sky_rows[1].gfx_id = 0x01001f6au;    // Alb'arel
    sky_rows[1].rotation = 38.0f;
    sky_rows[1].transparent = 50.0f;     // half translucent
    sky_rows[2].gfx_id = 0x02000714u;    // cloud with a PhysicsScript -> excluded
    sky_rows[2].pes_id = 0x330007dbu;
    sky_rows[3].gfx_id = 0x01004c42u;    // rain layer (weather bit) -> excluded
    sky_rows[3].properties = 0x4u;
    // sky_rows[4] left zeroed -> empty slot, excluded.

    AcSky sky{};
    assert(AcBridge_FillCelestialBodies(sky_rows, 5, 5, &sky));
    assert(sky.flags == AC_SKY_VALID);
    assert(sky.body_count == 2);
    assert(sky.bodies[0].gfx_id == 0x01001f67u);
    assert(sky.bodies[0].heading == 12.0f);
    assert(sky.bodies[0].arc_angle == 9.0f);
    assert(sky.bodies[0].transparent == -1.0f);
    assert(sky.bodies[1].gfx_id == 0x01001f6au);
    assert(sky.bodies[1].arc_angle == 38.0f);
    assert(sky.bodies[1].transparent == 50.0f);
    assert(sky.sky_epoch == 0); // caller stamps the epoch, not the fill

    // Fail closed: torn header (count > capacity), oversized count, and a null buffer
    // with a nonzero count all leave the snapshot empty.
    AcSky torn{};
    assert(!AcBridge_FillCelestialBodies(sky_rows, 2, 5, &torn));
    assert(torn.body_count == 0 && torn.flags == 0);
    assert(!AcBridge_FillCelestialBodies(
        sky_rows, AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS + 1,
        AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS + 1, &torn));
    assert(!AcBridge_FillCelestialBodies(nullptr, 1, 1, &torn));
    assert(!AcBridge_FillCelestialBodies(sky_rows, 5, 5, nullptr));

    // Non-finite placement/visibility is skipped rather than published.
    AcClientCelestialPosition nan_row{};
    nan_row.gfx_id = 0x01001f67u;
    nan_row.transparent = std::numeric_limits<float>::quiet_NaN();
    AcSky nan_sky{};
    assert(AcBridge_FillCelestialBodies(&nan_row, 1, 1, &nan_sky));
    assert(nan_sky.body_count == 0);

    // A realized storm-group night (issue #1832; `datpipe export-sky-objects` day group 3):
    // sky dome, the star layer, both moons, the scrolling cloud layer (properties 0x2, not a
    // weather row), the PhysicsScript sky Setup, and rain rows. The five non-weather GfxObjs
    // fit the cap in array order, and the star row keeps its live Transparent fade.
    AcClientCelestialPosition night[9]{};
    night[0].gfx_id = 0x010015f0u;       // overcast sky-colour dome
    night[0].heading = 270.0f;
    night[0].transparent = -1.0f;
    night[1].gfx_id = 0x010015efu;       // the star layer, mid dawn fade
    night[1].transparent = 70.0f;
    night[2].gfx_id = 0x01001f67u;
    night[2].rotation = 9.0f;
    night[2].transparent = -1.0f;
    night[3].gfx_id = 0x01001f6au;
    night[3].rotation = 38.0f;
    night[3].transparent = -1.0f;
    night[4].gfx_id = 0x01004c42u;       // rain layer -> excluded
    night[4].properties = 0x4u;
    night[5].gfx_id = 0x01004c35u;       // cloud layer, scrolling UVs
    night[5].properties = 0x2u;
    night[6].gfx_id = 0x02000714u;       // PhysicsScript Setup -> excluded
    night[6].pes_id = 0x330007dbu;
    night[7].gfx_id = 0x02000588u;       // rain Setup -> excluded
    night[7].properties = 0x4u;
    night[8].gfx_id = 0x01004c44u;       // rain layer -> excluded
    night[8].properties = 0x4u;
    AcSky night_sky{};
    assert(AcBridge_FillCelestialBodies(night, 9, 9, &night_sky));
    assert(night_sky.body_count == 5);
    assert(night_sky.bodies[1].gfx_id == 0x010015efu);
    assert(night_sky.bodies[1].transparent == 70.0f);
    assert(night_sky.bodies[4].gfx_id == 0x01004c35u);

    // The client day fraction (v103): published only as a finite value in [0, 1), and
    // never disturbing the body snapshot's validity.
    AcBridge_SetSkyDayFraction(&night_sky, 0.0625f);
    assert(night_sky.flags == (AC_SKY_VALID | AC_SKY_DAY_FRACTION_VALID));
    assert(night_sky.day_fraction == 0.0625f);
    const float bad_fractions[] = { 1.0f, -0.01f, std::numeric_limits<float>::quiet_NaN(),
                                    std::numeric_limits<float>::infinity() };
    for (const float bad : bad_fractions) {
        AcBridge_SetSkyDayFraction(&night_sky, bad);
        assert(night_sky.flags == AC_SKY_VALID);
        assert(night_sky.day_fraction == 0.0f);
    }

    // Truncation: more celestial bodies than the cap fills exactly the cap.
    AcClientCelestialPosition many[AC_BRIDGE_MAX_CELESTIAL_BODIES + 2]{};
    for (uint32_t i = 0; i < AC_BRIDGE_MAX_CELESTIAL_BODIES + 2; ++i) {
        many[i].gfx_id = 0x01000000u + i;
    }
    AcSky many_sky{};
    assert(AcBridge_FillCelestialBodies(
        many, AC_BRIDGE_MAX_CELESTIAL_BODIES + 2,
        AC_BRIDGE_MAX_CELESTIAL_BODIES + 2, &many_sky));
    assert(many_sky.body_count == AC_BRIDGE_MAX_CELESTIAL_BODIES);
    return 0;
}
