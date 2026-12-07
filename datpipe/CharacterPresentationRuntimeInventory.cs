using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Emits the ADR 0032 P0 direct-DAT geometry/runtime census. The generated
/// geometry counts mirror Exporter.Gltf's polygon-side, fan-triangulation,
/// per-surface, and (part, vertex, UV, face) dedup rules without writing glTF.
/// </summary>
internal static class CharacterPresentationRuntimeInventory
{
    public const string ReportSchema = "mattekar.character-presentation-runtime-inventory.v1";

    private sealed class MetricSet
    {
        private readonly SortedDictionary<string, long> Values = new(StringComparer.Ordinal);

        public void Add(string name, long value = 1)
        {
            Values.TryGetValue(name, out long current);
            Values[name] = checked(current + value);
        }

        public void Maximum(string name, long value)
        {
            if (!Values.TryGetValue(name, out long current) || value > current)
            {
                Values[name] = value;
            }
        }

        public SortedDictionary<string, long> Snapshot() => new(Values, StringComparer.Ordinal);
    }

    private sealed record GeometryCounts(
        long Vertices,
        long Indices,
        long Triangles,
        long Sections,
        long DrawablePolygons);

    private sealed record MaximumWitness(long Value, uint SetupId);

    public static int Export(string outDir)
    {
        SortedDictionary<string, object> report = Compute();
        Directory.CreateDirectory(outDir);
        string path = Path.Combine(outDir, "runtime_inventory_v1.json");
        CharacterPresentationInventory.WriteJsonAtomic(path, report);
        Console.WriteLine(
            $"export-character-presentation-runtime-inventory: report={report["report_identity_sha256"]} -> {path}");
        return 0;
    }

    public static SortedDictionary<string, object> Compute()
    {
        uint[] setupIds = CharacterPresentationInventory.RecordIds(0x02);
        uint[] gfxIds = CharacterPresentationInventory.RecordIds(0x01);
        var setups = new SortedDictionary<uint, DatSetup>();
        var referencedGfx = new HashSet<uint>();
        long nonGfxPartSlotCount = 0;
        foreach (uint setupId in setupIds)
        {
            DatSetup setup = Dats.Portal.Get<DatSetup>(setupId);
            setups.Add(setupId, setup);
            foreach (uint partId in setup.Parts)
            {
                if ((partId >> 24) == 0x01)
                {
                    referencedGfx.Add(partId);
                }
                else
                {
                    nonGfxPartSlotCount++;
                }
            }
        }

        var gfxMetrics = new MetricSet();
        var gfxCache = new Dictionary<uint, DatGfxObj>();
        using IncrementalHash gfxHash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        gfxHash.AppendData(Encoding.ASCII.GetBytes(
            "MATTEKAR-CHARACTER-PRESENTATION-RUNTIME-GFX-V1\0"));
        long gfxPayloadBytes = 0;
        foreach (uint gfxId in gfxIds)
        {
            byte[] payload = Dats.Portal.TryReadBytes(gfxId)
                ?? throw new InvalidDataException($"GfxObj record 0x{gfxId:X8} disappeared during inventory");
            gfxPayloadBytes = checked(gfxPayloadBytes + payload.Length);
            AppendUInt32(gfxHash, gfxId);
            AppendUInt32(gfxHash, checked((uint)payload.Length));
            gfxHash.AppendData(payload);
            // Parse the bytes already hashed; only the referenced meshes are kept, in gfxCache.
            DatGfxObj gfx = Dats.Portal.Parse<DatGfxObj>(gfxId, payload);
            if (referencedGfx.Contains(gfxId))
            {
                gfxCache.Add(gfxId, gfx);
            }
            GeometryCounts geometry = AnalyzeGfx(gfx, partKey: 0);
            gfxMetrics.Add("record_count");
            gfxMetrics.Add("source_vertex_count", gfx.VertexArray.Vertices.Count);
            gfxMetrics.Add("source_polygon_count", gfx.Polygons.Count);
            gfxMetrics.Add("source_surface_reference_count", gfx.Surfaces.Count);
            gfxMetrics.Add("drawable_polygon_count", geometry.DrawablePolygons);
            gfxMetrics.Add("generated_unique_vertex_count", geometry.Vertices);
            gfxMetrics.Add("generated_index_count", geometry.Indices);
            gfxMetrics.Add("generated_triangle_count", geometry.Triangles);
            gfxMetrics.Add("generated_section_count", geometry.Sections);
            gfxMetrics.Maximum("maximum_source_vertices_per_gfx", gfx.VertexArray.Vertices.Count);
            gfxMetrics.Maximum("maximum_source_polygons_per_gfx", gfx.Polygons.Count);
            gfxMetrics.Maximum("maximum_generated_vertices_per_gfx", geometry.Vertices);
            gfxMetrics.Maximum("maximum_generated_triangles_per_gfx", geometry.Triangles);
            gfxMetrics.Maximum("maximum_generated_sections_per_gfx", geometry.Sections);
        }

        var setupMetrics = new MetricSet();
        HashSet<uint> missingReferencedGfx = referencedGfx.Except(gfxCache.Keys).ToHashSet();
        setupMetrics.Add("missing_referenced_gfx_record_count", missingReferencedGfx.Count);
        setupMetrics.Add(
            "missing_referenced_gfx_slot_count",
            setups.Values.Sum(setup => setup.Parts.LongCount(missingReferencedGfx.Contains)));
        setupMetrics.Add("non_gfx_part_slot_count", nonGfxPartSlotCount);
        var witnesses = new SortedDictionary<string, MaximumWitness>(StringComparer.Ordinal);
        foreach ((uint setupId, DatSetup setup) in setups)
        {
            GeometryCounts geometry = AnalyzeSetup(setup, gfxCache);
            long bones = checked(setup.Parts.Count + 1L);
            setupMetrics.Add("record_count");
            setupMetrics.Add("part_slot_count", setup.Parts.Count);
            setupMetrics.Add("flat_bone_count", bones);
            setupMetrics.Add("generated_unique_vertex_count", geometry.Vertices);
            setupMetrics.Add("generated_index_count", geometry.Indices);
            setupMetrics.Add("generated_triangle_count", geometry.Triangles);
            setupMetrics.Add("generated_section_count", geometry.Sections);
            setupMetrics.Add("rigid_influence_count", geometry.Vertices);
            setupMetrics.Add("drawable_polygon_count", geometry.DrawablePolygons);
            if (geometry.Vertices > 0)
            {
                setupMetrics.Add("geometry_setup_count");
                setupMetrics.Add("lod_count");
            }
            Maximum(setupMetrics, witnesses, "maximum_parts_per_setup", setup.Parts.Count, setupId);
            Maximum(setupMetrics, witnesses, "maximum_flat_bones_per_setup", bones, setupId);
            Maximum(setupMetrics, witnesses, "maximum_generated_vertices_per_setup", geometry.Vertices, setupId);
            Maximum(setupMetrics, witnesses, "maximum_generated_indices_per_setup", geometry.Indices, setupId);
            Maximum(setupMetrics, witnesses, "maximum_generated_triangles_per_setup", geometry.Triangles, setupId);
            Maximum(setupMetrics, witnesses, "maximum_generated_sections_per_setup", geometry.Sections, setupId);
            Maximum(setupMetrics, witnesses, "maximum_draw_calls_per_setup", geometry.Sections, setupId);
            Maximum(setupMetrics, witnesses, "maximum_rigid_influences_per_setup", geometry.Vertices, setupId);
        }

        SortedDictionary<string, object> source = CharacterPresentationInventory.Compute();
        var report = new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["classic_invariants"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["cloth_particle_count"] = 0,
                ["influences_per_vertex"] = 1,
                ["lods_per_geometry_setup"] = 1,
                ["morph_target_count"] = 0,
                ["skeleton_shape"] = "one root plus one direct child bone per Setup part slot",
            },
            ["gfx_objects"] = gfxMetrics.Snapshot(),
            ["gfx_source_basis"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["normalization"] = "ascending uint32 record id, uint32 payload length, exact decompressed DAT record bytes",
                ["payload_bytes"] = gfxPayloadBytes,
                ["record_count"] = gfxIds.Length,
                ["sha256"] = Convert.ToHexString(gfxHash.GetHashAndReset()).ToLowerInvariant(),
            },
            ["maxima_witnesses"] = new SortedDictionary<string, object>(
                witnesses.ToDictionary(
                    row => row.Key,
                    row => (object)new SortedDictionary<string, object>(StringComparer.Ordinal)
                    {
                        ["setup_id"] = $"0x{row.Value.SetupId:X8}",
                        ["value"] = row.Value.Value,
                    },
                    StringComparer.Ordinal),
                StringComparer.Ordinal),
            ["schema"] = ReportSchema,
            ["setups"] = setupMetrics.Snapshot(),
            ["source_identity_sha256"] = source["source_identity_sha256"],
            ["source_inventory_report_identity_sha256"] = source["report_identity_sha256"],
            ["unmeasured_by_direct_dat"] = new[]
            {
                "cooked CPU and GPU resource bytes",
                "decoded and resident texture bytes",
                "shader permutations after cook",
                "runtime async, prepare, commit, retirement, and per-frame wall time",
                "Restored and Remastered skinning, morph, cloth, LOD, and retarget costs",
            },
        };
        report["report_identity_sha256"] = Convert.ToHexString(
            SHA256.HashData(CharacterPresentationInventory.CanonicalJsonBytes(report)))
            .ToLowerInvariant();
        return report;
    }

    private static void Maximum(
        MetricSet metrics,
        SortedDictionary<string, MaximumWitness> witnesses,
        string name,
        long value,
        uint setupId)
    {
        metrics.Maximum(name, value);
        if (!witnesses.TryGetValue(name, out MaximumWitness? current) || value > current.Value)
        {
            witnesses[name] = new MaximumWitness(value, setupId);
        }
    }

    private static GeometryCounts AnalyzeGfx(DatGfxObj gfx, int partKey)
    {
        var buckets = new Dictionary<uint, HashSet<(int Part, short Vertex, byte Uv, bool Negative)>>();
        long indices = 0;
        long triangles = 0;
        long drawablePolygons = 0;
        AccumulateGfx(
            gfx, partKey, buckets, ref indices, ref triangles, ref drawablePolygons);
        return new GeometryCounts(
            buckets.Values.Sum(bucket => (long)bucket.Count),
            indices,
            triangles,
            buckets.Values.LongCount(bucket => bucket.Count > 0),
            drawablePolygons);
    }

    private static void AccumulateGfx(
        DatGfxObj gfx,
        int partKey,
        Dictionary<uint, HashSet<(int Part, short Vertex, byte Uv, bool Negative)>> buckets,
        ref long indices,
        ref long triangles,
        ref long drawablePolygons)
    {
        HashSet<ushort> drawingPortals = Exporter.DrawingPortalPolygons(gfx);
        foreach ((ushort polygonId, DatPolygon polygon) in gfx.Polygons)
        {
            int count = polygon.VertexIds.Count;
            var faces = Exporter.ObjectDrawFaces(polygon, gfx.Surfaces,
                drawingPortals.Contains(polygonId)).ToArray();
            if (count < 3 || faces.Length == 0)
            {
                continue;
            }
            drawablePolygons++;
            foreach (var face in faces)
            {
                bool negative = face == Exporter.PolygonDrawFace.Negative;
                int surfaceIndex = Exporter.DrawSurfaceIndex(polygon, face);
                uint surfaceId = surfaceIndex >= 0 && surfaceIndex < gfx.Surfaces.Count
                    ? gfx.Surfaces[surfaceIndex]
                    : 0;
                if (!buckets.TryGetValue(surfaceId, out HashSet<(int, short, byte, bool)>? vertices))
                {
                    vertices = new HashSet<(int, short, byte, bool)>();
                    buckets.Add(surfaceId, vertices);
                }
                for (int k = 1; k < count - 1; k++)
                {
                    (int a, int b, int c) = Exporter.TriangleCorners(k, negative);
                    foreach (int corner in new[] { a, b, c })
                    {
                        short vertexId = polygon.VertexIds[corner];
                        byte uv = Exporter.DrawUvIndex(
                            polygon.PosUVIndices, polygon.NegUVIndices, corner, negative);
                        vertices.Add((partKey, vertexId, uv, negative));
                        indices++;
                    }
                    triangles++;
                }
            }
        }
    }

    private static GeometryCounts AnalyzeSetup(
        DatSetup setup,
        IReadOnlyDictionary<uint, DatGfxObj> gfxCache)
    {
        var buckets = new Dictionary<uint, HashSet<(int Part, short Vertex, byte Uv, bool Negative)>>();
        long indices = 0;
        long triangles = 0;
        long drawablePolygons = 0;
        for (int part = 0; part < setup.Parts.Count; part++)
        {
            uint partId = setup.Parts[part];
            if (!gfxCache.TryGetValue(partId, out DatGfxObj? gfx))
            {
                continue;
            }
            AccumulateGfx(
                gfx, part, buckets, ref indices, ref triangles, ref drawablePolygons);
        }
        return new GeometryCounts(
            buckets.Values.Sum(bucket => (long)bucket.Count),
            indices,
            triangles,
            buckets.Values.LongCount(bucket => bucket.Count > 0),
            drawablePolygons);
    }

    private static void AppendUInt32(IncrementalHash hash, uint value)
    {
        Span<byte> bytes = stackalloc byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, value);
        hash.AppendData(bytes);
    }
}
