using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Imaging;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    internal static int ExportMaterialBindingCorpus(string outDir)
    {
        var records = new List<RuntimeContentRecord>();
        var textureRecords = new SortedDictionary<(uint SourceId, uint Variant), RuntimeContentRecord>();
        var clipMapEncodedKeys = new HashSet<(uint SourceId, uint Variant)>();
        var clipMapReferencedKeys = new HashSet<(uint SourceId, uint Variant)>();
        var plainReferencedKeys = new HashSet<(uint SourceId, uint Variant)>();
        var blendCounts = Enum.GetValues<RuntimeMaterialBlendMode>()
            .ToDictionary(mode => mode, _ => 0);
        var texturedBindings = 0;
        var invertedAlphaBindings = 0;
        var clipMapBindings = 0;
        var clipMapBindingsLost = 0;
        var plainBindingsInheritingClipMap = 0;
        var translucentBindingsInheritingClipMap = 0;
        var surfaceIds = Dats.Portal.Ids
            .Where(id => (id >> 24) == 0x08).Order().ToArray();
        foreach (var surfaceId in surfaceIds)
        {
            RuntimeMaterialBindingDefinition binding = RuntimeMaterialBindingCodec.Build(surfaceId);
            records.Add(new RuntimeContentRecord(
                RuntimeContentKind.MaterialBinding, surfaceId, 0, binding.Payload));
            ++blendCounts[binding.BlendMode];
            if (binding.TextureFlags != 0) ++invertedAlphaBindings;
            var clipMap = binding.SurfaceFlags.HasFlag(SurfaceFlags.Base1ClipMap);
            if (clipMap) ++clipMapBindings;
            if (binding.TextureSourceId == 0) continue;
            ++texturedBindings;
            var key = (binding.TextureSourceId, binding.TextureVariant);
            (clipMap ? clipMapReferencedKeys : plainReferencedKeys).Add(key);
            if (!textureRecords.ContainsKey(key))
            {
                textureRecords.Add(key, EncodeBoundTexture(binding));
                if (clipMap) clipMapEncodedKeys.Add(key);
            }

            // Clipmap is now folded into TextureVariant, so a clipmap and a plain binding of the
            // same texture no longer share a key and neither can inherit the other's encoding.
            // These counters therefore MUST read zero; they remain as a regression check that the
            // fold holds (a non-zero value would mean the texture identity stopped distinguishing
            // clipmap). The record is final once created.
            var encodedAsClipMap = clipMapEncodedKeys.Contains(key);
            if (clipMap && !encodedAsClipMap)
            {
                ++clipMapBindingsLost;
            }
            else if (!clipMap && encodedAsClipMap)
            {
                ++plainBindingsInheritingClipMap;
                if (binding.BlendMode == RuntimeMaterialBlendMode.Translucent)
                {
                    ++translucentBindingsInheritingClipMap;
                }
            }
        }

        // Base1ClipMap is now folded into TextureVariant, so a clipmap and a plain binding of the
        // same texture take distinct keys: the intersection below must be empty. These counters
        // stay as a zero-expected regression check that the fold closed the gap the spike flagged.
        var conflictKeys = clipMapReferencedKeys.Count(plainReferencedKeys.Contains);
        // Safe as a subtraction only because a key enters clipMapEncodedKeys exclusively
        // under the same clipMap condition that enters it into clipMapReferencedKeys.
        var clipMapKeysLost = clipMapReferencedKeys.Count - clipMapEncodedKeys.Count;
        long textureBytes = 0;
        long bgra8TextureBytes = 0;
        long clipMapEncodedTextureBytes = 0;
        var textureHeader = new byte[RuntimeTextureCodec.HeaderBytes];
        foreach ((var key, RuntimeContentRecord record) in textureRecords)
        {
            long payloadBytes = record.PayloadLength;
            textureBytes += payloadBytes;
            if (RuntimeTextureCodec.ReadPixelFormat(record.PayloadStart(textureHeader))
                == RuntimeTexturePixelFormat.Bgra8)
            {
                bgra8TextureBytes += payloadBytes;
            }
            if (clipMapEncodedKeys.Contains(key))
            {
                clipMapEncodedTextureBytes += payloadBytes;
            }
        }
        if (clipMapBindingsLost != 0 || plainBindingsInheritingClipMap != 0 || conflictKeys != 0)
        {
            // Base1ClipMap is folded into TextureVariant, so this can only fire if that fold
            // regressed. Fail BEFORE writing so a regressed run never leaves an incompatible archive
            // (or overwrites a valid prior one) on disk.
            throw new InvalidDataException(
                $"clipmap texture-key fold regressed: {clipMapBindingsLost} clipmap and " +
                $"{plainBindingsInheritingClipMap} plain bindings share a key with the opposite " +
                $"clipmap mode ({conflictKeys} conflicting keys); see ADR 0033");
        }
        records.AddRange(textureRecords.Values);
        var archivePath = Path.Combine(outDir, "runtime-material-binding-corpus.accontent");
        Write(archivePath, records, BoundContentIdentity(records));
        Console.WriteLine($"export-runtime-material-binding-corpus: bindings={surfaceIds.Length} " +
                          $"textured={texturedBindings} inverted_alpha={invertedAlphaBindings} " +
                          $"clipmap={clipMapBindings} " +
                          $"clipmap_textures_encoded={clipMapEncodedKeys.Count} " +
                          $"clipmap_textures_referenced={clipMapReferencedKeys.Count} " +
                          $"clipmap_key_conflicts={conflictKeys} " +
                          $"clipmap_keys_lost={clipMapKeysLost} " +
                          $"clipmap_bindings_lost={clipMapBindingsLost} " +
                          $"plain_bindings_inheriting_clipmap={plainBindingsInheritingClipMap} " +
                          $"translucent_inheriting_clipmap={translucentBindingsInheritingClipMap} " +
                          $"texture_bytes={textureBytes:N0} " +
                          $"bgra8_texture_bytes={bgra8TextureBytes:N0} " +
                          $"clipmap_encoded_texture_bytes={clipMapEncodedTextureBytes:N0} " +
                          $"textures={textureRecords.Count} " +
                          $"inverted_textures={textureRecords.Keys.Count(key => (key.Variant & 0x80000000) != 0)} " +
                          $"opaque={blendCounts[RuntimeMaterialBlendMode.Opaque]} " +
                          $"masked={blendCounts[RuntimeMaterialBlendMode.Masked]} " +
                          $"translucent={blendCounts[RuntimeMaterialBlendMode.Translucent]} " +
                          $"additive={blendCounts[RuntimeMaterialBlendMode.Additive]} -> {archivePath}");
        return 0;
    }

    // A2b-2b runtime composition: the per-pixel palette index buffer for a palette-indexed surface,
    // so the runtime can recolor this section to a LIVE composed palette (the flattened ACTX bakes
    // only the surface's default palette). Returns null when the surface is not palette-indexed --
    // an unpaletted texture or solid color simply keeps the flattened ACTX. Keyed by the SAME
    // (TextureSourceId, TextureVariant) as the flattened ACTX so the consumer pairs them.
    //
    // Indices are stored VERTICALLY FLIPPED (bottom source row first) to match the flattened ACTX
    // pixel order: DecodeIndexed writes top-to-bottom and EncodeBoundTexture then encodes with
    // flipVertical: true, so a runtime texture rebuilt as composedPalette[index] in this order drops
    // in under identical UVs. A round-trip test (decode + base palette == the flipped DecodeIndexed
    // bitmap) locks the orientation headlessly.
    private static RuntimeContentRecord? EncodePaletteIndexMap(RuntimeMaterialBindingDefinition binding)
    {
        if (binding.TextureSourceId == 0)
            return null;
        uint textureId = binding.TextureSourceId;
        if ((textureId >> 24) == 0x05)
        {
            if (!Dats.Portal.Contains(textureId))
                return null;
            textureId = Dats.FindSurfaceTextureImageId(textureId);
            if (textureId == 0)
                return null;
        }
        if ((textureId >> 24) != 0x06)
            return null;
        var texture = Dats.FindImage(textureId);
        if (texture == null ||
            texture.Format is not (PixelFormatId.PFID_INDEX16 or PixelFormatId.PFID_P8))
            return null;
        // The base palette FAMILY this texture belongs to: the surface's explicit palette if it has
        // one, else the texture's own default. A palette shift matches against this base_did, so a
        // skin/body surface whose palette comes from the texture default (OrigPaletteId == 0) still
        // recolors. Without a family we cannot match a live shift, so skip.
        uint basePaletteId = binding.PaletteId != 0 ? binding.PaletteId : (texture.DefaultPaletteId ?? 0);
        if (basePaletteId == 0)
            return null;
        int width = texture.Width, height = texture.Height;
        long count = (long)width * height;
        var bytesPerIndex = texture.Format == PixelFormatId.PFID_INDEX16 ? 2 : 1;
        if (width <= 0 || height <= 0 || count > (1L << 26) ||
            texture.SourceData.Length != checked(count * bytesPerIndex))
            return null;
        const int header = 24;
        var payload = new byte[header + count * 2];
        "ACPI"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(6, 2), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), (uint)width);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), (uint)height);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), basePaletteId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), (uint)count);
        int offset = header;
        for (int y = height - 1; y >= 0; --y)      // vertical flip -> flattened-ACTX pixel order
            for (int x = 0; x < width; ++x)
            {
                long pixel = (long)y * width + x;
                ushort index = bytesPerIndex == 2
                    ? BinaryPrimitives.ReadUInt16LittleEndian(
                        texture.SourceData.AsSpan((int)(pixel * 2), 2))
                    : texture.SourceData[(int)pixel];
                BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(offset, 2), index);
                offset += 2;
            }
        return new RuntimeContentRecord(RuntimeContentKind.PaletteIndex,
            binding.TextureSourceId, binding.TextureVariant, payload);
    }

    // A default-palette ramp (ACPL): the full ARGB colour table of a base Palette DID (0x04......),
    // so the runtime can rebuild a texture-override's clipmap / inverted-alpha alpha from its ACPI
    // index buffer (the override's flat ACTX carries neither, its new_tex being a bare 0x05 with no
    // Surface). Colours are stored verbatim (ARGB, A high byte) exactly as the 0x04 palette
    // returns them, matching the live AcPalette.colors the recolor path already consumes. Returns
    // null for a non-0x04 id or an empty/unreadable palette (the override then keeps its flat ACTX).
    private static RuntimeContentRecord? EncodeDefaultPalette(uint paletteId)
    {
        if ((paletteId >> 24) != 0x04)
            return null;
        IReadOnlyList<uint> colors;
        try
        {
            colors = Dats.Portal.Get<DatPalette>(paletteId).Colors;
        }
        catch (Exception ex) when (ex is InvalidDataException or ArgumentException or NotSupportedException)
        {
            return null;
        }
        if (colors == null || colors.Count == 0)
            return null;
        // AC 0x04 palettes are at most AC_PALETTE_MAX_COLORS (2048) entries, which the native LUT
        // holds; clamp defensively so an anomalous oversized palette cannot desync index bounds.
        int count = Math.Min(colors.Count, 2048);
        const int header = 12;
        var payload = new byte[header + count * 4];
        "ACPL"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);   // version
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(6, 2), 0);   // reserved
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), (uint)count);
        for (int i = 0; i < count; ++i)
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(header + i * 4, 4), colors[i]);
        return new RuntimeContentRecord(RuntimeContentKind.DefaultPalette, paletteId, 0, payload);
    }

    // Texture keys bound by any Additive surface, per loaded portal DAT. Retail adds these texels
    // straight into its framebuffer, and its additive art is mostly dim gradients on black (the
    // strange device's halo peaks at 23/32/49 and ramps to 0). BC1's 5:6:5 endpoints cannot hold
    // the near-black rim (blue steps by 8), so the rim is lifted or cut in 4x4 blocks and reads as
    // a hard-edged disc (#8360). The key does not carry the blend mode, so a texture shared with a
    // non-additive binding stays uncompressed too; additive art is small (mostly 32x32 to 64x64).
    private static readonly System.Runtime.CompilerServices.ConditionalWeakTable<DatContainer, HashSet<(uint, uint)>>
        AdditiveTextureKeysByPortal = new();

    internal static bool IsAdditiveBoundTexture(uint textureSourceId, uint textureVariant) =>
        AdditiveTextureKeysByPortal.GetValue(Dats.Portal, CollectAdditiveTextureKeys)
            .Contains((textureSourceId, textureVariant));

    private static HashSet<(uint, uint)> CollectAdditiveTextureKeys(DatContainer portal)
    {
        var keys = new HashSet<(uint, uint)>();
        foreach (var surfaceId in portal.Ids.Where(id => (id >> 24) == 0x08))
        {
            RuntimeMaterialBindingDefinition binding = RuntimeMaterialBindingCodec.Build(surfaceId);
            if (binding.TextureSourceId != 0 && binding.SurfaceFlags.HasFlag(SurfaceFlags.Additive))
            {
                keys.Add((binding.TextureSourceId, binding.TextureVariant));
            }
        }
        return keys;
    }

    private static RuntimeContentRecord EncodeBoundTexture(
        RuntimeMaterialBindingDefinition binding, bool forceBgra8 = false)
    {
        DecodedRuntimeTexture decoded = ReadTextureBitmap(
            binding.TextureSourceId, binding.PaletteId,
            binding.SurfaceFlags.HasFlag(SurfaceFlags.Base1ClipMap));
        using Bitmap bitmap = decoded.Bitmap;
        RuntimeTextureEncoding encoded;
        try
        {
              encoded = RuntimeTextureCodec.Encode(
                  bitmap, decoded.Srgb,
                  invertAlpha: (binding.TextureFlags &
                      RuntimeMaterialBindingCodec.InvertedAlphaTextureFlag) != 0,
                    forceBgra8: forceBgra8 || binding.SurfaceFlags.HasFlag(SurfaceFlags.Base1ClipMap) ||
                        IsAdditiveBoundTexture(binding.TextureSourceId, binding.TextureVariant),
                  flipVertical: true);
        }
        catch (InvalidDataException error)
        {
            throw new InvalidDataException(
                $"surface 0x{binding.SurfaceId:X8} texture " +
                $"0x{binding.TextureSourceId:X8}: {error.Message}", error);
        }
        return new RuntimeContentRecord(
            RuntimeContentKind.Texture2D,
            binding.TextureSourceId,
            binding.TextureVariant,
            encoded.Payload);
    }

    // Alternate image for the same bound source, separate from the palette and alpha bits.
    private const uint StandardObjectTextureVariant = 1u << 29;
    private const uint OriginalViewEnvCellTextureVariant = 1u << 30;
    private const uint OriginalViewParticleTextureVariant = 1u << 28;
    private const uint OriginalViewPlacedClipmapVariant = 1u << 27;

    private static IEnumerable<RuntimeContentRecord> EncodeOriginalViewPlacedClipmaps(
        IEnumerable<uint> surfaceIds)
    {
        var bindings = surfaceIds.Order().Select(RuntimeMaterialBindingCodec.Build)
            .Where(binding => binding.SurfaceFlags == SurfaceFlags.Base1ClipMap)
            .DistinctBy(binding => (binding.TextureSourceId, binding.TextureVariant));
        foreach (var binding in bindings)
        {
            var image = ResolveTextureImage(binding.TextureSourceId);
            if (EncodeOriginalViewPlacedClipmap(binding, image, 0) is not { } high)
                continue;
            yield return high;
            uint standardImage = FindStandardObjectImage(binding.TextureSourceId);
            if (standardImage != 0 && EncodeOriginalViewPlacedClipmap(binding,
                    ResolveTextureImage(standardImage), StandardObjectTextureVariant) is { } standard)
            {
                yield return standard;
            }
        }
    }

    private static RuntimeContentRecord? EncodeOriginalViewPlacedClipmap(
        RuntimeMaterialBindingDefinition binding, RenderSurface image, uint detailVariant)
    {
        RuntimeTextureEncoding encoded;
        if (image.Format is PixelFormatId.PFID_INDEX16 or PixelFormatId.PFID_P8)
        {
            uint palette = binding.PaletteId != 0 ? binding.PaletteId : image.DefaultPaletteId ?? 0u;
            using var bitmap = DecodeIndexed(image, palette, clipMap: true, clipOpaqueAlpha: null);
            encoded = RuntimeTextureCodec.EncodeOriginalViewBgra8(bitmap);
        }
        else if (image.Format == PixelFormatId.PFID_DXT5 && binding.PaletteId == 0 &&
                 image.Width % 4 == 0 && image.Height % 4 == 0)
        {
            using var bitmap = ImageDecode.ToBitmap(image);
            encoded = RuntimeTextureCodec.EncodeOriginalViewCompressed(
                bitmap, image.SourceData, RuntimeTexturePixelFormat.Bc3);
        }
        else
        {
            return null;
        }
        return new RuntimeContentRecord(RuntimeContentKind.Texture2D, binding.TextureSourceId,
            binding.TextureVariant | OriginalViewPlacedClipmapVariant | detailVariant, encoded.Payload);
    }

    private static IReadOnlyList<RuntimeContentRecord> EncodeOriginalViewParticleTextures(
        IReadOnlyCollection<uint> surfaceIds)
    {
        var records = new List<RuntimeContentRecord>();
        var bindings = surfaceIds.Order().Select(RuntimeMaterialBindingCodec.Build)
            .Where(binding => binding.TextureSourceId != 0 &&
                binding.SurfaceFlags == (SurfaceFlags.Base1Image | SurfaceFlags.Additive | SurfaceFlags.Alpha))
            .DistinctBy(binding => (binding.TextureSourceId, binding.TextureVariant));
        foreach (var binding in bindings)
        {
            var texture = ResolveTextureImage(binding.TextureSourceId);
            if (texture.Format != PixelFormatId.PFID_R8G8B8)
                continue;
            using var bitmap = ImageDecode.ToBitmap(texture);
            var encoded = RuntimeTextureCodec.EncodeOriginalViewTopLevelBgra8(bitmap);
            records.Add(new RuntimeContentRecord(RuntimeContentKind.Texture2D,
                binding.TextureSourceId, binding.TextureVariant | OriginalViewParticleTextureVariant,
                encoded));
        }
        return records;
    }

    private static uint FindStandardObjectImage(uint textureSourceId)
    {
        if ((textureSourceId >> 24) != 0x05 || !Dats.Portal.Contains(textureSourceId))
            return 0;
        var images = Dats.Portal.Get<ImgTex>(textureSourceId).Textures;
        return images.Count == 2 && Dats.IsTexturePresent(images[0]) && Dats.IsTexturePresent(images[1])
            ? images[1] : 0;
    }

    private static IReadOnlyList<RuntimeContentRecord> EncodeEnvCellTextureVariants(
        IReadOnlyCollection<uint> surfaceIds)
    {
        var alternateBindings = new SortedDictionary<(uint SourceId, uint Variant), RuntimeMaterialBindingDefinition>();
        var originalViewImages = new SortedDictionary<(uint SourceId, uint Variant), uint>();
        foreach (uint surfaceId in surfaceIds)
        {
            var binding = RuntimeMaterialBindingCodec.Build(surfaceId);
            uint source = binding.TextureSourceId;
            bool isOpaqueImage = source != 0 && binding.SurfaceFlags == SurfaceFlags.Base1Image &&
                binding.TextureVariant == 0 && binding.Translucency == 0.0f;
            if (isOpaqueImage)
                originalViewImages.TryAdd((source, OriginalViewEnvCellTextureVariant), source);

            uint standardImage = FindStandardObjectImage(source);
            if (standardImage == 0)
                continue;

            var key = (source, binding.TextureVariant | StandardObjectTextureVariant);
            alternateBindings.TryAdd(key, binding with { TextureSourceId = standardImage });
            if (isOpaqueImage)
                originalViewImages.TryAdd((source, StandardObjectTextureVariant | OriginalViewEnvCellTextureVariant),
                    standardImage);
        }

        var standard = ParallelExport.Map(alternateBindings.ToArray(), entry => EncodeBoundTexture(entry.Value) with
        {
            SourceId = entry.Key.SourceId,
            Variant = entry.Key.Variant,
        });
        var originalView = ParallelExport.Map(originalViewImages.ToArray(), entry =>
            EncodeOriginalViewEnvCellTexture(entry.Key.SourceId, entry.Key.Variant, entry.Value));
        return standard.Concat(originalView.OfType<RuntimeContentRecord>()).ToArray();
    }

    private static RuntimeContentRecord? EncodeOriginalViewEnvCellTexture(uint source, uint variant, uint imageId)
    {
        var image = ResolveTextureImage(imageId);
        if (image.Format == PixelFormatId.PFID_INDEX16 && image.DefaultPaletteId is uint palette &&
            Dats.Portal.Contains(palette))
        {
            // Opaque indexed shells use an encoded-color mip chain, as stock's autogen textures do.
            using var indexed = DecodeIndexed(image, palette);
            var indexedTexture = RuntimeTextureCodec.EncodeOriginalViewBgra8(indexed);
            return new RuntimeContentRecord(RuntimeContentKind.Texture2D, source, variant, indexedTexture.Payload);
        }
        if (image.Format != PixelFormatId.PFID_DXT1 || image.Width % 4 != 0 || image.Height % 4 != 0)
            return null;

        using var bitmap = ImageDecode.ToBitmap(image);
        var encoded = RuntimeTextureCodec.EncodeOriginalViewCompressed(
            bitmap, image.SourceData, RuntimeTexturePixelFormat.Bc1);
        return new RuntimeContentRecord(RuntimeContentKind.Texture2D, source, variant, encoded.Payload);
    }

    private static byte[] BoundContentIdentity(IEnumerable<RuntimeContentRecord> sourceRecords)
    {
        RuntimeContentRecord[] records = sourceRecords
            .OrderBy(record => record.Kind)
            .ThenBy(record => record.SourceId)
            .ThenBy(record => record.Variant)
            .ToArray();
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("ACMB-BOUND-CONTENT-V1\0"u8);
        Span<byte> key = stackalloc byte[12];
        foreach (RuntimeContentRecord record in records)
        {
            key.Clear();
            BinaryPrimitives.WriteUInt16LittleEndian(key, (ushort)record.Kind);
            BinaryPrimitives.WriteUInt32LittleEndian(key[4..], record.SourceId);
            BinaryPrimitives.WriteUInt32LittleEndian(key[8..], record.Variant);
            identity.AppendData(key);
            record.AppendPayloadTo(identity);
        }
        return identity.GetHashAndReset();
    }

    // ADR 0033 P3 Milestone C: the canonical, leasable runtime-skeletal archive for the closed
    // first slice -- Setup 0x02000001, NonCombat stance 0x3D, motion 0x5 (motionKey 0x003D0005).
    // Textured material/texture dependencies are deferred (the slice is untextured), so this is
    // currently the ACRG rig + shared-record ACAN v2 loop + per-part ACSM the rigid-animation path
    // produces, emitted under the same canonical name the runtime route and production pack
    // reference. A "bound" texture/material closure joins here when the slice widens to textured.
}
