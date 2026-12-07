using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    // The installed Original View sky source: a pure DAT export the player's cookless export runs
    // (tools/rendition/cookless_content_pack_v1.py), loaded from the loose root at run time.
    internal const string OriginalViewSkyArchiveName = "runtime-original-view-sky.accontent";

    internal static int ExportOriginalViewSky(string outDir)
    {
        const uint StarLayerGfxId = 0x010015EF;
        var region = Dats.Portal.Get<DatRegion>(0x13000000);
        var backdropModels = new SortedSet<uint>();
        var weatherModels = new SortedSet<uint>();
        var skyScripts = new HashSet<uint>();
        void AddSetupScript(uint model)
        {
            if ((model >> 24) == 2 && Dats.Portal.Contains(model))
                skyScripts.Add(Dats.Portal.Get<DatSetup>(model).DefaultScript);
        }

        foreach (var group in region.SkyInfo.DayGroups)
        {
            var layerSlots = new HashSet<int>();
            for (int index = 0; index < group.SkyObjects.Count; ++index)
            {
                var layer = group.SkyObjects[index];
                skyScripts.Add(layer.DefaultPesObjectId);
                AddSetupScript(layer.DefaultGfxObjectId);
                if ((layer.Properties & 4) != 0 && (layer.DefaultGfxObjectId >> 24) == 1)
                    weatherModels.Add(layer.DefaultGfxObjectId);
                // Slot zero is the dome. The stars and moving clouds composite over it.
                if (index == 0 || layer.DefaultGfxObjectId == StarLayerGfxId || ((layer.Properties & 2) != 0 &&
                    (layer.TexVelocityX != 0 || layer.TexVelocityY != 0)))
                {
                    layerSlots.Add(index);
                    if ((layer.DefaultGfxObjectId >> 24) == 1)
                        backdropModels.Add(layer.DefaultGfxObjectId);
                }
            }
            foreach (var replacement in group.SkyTime.SelectMany(time => time.SkyObjReplace))
            {
                if (replacement.ObjectIndex < group.SkyObjects.Count)
                {
                    AddSetupScript(replacement.GfxObjId);
                    if ((group.SkyObjects[(int)replacement.ObjectIndex].Properties & 4) != 0 &&
                        (replacement.GfxObjId >> 24) == 1)
                        weatherModels.Add(replacement.GfxObjId);
                }
                if (layerSlots.Contains((int)replacement.ObjectIndex) &&
                    (replacement.GfxObjId >> 24) == 1)
                    backdropModels.Add(replacement.GfxObjId);
            }
        }
        var models = new SortedSet<uint>(backdropModels);
        models.UnionWith(weatherModels);
        foreach (uint script in skyScripts)
        {
            foreach (var (hook, _) in Particles.WalkScript(script))
            {
                uint model = Particles.ReadEmitterInfo(hook.EmitterInfoId)?.HwGfxObjId ?? 0;
                if (model == 0)
                    continue;
                models.Add(model);
                uint degrade = Dats.Portal.Get<DatGfxObj>(model).DidDegrade;
                if (degrade != 0)
                {
                    models.UnionWith(Dats.Portal.Get<DatDegradeInfo>(degrade).Degrades
                        .Select(level => level.GfxObjId).Where(id => id != 0));
                }
            }
        }

        var records = new List<RuntimeContentRecord>();
        var surfaces = new HashSet<uint>();
        var textures = new HashSet<(uint SourceId, uint Variant)>();
        foreach (uint model in backdropModels.Concat(models.Except(backdropModels)))
        {
            var mesh = BuildStaticMeshPayload(model, out _, out _, out _, out _, out var modelSurfaces);
            records.Add(new RuntimeContentRecord(RuntimeContentKind.StaticMesh, model, 0, mesh));
            foreach (uint surface in modelSurfaces)
            {
                if (!surfaces.Add(surface))
                    continue;
                var binding = RuntimeMaterialBindingCodec.Build(surface);
                records.Add(new RuntimeContentRecord(RuntimeContentKind.MaterialBinding, surface, 0, binding.Payload));
                if (binding.TextureSourceId != 0 &&
                    textures.Add((binding.TextureSourceId, binding.TextureVariant)))
                    records.Add(backdropModels.Contains(model)
                        ? EncodeOriginalViewBackdropTexture(binding)
                        : EncodeBoundTexture(binding, forceBgra8: true));
            }
        }
        records.AddRange(EncodeOriginalViewParticleTextures(surfaces));
        records.AddRange(EncodeOriginalViewAlphaParticleTextures());
        Directory.CreateDirectory(outDir);
        var path = Path.Combine(outDir, OriginalViewSkyArchiveName);
        Write(path, records, BoundContentIdentity(records));
        Console.WriteLine($"original view sky: {models.Count} meshes, {textures.Count} textures -> {path}");
        return 0;
    }

    private static RuntimeContentRecord EncodeOriginalViewBackdropTexture(RuntimeMaterialBindingDefinition binding)
    {
        if (binding.TextureVariant == 0 &&
            (binding.SurfaceFlags == SurfaceFlags.Base1Image ||
             binding.SurfaceFlags == (SurfaceFlags.Base1Image | SurfaceFlags.Alpha)))
        {
            var image = ResolveTextureImage(binding.TextureSourceId);
            if (image.Format is PixelFormatId.PFID_R8G8B8 or PixelFormatId.PFID_A8R8G8B8)
            {
                using var bitmap = ImageDecode.ToBitmap(image);
                return new RuntimeContentRecord(RuntimeContentKind.Texture2D, binding.TextureSourceId, 0,
                    RuntimeTextureCodec.EncodeOriginalViewTopLevelBgra8(bitmap));
            }
        }
        return EncodeBoundTexture(binding, forceBgra8: true);
    }

    private static IEnumerable<RuntimeContentRecord> EncodeOriginalViewAlphaParticleTextures()
    {
        var bindings = Particles.CollectParticleGfxIds()
            .SelectMany(model => Dats.Portal.Get<DatGfxObj>(model).Surfaces)
            .Distinct().Order().Select(RuntimeMaterialBindingCodec.Build)
            .Where(binding => binding.TextureSourceId != 0 &&
                binding.SurfaceFlags == (SurfaceFlags.Base1Image | SurfaceFlags.Alpha))
            .DistinctBy(binding => (binding.TextureSourceId, binding.TextureVariant));
        foreach (var binding in bindings)
        {
            var image = ResolveTextureImage(binding.TextureSourceId);
            if (image.Format != PixelFormatId.PFID_A8R8G8B8)
                continue;
            using var bitmap = ImageDecode.ToBitmap(image);
            var texture = RuntimeTextureCodec.EncodeOriginalViewBgra8(bitmap);
            yield return new RuntimeContentRecord(RuntimeContentKind.Texture2D, binding.TextureSourceId,
                binding.TextureVariant | OriginalViewParticleTextureVariant, texture.Payload);
        }
    }
}
