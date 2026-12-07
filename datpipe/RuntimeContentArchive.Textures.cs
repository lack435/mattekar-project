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
    internal static int ExportTexture(uint sourceId, string outDir)
    {
        if ((sourceId >> 24) is not (0x05 or 0x06))
            throw new ArgumentException("runtime texture source id must be a 0x05 or 0x06 DAT id");
        var decoded = ReadTextureBitmap(sourceId);
        using var source = decoded.Bitmap;
        var encoded = RuntimeTextureCodec.Encode(source, decoded.Srgb);
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("ACTX-NORMALIZED-SOURCE-V3\0"u8);
        Span<byte> sourceBytes = stackalloc byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(sourceBytes, sourceId);
        identity.AppendData(sourceBytes);
        identity.AppendData(encoded.Payload);
        var sourceIdentity = identity.GetHashAndReset();
        var archivePath = Path.Combine(outDir, $"runtime-texture-0x{sourceId:X8}.accontent");
        Write(archivePath, new[]
        {
            new RuntimeContentRecord(RuntimeContentKind.Texture2D, sourceId, 0, encoded.Payload),
        }, sourceIdentity);
        Console.WriteLine($"export-runtime-texture: 0x{sourceId:X8} " +
                          $"{source.Width}x{source.Height} {encoded.PixelFormat} " +
                          $"mips={encoded.MipCount} data={encoded.StoredDataBytes:N0} -> {archivePath}");
        return 0;
    }

    internal static int ExportTextureCorpus(string outDir, int limit)
    {
        var highResolutionIds = Dats.HighRes is { } highResolution
            ? highResolution.Ids.AsEnumerable()
            : Enumerable.Empty<uint>();
        IEnumerable<uint> ids = Dats.Portal.Ids
            .Concat(highResolutionIds)
            .Where(id => (id >> 24) == 0x06)
            .Distinct()
            .OrderBy(id => id);
        if (limit > 0)
        {
            ids = ids.Take(limit);
        }

        var records = new List<RuntimeContentRecord>();
        var failures = new List<string>();
        var formats = new SortedDictionary<string, int>(StringComparer.Ordinal);
        var sourceFormats = new SortedDictionary<string, int>(StringComparer.Ordinal);
        long rawBgraBytes = 0;
        long storedDataBytes = 0;
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("ACTX-CORPUS-NORMALIZED-SOURCE-V1\0"u8);
        Span<byte> sourceBytes = stackalloc byte[sizeof(uint)];
        foreach (var sourceId in ids)
        {
            try
            {
                var decoded = ReadTextureBitmap(sourceId);
                using var bitmap = decoded.Bitmap;
                var encoded = RuntimeTextureCodec.Encode(bitmap, decoded.Srgb);
                records.Add(new RuntimeContentRecord(
                    RuntimeContentKind.Texture2D, sourceId, 0, encoded.Payload));
                var formatName = encoded.PixelFormat.ToString();
                formats[formatName] = formats.GetValueOrDefault(formatName) + 1;
                var sourceFormatName = decoded.SourceFormat.ToString();
                sourceFormats[sourceFormatName] = sourceFormats.GetValueOrDefault(sourceFormatName) + 1;
                rawBgraBytes += encoded.RawBgraBytes;
                storedDataBytes += encoded.StoredDataBytes;
                BinaryPrimitives.WriteUInt32LittleEndian(sourceBytes, sourceId);
                identity.AppendData(sourceBytes);
                identity.AppendData(encoded.Payload);
            }
            catch (Exception exception) when (exception is not OutOfMemoryException)
            {
                failures.Add($"0x{sourceId:X8}: {exception.Message}");
            }
        }
        if (records.Count == 0)
        {
            throw new InvalidDataException("runtime texture corpus contained no decodable textures");
        }

        var reportPath = Path.Combine(outDir, "runtime-texture-corpus.json");
        Directory.CreateDirectory(outDir);
        var archivePath = Path.Combine(outDir, "runtime-texture-corpus.accontent");
        File.WriteAllText(reportPath, JsonSerializer.Serialize(new
        {
            schema = 1,
            archive = Path.GetFileName(archivePath),
            record_count = records.Count,
            failure_count = failures.Count,
            failures,
            formats,
            source_formats = sourceFormats,
            raw_bgra_mip_bytes = rawBgraBytes,
            stored_texture_data_bytes = storedDataBytes,
            ratio = storedDataBytes == 0 ? 0.0 : (double)rawBgraBytes / storedDataBytes,
        }, new JsonSerializerOptions { WriteIndented = true }) + "\n");
        if (failures.Count != 0)
        {
            File.Delete(archivePath);
            throw new InvalidDataException(
                $"runtime texture corpus rejected {failures.Count:N0} source records; see {reportPath}");
        }
        Write(archivePath, records, identity.GetHashAndReset());
        Console.WriteLine($"export-runtime-texture-corpus: records={records.Count:N0} " +
                          $"failures={failures.Count:N0} raw={rawBgraBytes:N0} " +
                          $"stored={storedDataBytes:N0} ratio={(double)rawBgraBytes / storedDataBytes:F2}x " +
                          $"-> {archivePath}");
        return 0;
    }

    // Interface Art (ADR 0033 P3, first brush slice): the unique 0x06 icon DIDs referenced by the
    // retail SpellTable (0x0E00000E), each written as one standalone ACTX Texture2D record
    // (variant 0). This mirrors SpellIcons.Export's selection but emits the runtime archive the new
    // by-key UI texture route consumes instead of source PNGs -- there is no ACMB/ACSM closure
    // because a UI icon is a standalone presentation object handed to a UMG brush, not a mesh
    // section. UI sampling properties (clamp/TEXTUREGROUP_UI/no-mip) are applied natively at
    // construction, not baked into these bytes; the pixels are the same normalized source the
    // in-world ACTX path produces.
    internal sealed record DecodedRuntimeTexture(
        Bitmap Bitmap, PixelFormatId SourceFormat, bool Srgb);

    private static RenderSurface ResolveTextureImage(uint sourceId)
    {
        var textureId = sourceId;
        if ((sourceId >> 24) == 0x05)
        {
            if (!Dats.Portal.Contains(sourceId))
            {
                throw new InvalidDataException($"surface texture 0x{sourceId:X8} is missing");
            }
            var surfaceTexture = Dats.Portal.Get<ImgTex>(sourceId);
            textureId = surfaceTexture.Textures.FirstOrDefault(IsTexturePresent);
            if (textureId == 0)
            {
                throw new InvalidDataException(
                    $"surface texture 0x{sourceId:X8} has no valid texture records");
            }
        }
        if ((textureId >> 24) != 0x06)
        {
            throw new InvalidDataException($"texture 0x{textureId:X8} has an unsupported identity");
        }
        return Dats.FindImage(textureId)
            ?? throw new InvalidDataException($"texture 0x{textureId:X8} is missing");
    }

    // clipMap keys a paletted texture's clip-map texels (ClipMapAlpha). clipOpaqueAlpha is the
    // alpha written to every non-keyed texel: 170 (default) is the masked-material convention; a
    // consumer that samples the alpha as real coverage (the celestial discs) passes 255.
    internal static DecodedRuntimeTexture ReadTextureBitmap(
        uint sourceId, uint paletteId = 0, bool clipMap = false,
        byte clipOpaqueAlpha = 170)
    {
        var texture = ResolveTextureImage(sourceId);
        var indexed = texture.Format is
            PixelFormatId.PFID_INDEX16 or PixelFormatId.PFID_P8;
        if (paletteId != 0 && !indexed)
        {
            throw new InvalidDataException(
                $"texture 0x{texture.Id:X8} cannot apply palette 0x{paletteId:X8} " +
                $"to non-indexed format {texture.Format}");
        }
        return texture.Format switch
        {
            PixelFormatId.PFID_CUSTOM_RAW_JPEG or
            PixelFormatId.PFID_DXT1 or
            PixelFormatId.PFID_DXT3 or
            PixelFormatId.PFID_DXT5 or
            PixelFormatId.PFID_R8G8B8 or
            PixelFormatId.PFID_CUSTOM_LSCAPE_R8G8B8 or
            PixelFormatId.PFID_A8R8G8B8 =>
                new DecodedRuntimeTexture(ImageDecode.ToBitmap(texture), texture.Format, Srgb: true),
              PixelFormatId.PFID_INDEX16 or PixelFormatId.PFID_P8 =>
                  new DecodedRuntimeTexture(
                      paletteId == 0 && !clipMap
                          ? ImageDecode.ToBitmap(texture)
                          : DecodeIndexed(
                              texture,
                              paletteId != 0 ? paletteId : texture.DefaultPaletteId ?? 0,
                              clipMap, clipOpaqueAlpha),
                      texture.Format, Srgb: true),
            PixelFormatId.PFID_R5G6B5 or PixelFormatId.PFID_A4R4G4B4 =>
                new DecodedRuntimeTexture(DecodePacked16Bit(texture), texture.Format, Srgb: true),
            PixelFormatId.PFID_A8 or PixelFormatId.PFID_CUSTOM_LSCAPE_ALPHA =>
                new DecodedRuntimeTexture(DecodeAlphaMask(texture), texture.Format, Srgb: false),
            _ => throw new InvalidDataException(
                $"texture 0x{texture.Id:X8} uses unsupported source format {texture.Format}"),
        };
    }

    // Retail's clip-map decode (ImgTex::CopyIntoData, 0x53F9C0) clears every texel whose palette
    // index is below 8, whatever the palette holds there; the rest keep the palette colour.
    internal const int ClipMapKeyIndexLimit = 8;

    // A clip-map texel's alpha: clear for a key index, clipOpaqueAlpha otherwise. The cooked
    // Interchange mask uses a 0.5 cutoff; the project-owned runtime master uses Unreal's 1/3
    // default. Mapping opaque clip texels to 170/255 makes the filtered binary edge cross both
    // cutoffs at 0.5.
    internal static byte ClipMapAlpha(int paletteIndex, byte clipOpaqueAlpha) =>
        paletteIndex < ClipMapKeyIndexLimit ? (byte)0 : clipOpaqueAlpha;

    private static Bitmap DecodeIndexed(
        RenderSurface texture, uint paletteId, bool clipMap = false,
        byte? clipOpaqueAlpha = 170)
    {
        if ((paletteId >> 24) != 0x04 ||
            !Dats.Portal.Contains(paletteId))
        {
            throw new InvalidDataException(
                $"texture 0x{texture.Id:X8} references missing palette 0x{paletteId:X8}");
        }
        var pixelCount = checked(texture.Width * texture.Height);
        var bytesPerIndex = texture.Format == PixelFormatId.PFID_INDEX16 ? 2 : 1;
        if (texture.Width <= 0 || texture.Height <= 0 ||
            texture.SourceData.Length != checked(pixelCount * bytesPerIndex))
        {
            throw new InvalidDataException(
                $"texture 0x{texture.Id:X8} has an invalid indexed extent");
        }
        var colors = Dats.Portal.Get<DatPalette>(paletteId).Colors.ToArray();
        var bitmap = new Bitmap(texture.Width, texture.Height, PixelFormat.Format32bppArgb);
        var rectangle = new Rectangle(0, 0, texture.Width, texture.Height);
        try
        {
            BitmapData bitmapData = bitmap.LockBits(
                rectangle, ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
            try
            {
                if (bitmapData.Stride < checked(texture.Width * 4))
                {
                    throw new InvalidDataException(
                        $"texture 0x{texture.Id:X8} has an unsupported bitmap stride");
                }
                var pixels = new byte[checked(bitmapData.Stride * texture.Height)];
                for (var pixel = 0; pixel < pixelCount; ++pixel)
                {
                    var paletteIndex = bytesPerIndex == 2
                        ? BinaryPrimitives.ReadUInt16LittleEndian(
                            texture.SourceData.AsSpan(pixel * 2, 2))
                        : texture.SourceData[pixel];
                    if (paletteIndex >= colors.Length)
                    {
                        throw new InvalidDataException(
                            $"texture 0x{texture.Id:X8} has an out-of-range palette index");
                    }
                    if (clipMap && !clipOpaqueAlpha.HasValue && paletteIndex < ClipMapKeyIndexLimit)
                        continue;
                    var color = colors[paletteIndex];
                    var x = pixel % texture.Width;
                    var y = pixel / texture.Width;
                    var destination = y * bitmapData.Stride + x * 4;
                    pixels[destination] = (byte)color;
                    pixels[destination + 1] = (byte)(color >> 8);
                    pixels[destination + 2] = (byte)(color >> 16);
                    pixels[destination + 3] = clipMap && clipOpaqueAlpha is byte opaqueAlpha
                        ? ClipMapAlpha(paletteIndex, opaqueAlpha)
                        : (byte)(color >> 24);
                }
                Marshal.Copy(pixels, 0, bitmapData.Scan0, pixels.Length);
            }
            finally
            {
                bitmap.UnlockBits(bitmapData);
            }
        }
        catch
        {
            bitmap.Dispose();
            throw;
        }
        return bitmap;
    }

    // Soften the 1-bit clip-map cutout of a celestial disc (moon black-rim fix). A clip disc is
    // decoded as a hard silhouette (alpha 0 off-disc, 255 on) so its opaque edge occludes the sky
    // exactly. Against a bright dawn/dusk/moonset sky the base disc is dimmed near-black by aerial
    // perspective, so that hard edge reads as a black rim. Erode the coverage inward by `inset`
    // texels and ramp it out over `feather` texels: the outermost (darkest, fog-crushed) ring
    // becomes (semi-)transparent so the sky shows through instead of a hard dark line, while the
    // disc interior stays fully opaque. RGB is untouched -- the codec's bleed still fills the newly
    // transparent texels with disc colour, and the alpha-weighted mip chain carries the soft edge
    // down every level. Operates in-place on a Format32bppArgb bitmap; clip discs only.
    internal static void FeatherClipAlpha(Bitmap bitmap, float inset, float feather)
    {
        var width = bitmap.Width;
        var height = bitmap.Height;
        var rectangle = new Rectangle(0, 0, width, height);
        var data = bitmap.LockBits(rectangle, ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
        try
        {
            var stride = data.Stride;
            var pixels = new byte[stride * height];
            Marshal.Copy(data.Scan0, pixels, 0, pixels.Length);
            // BFS distance (in texels) from every opaque texel to the nearest transparent one.
            var count = width * height;
            var distance = new int[count];
            for (var i = 0; i < count; ++i) { distance[i] = int.MaxValue; }
            var queue = new Queue<int>(count);
            for (var y = 0; y < height; ++y)
            {
                for (var x = 0; x < width; ++x)
                {
                    if (pixels[y * stride + x * 4 + 3] == 0)
                    {
                        distance[y * width + x] = 0;
                        queue.Enqueue(y * width + x);
                    }
                }
            }
            int[] dx = { 1, -1, 0, 0 };
            int[] dy = { 0, 0, 1, -1 };
            while (queue.Count != 0)
            {
                var i = queue.Dequeue();
                var x = i % width;
                var y = i / width;
                for (var k = 0; k < 4; ++k)
                {
                    var nx = x + dx[k];
                    var ny = y + dy[k];
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height) { continue; }
                    var j = ny * width + nx;
                    if (distance[j] > distance[i] + 1)
                    {
                        distance[j] = distance[i] + 1;
                        queue.Enqueue(j);
                    }
                }
            }
            var ramp = Math.Max(0.001f, feather);
            for (var i = 0; i < count; ++i)
            {
                var offset = i / width * stride + i % width * 4 + 3;
                if (pixels[offset] == 0) { continue; }
                var coverage = Math.Clamp((distance[i] - inset) / ramp, 0.0f, 1.0f);
                pixels[offset] = (byte)Math.Round(coverage * 255.0f);
            }
            Marshal.Copy(pixels, 0, data.Scan0, pixels.Length);
        }
        finally
        {
            bitmap.UnlockBits(data);
        }
    }

    private static bool IsTexturePresent(uint textureId) =>
        (textureId >> 24) == 0x06 &&
        (Dats.Portal.Contains(textureId) ||
         (Dats.HighRes?.Contains(textureId) ?? false));

    private static Bitmap DecodeAlphaMask(RenderSurface texture)
    {
        var pixelCount = checked(texture.Width * texture.Height);
        if (texture.Width <= 0 || texture.Height <= 0 || texture.SourceData.Length != pixelCount)
        {
            throw new InvalidDataException(
                $"texture 0x{texture.Id:X8} has an invalid single-channel extent");
        }
        var bitmap = new Bitmap(texture.Width, texture.Height,
            System.Drawing.Imaging.PixelFormat.Format32bppArgb);
        for (var y = 0; y < texture.Height; ++y)
        {
            for (var x = 0; x < texture.Width; ++x)
            {
                var alpha = texture.SourceData[y * texture.Width + x];
                bitmap.SetPixel(x, y, Color.FromArgb(alpha, 255, 255, 255));
            }
        }
        return bitmap;
    }

    private static Bitmap DecodePacked16Bit(RenderSurface texture)
    {
        var pixelCount = checked(texture.Width * texture.Height);
        if (texture.Width <= 0 || texture.Height <= 0 ||
            texture.SourceData.Length != checked(pixelCount * 2))
        {
            throw new InvalidDataException(
                $"texture 0x{texture.Id:X8} has an invalid packed 16-bit extent");
        }
        var bitmap = new Bitmap(texture.Width, texture.Height,
            System.Drawing.Imaging.PixelFormat.Format32bppArgb);
        for (var y = 0; y < texture.Height; ++y)
        {
            for (var x = 0; x < texture.Width; ++x)
            {
                var offset = (y * texture.Width + x) * 2;
                var packed = BinaryPrimitives.ReadUInt16LittleEndian(
                    texture.SourceData.AsSpan(offset, 2));
                Color color;
                if (texture.Format == PixelFormatId.PFID_R5G6B5)
                {
                    var red = (packed >> 11) & 31;
                    var green = (packed >> 5) & 63;
                    var blue = packed & 31;
                    color = Color.FromArgb(255,
                        (red << 3) | (red >> 2),
                        (green << 2) | (green >> 4),
                        (blue << 3) | (blue >> 2));
                }
                else
                {
                    color = Color.FromArgb(
                        ((packed >> 12) & 15) * 17,
                        ((packed >> 8) & 15) * 17,
                        ((packed >> 4) & 15) * 17,
                        (packed & 15) * 17);
                }
                bitmap.SetPixel(x, y, color);
            }
        }
        return bitmap;
    }

    private static void WriteTextureCorpus(
        IReadOnlyList<RuntimeContentRecord> textureRecords,
        string outDir,
        ReadOnlySpan<byte> identityLabel,
        string fileName,
        string logPrefix,
        ReadOnlySpan<byte> extraIdentity = default)
    {
        if (textureRecords.Count == 0)
        {
            throw new InvalidDataException($"{logPrefix} corpus contained no textures");
        }
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData(identityLabel);
        // An optional caller-supplied identity contribution folded in right after the label, before
        // the per-record digest. The cursors corpus passes a digest of its semantic manifest bindings
        // (hotspot/role/mode/DPI/scale/DID per ordinal) so the archive content id -- and therefore the
        // installed-set provenance -- reflects those bindings, not only the encoded pixels.
        identity.AppendData(extraIdentity);
        Span<byte> number = stackalloc byte[sizeof(uint)];
        foreach (var record in textureRecords.OrderBy(record => (ushort)record.Kind)
                     .ThenBy(record => record.SourceId).ThenBy(record => record.Variant))
        {
            BinaryPrimitives.WriteUInt32LittleEndian(number, (uint)record.Kind);
            identity.AppendData(number);
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.SourceId);
            identity.AppendData(number);
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.Variant);
            identity.AppendData(number);
            identity.AppendData(record.Payload.Span);
        }
        var archivePath = Path.Combine(outDir, fileName);
        Write(archivePath, textureRecords, identity.GetHashAndReset());
        Console.WriteLine($"{logPrefix}: textures={textureRecords.Count} -> {archivePath}");
    }

}
