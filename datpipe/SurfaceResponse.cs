using System.Reflection;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Exports orthogonal render facts and Mattekar-authored physical material identity.
/// Physical identity is resolved only from explicit registry metadata; filenames,
/// decoded images, and material-slot names never participate.
/// </summary>
internal static class SurfaceResponse
{
    internal enum ResponseClass
    {
        Neutral,
        SolidColor,
        Cutout,
        Translucent,
        Luminous,
    }

    internal readonly record struct Response(
        ResponseClass Class, float Porosity, float WetDarkening,
        float WetRoughness, float WetSpecular, float SnowRetention);

    private sealed class Profile
    {
        public string PhysicalFamily { get; set; } = "";
        public float Porosity { get; set; }
        public float WetDarkening { get; set; }
        public float WetRoughness { get; set; }
        public float WetSpecular { get; set; }
        public float SnowRetention { get; set; }
    }

    private class Identity
    {
        public string PhysicalFamily { get; set; } = "";
        public string WeatherProfile { get; set; } = "";
        public string Provenance { get; set; } = "";
        public string Confidence { get; set; } = "";
        public string Evidence { get; set; } = "";
    }

    private sealed class MaterialGroup : Identity
    {
        public int[] Values { get; set; } = [];
        public int[] Range { get; set; } = [];
    }

    private sealed class SlotOverride : Identity
    {
        public string GfxDid { get; set; } = "";
        public string SurfaceDid { get; set; } = "";
    }

    private sealed class MatrixCase
    {
        public string Name { get; set; } = "";
        public string GfxDid { get; set; } = "0x00000000";
        public string SurfaceDid { get; set; } = "0x00000000";
        public int MaterialType { get; set; }
        public string ExpectedFamily { get; set; } = "";
        public string ExpectedProvenance { get; set; } = "";
    }

    private sealed class Registry
    {
        public int SchemaVersion { get; set; }
        public string UnknownPolicy { get; set; } = "";
        public Dictionary<string, Profile> Profiles { get; set; } = [];
        public List<MaterialGroup> ClientMaterialGroups { get; set; } = [];
        public Dictionary<string, Identity> Surfaces { get; set; } = [];
        public List<SlotOverride> SlotOverrides { get; set; } = [];
        public List<MatrixCase> RepresentativeMatrix { get; set; } = [];
    }

    private static readonly JsonSerializerOptions Json = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
    };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var registry = LoadRegistry();
        ValidateRegistry(registry);
        var materialTypes = ExpandMaterialTypes(registry);
        var surfaces = new SortedDictionary<string, object>();
        var renderCounts = Enum.GetValues<ResponseClass>().ToDictionary(v => v, _ => 0);
        var provenanceCounts = new SortedDictionary<string, int>();
        var failed = 0;
        var unauditedNeutral = 0;
        foreach (var id in Dats.Portal.Ids
                     .Where(k => (k >> 24) == 0x08).OrderBy(k => k))
        {
            try
            {
                var surface = Dats.Portal.Get<SurfaceMaterial>(id);
                var render = Classify(surface.Type, surface.Translucency,
                    surface.Luminosity, surface.Diffuse);
                renderCounts[render.Class]++;
                var key = $"0x{id:X8}";
                var identity = registry.Surfaces.GetValueOrDefault(key) ??
                    new Identity
                    {
                        PhysicalFamily = "Neutral",
                        WeatherProfile = "Neutral",
                        Provenance = "UnauditedNeutral",
                        Confidence = "Unknown",
                        Evidence = "No authored physical identity entry.",
                    };
                if (identity.Provenance == "UnauditedNeutral") unauditedNeutral++;
                provenanceCounts[identity.Provenance] =
                    provenanceCounts.GetValueOrDefault(identity.Provenance) + 1;
                var profile = registry.Profiles[identity.WeatherProfile];
                surfaces[key] = Entry(render.Class, identity, profile, new Dictionary<string, object>
                {
                    ["surface_type"] = $"0x{(uint)surface.Type:X8}",
                    ["translucency"] = surface.Translucency,
                    ["luminosity"] = surface.Luminosity,
                    ["diffuse"] = surface.Diffuse,
                });
            }
            catch
            {
                failed++;
            }
        }

        var matrix = ResolveMatrix(registry, materialTypes);
        var matrixUnknown = matrix.Count(v =>
            string.Equals((string)v["physical_family"], "Neutral", StringComparison.Ordinal));
        var document = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 2,
            ["kind"] = "Orthogonal render facts and layered authored physical material identity",
            ["precedence"] = new[]
            {
                "AuthoredSlotOverride",
                "ClientMaterialType",
                "AuthoredSurface",
                "TerrainSemantic",
                "UnauditedNeutral",
            },
            ["unknown_policy"] = registry.UnknownPolicy,
            ["source_rule"] = "Explicit registry metadata only; no filename, image, or slot-name guessing",
            ["count"] = surfaces.Count,
            ["failed"] = failed,
            ["render_class_counts"] = renderCounts.ToDictionary(kv => ClassName(kv.Key), kv => kv.Value),
            ["provenance_counts"] = provenanceCounts,
            ["profiles"] = registry.Profiles,
            ["client_material_types"] = materialTypes.ToDictionary(
                kv => kv.Key.ToString(), kv => (object)IdentityRecord(kv.Value)),
            ["slot_overrides"] = registry.SlotOverrides,
            ["surfaces"] = surfaces,
        };
        var path = Path.Combine(outDir, "surface_response.json");
        File.WriteAllText(path, JsonSerializer.Serialize(document, Json));

        var coverage = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 1,
            ["registry_schema_version"] = registry.SchemaVersion,
            ["surface_count"] = surfaces.Count,
            ["unreadable_surface_count"] = failed,
            ["authored_surface_count"] = surfaces.Count - unauditedNeutral,
            ["unaudited_neutral_count"] = unauditedNeutral,
            ["representative_matrix_count"] = matrix.Count,
            ["representative_matrix_unaudited_neutral_count"] = matrixUnknown,
            ["representative_matrix_passed"] = matrixUnknown == 0,
            ["representative_matrix"] = matrix,
        };
        var coveragePath = Path.Combine(outDir, "surface_response_coverage.json");
        File.WriteAllText(coveragePath, JsonSerializer.Serialize(coverage, Json));
        Console.WriteLine($"surface response: {surfaces.Count:N0} surfaces, {failed:N0} unreadable -> {path}");
        Console.WriteLine($"  authored physical identity: {surfaces.Count - unauditedNeutral:N0}");
        Console.WriteLine($"  unaudited Neutral: {unauditedNeutral:N0}");
        Console.WriteLine($"  representative matrix: {matrix.Count - matrixUnknown}/{matrix.Count} resolved -> {coveragePath}");
        return surfaces.Count > 0 && matrixUnknown == 0 ? 0 : 1;
    }

    internal static Response Classify(SurfaceFlags type, float translucency,
                                      float luminosity, float diffuse)
    {
        _ = diffuse;
        if (type.HasFlag(SurfaceFlags.Luminous) || type.HasFlag(SurfaceFlags.Additive) || luminosity > 0.0f)
            return new(ResponseClass.Luminous, 0, 0, 0, 0, 0);
        if (type.HasFlag(SurfaceFlags.Translucent) || type.HasFlag(SurfaceFlags.Alpha) ||
            type.HasFlag(SurfaceFlags.InvAlpha) || translucency > 0.0f)
            return new(ResponseClass.Translucent, 0, 0, 0, 0, 0);
        if (type.HasFlag(SurfaceFlags.Base1ClipMap))
            return new(ResponseClass.Cutout, 0, 0, 0, 0, 0);
        if (type.HasFlag(SurfaceFlags.Base1Solid))
            return new(ResponseClass.SolidColor, 0, 0, 0, 0, 0);
        return new(ResponseClass.Neutral, 0, 0, 0, 0, 0);
    }

    public static int SelfTest()
    {
        var registry = LoadRegistry();
        ValidateRegistry(registry);
        var materialTypes = ExpandMaterialTypes(registry);
        var matrix = ResolveMatrix(registry, materialTypes);
        Require(matrix.Count == 4, "representative matrix count");
        Require(matrix.All(v => (string)v["physical_family"] != "Neutral"),
            "representative matrix has zero unaudited Neutral fallbacks");
        Require((string)matrix[0]["provenance"] == "AuthoredSlotOverride",
            "slot override wins");
        Require((string)matrix[1]["provenance"] == "ClientMaterialType",
            "client MaterialType wins over Surface DID");
        Require((string)matrix[2]["provenance"] == "AuthoredSurface",
            "Surface DID resolves after item metadata");
          Require(Resolve(registry, materialTypes, 0, 0, 0).Provenance == "UnauditedNeutral",
              "unknown identity fails closed");
          Require(Classify(SurfaceFlags.Base1Solid, 0, 0, 1).Class == ResponseClass.SolidColor,
              "render class remains orthogonal");
          var malformed = LoadRegistry();
          malformed.Profiles["Metal"].WetSpecular = 2.0f;
          var malformedRejected = false;
          try
          {
              ValidateRegistry(malformed);
          }
          catch (InvalidDataException)
          {
              malformedRejected = true;
          }
          Require(malformedRejected, "out-of-range weather profile is rejected");
          Console.WriteLine("surface response self-test: schema, precedence, coverage, and unknown policy passed");
        return 0;
    }

    private static Registry LoadRegistry()
    {
        var assembly = Assembly.GetExecutingAssembly();
        var name = assembly.GetManifestResourceNames()
            .Single(v => v.EndsWith("material_registry.json", StringComparison.Ordinal));
        using var stream = assembly.GetManifestResourceStream(name) ??
            throw new InvalidDataException("embedded material registry is missing");
        return JsonSerializer.Deserialize<Registry>(stream, Json) ??
            throw new InvalidDataException("material registry is empty");
    }

    private static void ValidateRegistry(Registry registry)
    {
        Require(registry.SchemaVersion == 1, "registry schema_version must be 1");
        Require(registry.UnknownPolicy == "Neutral", "unknown policy must be Neutral");
        Require(registry.Profiles.ContainsKey("Neutral"), "Neutral profile exists");
        foreach (var pair in registry.Profiles)
        {
            var p = pair.Value;
            Require(p.PhysicalFamily.Length > 0, $"profile {pair.Key} physical_family");
            Require(p.Porosity is >= 0 and <= 1 &&
                    p.WetDarkening is >= 0 and <= 1 &&
                    p.WetRoughness is >= 0 and <= 1 &&
                    p.WetSpecular is >= 0 and <= 1 &&
                    p.SnowRetention is >= 0 and <= 1,
                $"profile {pair.Key} constants are normalized");
        }
        var materialValues = new HashSet<int>();
        foreach (var group in registry.ClientMaterialGroups)
        {
            ValidateIdentity(registry, group);
            var values = group.Values.AsEnumerable();
            if (group.Range.Length == 2)
                values = values.Concat(Enumerable.Range(
                    group.Range[0], group.Range[1] - group.Range[0] + 1));
            foreach (var value in values)
                Require(value is > 0 and <= 0x4D && materialValues.Add(value),
                    $"MaterialType {value} is unique and in range");
        }
        foreach (var entry in registry.Surfaces.Values) ValidateIdentity(registry, entry);
        var slots = new HashSet<string>(StringComparer.Ordinal);
        foreach (var entry in registry.SlotOverrides)
        {
            ValidateIdentity(registry, entry);
            Require(ParseDid(entry.GfxDid, 0x01) != 0, "slot override GfxObj DID");
            Require(ParseDid(entry.SurfaceDid, 0x08) != 0, "slot override Surface DID");
            Require(slots.Add($"{entry.GfxDid}:{entry.SurfaceDid}"), "slot override key is unique");
        }
    }

    private static void ValidateIdentity(Registry registry, Identity identity)
    {
        Require(identity.PhysicalFamily.Length > 0, "physical_family is required");
        if (!registry.Profiles.TryGetValue(identity.WeatherProfile, out var profile))
            throw new InvalidDataException(
                $"surface response self-test failed: weather_profile {identity.WeatherProfile} exists");
        Require(profile.PhysicalFamily == identity.PhysicalFamily,
            $"profile {identity.WeatherProfile} family matches identity");
        Require(identity.Provenance.Length > 0, "provenance is required");
        Require(identity.Confidence.Length > 0, "confidence is required");
    }

    private static SortedDictionary<int, Identity> ExpandMaterialTypes(Registry registry)
    {
        var result = new SortedDictionary<int, Identity>();
        foreach (var group in registry.ClientMaterialGroups)
        {
            foreach (var value in group.Values) result.Add(value, group);
            if (group.Range.Length == 2)
                for (var value = group.Range[0]; value <= group.Range[1]; value++)
                    result.Add(value, group);
        }
        return result;
    }

    private static List<Dictionary<string, object>> ResolveMatrix(
        Registry registry, IReadOnlyDictionary<int, Identity> materialTypes)
    {
        var result = new List<Dictionary<string, object>>();
        foreach (var item in registry.RepresentativeMatrix)
        {
            var identity = Resolve(registry, materialTypes, ParseDid(item.GfxDid, 0x01),
                ParseDid(item.SurfaceDid, 0x08), item.MaterialType);
            Require(identity.PhysicalFamily == item.ExpectedFamily,
                $"matrix {item.Name} family");
            Require(identity.Provenance == item.ExpectedProvenance,
                $"matrix {item.Name} provenance");
            result.Add(new Dictionary<string, object>
            {
                ["name"] = item.Name,
                ["physical_family"] = identity.PhysicalFamily,
                ["weather_profile"] = identity.WeatherProfile,
                ["provenance"] = identity.Provenance,
                ["confidence"] = identity.Confidence,
                ["audited"] = identity.Provenance != "UnauditedNeutral",
            });
        }
        return result;
    }

    private static Identity Resolve(Registry registry,
                                    IReadOnlyDictionary<int, Identity> materialTypes,
                                    uint gfxDid, uint surfaceDid, int materialType)
    {
        var slot = registry.SlotOverrides.FirstOrDefault(v =>
            ParseDid(v.GfxDid, 0x01) == gfxDid && ParseDid(v.SurfaceDid, 0x08) == surfaceDid);
        if (slot is not null) return slot;
        if (materialTypes.TryGetValue(materialType, out var material)) return material;
        if (registry.Surfaces.TryGetValue($"0x{surfaceDid:X8}", out var surface)) return surface;
        return new Identity
        {
            PhysicalFamily = "Neutral",
            WeatherProfile = "Neutral",
            Provenance = "UnauditedNeutral",
            Confidence = "Unknown",
            Evidence = "No explicit identity at any accepted precedence layer.",
        };
    }

    private static Dictionary<string, object> Entry(
        ResponseClass renderClass, Identity identity, Profile profile,
        Dictionary<string, object> extra)
    {
        var result = IdentityRecord(identity);
        result["render_class"] = ClassName(renderClass);
        result["porosity"] = profile.Porosity;
        result["wet_darkening"] = profile.WetDarkening;
        result["wet_roughness"] = profile.WetRoughness;
        result["wet_specular"] = profile.WetSpecular;
        result["snow_retention"] = profile.SnowRetention;
        foreach (var pair in extra) result[pair.Key] = pair.Value;
        return result;
    }

    private static Dictionary<string, object> IdentityRecord(Identity identity) => new()
    {
        ["physical_family"] = identity.PhysicalFamily,
        ["weather_profile"] = identity.WeatherProfile,
        ["provenance"] = identity.Provenance,
        ["confidence"] = identity.Confidence,
    };

    private static uint ParseDid(string value, uint type)
    {
        if (string.IsNullOrWhiteSpace(value)) return 0;
        var parsed = Convert.ToUInt32(value, 16);
        return parsed >> 24 == type ? parsed : 0;
    }

    private static string ClassName(ResponseClass value) => value switch
    {
        ResponseClass.SolidColor => "SolidColor",
        ResponseClass.Cutout => "Cutout",
        ResponseClass.Translucent => "Translucent",
        ResponseClass.Luminous => "Luminous",
        _ => "Neutral",
    };

    private static void Require(bool condition, string label)
    {
        if (!condition) throw new InvalidDataException(
            $"surface response self-test failed: {label}");
    }
}
