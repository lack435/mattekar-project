using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Exports per-Setup light sources (ADR 0003 P3 dungeon lighting). AC authors light emitters -- torches,
/// candles, braziers, glowing crystals -- directly in the Setup (0x02) as SetupModel.Lights: each LightInfo
/// carries a type (the dictionary key), setup-space Frame (ViewerSpaceLocation), _RGB Color (0xFFRRGGBB),
/// Intensity, Falloff, and ConeAngle. Type 0 is point, 1 directional, and 2 spot. The orientation is
/// load-bearing for directional/spot lights: acclient's LIGHTINFO::GetDirection extracts the Frame's
/// +Y axis. Emit the complete descriptor so UE does not have to guess from sentinel cone/falloff values.
///
/// Frames are in SETUP space (same convention as the merged mesh), so the UE consumer applies the same
/// C=(x,-y,z) / FQuat(x,-y,z,-w) it uses for the object itself. Color bytes are linear fixed-function
/// factors, not sRGB art. Intensity and falloff remain raw AC values; acclient maps point/spot range to
/// falloff * 1.5 and uses reciprocal-linear distance attenuation.
/// </summary>
internal static class SetupLights
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var setups = Dats.Portal.Ids.Where(k => (k >> 24) == 0x02).OrderBy(k => k).ToList();
        var map = new SortedDictionary<string, object>();
        int withLights = 0, totalLights = 0;
        foreach (var id in setups)
        {
            DatSetup s;
            try { s = Dats.Portal.Get<DatSetup>(id); }
            catch { continue; }
            if (s.Lights.Count == 0) continue;

            var lights = new List<object>();
            foreach (var pair in s.Lights.OrderBy(kv => kv.Key))
            {
                int type = pair.Key;
                if (type is < 0 or > 2)
                    throw new InvalidDataException($"setup 0x{id:X8} has unknown LIGHTINFO type {type}");

                var li = pair.Value;
                var o = li.ViewerSpaceLocation.Origin;
                var q = li.ViewerSpaceLocation.Orientation;
                if (!float.IsFinite(o.X) || !float.IsFinite(o.Y) || !float.IsFinite(o.Z) ||
                    !float.IsFinite(q.W) || !float.IsFinite(q.X) || !float.IsFinite(q.Y) || !float.IsFinite(q.Z) ||
                    !float.IsFinite(li.Intensity) || !float.IsFinite(li.Falloff) || !float.IsFinite(li.ConeAngle))
                    throw new InvalidDataException($"setup 0x{id:X8} type {type} has a non-finite light field");

                uint c = li.Color; // 0xFFRRGGBB
                lights.Add(new Dictionary<string, object>
                {
                    ["type"] = type,
                    ["pos"] = new[] { o.X, o.Y, o.Z },
                    ["orientation"] = new[] { q.W, q.X, q.Y, q.Z },
                    ["color"] = new[] { (int)((c >> 16) & 0xFF), (int)((c >> 8) & 0xFF), (int)(c & 0xFF) },
                    ["intensity"] = li.Intensity,
                    ["falloff"] = li.Falloff,
                    ["cone"] = li.ConeAngle,
                });
            }
            map[$"0x{id:X8}"] = lights;
            withLights++;
            totalLights += lights.Count;
        }

        var path = Path.Combine(outDir, "setup_lights.json");
        File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 2,
            ["kind"] = "setup_id -> [{type, pos, orientation[w,x,y,z], color, intensity, falloff, cone}] from complete SetupModel.Lights",
            ["setups"] = map,
        }, Json));

        Console.WriteLine($"setup lights: {withLights}/{setups.Count} setups have lights, {totalLights} lights total -> {path}");
        return 0;
    }
}
