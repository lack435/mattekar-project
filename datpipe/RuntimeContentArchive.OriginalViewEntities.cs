using System.Buffers.Binary;
using System.Security.Cryptography;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    private const uint EntityClampSurfaceVariant = 1u << 31;

    // The installed Original View entity source (#5680): every GfxObj, without the records the installed
    // corpora already carry byte for byte. Original View reads this archive first and falls back to them.
    internal const string RuntimeOriginalViewEntitiesName = "runtime-original-view-entities.accontent";

    internal static int ExportRuntimeOriginalViewEntities(string outDir, IReadOnlyList<string> sharedArchives) =>
        ExportOriginalViewEntities(outDir, [], RuntimeOriginalViewEntitiesName, NotInSharedArchives(sharedArchives));

    // True for a record the shared archives do not already carry byte for byte (same key, same payload).
    private static Func<RuntimeContentRecord, bool> NotInSharedArchives(IReadOnlyList<string> sharedArchives)
    {
        var shared = new Dictionary<(ushort Kind, uint SourceId, uint Variant), byte[]>();
        foreach (string archive in sharedArchives)
        {
            foreach (var (key, digest) in ReadArchiveDigests(archive))
                shared.TryAdd(key, digest);
        }
        return record =>
            !shared.TryGetValue(((ushort)record.Kind, record.SourceId, record.Variant), out var digest) ||
            !digest.AsSpan().SequenceEqual(SHA256.HashData(record.Payload.Span));
    }

    // (Kind, SourceId, Variant) -> payload SHA-256 for every record in an ACARCH01 archive's index.
    private static List<((ushort Kind, uint SourceId, uint Variant) Key, byte[] Digest)> ReadArchiveDigests(string path)
    {
        var result = new List<((ushort Kind, uint SourceId, uint Variant) Key, byte[] Digest)>();
        using var stream = File.OpenRead(path);
        var header = new byte[HeaderBytes];
        stream.ReadExactly(header);
        if (!header.AsSpan(0, Magic.Length).SequenceEqual(Magic))
            throw new InvalidDataException($"{path} is not a runtime content archive");
        ulong indexOffset = BinaryPrimitives.ReadUInt64LittleEndian(header.AsSpan(32, 8));
        ulong count = BinaryPrimitives.ReadUInt64LittleEndian(header.AsSpan(64, 8));
        if (count > MaxRecords)
            throw new InvalidDataException($"{path} lists {count} records");
        stream.Position = checked((long)indexOffset);
        var index = new byte[checked((int)count * EntryBytes)];
        stream.ReadExactly(index);
        for (int entry = 0; entry < (int)count; ++entry)
        {
            var bytes = index.AsSpan(entry * EntryBytes, EntryBytes);
            var key = (BinaryPrimitives.ReadUInt16LittleEndian(bytes[0..2]),
                BinaryPrimitives.ReadUInt32LittleEndian(bytes[4..8]), BinaryPrimitives.ReadUInt32LittleEndian(bytes[8..12]));
            result.Add((key, bytes[48..80].ToArray()));
        }
        return result;
    }

    internal static int ExportOriginalViewEntities(string outDir, IEnumerable<uint> requested,
        string fileName = "entities.accontent", Func<RuntimeContentRecord, bool>? keep = null)
    {
        uint[] ids = requested.Distinct().Order().ToArray();
        if (ids.Length == 0)
            ids = Dats.Portal.Ids.Where(id => id >> 24 == 1).Order().ToArray();

        var applied = new SortedSet<uint>();
        foreach (uint id in ids)
        {
            if (!Dats.Portal.Contains(id) || (id >> 24) is not (1 or 2))
                throw new ArgumentException($"expected a DAT GfxObj or Setup, got 0x{id:X8}");
            if (id >> 24 == 2)
                applied.UnionWith(Dats.Portal.Get<DatSetup>(id).Parts.Where(IsPart));
            else
                applied.Add(id);
        }

        var models = new SortedSet<(uint Mesh, uint Surfaces)>();
        var sources = new SortedSet<uint>();
        var metadata = new List<RuntimeContentRecord>();
        foreach (uint id in applied)
        {
            var gfx = Dats.Portal.Get<DatGfxObj>(id);
            var levels = HasDegrades(gfx) ? Dats.Portal.Get<DatDegradeInfo>(gfx.DidDegrade).Degrades : null;
            if (levels == null || levels.Count == 0)
            {
                models.Add((id, 0));
                sources.Add(id);
                continue;
            }

            uint firstGfx = IsPart(levels[0].GfxObjId) ? levels[0].GfxObjId : 0;
            var source = firstGfx == 0 ? null : Dats.Portal.Get<DatGfxObj>(firstGfx);
            if (source != null)
                sources.Add(firstGfx);
            var center = source?.SortCenter ?? gfx.SortCenter;
            using var data = new MemoryStream();
            using var writer = new BinaryWriter(data);
            writer.Write(center.X);
            writer.Write(center.Y);
            writer.Write(center.Z);
            writer.Write(levels.Count);
            foreach (var level in levels)
            {
                writer.Write(level.GfxObjId);
                writer.Write(level.DegradeMode);
                writer.Write(level.MinDist);
                writer.Write(level.IdealDist);
                writer.Write(level.MaxDist);
                if (IsPart(level.GfxObjId))
                {
                    var selected = Dats.Portal.Get<DatGfxObj>(level.GfxObjId);
                    uint variant = source != null && !source.Surfaces.SequenceEqual(selected.Surfaces) ? firstGfx : 0;
                    models.Add((level.GfxObjId, variant));
                    models.Add((level.GfxObjId, 0));
                }
            }
            metadata.Add(new RuntimeContentRecord(RuntimeContentKind.OriginalViewDegrade, id, 0, data.ToArray()));
        }
        foreach (uint id in sources)
        {
            using var data = new MemoryStream();
            using var writer = new BinaryWriter(data);
            foreach (uint surface in Dats.Portal.Get<DatGfxObj>(id).Surfaces)
                writer.Write(surface);
            if (data.Length > 0)
                metadata.Add(new RuntimeContentRecord(RuntimeContentKind.OriginalViewEntitySurfaces, id, 0, data.ToArray()));
        }

        var records = new List<RuntimeContentRecord>();
        var surfaces = new SortedSet<uint>();
        foreach (var (mesh, variant) in models)
        {
            var overrides = variant == 0 ? null : Dats.Portal.Get<DatGfxObj>(variant).Surfaces;
            try
            {
                var payload = BuildStaticMeshPayload(mesh, out _, out _, out _, out _, out var meshSurfaces,
                    surfaceOverride: overrides, rawGfxObj: true);
                surfaces.UnionWith(meshSurfaces);
                records.Add(new RuntimeContentRecord(RuntimeContentKind.StaticMesh, mesh, variant, payload));
                var geometry = Dats.Portal.Get<DatGfxObj>(mesh);
                if (variant == 0 && geometry.DrawingBsp?.Sphere is { } sphere)
                {
                    using var sphereData = new MemoryStream();
                    using var sphereWriter = new BinaryWriter(sphereData);
                    sphereWriter.Write(sphere.Center.X);
                    sphereWriter.Write(sphere.Center.Y);
                    sphereWriter.Write(sphere.Center.Z);
                    sphereWriter.Write(sphere.Radius);
                    metadata.Add(new RuntimeContentRecord(RuntimeContentKind.OriginalViewEntitySphere,
                        mesh, 0, sphereData.ToArray()));
                }
                var wrapped = geometry.Polygons.Values.Where(polygon => unchecked((sbyte)polygon.Stippling) > 0)
                    .Select(polygon => StaticMeshSurfaceId(geometry.Surfaces, overrides, polygon.PosSurface)).ToHashSet();
                using var data = new MemoryStream();
                using var writer = new BinaryWriter(data);
                foreach (uint surface in meshSurfaces)
                {
                    if (surface >> 24 == 8 && !wrapped.Contains(surface))
                        writer.Write(surface);
                }
                if (data.Length > 0)
                    metadata.Add(new RuntimeContentRecord(RuntimeContentKind.OriginalViewEntitySurfaces,
                        mesh, variant | EntityClampSurfaceVariant, data.ToArray()));
            }
            catch (EmptyRuntimeMeshException)
            {
                records.Add(UnsupportedStaticMesh(mesh, RuntimeContentUnsupportedReason.NoDrawableTriangles, variant));
            }
        }
        Directory.CreateDirectory(outDir);
        metadata.AddRange(EncodeOriginalViewEntityTextureVariants(surfaces));
        WriteBoundMeshCorpus(records, surfaces, outDir, "AC-ORIGINAL-VIEW-ENTITIES-V1\0"u8,
            fileName, "export-original-view-entities", "entity_meshes", metadata, keep);
        return 0;
    }

    private static IEnumerable<RuntimeContentRecord> EncodeOriginalViewEntityTextureVariants(IEnumerable<uint> surfaceIds)
    {
        var bindings = new SortedDictionary<(uint Source, uint Variant), RuntimeMaterialBindingDefinition>();
        foreach (uint surfaceId in surfaceIds)
        {
            var binding = RuntimeMaterialBindingCodec.Build(surfaceId);
            uint image = FindStandardObjectImage(binding.TextureSourceId);
            if (image == 0)
                continue;
            var key = (binding.TextureSourceId, binding.TextureVariant | StandardObjectTextureVariant);
            bindings.TryAdd(key, binding with { TextureSourceId = image });
        }
        return ParallelExport.Map(bindings.ToArray(), item =>
        {
            var (key, binding) = item;
            var texture = EncodeBoundTexture(binding) with { SourceId = key.Source, Variant = key.Variant };
            if (EncodePaletteIndexMap(binding) is { } indices)
                return new[] { texture, indices with { SourceId = key.Source, Variant = key.Variant } };
            return new[] { texture };
        }).SelectMany(records => records);
    }

    private static bool IsPart(uint id) => id >> 24 == 1 && Dats.Portal.Contains(id);
}
