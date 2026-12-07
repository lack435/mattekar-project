using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    // Issue #1437: the bridge publishes each celestial body by its GfxObj DID (AcSky,
    // protocol v94). This corpus lets the editorless UE runtime resolve that DID to the
    // retail sky texture (the moon discs -- Rez'arel reddish, Alb'arel light -- plus the sun,
    // the star tile and the other non-weather sky GfxObjs), so the UE sky renders the real art
    // instead of the plain SkyAtmosphere disc. This is the Classic art; the Restored star
    // tile is a separate record in runtime-restored-textures.accontent.
    //
    // Every record is BGRA8, never block-compressed: sky art is magnified across the whole
    // sky, and BC1's 565 endpoints shift the values and colours of the dim 1-2 px stars.
    //
    // Records are keyed (Texture2D, gfx_id, surfaceIndex): a single-surface body (sun,
    // Rez'arel) is variant 0; a two-surface body (Alb'arel = disc + additive glow) is
    // variants 0 and 1, so the UE side can composite the glow. The GfxObj -> Surface ->
    // Texture chain is resolved here exactly as `inspect-surface` does.
    internal static int ExportCelestialArtCorpus(string outDir)
    {
        const uint RegionId = 0x13000000;
        const uint WeatherProperty = 0x4;
        var region = Dats.Portal.Get<DatRegion>(RegionId);

        // Distinct celestial GfxObjs, matching the bridge producer's filter exactly (AcSky):
        // a GfxObj, no PhysicsScript, weather bit clear. That drops the PhysicsScript-driven
        // cloud/sky-dome Setups (e.g. 0x02000714, a 0x02 DID with a PES) that are not discs.
        var gfxIds = new SortedSet<uint>();
        foreach (var group in region.SkyInfo.DayGroups)
        {
            foreach (var o in group.SkyObjects)
            {
                if (o.DefaultGfxObjectId != 0 && o.DefaultPesObjectId == 0 &&
                    (o.Properties & WeatherProperty) == 0 &&
                    (o.DefaultGfxObjectId >> 24) == 0x01)
                {
                    gfxIds.Add(o.DefaultGfxObjectId);
                }
            }
        }
        if (gfxIds.Count == 0)
        {
            throw new InvalidDataException(
                "celestial art corpus found no non-weather DatGfxObj DIDs in the RegionDesc sky");
        }

        var records = new List<RuntimeContentRecord>();
        var failures = new List<string>();
        foreach (var gfxId in gfxIds)
        {
            try
            {
                var gfx = Dats.Portal.Get<DatGfxObj>(gfxId);
                if (gfx.Surfaces.Count == 0)
                {
                    failures.Add($"0x{gfxId:X8}: GfxObj has no surfaces");
                    continue;
                }
                for (var surfaceIndex = 0; surfaceIndex < gfx.Surfaces.Count; ++surfaceIndex)
                {
                    var surface = Dats.Portal.Get<SurfaceMaterial>(gfx.Surfaces[surfaceIndex]);
                    var textureId = ResolveSurfaceTexture(surface);
                    if (textureId == 0)
                    {
                        // A solid-colour surface (no texture) is not a disc image; skip it.
                        continue;
                    }
                    // The moon discs are Base1ClipMap surfaces on paletted (INDEX16) art: the
                    // client keys palette indices below 8 to transparent and the palette itself
                    // carries no alpha, so a plain decode leaves the keyed texels as the opaque blue
                    // key colour (the blue square around each moon, #1468). Bake the cutout into the
                    // alpha channel as the material-binding corpus does, at full 255 coverage on
                    // the disc because the moon material samples the alpha as real coverage.
                    // BGRA8 also keeps block compression from smearing the edge.
                    var isClip = surface.Type.HasFlag(SurfaceFlags.Base1ClipMap);
                    var decoded = ReadTextureBitmap(
                        textureId, clipMap: isClip, clipOpaqueAlpha: 255);
                    using var bitmap = decoded.Bitmap;
                    // Soften the disc's hard 1-bit silhouette so its fog-darkened edge blends into
                    // the sky instead of reading as a black rim against a bright dawn/dusk sky.
                    if (isClip)
                    {
                        FeatherClipAlpha(bitmap, inset: 2.0f, feather: 3.0f);
                    }
                    var encoded = RuntimeTextureCodec.Encode(
                        bitmap, decoded.Srgb, forceBgra8: true);
                    records.Add(new RuntimeContentRecord(
                        RuntimeContentKind.Texture2D, gfxId, (uint)surfaceIndex, encoded.Payload));
                }
            }
            catch (Exception exception) when (exception is not OutOfMemoryException)
            {
                failures.Add($"0x{gfxId:X8}: {exception.Message}");
            }
        }
        if (failures.Count != 0)
        {
            throw new InvalidDataException(
                $"celestial art corpus rejected {failures.Count:N0} of {gfxIds.Count:N0} bodies: " +
                string.Join(", ", failures));
        }
        if (records.Count == 0)
        {
            throw new InvalidDataException("celestial art corpus produced no texture records");
        }

        WriteTextureCorpus(
            records, outDir,
            "AC-CELESTIAL-ART-CORPUS-V1\0"u8,
            "runtime-celestial-art.accontent",
            "export-runtime-celestial-art");
        return 0;
    }

    // Surface (0x08) -> its 0x06 Texture DID. OrigTextureId is either a 0x05 SurfaceTexture
    // (whose Textures[0] is the 0x06) or already a 0x06; 0 means a textureless surface.
    private static uint ResolveSurfaceTexture(SurfaceMaterial surface)
    {
        var high = (byte)(surface.OrigTextureId >> 24);
        if (high == 0x06)
        {
            return surface.OrigTextureId;
        }
        if (high == 0x05 && Dats.Portal.Contains(surface.OrigTextureId))
        {
            var surfaceTexture = Dats.Portal.Get<ImgTex>(surface.OrigTextureId);
            if (surfaceTexture.Textures.Count > 0)
            {
                return surfaceTexture.Textures[0];
            }
        }
        return 0;
    }
}
