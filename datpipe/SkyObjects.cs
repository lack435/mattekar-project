using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Read-only enumeration of the retail RegionDesc (0x13) sky objects: sun, moons,
/// stars, and cloud/weather layers. Issue #1437 asks the rendition to present
/// Auberean's two moons (Rez'arel, Alb'arel) instead of a single Earth-like disc;
/// this dump pins the celestial GFX DIDs so the client-authored moon path has
/// concrete inputs. The local manifest also includes the fog schedule for Original View.
///
/// A day group holds two authorities the client composes over a day:
///   DayGroup.SkyObjects[]  -- the DEFAULT sky cast. A SkyObject (see below) that
///     is non-weather and sweeps an angle is the sun or a moon.
///   DayGroup.SkyTime[].SkyObjReplace[] -- per-keyframe overrides that swap a slot's
///     GFXObjId and drive its Transparent/Luminosity/MaxBright across the day.
/// `celestial_inventory` is deliberately scoped to the DEFAULTS (that is where the
/// weather property bit lives, so bodies can be classified reliably); the full
/// per-keyframe replacement list is emitted under each day group's
/// `sky_time_keyframes`, carrying `object_index` so a consumer can map a
/// replacement back to the default slot it overrides.
///
/// SkyObject fields that separate a celestial body from a weather layer:
///   BeginTime/EndTime   -- fraction-of-day window the object is drawn (0..1)
///   BeginAngle/EndAngle -- angle sweep across that window, authored in DEGREES; a
///                          moving body (sun/moon) sweeps, a static backdrop does not
///   TexVelocityX/Y      -- scrolling texture velocity (cloud/rain layers move)
///   Properties          -- bit 0x4 is the weather gate (clouds/rain); celestials clear it
///   DefaultGFXObjectId  -- the 0x01 GfxObj drawn for the body
/// The moons are the non-weather, swept, GfxObj-bearing bodies that are not the sun.
/// This exporter labels by those facts only; the exact Rez'arel/Alb'arel assignment
/// is confirmed by extracting each candidate GfxObj's art (size/colour) and by the
/// live CelestialPosition array -- see the spike note in re/offsets/weather.md.
/// </summary>
internal static class SkyObjects
{
    private const uint RegionId = 0x13000000;
    private const uint WeatherProperty = 0x4;
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var region = Dats.Portal.Get<DatRegion>(RegionId);

        var groups = new List<object>();
        // Deduped celestial (non-weather DEFAULT) inventory keyed by GfxObj DID: the same
        // sun/moon/star bodies repeat across every day group (only the weather layers differ),
        // so the union across groups is the true celestial cast the rendition must present.
        var celestial = new Dictionary<uint, CelestialAccum>();

        for (var index = 0; index < region.SkyInfo.DayGroups.Count; index++)
        {
            var group = region.SkyInfo.DayGroups[index];

            var defaults = new List<object>();
            foreach (var o in group.SkyObjects)
            {
                var isWeather = (o.Properties & WeatherProperty) != 0;
                defaults.Add(Describe(o, isWeather));
                if (!isWeather && o.DefaultGfxObjectId != 0)
                {
                    if (!celestial.TryGetValue(o.DefaultGfxObjectId, out var acc))
                    {
                        acc = new CelestialAccum(o.DefaultGfxObjectId);
                        celestial[o.DefaultGfxObjectId] = acc;
                    }
                    acc.Observe(o, group.DayName);
                }
            }

            var keyframes = new List<object>();
            foreach (var t in group.SkyTime)
            {
                if (t.SkyObjReplace.Count == 0) continue;
                var replaces = new List<object>();
                foreach (var r in t.SkyObjReplace)
                {
                    replaces.Add(new Dictionary<string, object>
                    {
                        // object_index maps this override back to the default SkyObjects slot.
                        ["object_index"] = r.ObjectIndex,
                        ["gfx_id"] = HexId(r.GfxObjId),
                        ["rotate_deg"] = r.Rotate,      // authored in degrees; do NOT convert
                        // Transparent/Luminosity/MaxBright are authored on the SAME record here;
                        // this is the source of truth for how the runtime CelestialPosition array
                        // separates those fields (see re/offsets/weather.md).
                        ["transparent"] = r.Transparent,
                        ["luminosity"] = r.Luminosity,
                        ["max_bright"] = r.MaxBright,
                    });
                }
                keyframes.Add(new Dictionary<string, object>
                {
                    ["begin_time"] = t.Begin,
                    ["replacements"] = replaces,
                });
            }

            groups.Add(new Dictionary<string, object>
            {
                ["day_group_index"] = index,
                ["name"] = group.DayName,
                ["chance"] = group.ChanceOfOccur,
                ["default_sky_objects"] = defaults,
                ["sky_time_keyframes"] = keyframes,
                ["fog_keyframes"] = group.SkyTime.Select(t => new
                {
                    begin_time = t.Begin,
                    enabled = t.WorldFog != 0,
                    near_m = t.MinWorldFog,
                    far_m = t.MaxWorldFog,
                    color_argb = t.WorldFogColor,
                }).ToArray(),
            });
        }

        var celestialRows = celestial.Values
            .OrderBy(c => c.GfxId)
            .Select(c => c.ToRow())
            .ToArray();

        var document = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 1,
            ["source_region_id"] = HexId(RegionId),
            ["source_region_name"] = region.RegionName,
            ["weather_property_bit"] = WeatherProperty,
            // Non-weather DEFAULT bodies that sweep an angle are the sun + moons; a body with
            // no sweep (BeginAngle == EndAngle) is the static star backdrop. Two swept moon
            // candidates are the #1437 target. Scoped to defaults so the weather bit can
            // classify each body; replacements live under day_groups[].sky_time_keyframes.
            ["celestial_inventory"] = celestialRows,
            ["day_groups"] = groups,
        };

        var path = Path.Combine(outDir, "sky_objects.json");
        File.WriteAllText(path, JsonSerializer.Serialize(document, Json));

        var swept = celestialRows.Count(r => (bool)((Dictionary<string, object>)r)["angle_swept"]);
        Console.WriteLine(
            $"sky objects: {groups.Count} day groups, {celestialRows.Length} distinct celestial GfxObjs " +
            $"({swept} angle-swept -- sun + moon candidates) -> {path}");
        return 0;
    }

    private static Dictionary<string, object> Describe(DatSkyObject o, bool isWeather) => new()
    {
        ["gfx_id"] = HexId(o.DefaultGfxObjectId),
        ["pes_id"] = HexId(o.DefaultPesObjectId),
        ["properties"] = HexId(o.Properties),
        ["weather"] = isWeather,
        ["begin_time"] = o.BeginTime,
        ["end_time"] = o.EndTime,
        ["begin_angle_deg"] = o.BeginAngle,   // authored in degrees; do NOT convert
        ["end_angle_deg"] = o.EndAngle,
        ["tex_velocity"] = new[] { o.TexVelocityX, o.TexVelocityY },
    };

    private sealed class CelestialAccum
    {
        private readonly uint _gfxId;
        private readonly SortedSet<string> _dayGroups = new(StringComparer.Ordinal);
        private float _minBegin = float.MaxValue, _maxEnd = float.MinValue;
        private float _minAngle = float.MaxValue, _maxAngle = float.MinValue;
        private bool _swept;

        public CelestialAccum(uint gfxId) => _gfxId = gfxId;
        public uint GfxId => _gfxId;

        public void Observe(DatSkyObject o, string dayName)
        {
            _dayGroups.Add(dayName);
            _minBegin = MathF.Min(_minBegin, o.BeginTime);
            _maxEnd = MathF.Max(_maxEnd, o.EndTime);
            _minAngle = MathF.Min(_minAngle, MathF.Min(o.BeginAngle, o.EndAngle));
            _maxAngle = MathF.Max(_maxAngle, MathF.Max(o.BeginAngle, o.EndAngle));
            if (MathF.Abs(o.EndAngle - o.BeginAngle) > 1e-4f) _swept = true;
        }

        public Dictionary<string, object> ToRow() => new()
        {
            ["gfx_id"] = HexId(_gfxId),
            ["angle_swept"] = _swept,
            ["begin_time"] = _minBegin,
            ["end_time"] = _maxEnd,
            ["min_angle_deg"] = _minAngle,
            ["max_angle_deg"] = _maxAngle,
            ["day_groups"] = _dayGroups.ToArray(),
        };
    }

    private static string HexId(uint id) => $"0x{id:X8}";
}
