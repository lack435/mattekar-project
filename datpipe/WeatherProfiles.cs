using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Converts the retail RegionDesc weather descriptions into a stable semantic
/// manifest. Runtime code consumes this file; it never reads DATs or retail art IDs.
/// Source DIDs are retained only as diagnostic provenance.
/// </summary>
internal static class WeatherProfiles
{
    private const uint RegionId = 0x13000000;
    private const uint WeatherProperty = 0x4;
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    internal readonly record struct SkyObjectFacts(
        uint GfxId, uint PesId, uint Properties, float VelocityX, float VelocityY);

    internal readonly record struct Classification(
        string Kind, float RainIntensity, float CloudCoverage, bool StormCapable,
        float WindX, float WindY);

    internal readonly record struct TerrainResponse(string Kind, float PuddleAffinity);

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var region = Dats.Portal.Get<DatRegion>(RegionId);
        var profiles = new List<object>();

        for (var index = 0; index < region.SkyInfo.DayGroups.Count; index++)
        {
            var group = region.SkyInfo.DayGroups[index];
            var facts = group.SkyObjects.Select(ToFacts).ToArray();
            var c = Classify(group.DayName, facts);
            var fog = RepresentativeFog(group);

            profiles.Add(new Dictionary<string, object>
            {
                ["day_group_index"] = index,
                ["name"] = group.DayName,
                ["chance"] = group.ChanceOfOccur,
                ["kind"] = c.Kind,
                ["rain_intensity"] = c.RainIntensity,
                ["cloud_coverage"] = c.CloudCoverage,
                ["storm_capable"] = c.StormCapable,
                ["wind"] = new[] { c.WindX, c.WindY },
                ["fog_near_m"] = fog.Near,
                ["fog_far_m"] = fog.Far,
                ["fog_color"] = ColorRgb(fog.Color),
                ["source_gfx_ids"] = facts.Select(f => f.GfxId).Where(v => v != 0)
                    .Distinct().OrderBy(v => v).Select(HexId).ToArray(),
                ["source_pes_ids"] = facts.Select(f => f.PesId).Where(v => v != 0)
                    .Distinct().OrderBy(v => v).Select(HexId).ToArray(),
            });
        }

        var climates = new List<object>();
        for (var index = 0; index < region.TerrainTypes.Count; index++)
        {
            var terrain = region.TerrainTypes[index];
            var response = ClassifyTerrainResponse(terrain.TerrainName);
            climates.Add(new Dictionary<string, object>
            {
                ["terrain_index"] = index,
                ["terrain_name"] = terrain.TerrainName,
                ["climate"] = ClassifyTerrainClimate(terrain.TerrainName),
                ["response_class"] = response.Kind,
                ["puddle_affinity"] = response.PuddleAffinity,
            });
        }

        var document = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 2,
            ["source_region_id"] = HexId(RegionId),
            ["source_region_name"] = region.RegionName,
            ["weather_property_bit"] = WeatherProperty,
            ["profiles"] = profiles,
            ["terrain_climates"] = climates,
        };

        var path = Path.Combine(outDir, "weather_profiles.json");
        File.WriteAllText(path, JsonSerializer.Serialize(document, Json));
        Console.WriteLine($"weather profiles: {profiles.Count} day groups, {climates.Count} terrain climates -> {path}");
        return 0;
    }

    internal static Classification Classify(string dayName, IReadOnlyList<SkyObjectFacts> objects)
    {
        var name = dayName.Trim().ToLowerInvariant();
        var kind = name.Contains("rain", StringComparison.Ordinal) ||
                   name.Contains("storm", StringComparison.Ordinal)
            ? "rain"
            : name.Contains("cloud", StringComparison.Ordinal) ||
              name.Contains("overcast", StringComparison.Ordinal)
                ? "cloudy"
                : "clear";

        var weather = objects.Where(o => (o.Properties & WeatherProperty) != 0).ToArray();
        var fastLayers = weather.Count(o => MathF.Abs(o.VelocityY) >= 1.0f || MathF.Abs(o.VelocityX) >= 1.0f);
        var stormCapable = kind == "rain" && weather.Any(o => o.PesId != 0);
        var rain = kind == "rain" ? Math.Clamp(0.55f + fastLayers * 0.2f, 0.0f, 1.0f) : 0.0f;
        var clouds = kind switch
        {
            "rain" => 0.9f,
            "cloudy" => 0.7f,
            _ => name.Contains("sun", StringComparison.Ordinal) ? 0.2f : 0.35f,
        };

        // Retail texture velocities are presentation-relative rather than metres/sec.
        // Preserve direction and relative strength, then bound the semantic value.
        var movers = weather.Where(o => o.GfxId != 0).ToArray();
        var windX = movers.Length == 0 ? 0.0f : Math.Clamp(movers.Average(o => o.VelocityX), -2.0f, 2.0f);
        var windY = movers.Length == 0 ? 0.0f : Math.Clamp(movers.Average(o => o.VelocityY), -2.0f, 2.0f);
        return new Classification(kind, rain, clouds, stormCapable, windX, windY);
    }

    internal static string ClassifyTerrainClimate(string terrainName)
    {
        var name = terrainName.Trim().ToLowerInvariant();
        if (name is "ice" or "snow" or "blueice" or "blue ice") return "snow";
        if (name.Contains("yellow", StringComparison.Ordinal) &&
            name.Contains("sand", StringComparison.Ordinal)) return "dust";
        if (name.Contains("volcano", StringComparison.Ordinal) ||
            name.Contains("volcanic", StringComparison.Ordinal)) return "ash";
        return "none";
    }

    /// <summary>
    /// Resolve drainage from the authored RegionDesc terrain identity. This is semantic DAT
    /// metadata, not a texture or material-slot name guess. Values are deliberately normalized and
    /// conservative: zero means damp-only drainage, one means standing water forms readily.
    /// </summary>
    internal static TerrainResponse ClassifyTerrainResponse(string terrainName)
    {
        var name = terrainName.Trim().ToLowerInvariant();
        if (name.Contains("water", StringComparison.Ordinal))
            return new("water", 1.0f);
        if (name.Contains("rock", StringComparison.Ordinal) ||
            name.Contains("obsidian", StringComparison.Ordinal) ||
            name.Contains("volcano", StringComparison.Ordinal) ||
            name.Contains("ice", StringComparison.Ordinal) ||
            name.Contains("olthoi", StringComparison.Ordinal))
            return new("impermeable", 0.88f);
        if (name.Contains("packed", StringComparison.Ordinal) ||
            name.Contains("argila", StringComparison.Ordinal) ||
            name.Contains("desolate", StringComparison.Ordinal))
            return new("semi_permeable", 0.38f);
        if (name.Contains("mud", StringComparison.Ordinal) ||
            name.Contains("marsh", StringComparison.Ordinal) ||
            name.Contains("slime", StringComparison.Ordinal))
            return new("saturated_soil", 0.22f);
        if (name.Contains("grass", StringComparison.Ordinal) ||
            name.Contains("moss", StringComparison.Ordinal) ||
            name.Contains("forest", StringComparison.Ordinal) ||
            name.Contains("sand", StringComparison.Ordinal) ||
            name.Contains("dirt", StringComparison.Ordinal) ||
            name.Contains("snow", StringComparison.Ordinal))
            return new("permeable", 0.06f);
        return new("neutral", 0.12f);
    }

    public static int SelfTest()
    {
        var rain = Classify("Rainy 1", new[]
        {
            new SkyObjectFacts(0x01004C44, 0, WeatherProperty | 1, 0.02f, -1.7f),
            new SkyObjectFacts(0x01004C42, 0x02000BA6, WeatherProperty, 0.02f, -2.0f),
        });
        var cloudy = Classify("Cloudy 2", Array.Empty<SkyObjectFacts>());
        var clear = Classify("Sunny 3", Array.Empty<SkyObjectFacts>());

        Require(rain.Kind == "rain" && rain.RainIntensity > 0.9f && rain.StormCapable,
            "rain fixture classification");
        Require(cloudy.Kind == "cloudy" && cloudy.CloudCoverage == 0.7f,
            "cloudy fixture classification");
        Require(clear.Kind == "clear" && clear.RainIntensity == 0.0f,
            "clear fixture classification");
        Require(ClassifyTerrainClimate("Ice") == "snow" &&
                ClassifyTerrainClimate("Snow") == "snow" &&
                ClassifyTerrainClimate("BlueIce") == "snow",
            "snow terrain fixtures");
        Require(ClassifyTerrainClimate("Yellow Sand") == "dust" &&
                ClassifyTerrainClimate("Volcano1") == "ash" &&
                ClassifyTerrainClimate("Grass") == "none",
            "local climate fixtures");
        Require(ClassifyTerrainResponse("BarrenRock").Kind == "impermeable" &&
                ClassifyTerrainResponse("BarrenRock").PuddleAffinity > 0.8f &&
                ClassifyTerrainResponse("Grassland").PuddleAffinity < 0.1f &&
                ClassifyTerrainResponse("PackedDirt").Kind == "semi_permeable" &&
                ClassifyTerrainResponse("WaterRunning").Kind == "water",
            "terrain response fixtures");

        Console.WriteLine("weather self-test: clear/cloudy/rain and local climate fixtures passed");
        return 0;
    }

    private static SkyObjectFacts ToFacts(DatSkyObject o) =>
        new(o.DefaultGfxObjectId, o.DefaultPesObjectId, o.Properties, o.TexVelocityX, o.TexVelocityY);

    private static (float Near, float Far, uint Color) RepresentativeFog(DatDayGroup group)
    {
        var samples = group.SkyTime.Where(s => s.WorldFog != 0 && s.MaxWorldFog > 0.0f).ToArray();
        if (samples.Length == 0) return (0.0f, 0.0f, 0u);

        // Midday is a stable representative for global-profile blending. Lighting continues
        // to own the actual time-of-day curve; weather uses this only as atmospheric intent.
        var sample = samples.MinBy(s => MathF.Abs(s.Begin - 0.5f))!;
        return (sample.MinWorldFog, sample.MaxWorldFog, sample.WorldFogColor);
    }

    private static int[] ColorRgb(uint color) =>
        new[] { (int)((color >> 16) & 0xFF), (int)((color >> 8) & 0xFF), (int)(color & 0xFF) };

    private static string HexId(uint id) => $"0x{id:X8}";

    private static void Require(bool condition, string label)
    {
        if (!condition) throw new InvalidDataException($"weather self-test failed: {label}");
    }
}
