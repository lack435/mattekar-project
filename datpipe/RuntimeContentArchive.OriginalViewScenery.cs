using System.Numerics;
using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    private const uint OriginalViewObjectTextureVariant = 0x20000000;
    private const uint OriginalViewIndexedObjectTextureVariant = 0x60000000;

    // The installed Original View scenery source (#5680): every landblock's scenery, placed and building
    // models, without the meshes, bindings and textures the installed corpora already carry byte for byte.
    // Original View reads it first and falls back to them. Its SetupParts and degrade tables always stay:
    // Original View enumerates them from this archive alone.
    internal const string RuntimeOriginalViewSceneryName = "runtime-original-view-scenery.accontent";

    internal static int ExportRuntimeOriginalViewScenery(string outDir, IReadOnlyList<string> sharedArchives)
    {
        var notShared = NotInSharedArchives(sharedArchives);
        var world = from x in Enumerable.Range(0, 255) from y in Enumerable.Range(0, 255) select (uint)((x << 8) | y);
        return ExportOriginalViewScenery(outDir, world, legacyBc1: null, RuntimeOriginalViewSceneryName,
            record => record.Kind is RuntimeContentKind.SetupParts or RuntimeContentKind.OriginalViewDegrade ||
                      notShared(record));
    }

    internal static int ExportOriginalViewScenery(string outDir, IEnumerable<uint> blocks,
        OriginalViewLegacyBc1? legacyBc1, string fileName = "scenery.accontent",
        Func<RuntimeContentRecord, bool>? keep = null)
    {
        var region = Dats.Portal.Get<DatRegion>(0x13000000);
        var cell = Dats.Cell ?? throw new InvalidOperationException("Original View scenery needs the cell DAT");
        var models = new SortedSet<uint>();
        var placedModels = new SortedSet<uint>();
        var buildingModels = new SortedSet<uint>();
        foreach (var block in blocks)
        {
            if (cell.Contains((block << 16) | 0xffff))
                models.UnionWith(SceneryGen.Generate(block, region).Select(placement => placement.ModelId));
            uint infoId = (block << 16) | 0xfffe;
            if (cell.Contains(infoId))
            {
                var info = cell.Get<DatLandblockInfo>(infoId);
                placedModels.UnionWith(info.Objects.Select(placement => placement.Id));
                buildingModels.UnionWith(info.Buildings.Select(building => building.ModelId));
                for (uint index = 0x0100; index < 0x0100u + info.NumCells; ++index)
                {
                    uint cellId = (block << 16) | index;
                    if (cell.Contains(cellId))
                        placedModels.UnionWith(cell.Get<DatEnvCell>(cellId).StaticObjects.Select(placement => placement.Id));
                }
            }
        }

        var records = new List<RuntimeContentRecord>();
        var policies = new Dictionary<uint, DatGfxObj>();
        var meshes = new SortedSet<uint>();
        foreach (uint model in models)
        {
            // The authored scenery entries carry Setup IDs. Keep the merged
            // preview path for a non-Setup or a Setup without a degrade table.
            if ((model >> 24) != 2 || !Dats.Portal.Contains(model))
                continue;
            var setup = Dats.Portal.Get<DatSetup>(model);
            var parts = setup.Parts.Where(id => (id >> 24) == 1 && Dats.Portal.Contains(id))
                .Distinct().Select(id => Dats.Portal.Get<DatGfxObj>(id)).ToArray();
            if (!parts.Any(HasDegrades))
                continue;
            records.Add(new RuntimeContentRecord(RuntimeContentKind.SetupParts, model, 0,
                BuildRigidRigPayload(setup, model, parts.Select(part => part.Id).ToHashSet())));
            foreach (var part in parts)
            {
                if (HasDegrades(part))
                    policies.TryAdd(part.Id, part);
                else
                    meshes.Add(part.Id);
            }
        }

        foreach (uint model in buildingModels)
        {
            if ((model >> 24) != 1 || !Dats.Portal.Contains(model))
                continue;
            var gfx = Dats.Portal.Get<DatGfxObj>(model);
            if (HasDegrades(gfx))
                policies.TryAdd(model, gfx);
        }

        foreach (var (id, gfx) in policies)
        {
            var levels = Dats.Portal.Get<DatDegradeInfo>(gfx.DidDegrade).Degrades;
            if (levels.Count == 0)
            {
                meshes.Add(id);
                continue;
            }
            Vector3 center = !Dats.Portal.Contains(levels[0].GfxObjId)
                ? gfx.SortCenter : Dats.Portal.Get<DatGfxObj>(levels[0].GfxObjId).SortCenter;
            using var payload = new MemoryStream();
            using var writer = new BinaryWriter(payload);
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
                if (level.GfxObjId != 0)
                    meshes.Add(level.GfxObjId);
            }
            records.Add(new RuntimeContentRecord(RuntimeContentKind.OriginalViewDegrade, id, 0, payload.ToArray()));
        }

        var surfaces = new SortedSet<uint>();
        foreach (uint mesh in meshes)
        {
            try
            {
                var payload = BuildStaticMeshPayload(mesh, out _, out _, out _, out _, out var meshSurfaces,
                    rawGfxObj: true);
                records.Add(new RuntimeContentRecord(RuntimeContentKind.StaticMesh, mesh, 0, payload));
                surfaces.UnionWith(meshSurfaces);
            }
            catch (EmptyRuntimeMeshException)
            {
                records.Add(UnsupportedStaticMesh(mesh, RuntimeContentUnsupportedReason.NoDrawableTriangles));
            }
        }

        var textures = new HashSet<(uint SourceId, uint Variant)>();
        foreach (uint surface in surfaces)
        {
            var binding = RuntimeMaterialBindingCodec.Build(surface);
            records.Add(new RuntimeContentRecord(RuntimeContentKind.MaterialBinding, surface, 0, binding.Payload));
            if (binding.TextureSourceId != 0 && textures.Add((binding.TextureSourceId, binding.TextureVariant)))
                records.Add(EncodeOriginalViewSceneryTexture(binding));
        }

        // Include the closest baked parts of placed statics, including room objects, and
        // scenery fallbacks, plus every variant used by the distance-selection pass.
        placedModels.UnionWith(buildingModels);
        placedModels.UnionWith(models);
        var warnedDegrades = new HashSet<uint>();
        foreach (uint model in placedModels)
            surfaces.UnionWith(OriginalViewObjectSurfaces(model, warnedDegrades));
        var objectTextures = new SortedSet<uint>();
        foreach (uint surface in surfaces)
        {
            if ((surface >> 24) != 0x08 || !Dats.Portal.Contains(surface))
                continue;
            var material = Dats.Portal.Get<SurfaceMaterial>(surface);
            if (material.Type == SurfaceFlags.Base1Image && material.OrigPaletteId == 0 &&
                material.Translucency == 0.0f)
                objectTextures.Add(material.OrigTextureId);
        }
        var objectTextureCount = 0;
        foreach (uint texture in objectTextures)
        {
            var image = ResolveOriginalViewPortalImage(texture);
            if (image == null || EncodeOriginalViewObjectTexture(image, legacyBc1) is not { } payload)
                continue;
            uint variant = image.Format == PixelFormatId.PFID_INDEX16
                ? OriginalViewIndexedObjectTextureVariant : OriginalViewObjectTextureVariant;
            records.Add(new RuntimeContentRecord(RuntimeContentKind.Texture2D, texture, variant, payload));
            ++objectTextureCount;
        }

        var path = Path.Combine(outDir, fileName);
        int composed = records.Count;
        if (keep != null)
            records = records.Where(keep).ToList();
        if (records.Count == 0)
        {
            File.Delete(path);
            return 0;
        }
        Directory.CreateDirectory(outDir);
        Write(path, records, BoundContentIdentity(records));
        Console.WriteLine($"original view scenery: {policies.Count} degrade tables, {meshes.Count} meshes, " +
                          $"{objectTextureCount} portal object textures, {records.Count} of {composed} records kept -> {path}");
        return 0;
    }

    private static IEnumerable<uint> OriginalViewObjectSurfaces(uint model, HashSet<uint> warnedDegrades)
    {
        if (!Dats.Portal.Contains(model))
            yield break;
        IReadOnlyList<uint> parts = (model >> 24) switch
        {
            1 => new[] { model },
            2 => Dats.Portal.Get<DatSetup>(model).Parts,
            _ => Array.Empty<uint>(),
        };
        foreach (uint part in parts)
        {
            if ((part >> 24) != 1 || !Dats.Portal.Contains(part))
                continue;
            var gfx = Dats.Portal.Get<DatGfxObj>(part);
            // Missing optional tables cannot select a replacement; use the base object's surfaces.
            uint drawn = part;
            if (HasDegrades(gfx))
                drawn = DegradeVisibility.ClosestDrawnGfxObj(part);
            else if (gfx.DidDegrade != 0 && warnedDegrades.Add(part))
                Console.Error.WriteLine($"warning: Original View scenery GfxObj 0x{part:X8} references " +
                                        $"missing or invalid degrade table 0x{gfx.DidDegrade:X8}; ignoring the table");
            if (drawn != 0 && Dats.Portal.Contains(drawn))
                foreach (uint surface in Dats.Portal.Get<DatGfxObj>(drawn).Surfaces)
                    yield return surface;
        }
    }

    private static RenderSurface? ResolveOriginalViewPortalImage(uint texture)
    {
        uint image = texture;
        if ((texture >> 24) == 0x05 && Dats.Portal.Contains(texture))
        {
            var sources = Dats.Portal.Get<ImgTex>(texture).Textures;
            // The pilot uses retail's portal source policy. In a two-row record
            // the first row is the optional HiFi image and the second is the portal image.
            if (sources.Count is not (1 or 2))
                return null;
            image = sources[^1];
        }
        return (image >> 24) == 0x06 && Dats.Portal.Contains(image)
            ? Dats.Portal.Read<RenderSurface>(image) : null;
    }

    private static bool HasDegrades(DatGfxObj gfx) =>
        (gfx.DidDegrade >> 24) == 0x11 && Dats.Portal.Contains(gfx.DidDegrade);

    private static byte[]? EncodeOriginalViewObjectTexture(RenderSurface image, OriginalViewLegacyBc1? legacyBc1)
    {
        if (image.Format == PixelFormatId.PFID_INDEX16 && image.DefaultPaletteId is uint palette &&
            Dats.Portal.Contains(palette))
        {
            // An opaque indexed object image expands to one RGB level in retail, uploaded with
            // D3DUSAGE_AUTOGENMIPMAP: the driver builds the box-filtered chain and samples it with
            // linear mip filtering (re/wire/original-view-rendering.md "Indexed object textures").
            using var indexed = DecodeIndexed(image, palette);
            return RuntimeTextureCodec.EncodeOriginalViewBgra8(indexed).Payload;
        }
        if (image.Format != PixelFormatId.PFID_DXT1 || image.Width % 4 != 0 || image.Height % 4 != 0)
            return null;

        byte[][]? mipBlocks = legacyBc1 != null
            ? legacyBc1.Bake(image.Width, image.Height, image.SourceData)
            : OriginalViewPortableBc1.BakeIfSupported(image.Width, image.Height, image.SourceData);
        if (mipBlocks != null)
            return RuntimeTextureCodec.PackOriginalViewBc1(image.Width, image.Height, mipBlocks).Payload;

        using var bitmap = ImageDecode.ToBitmap(image);
        return RuntimeTextureCodec.EncodeOriginalViewCompressed(
            bitmap, image.SourceData, RuntimeTexturePixelFormat.Bc1).Payload;
    }

    private static RuntimeContentRecord EncodeOriginalViewSceneryTexture(RuntimeMaterialBindingDefinition binding)
    {
        if (binding.SurfaceFlags.HasFlag(SurfaceFlags.Base1ClipMap) &&
            !binding.SurfaceFlags.HasFlag(SurfaceFlags.InvAlpha) && binding.PaletteId == 0)
        {
            var image = ResolveTextureImage(binding.TextureSourceId);
            if (image.Format == PixelFormatId.PFID_DXT5 &&
                image.Width % 4 == 0 && image.Height % 4 == 0)
            {
                using var bitmap = ImageDecode.ToBitmap(image);
                var encoded = RuntimeTextureCodec.EncodeOriginalViewCompressed(
                    bitmap, image.SourceData, RuntimeTexturePixelFormat.Bc3);
                return new RuntimeContentRecord(RuntimeContentKind.Texture2D, binding.TextureSourceId,
                    binding.TextureVariant, encoded.Payload);
            }
        }
        return EncodeBoundTexture(binding);
    }
}
