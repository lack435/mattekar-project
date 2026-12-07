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

internal enum RuntimeContentKind : ushort
{
    Texture2D = 1,
    StaticMesh = 2,
    SkeletalMesh = 3,
    Animation = 4,
    MaterialBinding = 5,
    Sound = 6,
    Skeleton = 7,
    EffectDescriptor = 8,
    // Per-pixel palette index buffer for a palette-indexed surface texture (A2b-2b runtime
    // composition): lets the runtime recolor a rig section to a live composed palette. Keyed by
    // the SAME (TextureSourceId, TextureVariant) as its flattened ACTX so the consumer pairs them.
    PaletteIndex = 9,
    // Full default-palette colour ramp (ARGB) for a base Palette DID (0x04......). A texture-map
    // override's new_tex is a bare 0x05 with no Surface, so a clipmap / inverted-alpha slot's alpha
    // semantic (which belongs to the SLOT being replaced) cannot be baked into the override's flat
    // ACTX. The runtime instead rebuilds the override's alpha from its PaletteIndex buffer + this
    // default palette. Keyed (DefaultPalette, paletteId, 0); deduped across the corpus.
    DefaultPalette = 10,
    // Explicit negative record for a requested source that the exporter inspected but cannot turn
    // into the Kind named by its ACUR payload. This distinguishes a deliberate bounded omission
    // (for example, a collision-only GfxObj with no drawable triangles) from an incomplete corpus.
    Unsupported = 11,
    // A Setup's part table: each part's GfxObj, DefaultScale and canonical (Resting or Default) frame, in
    // the ACRG layout (#4467). A static Setup bakes as one merged ACSM whose sections are keyed by surface,
    // so its parts are otherwise gone at run time; with this the runtime can draw a Setup part by part (a
    // composite whose parts have their own Remastered kits) and mount a kit fitted to one Setup's bake on
    // another placement of its part. Keyed (SetupParts, setupId, 0) in the bound-mesh corpus.
    SetupParts = 12,
    // Original View developer bake: sort centre and ordered GfxObj degrade bands.
    OriginalViewDegrade = 13,
    // Part surface slots at variant zero, or clamped section surface IDs at mesh variant | 1u << 31.
    OriginalViewEntitySurfaces = 14,
    // Drawing-BSP root sphere as four AC-metre floats, keyed by the selected GfxObj.
    OriginalViewEntitySphere = 15,
}

internal enum RuntimeContentUnsupportedReason : uint
{
    NoDrawableTriangles = 1,
    MissingCellStructure = 2,
    MalformedSource = 3,
}

internal sealed record RuntimeContentRecord(
    RuntimeContentKind Kind,
    uint SourceId,
    uint Variant,
    ReadOnlyMemory<byte> Payload);

internal sealed class EmptyRuntimeMeshException(string message) : Exception(message);

/// <summary>
/// Deterministic writer for the editorless runtime-content spike archive.
/// This remains an arm's-length datpipe output: the MIT runtime consumes the
/// documented bytes.
/// </summary>
internal static partial class RuntimeContentArchive
{
    internal const int HeaderBytes = 256;
    internal const int EntryBytes = 96;
    internal const int RecordAlignment = 64;

    internal static RuntimeContentRecord UnsupportedStaticMesh(
        uint sourceId, RuntimeContentUnsupportedReason reason, uint variant = 0)
    {
        var payload = new byte[32];
        "ACUR"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(6, 2), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), 32);
        BinaryPrimitives.WriteUInt32LittleEndian(
            payload.AsSpan(12, 4), (uint)RuntimeContentKind.StaticMesh);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), (uint)reason);
        return new RuntimeContentRecord(RuntimeContentKind.Unsupported, sourceId, variant, payload);
    }
    internal const int MaxRecords = 2_000_000;
    internal const ulong MaxRecordBytes = int.MaxValue;
    internal const ulong MaxArchiveBytes = 64UL * 1024UL * 1024UL * 1024UL;
    internal const float MinimumScaleMagnitude = 1.0e-8f;
    internal static readonly byte[] Magic = "ACARCH01"u8.ToArray();

    internal const string GeneratorContract =
        "mattekar.runtime-content-archive.v1;header=256;entry=96;alignment=64;codec=none";

    internal static void Write(
        string path,
        IEnumerable<RuntimeContentRecord> sourceRecords,
        ReadOnlySpan<byte> sourceIdentity)
    {
        if (sourceIdentity.Length != 32)
            throw new ArgumentException("source identity must be exactly 32 bytes", nameof(sourceIdentity));

        var records = sourceRecords
            .OrderBy(r => (ushort)r.Kind)
            .ThenBy(r => r.SourceId)
            .ThenBy(r => r.Variant)
            .ToArray();
        if (records.Length == 0)
            throw new ArgumentException("archive must contain at least one record", nameof(sourceRecords));
        if (records.Length > MaxRecords)
            throw new ArgumentException($"archive exceeds the {MaxRecords} record limit", nameof(sourceRecords));

        for (var i = 0; i < records.Length; ++i)
        {
            var record = records[i];
            if (!Enum.IsDefined(record.Kind))
                throw new ArgumentException($"unknown runtime content kind {(ushort)record.Kind}");
            if (record.Payload.IsEmpty)
                throw new ArgumentException("archive records must have non-empty payloads");
            if ((ulong)record.Payload.Length > MaxRecordBytes)
                throw new ArgumentException("archive record exceeds the supported byte limit");
            if (i > 0 && records[i - 1].Kind == record.Kind &&
                records[i - 1].SourceId == record.SourceId &&
                records[i - 1].Variant == record.Variant)
                throw new ArgumentException("archive contains a duplicate record key");
        }

        var indexBytes = checked((ulong)records.Length * EntryBytes);
        var indexOffset = (ulong)HeaderBytes;
        var dataOffset = Align(checked(indexOffset + indexBytes), RecordAlignment);
        var offsets = new ulong[records.Length];
        var cursor = dataOffset;
        for (var i = 0; i < records.Length; ++i)
        {
            cursor = Align(cursor, RecordAlignment);
            offsets[i] = cursor;
            cursor = checked(cursor + (ulong)records[i].Payload.Length);
        }
        var fileBytes = cursor;
        if (fileBytes > MaxArchiveBytes)
            throw new ArgumentException("archive exceeds the supported 64 GiB limit");
        var dataBytes = checked(fileBytes - dataOffset);

        var index = new byte[checked(records.Length * EntryBytes)];
        for (var i = 0; i < records.Length; ++i)
        {
            var record = records[i];
            var entry = index.AsSpan(i * EntryBytes, EntryBytes);
            BinaryPrimitives.WriteUInt16LittleEndian(entry[0..2], (ushort)record.Kind);
            BinaryPrimitives.WriteUInt16LittleEndian(entry[2..4], 0); // flags
            BinaryPrimitives.WriteUInt32LittleEndian(entry[4..8], record.SourceId);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[8..12], record.Variant);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[12..16], 0); // codec: none
            BinaryPrimitives.WriteUInt64LittleEndian(entry[16..24], offsets[i]);
            BinaryPrimitives.WriteUInt64LittleEndian(entry[24..32], (ulong)record.Payload.Length);
            BinaryPrimitives.WriteUInt64LittleEndian(entry[32..40], (ulong)record.Payload.Length);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[40..44], RecordAlignment);
            SHA256.HashData(record.Payload.Span).CopyTo(entry[48..80]);
            // 44..48 and 80..96 are reserved zero bytes.
        }

        var dataHash = HashDataRegion(records, offsets, dataOffset);
        var header = new byte[HeaderBytes];
        Magic.CopyTo(header, 0);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(8, 2), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(10, 2), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(12, 4), HeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(16, 4), EntryBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(20, 4), 0); // flags
        BinaryPrimitives.WriteUInt64LittleEndian(header.AsSpan(24, 8), fileBytes);
        BinaryPrimitives.WriteUInt64LittleEndian(header.AsSpan(32, 8), indexOffset);
        BinaryPrimitives.WriteUInt64LittleEndian(header.AsSpan(40, 8), indexBytes);
        BinaryPrimitives.WriteUInt64LittleEndian(header.AsSpan(48, 8), dataOffset);
        BinaryPrimitives.WriteUInt64LittleEndian(header.AsSpan(56, 8), dataBytes);
        BinaryPrimitives.WriteUInt64LittleEndian(header.AsSpan(64, 8), (ulong)records.Length);
        sourceIdentity.CopyTo(header.AsSpan(72, 32));
        SHA256.HashData(Encoding.ASCII.GetBytes(GeneratorContract)).CopyTo(header.AsSpan(104, 32));
        SHA256.HashData(index).CopyTo(header.AsSpan(136, 32));
        dataHash.CopyTo(header.AsSpan(168, 32));
        SHA256.HashData(header.AsSpan(0, 200)).CopyTo(header.AsSpan(200, 32));
        // 232..256 are reserved zero bytes.

        var fullPath = Path.GetFullPath(path);
        var directory = Path.GetDirectoryName(fullPath) ?? throw new ArgumentException("archive path has no directory");
        Directory.CreateDirectory(directory);
        var tempPath = Path.Combine(directory, $".{Path.GetFileName(fullPath)}.{Guid.NewGuid():N}.tmp");
        try
        {
            using (var file = new FileStream(tempPath, FileMode.CreateNew, FileAccess.Write,
                       FileShare.None, 1024 * 1024, FileOptions.SequentialScan))
            {
                file.Write(header);
                file.Write(index);
                WriteZeros(file, checked((long)(dataOffset - (ulong)file.Position)));
                for (var i = 0; i < records.Length; ++i)
                {
                    WriteZeros(file, checked((long)(offsets[i] - (ulong)file.Position)));
                    file.Write(records[i].Payload.Span);
                }
                if ((ulong)file.Position != fileBytes)
                    throw new InvalidOperationException("archive writer produced an unexpected size");
                file.Flush(flushToDisk: true);
            }
            File.Move(tempPath, fullPath, overwrite: true);
        }
        finally
        {
            File.Delete(tempPath);
        }
    }

    internal static int SelfTest(string outDir)
    {
        // Degrade geometry references ROOT surface slots, even when the alternate's
        // own surface IDs are duplicated (and would collapse into one ACSM section).
        uint[] alternateSurfaces = [0x08000003, 0x08000003];
        uint[] rootSurfaces = [0x08000001, 0x08000002];
        if (StaticMeshSurfaceId(alternateSurfaces, rootSurfaces, 0) != 0x08000001 ||
            StaticMeshSurfaceId(alternateSurfaces, rootSurfaces, 1) != 0x08000002 ||
            StaticMeshSurfaceId(alternateSurfaces, null, 1) != 0x08000003 ||
            StaticMeshSurfaceId(alternateSurfaces, rootSurfaces, 2) != 0)
            throw new InvalidOperationException("particle degrade root surface-slot mapping changed");
        ParallelExport.SelfTest();
        RuntimeTextureCodec.OriginalViewCompressedSelfTest();
        var sourceIdentity = SHA256.HashData("mattekar.synthetic.source.v1"u8);
        var texturePayload = SyntheticTexturePayload();
        var meshPayload = SyntheticStaticMeshPayload();
        var records = new RuntimeContentRecord[]
        {
            new(RuntimeContentKind.StaticMesh, 0x01000002, 7, meshPayload),
            new(RuntimeContentKind.Texture2D, 0x06000001, 0, texturePayload),
            new(RuntimeContentKind.Texture2D, 0x06000001, 0x04000003, texturePayload),
            new(RuntimeContentKind.Texture2D, 0x06000001, 0x84000003, texturePayload),
            UnsupportedStaticMesh(
                0x01001646, RuntimeContentUnsupportedReason.NoDrawableTriangles),
        };
        var first = Path.Combine(outDir, "synthetic.accontent");
        var second = Path.Combine(outDir, "synthetic-repeat.accontent");
        Write(first, records, sourceIdentity);
        Write(second, records.Reverse(), sourceIdentity);
        var firstBytes = File.ReadAllBytes(first);
        var secondBytes = File.ReadAllBytes(second);
        if (!firstBytes.AsSpan().SequenceEqual(secondBytes))
            throw new InvalidOperationException("archive output changed when input order changed");
        using var texture = new Bitmap(4, 4, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
        for (var y = 0; y < texture.Height; ++y)
        {
            for (var x = 0; x < texture.Width; ++x)
            {
                texture.SetPixel(x, y, Color.FromArgb(
                    x == y ? 128 : 255, x * 64, y * 64, (x + y) * 32));
            }
        }
        var encoded = RuntimeTextureCodec.Encode(texture);
        var encodedRepeat = RuntimeTextureCodec.Encode(texture);
        if (!encoded.Payload.AsSpan().SequenceEqual(encodedRepeat.Payload) ||
            encoded.PixelFormat != RuntimeTexturePixelFormat.Bc3 || encoded.MipCount != 3)
        {
            throw new InvalidOperationException("ACTX v2 texture encoding is not deterministic or canonical");
        }
        var lossless = RuntimeTextureCodec.Encode(texture, forceBgra8: true);
        if (lossless.PixelFormat != RuntimeTexturePixelFormat.Bgra8 || lossless.MipCount != 3)
            throw new InvalidOperationException("ACTX v2 lossless texture encoding did not select BGRA8");
        var losslessDataOffset = BinaryPrimitives.ReadInt32LittleEndian(lossless.Payload.AsSpan(40, 4));
        Color topLeft = texture.GetPixel(0, 0);
        if (!lossless.Payload.AsSpan(losslessDataOffset, 4).SequenceEqual(
                new byte[] { topLeft.B, topLeft.G, topLeft.R, topLeft.A }))
        {
            throw new InvalidOperationException("ACTX v2 first row does not match bitmap y=0");
        }
        var opaqueRedBlack = Enumerable.Range(0, 16)
            .SelectMany(pixel => pixel < 8
                ? new byte[] { 0, 0, 255, 255 }
                : new byte[] { 0, 0, 0, 255 })
            .ToArray();
        var goldenBc1 = RuntimeTextureCodec.EncodeBgra8LevelForTest(
            4, 4, opaqueRedBlack, RuntimeTexturePixelFormat.Bc1);
        var expectedBc1 = new byte[] { 0x00, 0xf8, 0x00, 0x00, 0, 0, 0x55, 0x55 };
        if (!goldenBc1.AsSpan().SequenceEqual(expectedBc1))
        {
            throw new InvalidOperationException(
                $"BC1 golden block drifted: {Convert.ToHexStringLower(goldenBc1)}");
        }
        var alphaRedBlack = Enumerable.Range(0, 16)
            .SelectMany(pixel => pixel < 8
                ? new byte[] { 0, 0, 255, 255 }
                : new byte[] { 0, 0, 0, 0 })
            .ToArray();
        var goldenBc3 = RuntimeTextureCodec.EncodeBgra8LevelForTest(
            4, 4, alphaRedBlack, RuntimeTexturePixelFormat.Bc3);
        var expectedBc3 = new byte[]
        {
            0xff, 0x00, 0, 0, 0, 0x49, 0x92, 0x24,
            0x00, 0xf8, 0x00, 0x00, 0x00, 0x00, 0x55, 0x55,
        };
        if (!goldenBc3.AsSpan().SequenceEqual(expectedBc3))
        {
            throw new InvalidOperationException(
                $"BC3 golden block drifted: {Convert.ToHexStringLower(goldenBc3)}");
        }
        var diagonal = Enumerable.Range(0, 16)
            .SelectMany(pixel => pixel < 8
                ? new byte[] { 0, 0, 255, 255 }
                : new byte[] { 255, 255, 0, 255 })
            .ToArray();
        var (boundingError, axisError) = RuntimeTextureCodec.SeedErrorsForTest(
            diagonal, alphaWeighted: false);
        if (axisError >= boundingError)
        {
            throw new InvalidOperationException(
                $"covariance-axis seed did not improve a diagonal block: {axisError} >= {boundingError}");
        }
        RuntimeMaterialBindingDefinition binding =
            RuntimeMaterialBindingCodec.BuildCanonical(
                0x08000001,
                SurfaceFlags.Base1ClipMap | SurfaceFlags.Translucent | SurfaceFlags.InvAlpha,
                0x05000002, 0x04000003, 0,
                0.25f, 0.5f, 0.75f);
        RuntimeMaterialBindingDefinition bindingRepeat =
            RuntimeMaterialBindingCodec.BuildCanonical(
                0x08000001,
                SurfaceFlags.Base1ClipMap | SurfaceFlags.Translucent | SurfaceFlags.InvAlpha,
                0x05000002, 0x04000003, 0,
                0.25f, 0.5f, 0.75f);
        // A plain (Base1Image) binding that shares every other field must take a DISTINCT texture
        // variant -- only Base1ClipMap bit 30 differs -- so clipmap and plain art of the same texture
        // resolve to separate ACTX records (the clipmap texture-key fold).
        RuntimeMaterialBindingDefinition plainBinding =
            RuntimeMaterialBindingCodec.BuildCanonical(
                0x08000001,
                SurfaceFlags.Base1Image | SurfaceFlags.Translucent | SurfaceFlags.InvAlpha,
                0x05000002, 0x04000003, 0,
                0.25f, 0.5f, 0.75f);
        RuntimeMaterialBindingDefinition portalInnerBinding =
            RuntimeMaterialBindingCodec.BuildCanonical(
                RuntimeMaterialBindingCodec.PortalInnerSurfaceId,
                SurfaceFlags.Base1Image,
                RuntimeMaterialBindingCodec.PortalInnerSurfaceTextureId,
                0, 0, 0.0f, 0.0f, 1.0f);
          if (binding.BlendMode != RuntimeMaterialBlendMode.Translucent ||
            binding.TextureFlags != RuntimeMaterialBindingCodec.InvertedAlphaTextureFlag ||
            // PaletteId 0x04000003 | inverted-alpha bit 31 | Base1ClipMap bit 30.
            binding.TextureVariant != 0xC4000003 ||
            // Same texture, plain base: inverted-alpha bit 31 only, no clipmap bit 30.
            plainBinding.TextureVariant != 0x84000003 ||
            portalInnerBinding.TextureSourceId != RuntimeMaterialBindingCodec.PortalInnerRetailImageId ||
            BinaryPrimitives.ReadUInt32LittleEndian(portalInnerBinding.Payload.AsSpan(20, 4)) !=
                RuntimeMaterialBindingCodec.PortalInnerRetailImageId ||
            (binding.TextureVariant ^ plainBinding.TextureVariant) != 0x40000000 ||
            binding.Payload.Length != RuntimeMaterialBindingCodec.HeaderBytes ||
            !binding.Payload.AsSpan().SequenceEqual(bindingRepeat.Payload) ||
            binding.Payload.AsSpan(52).IndexOfAnyExcept((byte)0) >= 0)
        {
              throw new InvalidOperationException(
                  "ACMB v1 material binding is not deterministic or canonical");
          }
        if (RuntimeMaterialBindingCodec.ResolveTextureSourceId(
                RuntimeMaterialBindingCodec.PortalInnerSurfaceId,
                RuntimeMaterialBindingCodec.PortalInnerSurfaceTextureId) !=
                RuntimeMaterialBindingCodec.PortalInnerRetailImageId ||
            RuntimeMaterialBindingCodec.ResolveTextureSourceId(
                0x08000001, RuntimeMaterialBindingCodec.PortalInnerSurfaceTextureId) !=
                RuntimeMaterialBindingCodec.PortalInnerSurfaceTextureId)
          {
              throw new InvalidOperationException(
                  "portal-space inner texture selection is not retail-exact or properly scoped");
          }
        using (var opaque24 = new Bitmap(2, 2, PixelFormat.Format24bppRgb))
        {
            using var graphics = Graphics.FromImage(opaque24);
            graphics.Clear(Color.Red);
            try
            {
                RuntimeTextureCodec.NormalizeBgra8ForTest(opaque24, invertAlpha: true);
                throw new InvalidOperationException(
                    "ACTX accepted inverted alpha over an alpha-less source");
            }
            catch (InvalidDataException error) when (
                error.Message.Contains("alpha-bearing", StringComparison.Ordinal))
            {
            }
        }
        const string expectedSha256 =
            "9922de688c321c231e0d5aed4dc2dcbdec60e6db250eb674ca6aef28e49d2f9c";
        var actualSha256 = Convert.ToHexStringLower(SHA256.HashData(firstBytes));
        if (!actualSha256.Equals(expectedSha256, StringComparison.Ordinal))
            throw new InvalidOperationException(
                $"archive fixture contract drifted: expected {expectedSha256}, got {actualSha256}");
        File.Delete(second);

        // ACWV runtime-sound record: deterministic serialization + canonical structure. Kept out
        // of the pinned synthetic.accontent above, which is a fixed cross-language byte anchor.
        var soundPcm = new byte[] { 0x00, 0x00, 0xFF, 0x7F, 0x00, 0x80, 0x34, 0x12 }; // 2 stereo frames
        var soundOne = SerializeAcwv(0x0A00002A, 22050, 2, soundPcm, out var soundFrames);
        var soundTwo = SerializeAcwv(0x0A00002A, 22050, 2, soundPcm, out _);
        if (!soundOne.AsSpan().SequenceEqual(soundTwo) || soundFrames != 2 ||
            !soundOne.AsSpan(0, 4).SequenceEqual("ACWV"u8) ||
            BinaryPrimitives.ReadUInt32LittleEndian(soundOne.AsSpan(20, 4)) != 2 ||
            BinaryPrimitives.ReadUInt32LittleEndian(soundOne.AsSpan(32, 4)) != (uint)soundPcm.Length ||
            !soundOne.AsSpan(SoundHeaderBytes).SequenceEqual(soundPcm))
        {
            throw new InvalidOperationException(
                "ACWV runtime sound serialization is not deterministic or canonical");
        }

        // Item-icon default-white key (ADR 0033 P3 Interface Art): an exact-white pixel (A != 0,
        // R == G == B == 255) becomes transparent; partial-alpha exact white is still keyed; off-white
        // is untouched; already-transparent is untouched; and only 32x32 art is transformed. This is a
        // DAT-independent guard on ApplyItemIconWhiteKey, whose keyed pixels the item-icon ACTX corpus
        // bakes in (there is no cook step on the player machine to apply it).
        using (var keyFixture = new Bitmap(32, 32, PixelFormat.Format32bppArgb))
        {
            keyFixture.SetPixel(0, 0, Color.FromArgb(255, 255, 255, 255));
            keyFixture.SetPixel(1, 0, Color.FromArgb(128, 255, 255, 255));
            keyFixture.SetPixel(2, 0, Color.FromArgb(255, 254, 255, 255));
            keyFixture.SetPixel(3, 0, Color.FromArgb(0, 255, 255, 255));
            using var keyed = ApplyItemIconWhiteKey(keyFixture);
            if (ReferenceEquals(keyed, keyFixture) ||
                keyed.GetPixel(0, 0).A != 0 || keyed.GetPixel(1, 0).A != 0 ||
                keyed.GetPixel(2, 0).A != 255 || keyed.GetPixel(3, 0).A != 0)
            {
                throw new InvalidOperationException("item-icon default-white key transform is incorrect");
            }
        }
        using (var smallFixture = new Bitmap(16, 16, PixelFormat.Format32bppArgb))
        {
            if (!ReferenceEquals(ApplyItemIconWhiteKey(smallFixture), smallFixture))
            {
                throw new InvalidOperationException("item-icon white key altered non-32x32 art");
            }
        }
        using (var noopFixture = new Bitmap(32, 32, PixelFormat.Format32bppArgb))
        {
            // 32x32 art with no exact-white pixel must be returned unchanged (no clone), so a leak
            // cannot arise and the corpus writer never disposes the caller's source bitmap.
            noopFixture.SetPixel(0, 0, Color.FromArgb(255, 200, 200, 200));
            if (!ReferenceEquals(ApplyItemIconWhiteKey(noopFixture), noopFixture))
            {
                throw new InvalidOperationException("item-icon white key cloned 32x32 art with no exact white");
            }
        }

        // Cursors slice (ADR 0033 P3): the runtime feeds a cursor ACTX record's mip0 CPU pixels
        // straight to ICursor::CreateCursorFromRGBABuffer (ADR 0023), so the record MUST encode as
        // uncompressed BGRA8 and its mip0 must preserve the source alpha and every OPAQUE pixel's
        // color exactly. Transparent RGB is irrelevant to a hardware cursor and may be bled, so it is
        // not asserted. 32x32 is the block-aligned case the default selector would compress to BC1 --
        // the reason ExportRuntimeCursors passes forceBgra8. This is a DAT-independent guard on the
        // exact CPU-readable-pixel contract Milestone B's runtime cursor decode relies on.
        using (var cursorFixture = new Bitmap(32, 32, PixelFormat.Format32bppArgb))
        {
            for (var y = 0; y < 32; ++y)
            {
                for (var x = 0; x < 32; ++x)
                {
                    cursorFixture.SetPixel(x, y, (x + y) % 3 != 0
                        ? Color.FromArgb(255, (x * 8) & 0xFF, (y * 8) & 0xFF, 64)
                        : Color.FromArgb(0, 255, 255, 255));
                }
            }
            var cursorEncoded = RuntimeTextureCodec.Encode(cursorFixture, sRgb: true, forceBgra8: true);
            if (cursorEncoded.PixelFormat != RuntimeTexturePixelFormat.Bgra8)
            {
                throw new InvalidOperationException("cursor ACTX record is not uncompressed BGRA8");
            }
            var payload = cursorEncoded.Payload;
            var mip0Offset = (int)BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(40, 4));
            var mip0Bytes = (int)BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(64 + 12, 4));
            if (mip0Bytes != 32 * 32 * 4)
            {
                throw new InvalidOperationException("cursor ACTX mip0 is not full-size BGRA8");
            }
            var source = RuntimeTextureCodec.NormalizeBgra8(cursorFixture);
            var mip0 = payload.AsSpan(mip0Offset, mip0Bytes);
            for (var pixel = 0; pixel < 32 * 32; ++pixel)
            {
                var offset = pixel * 4;
                if (mip0[offset + 3] != source[offset + 3])
                {
                    throw new InvalidOperationException(
                        "cursor ACTX mip0 alpha diverged from the source");
                }
                if (source[offset + 3] != 0 &&
                    !mip0.Slice(offset, 3).SequenceEqual(source.AsSpan(offset, 3)))
                {
                    throw new InvalidOperationException(
                        "cursor ACTX mip0 changed an opaque pixel's color");
                }
            }
        }

        // Clip-map key (#3057): retail clears palette indices 0..7, not only 0. The Okane's knapped
        // blade edge (texture 0x060040EC) keys indices 1..7 and drew as a solid red band.
        for (var paletteIndex = 0; paletteIndex <= ClipMapKeyIndexLimit; ++paletteIndex)
        {
            var expected = paletteIndex < 8 ? (byte)0 : (byte)170;
            if (ClipMapAlpha(paletteIndex, 170) != expected)
            {
                throw new InvalidOperationException(
                    $"clip-map palette index {paletteIndex} keys alpha {ClipMapAlpha(paletteIndex, 170)}");
            }
        }

        StaticMeshWindingSelfTest();
        PolygonSidesSelfTest();
        RigidAnimationSelfTest(outDir);
        SpellWhiteFillSelfTest();

        Console.WriteLine($"runtime-content-archive-self-test: {firstBytes.Length} bytes " +
                          $"sha256={actualSha256} -> {first}");
        return 0;
    }

    internal static Vector3 ToUnrealPosition(Vector3 value) =>
        new(value.X * 100.0f, -value.Y * 100.0f, value.Z * 100.0f);

    // C=(x,-y,z) is an improper basis change. Quaternion vectors are axial,
    // so q' = det(C) * C(q.xyz), with the scalar component unchanged.
    private static Quaternion ToUnrealRotation(Quaternion value)
    {
        var converted = new Quaternion(-value.X, value.Y, -value.Z, value.W);
        if (!float.IsFinite(converted.X) || !float.IsFinite(converted.Y) ||
            !float.IsFinite(converted.Z) || !float.IsFinite(converted.W) ||
            converted.LengthSquared() <= 1.0e-12f)
            throw new InvalidDataException("runtime rigid animation contains an invalid rotation");
        return Quaternion.Normalize(converted);
    }

    private static void WriteVector3(byte[] target, int offset, Vector3 value)
    {
        if (!float.IsFinite(value.X) || !float.IsFinite(value.Y) || !float.IsFinite(value.Z))
            throw new InvalidDataException("runtime content contains a non-finite vector");
        WriteFloat(target, offset, value.X);
        WriteFloat(target, offset + 4, value.Y);
        WriteFloat(target, offset + 8, value.Z);
    }

    private static void WriteQuaternion(byte[] target, int offset, Quaternion value)
    {
        WriteFloat(target, offset, value.X);
        WriteFloat(target, offset + 4, value.Y);
        WriteFloat(target, offset + 8, value.Z);
        WriteFloat(target, offset + 12, value.W);
    }

    private static void WriteFloat(byte[] target, int offset, float value) =>
        BinaryPrimitives.WriteInt32LittleEndian(
            target.AsSpan(offset, sizeof(float)), BitConverter.SingleToInt32Bits(value));

    private static byte[] SyntheticTexturePayload()
    {
        var payload = new byte[48];
        "ACTX"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), 32);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), 2);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), 2);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), 16);
        new byte[]
        {
            0, 0, 255, 255, 0, 255, 0, 255,
            255, 0, 0, 255, 255, 255, 255, 255,
        }.CopyTo(payload, 32);
        return payload;
    }

    private static byte[] SyntheticStaticMeshPayload()
    {
        const int headerBytes = 64;
        const int sectionBytes = 16;
        const int vertexBytes = 32;
        var payload = new byte[headerBytes + sectionBytes + vertexBytes * 3 + 12];
        "ACSM"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), sectionBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), vertexBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), 3);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), 3);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(32, 4), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(36, 4), headerBytes + sectionBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(40, 4),
            headerBytes + sectionBytes + vertexBytes * 3);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(64, 4), 0x08000001);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(72, 4), 3);
        var positions = new[]
        {
            new Vector3(0, 0, 0), new Vector3(100, 0, 0), new Vector3(0, 100, 0),
        };
        for (var index = 0; index < positions.Length; ++index)
        {
            var offset = headerBytes + sectionBytes + index * vertexBytes;
            WriteFloat(payload, offset, positions[index].X);
            WriteFloat(payload, offset + 4, positions[index].Y);
            WriteFloat(payload, offset + 8, positions[index].Z);
            WriteFloat(payload, offset + 20, 1.0f);
            WriteFloat(payload, offset + 24, index == 1 ? 1.0f : 0.0f);
            WriteFloat(payload, offset + 28, index == 2 ? 1.0f : 0.0f);
        }
        var indices = headerBytes + sectionBytes + vertexBytes * 3;
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(indices, 4), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(indices + 4, 4), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(indices + 8, 4), 2);
        return payload;
    }

    private static byte[] HashDataRegion(
        IReadOnlyList<RuntimeContentRecord> records,
        IReadOnlyList<ulong> offsets,
        ulong dataOffset)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        var cursor = dataOffset;
        for (var i = 0; i < records.Count; ++i)
        {
            AppendZeros(hash, checked((long)(offsets[i] - cursor)));
            hash.AppendData(records[i].Payload.Span);
            cursor = checked(offsets[i] + (ulong)records[i].Payload.Length);
        }
        return hash.GetHashAndReset();
    }

    private static ulong Align(ulong value, ulong alignment) =>
        checked((value + alignment - 1) / alignment * alignment);

    private static void AppendZeros(IncrementalHash hash, long count)
    {
        Span<byte> zeros = stackalloc byte[RecordAlignment];
        while (count > 0)
        {
            var take = (int)Math.Min(count, zeros.Length);
            hash.AppendData(zeros[..take]);
            count -= take;
        }
    }

    private static void WriteZeros(Stream stream, long count)
    {
        Span<byte> zeros = stackalloc byte[RecordAlignment];
        while (count > 0)
        {
            var take = (int)Math.Min(count, zeros.Length);
            stream.Write(zeros[..take]);
            count -= take;
        }
    }
}
