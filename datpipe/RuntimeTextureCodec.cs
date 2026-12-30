using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Runtime.Intrinsics;
using System.Runtime.Intrinsics.X86;

namespace DatPipe;

internal enum RuntimeTexturePixelFormat : uint
{
    Bgra8 = 1,
    Bc1 = 2,
    Bc3 = 3,
}

internal sealed record RuntimeTextureEncoding(
    byte[] Payload,
    RuntimeTexturePixelFormat PixelFormat,
    int MipCount,
    long RawBgraBytes,
    long StoredDataBytes);

/// <summary>
/// Deterministic ACTX v2 mip generation and GPU block encoding. The bounded encoder is
/// production-gated against independently decoded retail strata and a packaged raster;
/// cooked data remains the fallback for renderer features outside that measured scope.
/// </summary>
internal static class RuntimeTextureCodec
{
    internal const int HeaderBytes = 64;
    internal const int MipEntryBytes = 16;
    private const ushort ActxVersion = 2;
    private const int PixelFormatOffset = 12;
    internal const int MaxTextureDimension = 16_384;
    private const int LinearScale = 16_777_215;
    // IEC 61966-2-1 sRGB EOTF, rounded once to unsigned Q24. Checked-in integers
    // keep archive bytes independent of platform libm implementations.
    private static readonly int[] SrgbToLinear =
    [
        0, 5092, 10185, 15277, 20369, 25462, 30554, 35646,
        40739, 45831, 50923, 56146, 61682, 67524, 73676, 80144,
        86931, 94043, 101483, 109255, 117364, 125813, 134607, 143749,
        153244, 163095, 173306, 183880, 194821, 206133, 217819, 229883,
        242327, 255157, 268373, 281981, 295983, 310382, 325182, 340386,
        355996, 372016, 388449, 405298, 422565, 440255, 458368, 476910,
        495881, 515286, 535127, 555406, 576126, 597291, 618902, 640963,
        663476, 686443, 709868, 733752, 758099, 782910, 808189, 833938,
        860159, 886854, 914027, 941680, 969814, 998433, 1027538, 1057133,
        1087218, 1117798, 1148873, 1180446, 1212520, 1245097, 1278179, 1311767,
        1345865, 1380475, 1415598, 1451237, 1487394, 1524071, 1561270, 1598994,
        1637244, 1676022, 1715332, 1755173, 1795550, 1836463, 1877914, 1919907,
        1962442, 2005522, 2049148, 2093324, 2138049, 2183328, 2229160, 2275550,
        2322497, 2370005, 2418074, 2466708, 2515908, 2565675, 2616012, 2666920,
        2718402, 2770458, 2823092, 2876304, 2930097, 2984472, 3039431, 3094977,
        3151109, 3207832, 3265145, 3323052, 3381553, 3440650, 3500346, 3560641,
        3621538, 3683038, 3745143, 3807855, 3871175, 3935106, 3999647, 4064802,
        4130573, 4196959, 4263964, 4331589, 4399836, 4468705, 4538200, 4608320,
        4679069, 4750447, 4822457, 4895099, 4968375, 5042288, 5116838, 5192027,
        5267856, 5344328, 5421443, 5499204, 5577611, 5656666, 5736372, 5816728,
        5897738, 5979402, 6061722, 6144699, 6228334, 6312631, 6397588, 6483210,
        6569496, 6656448, 6744068, 6832357, 6921316, 7010948, 7101253, 7192233,
        7283889, 7376223, 7469236, 7562930, 7657306, 7752365, 7848109, 7944540,
        8041658, 8139465, 8237962, 8337152, 8437034, 8537611, 8638884, 8740855,
        8843524, 8946893, 9050963, 9155737, 9261214, 9367397, 9474286, 9581884,
        9690191, 9799209, 9908939, 10019383, 10130541, 10242415, 10355007, 10468318,
        10582348, 10697100, 10812574, 10928772, 11045696, 11163346, 11281723, 11400830,
        11520667, 11641236, 11762537, 11884573, 12007344, 12130851, 12255097, 12380082,
        12505807, 12632273, 12759483, 12887437, 13016136, 13145582, 13275776, 13406718,
        13538412, 13670856, 13804054, 13938005, 14072711, 14208174, 14344395, 14481374,
        14619114, 14757614, 14896877, 15036904, 15177695, 15319252, 15461577, 15604670,
        15748532, 15893165, 16038570, 16184749, 16331701, 16479429, 16627933, 16777215,
    ];

    private sealed record MipLevel(int Width, int Height, byte[] Bgra8);
    private sealed record EncodedMipLevel(int Width, int Height, byte[] Data);

      internal static RuntimeTextureEncoding Encode(
          Bitmap source, bool sRgb = true, bool invertAlpha = false,
          bool forceBgra8 = false, bool flipVertical = false)
    {
        ValidateDimensions(source);
        var levels = BuildMipChain(source, sRgb, invertAlpha, flipVertical);
        var pixelFormat = forceBgra8
            ? RuntimeTexturePixelFormat.Bgra8
            : SelectPixelFormat(source.Width, source.Height, levels[0].Bgra8);
        return SerializeMips(levels, pixelFormat, sRgb);
    }

    internal static RuntimeTextureEncoding EncodeOriginalViewCompressed(
        Bitmap source, byte[] authoredBlocks, RuntimeTexturePixelFormat format)
    {
        ValidateDimensions(source);
        int blockBytes = format switch
        {
            RuntimeTexturePixelFormat.Bc1 => 8,
            RuntimeTexturePixelFormat.Bc3 => 16,
            _ => throw new ArgumentOutOfRangeException(nameof(format)),
        };
        if (source.Width % 4 != 0 || source.Height % 4 != 0 ||
            authoredBlocks.Length != checked((source.Width / 4) * (source.Height / 4) * blockBytes))
            throw new InvalidDataException("Original View compressed top level has a non-canonical extent");
        var levels = BuildMipChain(source, sRgb: false, invertAlpha: false, flipVertical: false,
            preserveSourceColors: true);
        return SerializeMips(levels, format, sRgb: false, authoredBlocks);
    }

    internal static RuntimeTextureEncoding EncodeOriginalViewBgra8(Bitmap source)
    {
        ValidateDimensions(source);
        var levels = BuildMipChain(source, sRgb: false, invertAlpha: false, flipVertical: true,
            preserveSourceColors: true);
        return SerializeMips(levels, RuntimeTexturePixelFormat.Bgra8, sRgb: false);
    }

    internal static byte[] EncodeOriginalViewTopLevelBgra8(Bitmap source)
    {
        ValidateDimensions(source);
        // ACTX v1 represents one uncompressed level. V2 requires a full mip chain.
        const int headerBytes = 32;
        byte[] pixels = ReadBgra8(source, flipVertical: true);
        byte[] payload = new byte[checked(headerBytes + pixels.Length)];
        "ACTX"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12), (uint)RuntimeTexturePixelFormat.Bgra8);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16), (uint)source.Width);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20), (uint)source.Height);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28), (uint)pixels.Length);
        pixels.CopyTo(payload, headerBytes);
        return payload;
    }

    internal static RuntimeTextureEncoding PackOriginalViewBc1(
        int width, int height, IReadOnlyList<byte[]> blocks)
    {
        int mipCount = 1 + System.Numerics.BitOperations.Log2((uint)Math.Max(width, height));
        if (blocks.Count != mipCount)
            throw new InvalidDataException("Original View BC1 ACTX requires a complete mip chain.");
        var levels = blocks.Select((data, level) => new EncodedMipLevel(
            Math.Max(1, width >> level), Math.Max(1, height >> level), data)).ToArray();
        return SerializeMips(levels, RuntimeTexturePixelFormat.Bc1, sRgb: false);
    }

    internal static void OriginalViewCompressedSelfTest()
    {
        AssertOriginalViewCompressed(RuntimeTexturePixelFormat.Bc1, 255, 0);
        AssertOriginalViewCompressed(RuntimeTexturePixelFormat.Bc3, 0, 8);

        // The reference repeats both rows of the 4x2 mip in each BC1 block.
        // The remaining levels average to one quantized purple endpoint.
        byte[] authored = Convert.FromHexString("00F81F000000555500F81F0000005555");
        byte[][]? levels = OriginalViewPortableBc1.BakeIfSupported(8, 4, authored);
        if (levels == null || levels.Length != 4 || !levels[0].AsSpan().SequenceEqual(authored) ||
            !levels[1].AsSpan().SequenceEqual(Convert.FromHexString("00F81F0000550055")) ||
            !levels[2].AsSpan().SequenceEqual(Convert.FromHexString("1080108000000000")) ||
            !levels[3].AsSpan().SequenceEqual(levels[2]))
            throw new InvalidOperationException("Original View portable BC1 mip padding or quantization differs");

        // Averaging the two green endpoints puts the lower-left texel on a selector tie.
        byte[] greenTie = Convert.FromHexString("2000000050505055");
        byte[][]? greenLevels = OriginalViewPortableBc1.BakeIfSupported(4, 4, greenTie);
        if (greenLevels == null ||
            !greenLevels[1].AsSpan().SequenceEqual(Convert.FromHexString("2000000044664466")))
            throw new InvalidOperationException("Original View portable BC1 green selector rounding differs");

        // Four opaque authored blocks filter to blue shades 0, 6 and 10 in a single mip block.
        byte[] blueTie = Convert.FromHexString("060000005555000006000000050500000A000600555500000A00060055550000");
        byte[][]? blueLevels = OriginalViewPortableBc1.BakeIfSupported(8, 8, blueTie);
        if (blueLevels == null ||
            !blueLevels[1].AsSpan().SequenceEqual(Convert.FromHexString("0900000095AAAA00")))
            throw new InvalidOperationException("Original View portable BC1 blue endpoint rounding differs");

        byte[] transparent = Convert.FromHexString("0000FFFFFFFFFFFF");
        if (OriginalViewPortableBc1.BakeIfSupported(4, 4, transparent) != null)
            throw new InvalidOperationException("Original View opaque BC1 path accepted a transparent texel");
    }

    private static void AssertOriginalViewCompressed(RuntimeTexturePixelFormat format, int alpha, int colorOffset)
    {
        using var source = new Bitmap(4, 4, PixelFormat.Format32bppArgb);
        for (int y = 0; y < source.Height; ++y)
            for (int x = 0; x < source.Width; ++x)
                source.SetPixel(x, y, Color.FromArgb(alpha, 255, 0, 0));
        var authored = new byte[8 + colorOffset];
        BinaryPrimitives.WriteUInt16LittleEndian(authored.AsSpan(colorOffset), 0xf800);
        var encoded = EncodeOriginalViewCompressed(source, authored, format).Payload;
        int topLevel = BinaryPrimitives.ReadInt32LittleEndian(encoded.AsSpan(HeaderBytes + 8));
        int lowerLevel = BinaryPrimitives.ReadInt32LittleEndian(encoded.AsSpan(HeaderBytes + MipEntryBytes + 8));
        ushort firstColor = BinaryPrimitives.ReadUInt16LittleEndian(encoded.AsSpan(lowerLevel + colorOffset));
        ushort secondColor = BinaryPrimitives.ReadUInt16LittleEndian(encoded.AsSpan(lowerLevel + colorOffset + 2));
        if (!encoded.AsSpan(topLevel, authored.Length).SequenceEqual(authored) ||
            firstColor >> 11 != 31 || secondColor >> 11 != 31)
            throw new InvalidOperationException("Original View compressed mip encoding discarded authored color");
    }

    private static void ValidateDimensions(Bitmap source)
    {
        ArgumentNullException.ThrowIfNull(source);
        if (source.Width <= 0 || source.Height <= 0 ||
            source.Width > MaxTextureDimension || source.Height > MaxTextureDimension)
            throw new InvalidDataException("decoded texture dimensions are outside supported bounds");
    }

    private static RuntimeTextureEncoding SerializeMips(IReadOnlyList<MipLevel> levels,
        RuntimeTexturePixelFormat pixelFormat, bool sRgb, byte[]? authoredBlocks = null)
    {
        var encodedLevels = levels.Select((level, index) => new EncodedMipLevel(level.Width, level.Height,
            index == 0 && authoredBlocks != null ? authoredBlocks :
            EncodeLevel(level, pixelFormat, weightAlpha: authoredBlocks == null))).ToArray();
        return SerializeMips(encodedLevels, pixelFormat, sRgb);
    }

    private static RuntimeTextureEncoding SerializeMips(IReadOnlyList<EncodedMipLevel> levels,
        RuntimeTexturePixelFormat pixelFormat, bool sRgb)
    {
        var dataOffset = checked(HeaderBytes + levels.Count * MipEntryBytes);
        var dataBytes = levels.Sum(level => (long)level.Data.Length);
        var payload = new byte[checked(dataOffset + (int)dataBytes)];

        "ACTX"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), ActxVersion);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(6, 2), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), HeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(PixelFormatOffset, 4), (uint)pixelFormat);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), (uint)levels[0].Width);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), (uint)levels[0].Height);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), sRgb ? 1u : 0u);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), (uint)levels.Count);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(32, 4), MipEntryBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(36, 4), HeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(40, 4), (uint)dataOffset);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(44, 4), checked((uint)dataBytes));

        var cursor = dataOffset;
        for (var index = 0; index < levels.Count; ++index)
        {
            var entry = payload.AsSpan(HeaderBytes + index * MipEntryBytes, MipEntryBytes);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[0..4], (uint)levels[index].Width);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[4..8], (uint)levels[index].Height);
            BinaryPrimitives.WriteUInt32LittleEndian(entry[8..12], (uint)cursor);
            var data = levels[index].Data;
            BinaryPrimitives.WriteUInt32LittleEndian(entry[12..16], (uint)data.Length);
            data.CopyTo(payload, cursor);
            cursor += data.Length;
        }

        var rawBytes = levels.Sum(level => (long)level.Width * level.Height * 4);
        return new RuntimeTextureEncoding(payload, pixelFormat, levels.Count, rawBytes, dataBytes);
    }

    /// <summary>
    /// Encode an opaque BGRA8 image and its full mip chain (the same sRGB-aware box filter as
    /// ACTX) in one block format, largest level first. Used for array slices, which are stored
    /// level by level rather than as standalone ACTX records.
    /// </summary>
    internal static byte[][] EncodeOpaqueMipChain(
        int width, int height, byte[] bgra8, RuntimeTexturePixelFormat pixelFormat)
    {
        if (width < 4 || height < 4 || width % 4 != 0 || height % 4 != 0 ||
            width > MaxTextureDimension || height > MaxTextureDimension ||
            bgra8.Length != checked(width * height * 4))
        {
            throw new ArgumentException("mip chain source must be block-aligned and consistent");
        }
        if (pixelFormat != RuntimeTexturePixelFormat.Bc1)
        {
            throw new ArgumentException("an opaque mip chain is encoded as BC1");
        }
        var current = new MipLevel(width, height, bgra8);
        var levels = new List<byte[]> { EncodeLevel(current, pixelFormat) };
        while (current.Width > 1 || current.Height > 1)
        {
            current = Downsample(current, sRgb: true);
            levels.Add(EncodeLevel(current, pixelFormat));
        }
        return levels.ToArray();
    }

    internal static byte[] EncodeBgra8LevelForTest(
        int width, int height, ReadOnlySpan<byte> bgra8, RuntimeTexturePixelFormat pixelFormat)
    {
        if (width <= 0 || height <= 0 || bgra8.Length != checked(width * height * 4))
        {
            throw new ArgumentException("test texture dimensions and bytes are inconsistent");
        }
        if (pixelFormat is not (RuntimeTexturePixelFormat.Bc1 or RuntimeTexturePixelFormat.Bc3))
        {
            throw new ArgumentException("golden block test requires BC1 or BC3");
        }
        return EncodeLevel(new MipLevel(width, height, bgra8.ToArray()), pixelFormat);
    }

    internal static (long BoundingError, long AxisError) SeedErrorsForTest(
        ReadOnlySpan<byte> bgra8, bool alphaWeighted)
    {
        if (bgra8.Length != 4 * 4 * 4)
        {
            throw new ArgumentException("seed comparison requires one 4x4 BGRA block");
        }
        byte minR = 255, minG = 255, minB = 255;
        byte maxR = 0, maxG = 0, maxB = 0;
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var offset = pixel * 4;
            minB = Math.Min(minB, bgra8[offset]);
            minG = Math.Min(minG, bgra8[offset + 1]);
            minR = Math.Min(minR, bgra8[offset + 2]);
            maxB = Math.Max(maxB, bgra8[offset]);
            maxG = Math.Max(maxG, bgra8[offset + 1]);
            maxR = Math.Max(maxR, bgra8[offset + 2]);
        }
        var bounding0 = PackRgb565(maxR, maxG, maxB);
        var bounding1 = PackRgb565(minR, minG, minB);
        NormalizeColorEndpoints(ref bounding0, ref bounding1);
        var (axis0, axis1) = PrincipalAxisEndpoints(bgra8, alphaWeighted);
        NormalizeColorEndpoints(ref axis0, ref axis1);
        return (
            EvaluateColorEndpoints(bgra8, bounding0, bounding1, alphaWeighted).Error,
            EvaluateColorEndpoints(bgra8, axis0, axis1, alphaWeighted).Error);
    }

    internal static RuntimeTexturePixelFormat SelectPixelFormat(
        int width, int height, ReadOnlySpan<byte> bgra8)
    {
        if (width <= 0 || height <= 0 || bgra8.Length != checked(width * height * 4))
        {
            throw new ArgumentException("texture dimensions and bytes are inconsistent");
        }
        var hasAlpha = false;
        for (var offset = 3; offset < bgra8.Length; offset += 4)
        {
            if (bgra8[offset] != 255)
            {
                hasAlpha = true;
                break;
            }
        }
        var blockAligned = width >= 4 && height >= 4 && width % 4 == 0 && height % 4 == 0;
        return blockAligned
            ? hasAlpha ? RuntimeTexturePixelFormat.Bc3 : RuntimeTexturePixelFormat.Bc1
            : RuntimeTexturePixelFormat.Bgra8;
    }

    /// <summary>
    /// Read the pixel format out of an encoded ACTX payload. Kept beside the writer above
    /// so the header layout has one owner; validates magic and version so a later format
    /// revision fails loudly instead of reporting a plausible wrong answer.
    /// </summary>
    internal static RuntimeTexturePixelFormat ReadPixelFormat(ReadOnlySpan<byte> payload)
    {
        if (payload.Length < HeaderBytes)
        {
            throw new InvalidDataException(
                $"ACTX payload is {payload.Length} bytes, shorter than its {HeaderBytes}-byte header");
        }
        if (!payload[..4].SequenceEqual("ACTX"u8))
        {
            throw new InvalidDataException("ACTX payload does not start with the ACTX magic");
        }
        var version = BinaryPrimitives.ReadUInt16LittleEndian(payload.Slice(4, 2));
        if (version != ActxVersion)
        {
            throw new InvalidDataException(
                $"ACTX payload version {version} is not the expected {ActxVersion}");
        }
        var pixelFormat = BinaryPrimitives.ReadUInt32LittleEndian(
            payload.Slice(PixelFormatOffset, 4));
        if (!Enum.IsDefined((RuntimeTexturePixelFormat)pixelFormat))
        {
            throw new InvalidDataException($"ACTX payload pixel format {pixelFormat} is not defined");
        }
        return (RuntimeTexturePixelFormat)pixelFormat;
    }

      internal static byte[] NormalizeBgra8(Bitmap source, bool flipVertical = false)
    {
        ArgumentNullException.ThrowIfNull(source);
        using var normalized = new Bitmap(source.Width, source.Height, PixelFormat.Format32bppArgb);
        using (var graphics = Graphics.FromImage(normalized))
        {
            graphics.CompositingMode = CompositingMode.SourceCopy;
            graphics.DrawImage(source, new Rectangle(0, 0, source.Width, source.Height),
                0, 0, source.Width, source.Height, GraphicsUnit.Pixel);
        }
          return ReadBgra8(normalized, flipVertical);
    }

    internal static byte[] NormalizeBgra8ForTest(Bitmap source, bool invertAlpha) =>
        NormalizeBaseLevel(source, invertAlpha);

      private static List<MipLevel> BuildMipChain(
          Bitmap source, bool sRgb, bool invertAlpha, bool flipVertical, bool preserveSourceColors = false)
    {
        var levels = new List<MipLevel>();
        // The clipmap source is already straight BGRA. Graphics.DrawImage
        // clears its RGB at alpha zero before the box filter can use it.
        var baseLevel = preserveSourceColors ? ReadBgra8(source, flipVertical)
            : NormalizeBaseLevel(source, invertAlpha, flipVertical);
        if (!preserveSourceColors)
            BleedTransparentRgb(source.Width, source.Height, baseLevel);
        var current = new MipLevel(source.Width, source.Height, baseLevel);
        levels.Add(current);
        while (current.Width > 1 || current.Height > 1)
        {
            current = Downsample(current, sRgb, weightAlpha: !preserveSourceColors);
            if (!preserveSourceColors)
                BleedTransparentRgb(current.Width, current.Height, current.Bgra8);
            levels.Add(current);
        }
        return levels;
    }

      private static byte[] NormalizeBaseLevel(
          Bitmap source, bool invertAlpha, bool flipVertical = false)
      {
          var baseLevel = NormalizeBgra8(source, flipVertical);
        if (invertAlpha)
        {
            if (!Enumerable.Range(0, baseLevel.Length / 4)
                .Any(pixel => baseLevel[pixel * 4 + 3] != 255))
            {
                throw new InvalidDataException(
                    "inverted alpha requires an alpha-bearing source texture");
            }
            for (var offset = 3; offset < baseLevel.Length; offset += 4)
            {
                baseLevel[offset] = (byte)(255 - baseLevel[offset]);
            }
        }
        return baseLevel;
    }

      private static byte[] ReadBgra8(Bitmap bitmap, bool flipVertical)
    {
        var result = new byte[checked(bitmap.Width * bitmap.Height * 4)];
        var rectangle = new Rectangle(0, 0, bitmap.Width, bitmap.Height);
        BitmapData? bitmapData = null;
        try
        {
            bitmapData = bitmap.LockBits(rectangle, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            if (bitmapData.Stride <= 0)
            {
                throw new InvalidDataException("normalized texture has an unsupported row stride");
            }
              var row = new byte[checked(bitmap.Width * 4)];
              for (var y = 0; y < bitmap.Height; ++y)
              {
                  // LockBits exposes bitmap y=0 at Scan0 for the supported positive stride.
                  // Bound static-mesh materials request an explicit storage flip because their
                  // project-owned runtime master applies VFlip=1 to match cooked Interchange UVs.
                  var sourceY = flipVertical ? bitmap.Height - 1 - y : y;
                  Marshal.Copy(IntPtr.Add(bitmapData.Scan0, sourceY * bitmapData.Stride), row, 0, row.Length);
                  row.CopyTo(result, y * row.Length);
              }
        }
        finally
        {
            if (bitmapData is not null)
            {
                bitmap.UnlockBits(bitmapData);
            }
        }
        return result;
    }

    private static MipLevel Downsample(MipLevel source, bool sRgb, bool weightAlpha = true)
    {
        var width = Math.Max(1, source.Width / 2);
        var height = Math.Max(1, source.Height / 2);
        var output = new byte[checked(width * height * 4)];
        if (source.Width % 2 == 0 && source.Height % 2 == 0)
        {
            DownsamplePairs(source, output, sRgb, weightAlpha);
        }
        else
        {
            DownsampleBoxes(source, width, height, output, sRgb, weightAlpha);
        }
        return new MipLevel(width, height, output);
    }

    private static void DownsampleBoxes(
        MipLevel source, int width, int height, byte[] output, bool sRgb, bool weightAlpha)
    {
        for (var y = 0; y < height; ++y)
        {
            var firstY = y * source.Height / height;
            var lastY = (y + 1) * source.Height / height;
            for (var x = 0; x < width; ++x)
            {
                var firstX = x * source.Width / width;
                var lastX = (x + 1) * source.Width / width;
                long blueSum = 0;
                long greenSum = 0;
                long redSum = 0;
                var alphaSum = 0;
                var weightSum = 0;
                var samples = 0;
                for (var sourceY = firstY; sourceY < lastY; ++sourceY)
                {
                    for (var sourceX = firstX; sourceX < lastX; ++sourceX)
                    {
                        var sourceOffset = (sourceY * source.Width + sourceX) * 4;
                        var alpha = source.Bgra8[sourceOffset + 3];
                        var weight = weightAlpha ? alpha : 1;
                        blueSum += (long)Linear(source.Bgra8[sourceOffset], sRgb) * weight;
                        greenSum += (long)Linear(source.Bgra8[sourceOffset + 1], sRgb) * weight;
                        redSum += (long)Linear(source.Bgra8[sourceOffset + 2], sRgb) * weight;
                        alphaSum += alpha;
                        weightSum += weight;
                        ++samples;
                    }
                }
                var targetOffset = (y * width + x) * 4;
                if (weightSum > 0)
                {
                    output[targetOffset] = EncodeLinear((blueSum + weightSum / 2) / weightSum, sRgb);
                    output[targetOffset + 1] = EncodeLinear((greenSum + weightSum / 2) / weightSum, sRgb);
                    output[targetOffset + 2] = EncodeLinear((redSum + weightSum / 2) / weightSum, sRgb);
                }
                output[targetOffset + 3] = (byte)((alphaSum + samples / 2) / samples);
            }
        }
    }

    // Downsample for even sizes, where every target pixel is the box of a 2x2 square.
    private static void DownsamplePairs(MipLevel source, byte[] output, bool sRgb, bool weightAlpha)
    {
        var linear = sRgb ? SrgbToLinear : UnitToLinear;
        var rowBytes = source.Width * 4;
        var target = 0;
        for (var y = 0; y < source.Height; y += 2)
        {
            var upper = source.Bgra8.AsSpan(y * rowBytes, rowBytes);
            var lower = source.Bgra8.AsSpan((y + 1) * rowBytes, rowBytes);
            for (var x = 0; x < rowBytes; x += 8, target += 4)
            {
                var a = upper.Slice(x, 8);
                var b = lower.Slice(x, 8);
                var alphaSum = a[3] + a[7] + b[3] + b[7];
                output[target + 3] = (byte)((alphaSum + 2) / 4);
                if (!weightAlpha || alphaSum == 4 * 255)
                {
                    // Equal weights cancel out of the rounded average.
                    for (var channel = 0; channel < 3; ++channel)
                    {
                        output[target + channel] = EncodeLinear(((long)linear[a[channel]] + linear[a[channel + 4]] +
                            linear[b[channel]] + linear[b[channel + 4]] + 2) / 4, sRgb);
                    }
                }
                else if (alphaSum > 0)
                {
                    for (var channel = 0; channel < 3; ++channel)
                    {
                        var sum = (long)linear[a[channel]] * a[3] + (long)linear[a[channel + 4]] * a[7] +
                            (long)linear[b[channel]] * b[3] + (long)linear[b[channel + 4]] * b[7];
                        output[target + channel] = EncodeLinear((sum + alphaSum / 2) / alphaSum, sRgb);
                    }
                }
            }
        }
    }

    private static readonly int[] UnitToLinear =
        Enumerable.Range(0, 256).Select(value => (int)((long)value * LinearScale / 255)).ToArray();

    private static int Linear(byte value, bool sRgb) => sRgb ? SrgbToLinear[value] : UnitToLinear[value];

    private static byte EncodeLinear(long value, bool sRgb)
    {
        value = Math.Clamp(value, 0, LinearScale);
        if (!sRgb)
        {
            return (byte)((value * 255 + LinearScale / 2) / LinearScale);
        }
        int encoded = SrgbBucketStart[value >> SrgbBucketShift];
        return (byte)(value > SrgbUpperBound[encoded] ? encoded + 1 : encoded);
    }

    // The nearest sRGB code of a linear value, the lower one on a tie. SrgbUpperBound holds the largest
    // value that rounds to each code. The bounds lie further apart than a bucket is wide, so a value's
    // code is its bucket's first one or the next.
    private const int SrgbBucketShift = 12;
    private static readonly int[] SrgbUpperBound = Enumerable.Range(0, 256)
        .Select(code => code == 255 ? LinearScale : (SrgbToLinear[code] + SrgbToLinear[code + 1]) / 2).ToArray();
    private static readonly byte[] SrgbBucketStart = Enumerable.Range(0, (LinearScale >> SrgbBucketShift) + 1)
        .Select(bucket => (byte)Array.FindIndex(SrgbUpperBound, bound => bucket << SrgbBucketShift <= bound)).ToArray();

    // Read as a little-endian integer, a BGRA pixel has its alpha in the top byte.
    private const uint FirstVisible = 1u << 24;

    private static bool HasZeroAlpha(ReadOnlySpan<byte> bgra8)
    {
        foreach (var pixel in MemoryMarshal.Cast<byte, uint>(bgra8))
        {
            if (pixel < FirstVisible) return true;
        }
        return false;
    }

    private static void BleedTransparentRgb(int width, int height, byte[] bgra8)
    {
        var pixelCount = checked(width * height);
        if (!HasZeroAlpha(bgra8))
        {
            return;
        }
        // Colors spread outward from the visible pixels, in raster order at equal distance. Only visible
        // pixels beside a transparent one have anything to give, so only they start in the queue.
        var pixels = MemoryMarshal.Cast<byte, uint>(bgra8.AsSpan());
        var filled = new bool[pixelCount];
        for (var pixel = 0; pixel < pixelCount; ++pixel)
        {
            filled[pixel] = pixels[pixel] >= FirstVisible;
        }
        var queue = new int[pixelCount];
        var tail = 0;
        for (int pixel = 0, y = 0; y < height; ++y)
        {
            for (var x = 0; x < width; ++x, ++pixel)
            {
                if (filled[pixel] && ((y > 0 && !filled[pixel - width]) || (x > 0 && !filled[pixel - 1]) ||
                    (x + 1 < width && !filled[pixel + 1]) || (y + 1 < height && !filled[pixel + width])))
                {
                    queue[tail++] = pixel;
                }
            }
        }
        for (var head = 0; head < tail; ++head)
        {
            var pixel = queue[head];
            var x = pixel % width;
            var color = pixels[pixel] & (FirstVisible - 1);
            if (pixel >= width) Fill(pixels, pixel - width);
            if (x > 0) Fill(pixels, pixel - 1);
            if (x + 1 < width) Fill(pixels, pixel + 1);
            if (pixel + width < pixelCount) Fill(pixels, pixel + width);

            void Fill(Span<uint> target, int neighbor)
            {
                if (filled[neighbor]) return;
                filled[neighbor] = true;
                target[neighbor] = color;   // alpha stays zero
                queue[tail++] = neighbor;
            }
        }
    }

    private static byte[] EncodeLevel(MipLevel level, RuntimeTexturePixelFormat format, bool weightAlpha = true)
    {
        if (format == RuntimeTexturePixelFormat.Bgra8)
        {
            return level.Bgra8;
        }
        var blockBytes = format == RuntimeTexturePixelFormat.Bc1 ? 8 : 16;
        var blocksX = (level.Width + 3) / 4;
        var blocksY = (level.Height + 3) / 4;
        var output = new byte[checked(blocksX * blocksY * blockBytes)];
        Span<byte> block = stackalloc byte[64];
        for (var blockY = 0; blockY < blocksY; ++blockY)
        {
            for (var blockX = 0; blockX < blocksX; ++blockX)
            {
                GatherBlock(level, blockX, blockY, block);
                var offset = (blockY * blocksX + blockX) * blockBytes;
                if (format == RuntimeTexturePixelFormat.Bc1)
                {
                    EncodeColorBlock(block, output.AsSpan(offset, 8), alphaWeighted: false);
                }
                else
                {
                    EncodeAlphaBlock(block, output.AsSpan(offset, 8));
                    EncodeColorBlock(block, output.AsSpan(offset + 8, 8), alphaWeighted: weightAlpha);
                }
            }
        }
        return output;
    }

    private static void GatherBlock(MipLevel level, int blockX, int blockY, Span<byte> output)
    {
        for (var y = 0; y < 4; ++y)
        {
            var sourceY = Math.Min(blockY * 4 + y, level.Height - 1);
            for (var x = 0; x < 4; ++x)
            {
                var sourceX = Math.Min(blockX * 4 + x, level.Width - 1);
                level.Bgra8.AsSpan((sourceY * level.Width + sourceX) * 4, 4)
                    .CopyTo(output.Slice((y * 4 + x) * 4, 4));
            }
        }
    }

    // A block's color encoding is a pure function of its pixels (and whether alpha weights
    // them), and icons, upscaled icons and mip tails repeat blocks often: flat backgrounds,
    // bled transparent texels. Each worker thread remembers the blocks it encoded, so a repeat
    // costs a lookup instead of the endpoint search, with the same bytes out (issue #8044).
    private const int ColorBlockCacheCapacity = 1 << 16;
    [ThreadStatic] private static Dictionary<ColorBlockKey, ulong>? ColorBlockCache;
    private static bool UseColorBlockCache = true;

    private readonly struct ColorBlockKey : IEquatable<ColorBlockKey>
    {
        private readonly ulong P0, P1, P2, P3, P4, P5, P6, P7;
        private readonly bool AlphaWeighted;

        public ColorBlockKey(ReadOnlySpan<byte> bgra, bool alphaWeighted)
        {
            // Unweighted, the search never reads alpha, so blocks that differ only there share one entry.
            var mask = alphaWeighted ? ulong.MaxValue : 0x00FFFFFF_00FFFFFFUL;
            var words = MemoryMarshal.Cast<byte, ulong>(bgra[..64]);
            P0 = words[0] & mask; P1 = words[1] & mask; P2 = words[2] & mask; P3 = words[3] & mask;
            P4 = words[4] & mask; P5 = words[5] & mask; P6 = words[6] & mask; P7 = words[7] & mask;
            AlphaWeighted = alphaWeighted;
        }

        public bool Equals(ColorBlockKey other) =>
            P0 == other.P0 && P1 == other.P1 && P2 == other.P2 && P3 == other.P3 &&
            P4 == other.P4 && P5 == other.P5 && P6 == other.P6 && P7 == other.P7 &&
            AlphaWeighted == other.AlphaWeighted;

        public override bool Equals(object? obj) => obj is ColorBlockKey other && Equals(other);

        public override int GetHashCode()
        {
            var hash = (P0 * 0x9E3779B97F4A7C15UL) ^ P1;
            hash = (hash * 0x9E3779B97F4A7C15UL) ^ P2;
            hash = (hash * 0x9E3779B97F4A7C15UL) ^ P3;
            hash = (hash * 0x9E3779B97F4A7C15UL) ^ P4;
            hash = (hash * 0x9E3779B97F4A7C15UL) ^ P5;
            hash = (hash * 0x9E3779B97F4A7C15UL) ^ P6;
            hash = (hash * 0x9E3779B97F4A7C15UL) ^ P7;
            hash = hash * 0x9E3779B97F4A7C15UL + (AlphaWeighted ? 1UL : 0UL);
            return (int)(hash ^ (hash >> 32));
        }
    }

    private static void EncodeColorBlock(
        ReadOnlySpan<byte> bgra, Span<byte> output, bool alphaWeighted)
    {
        if (!UseColorBlockCache)
        {
            SearchColorBlock(bgra, output, alphaWeighted);
            return;
        }
        var cache = ColorBlockCache ??= new Dictionary<ColorBlockKey, ulong>();
        var key = new ColorBlockKey(bgra, alphaWeighted);
        if (cache.TryGetValue(key, out var encoded))
        {
            BinaryPrimitives.WriteUInt64LittleEndian(output[..8], encoded);
            return;
        }
        SearchColorBlock(bgra, output, alphaWeighted);
        if (cache.Count >= ColorBlockCacheCapacity)
        {
            cache.Clear();
        }
        cache.Add(key, BinaryPrimitives.ReadUInt64LittleEndian(output[..8]));
    }

    private static void SearchColorBlock(
        ReadOnlySpan<byte> bgra, Span<byte> output, bool alphaWeighted)
    {
        byte minR = 255, minG = 255, minB = 255;
        byte maxR = 0, maxG = 0, maxB = 0;
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var offset = pixel * 4;
            minB = Math.Min(minB, bgra[offset]);
            minG = Math.Min(minG, bgra[offset + 1]);
            minR = Math.Min(minR, bgra[offset + 2]);
            maxB = Math.Max(maxB, bgra[offset]);
            maxG = Math.Max(maxG, bgra[offset + 1]);
            maxR = Math.Max(maxR, bgra[offset + 2]);
        }

        var bestColor0 = PackRgb565(maxR, maxG, maxB);
        var bestColor1 = PackRgb565(minR, minG, minB);
        NormalizeColorEndpoints(ref bestColor0, ref bestColor1);
        var block = new ColorBlock(bgra, alphaWeighted);
        var (bestError, bestSelectors) = EvaluateColorEndpoints(
            block, bestColor0, bestColor1);

        // A covariance-axis seed handles blocks whose color range is diagonal rather
        // than aligned with the RGB bounding box. A small coordinate descent in RGB565
        // space then captures most of the quality of a much more expensive cluster fit.
        var (axisColor0, axisColor1) = PrincipalAxisEndpoints(bgra, alphaWeighted);
        TryColorEndpoints(block, axisColor0, axisColor1, alphaWeighted,
            ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError);
        for (var iteration = 0; iteration < 8; ++iteration)
        {
            if (!RefineColorEndpoints(bgra, block, alphaWeighted,
                ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError))
            {
                break;
            }
        }
        Span<ushort> neighbors = stackalloc ushort[6];
        for (var iteration = 0; iteration < 8; ++iteration)
        {
            var improved = false;
            foreach (var candidate0 in neighbors[..ColorNeighbors(bestColor0, neighbors)])
            {
                improved |= TryColorEndpoints(block, candidate0, bestColor1, alphaWeighted,
                    ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError);
            }
            foreach (var candidate1 in neighbors[..ColorNeighbors(bestColor1, neighbors)])
            {
                improved |= TryColorEndpoints(block, bestColor0, candidate1, alphaWeighted,
                    ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError);
            }
            if (!improved)
            {
                break;
            }
        }

        BinaryPrimitives.WriteUInt16LittleEndian(output[0..2], bestColor0);
        BinaryPrimitives.WriteUInt16LittleEndian(output[2..4], bestColor1);
        BinaryPrimitives.WriteUInt32LittleEndian(output[4..8], bestSelectors);
    }

    private static bool RefineColorEndpoints(
        ReadOnlySpan<byte> bgra, in ColorBlock block, bool alphaWeighted,
        ref ushort bestColor0, ref ushort bestColor1, ref uint bestSelectors, ref long bestError)
    {
        // Weight and weighted color of the pixels on each palette entry.
        Span<long> weights = stackalloc long[4];
        Span<long> colors = stackalloc long[12];
        weights.Clear();
        colors.Clear();
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var offset = pixel * 4;
            var weight = alphaWeighted ? Math.Max(1, (int)bgra[offset + 3]) : 255;
            var selector = (int)((bestSelectors >> (pixel * 2)) & 3);
            weights[selector] += weight;
            colors[selector * 3] += weight * bgra[offset + 2];
            colors[selector * 3 + 1] += weight * bgra[offset + 1];
            colors[selector * 3 + 2] += weight * bgra[offset];
        }
        // Entry 0 is the first endpoint, entry 1 the second, entries 2 and 3 a third of the way between.
        var aa = 9 * weights[0] + 4 * weights[2] + weights[3];
        var ab = 2 * (weights[2] + weights[3]);
        var bb = 9 * weights[1] + weights[2] + 4 * weights[3];
        Span<long> at = stackalloc long[3];
        Span<long> bt = stackalloc long[3];
        for (var channel = 0; channel < 3; ++channel)
        {
            at[channel] = 3 * (3 * colors[channel] + 2 * colors[6 + channel] + colors[9 + channel]);
            bt[channel] = 3 * (3 * colors[3 + channel] + colors[6 + channel] + 2 * colors[9 + channel]);
        }
        var determinant = aa * bb - ab * ab;
        if (determinant <= 0)
        {
            return false;
        }
        Span<byte> endpoint0 = stackalloc byte[3];
        Span<byte> endpoint1 = stackalloc byte[3];
        for (var channel = 0; channel < 3; ++channel)
        {
            endpoint0[channel] = (byte)Math.Clamp(
                DivideRounded(at[channel] * bb - bt[channel] * ab, determinant), 0, 255);
            endpoint1[channel] = (byte)Math.Clamp(
                DivideRounded(bt[channel] * aa - at[channel] * ab, determinant), 0, 255);
        }
        return TryColorEndpoints(block,
            PackRgb565(endpoint0[0], endpoint0[1], endpoint0[2]),
            PackRgb565(endpoint1[0], endpoint1[1], endpoint1[2]),
            alphaWeighted, ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError);
    }

    // Score candidates eight pixels at a time where the CPU runs 256-bit vectors natively;
    // elsewhere (no AVX2, or a translation layer that does not expose it) the scalar loop
    // below, which the vector form matches bit for bit.
    private static bool UseVectorScorer = Avx2.IsSupported;

    // One 4x4 block, plus a copy for the vector scorer, eight pixels per vector: red and green side by
    // side as 16-bit values, blue beside a zero, so one multiply-add squares and sums two channels.
    private readonly ref struct ColorBlock
    {
        public readonly ReadOnlySpan<byte> Bgra;
        public readonly bool AlphaWeighted;
        public readonly Vector256<short> RedGreen0, RedGreen1, Blue0, Blue1;
        public readonly Vector256<int> Weight0, Weight1;

        public ColorBlock(ReadOnlySpan<byte> bgra, bool alphaWeighted)
        {
            Bgra = bgra;
            AlphaWeighted = alphaWeighted;
            RedGreen0 = RedGreen1 = Blue0 = Blue1 = Vector256<short>.Zero;
            Weight0 = Weight1 = Vector256<int>.Zero;
            if (!UseVectorScorer)
            {
                return;
            }
            Span<int> redGreen = stackalloc int[16];
            Span<int> blue = stackalloc int[16];
            Span<int> weight = stackalloc int[16];
            for (var pixel = 0; pixel < 16; ++pixel)
            {
                var offset = pixel * 4;
                blue[pixel] = bgra[offset];
                redGreen[pixel] = bgra[offset + 2] | (bgra[offset + 1] << 16);
                weight[pixel] = alphaWeighted ? Math.Max(1, (int)bgra[offset + 3]) : 255;
            }
            RedGreen0 = Vector256.Create<int>(redGreen[..8]).AsInt16();
            RedGreen1 = Vector256.Create<int>(redGreen[8..]).AsInt16();
            Blue0 = Vector256.Create<int>(blue[..8]).AsInt16();
            Blue1 = Vector256.Create<int>(blue[8..]).AsInt16();
            Weight0 = Vector256.Create<int>(weight[..8]);
            Weight1 = Vector256.Create<int>(weight[8..]);
        }
    }

    // Both scorers must agree: the evaluators directly on random blocks (with ties, flat
    // blocks and both weightings) and random endpoints, with and without a bound, then
    // whole BC1/BC3 levels encoded through each path.
    internal static void ColorScorerSelfTest()
    {
        var random = new Random(8044);
        var bgra = new byte[64];
        for (var trial = 0; trial < 20_000; ++trial)
        {
            var levels = trial % 3 == 0 ? 4 : 256;
            for (var index = 0; index < bgra.Length; ++index)
            {
                bgra[index] = (byte)(random.Next(levels) * (255 / (levels - 1)));
            }
            var alphaWeighted = trial % 2 == 0;
            var color0 = (ushort)random.Next(65536);
            var color1 = (ushort)random.Next(65536);
            var expected = EvaluateColorEndpoints(bgra, color0, color1, alphaWeighted);
            var bound = expected.Error / 2;
            var expectedRejected = EvaluateColorEndpoints(bgra, color0, color1, alphaWeighted, bound).Error > bound;
            var previous = UseVectorScorer;
            UseVectorScorer = Avx2.IsSupported;   // else the scalar path checks itself
            try
            {
                var block = new ColorBlock(bgra, alphaWeighted);
                if (EvaluateColorEndpoints(block, color0, color1) != expected ||
                    EvaluateColorEndpoints(block, color0, color1, bound).Error > bound != expectedRejected)
                {
                    throw new InvalidOperationException($"vector BC scorer differs at trial {trial}");
                }
            }
            finally
            {
                UseVectorScorer = previous;
            }
        }

        for (var code = 0; code < 255; ++code)
        {
            var middle = (SrgbToLinear[code] + SrgbToLinear[code + 1]) / 2;
            if (EncodeLinear(SrgbToLinear[code], sRgb: true) != code ||
                EncodeLinear(middle, sRgb: true) != code || EncodeLinear(middle + 1, sRgb: true) != code + 1)
            {
                throw new InvalidOperationException($"sRGB rounding differs at code {code}");
            }
        }
        if (EncodeLinear(LinearScale, sRgb: true) != 255)
        {
            throw new InvalidOperationException("sRGB rounding differs at white");
        }
        foreach (var (alphas, sRgb, weightAlpha) in new[] { (1, true, true), (2, true, true), (256, true, true),
            (256, false, true), (256, false, false) })
        {
            var source = new byte[34 * 18 * 4];
            random.NextBytes(source);
            for (var offset = 3; offset < source.Length; offset += 4)
            {
                source[offset] = (byte)(255 - random.Next(alphas) * 255 / Math.Max(1, alphas - 1));
            }
            var level = new MipLevel(34, 18, source);
            var boxes = new byte[17 * 9 * 4];
            DownsampleBoxes(level, 17, 9, boxes, sRgb, weightAlpha);
            if (!Downsample(level, sRgb, weightAlpha).Bgra8.AsSpan().SequenceEqual(boxes))
            {
                throw new InvalidOperationException("the 2x2 downsample differs from the box filter");
            }
        }
        // Each transparent pixel takes the nearest visible color: up before left before right before down.
        byte[] bleeding = [0, 0, 0, 0,  1, 2, 3, 9,  0, 0, 0, 0,  0, 0, 0, 0,  7, 7, 7, 0,  4, 5, 6, 8];
        BleedTransparentRgb(3, 2, bleeding);
        if (!bleeding.AsSpan().SequenceEqual(
            (byte[])[1, 2, 3, 0,  1, 2, 3, 9,  1, 2, 3, 0,  1, 2, 3, 0,  1, 2, 3, 0,  4, 5, 6, 8]))
        {
            throw new InvalidOperationException("transparent texels take another color than the nearest");
        }

        var texture = new byte[64 * 64 * 4];
        random.NextBytes(texture);
        for (var pixel = 0; pixel < 64 * 64 / 2; ++pixel)
        {
            // Smooth half, so the search runs its refinement as well as its seeds.
            texture.AsSpan(pixel * 4, 3).Fill((byte)(pixel % 256));
        }
        // Repeated blocks, so the block cache below has hits within a level as well as across.
        texture.AsSpan(0, 64 * 4 * 8).CopyTo(texture.AsSpan(64 * 4 * 8, 64 * 4 * 8));
        foreach (var format in new[] { RuntimeTexturePixelFormat.Bc1, RuntimeTexturePixelFormat.Bc3 })
        {
            var previous = UseVectorScorer;
            var previousCache = UseColorBlockCache;
            try
            {
                UseColorBlockCache = false;
                UseVectorScorer = false;
                var scalar = EncodeLevel(new MipLevel(64, 64, texture), format);
                UseVectorScorer = Avx2.IsSupported;   // else the scalar path checks itself
                var vector = EncodeLevel(new MipLevel(64, 64, texture), format);
                if (!scalar.AsSpan().SequenceEqual(vector))
                {
                    throw new InvalidOperationException($"vector and scalar {format} encodes differ");
                }
                // The block cache returns what the search would: cold, then warm.
                UseColorBlockCache = true;
                ColorBlockCache?.Clear();
                foreach (var pass in new[] { "cold", "warm" })
                {
                    if (!EncodeLevel(new MipLevel(64, 64, texture), format).AsSpan().SequenceEqual(vector))
                    {
                        throw new InvalidOperationException($"{format} encode differs with the block cache {pass}");
                    }
                }
            }
            finally
            {
                UseVectorScorer = previous;
                UseColorBlockCache = previousCache;
            }
        }
    }

    private static readonly Vector256<int> SelectorPlaces =
        Vector256.Create(1, 4, 16, 64, 256, 1024, 4096, 16384);

    private static (long Error, uint Selectors) EvaluateColorEndpoints(
        in ColorBlock block, ushort color0, ushort color1, long errorBound = long.MaxValue) =>
        UseVectorScorer
            ? VectorEvaluate(block, color0, color1, errorBound)
            : EvaluateColorEndpoints(block.Bgra, color0, color1, block.AlphaWeighted, errorBound);

    // The vector form of the scalar evaluator below, with the same result: the lowest
    // palette index wins a distance tie, the error is exact unless it passes errorBound,
    // and a candidate past the bound is rejected by the caller either way.
    private static (long Error, uint Selectors) VectorEvaluate(
        in ColorBlock block, ushort color0, ushort color1, long errorBound)
    {
        var palette = new VectorPalette(color0, color1);
        var error = VectorError(block, palette, errorBound);
        return (error, error > errorBound ? 0 : VectorSelectors(block, palette));
    }

    // The four colors of a block, laid out like ColorBlock's pixels.
    private readonly ref struct VectorPalette
    {
        public readonly Vector256<short> RedGreen0, RedGreen1, RedGreen2, RedGreen3;
        public readonly Vector256<short> Blue0, Blue1, Blue2, Blue3;

        public VectorPalette(ushort color0, ushort color1)
        {
            Span<byte> first = stackalloc byte[3];
            Span<byte> second = stackalloc byte[3];
            UnpackRgb565(color0, first);
            UnpackRgb565(color1, second);
            RedGreen0 = Vector256.Create(first[0] | (first[1] << 16)).AsInt16();
            RedGreen1 = Vector256.Create(second[0] | (second[1] << 16)).AsInt16();
            RedGreen2 = Vector256.Create((2 * first[0] + second[0]) / 3 |
                (((2 * first[1] + second[1]) / 3) << 16)).AsInt16();
            RedGreen3 = Vector256.Create((first[0] + 2 * second[0]) / 3 |
                (((first[1] + 2 * second[1]) / 3) << 16)).AsInt16();
            Blue0 = Vector256.Create((int)first[2]).AsInt16();
            Blue1 = Vector256.Create((int)second[2]).AsInt16();
            Blue2 = Vector256.Create((2 * first[2] + second[2]) / 3).AsInt16();
            Blue3 = Vector256.Create((first[2] + 2 * second[2]) / 3).AsInt16();
        }
    }

    private static Vector256<int> Distance(Vector256<short> redGreen, Vector256<short> blue,
        Vector256<short> paletteRedGreen, Vector256<short> paletteBlue)
    {
        var redGreenDelta = Avx2.Subtract(redGreen, paletteRedGreen);
        var blueDelta = Avx2.Subtract(blue, paletteBlue);
        return Avx2.Add(Avx2.MultiplyAddAdjacent(redGreenDelta, redGreenDelta),
            Avx2.MultiplyAddAdjacent(blueDelta, blueDelta));
    }

    private static long VectorError(in ColorBlock block, in VectorPalette palette, long errorBound)
    {
        long error = HalfError(palette, block.RedGreen0, block.Blue0, block.Weight0);
        return error > errorBound ? error
            : error + HalfError(palette, block.RedGreen1, block.Blue1, block.Weight1);
    }

    private static int HalfError(in VectorPalette palette,
        Vector256<short> redGreen, Vector256<short> blue, Vector256<int> weight)
    {
        var nearest = Avx2.Min(
            Avx2.Min(Distance(redGreen, blue, palette.RedGreen0, palette.Blue0),
                Distance(redGreen, blue, palette.RedGreen1, palette.Blue1)),
            Avx2.Min(Distance(redGreen, blue, palette.RedGreen2, palette.Blue2),
                Distance(redGreen, blue, palette.RedGreen3, palette.Blue3)));
        // Per lane at most 3 * 255^2 * 255, so eight lanes stay inside int32.
        return Vector256.Sum(nearest * weight);
    }

    private static uint VectorSelectors(in ColorBlock block, in VectorPalette palette) =>
        HalfSelectors(palette, block.RedGreen0, block.Blue0) |
        (HalfSelectors(palette, block.RedGreen1, block.Blue1) << 16);

    private static uint HalfSelectors(in VectorPalette palette, Vector256<short> redGreen, Vector256<short> blue)
    {
        var bestDistance = Distance(redGreen, blue, palette.RedGreen0, palette.Blue0);
        var bestIndex = Vector256<int>.Zero;
        Closer(Distance(redGreen, blue, palette.RedGreen1, palette.Blue1), 1, ref bestDistance, ref bestIndex);
        Closer(Distance(redGreen, blue, palette.RedGreen2, palette.Blue2), 2, ref bestDistance, ref bestIndex);
        Closer(Distance(redGreen, blue, palette.RedGreen3, palette.Blue3), 3, ref bestDistance, ref bestIndex);
        return (uint)Vector256.Sum(bestIndex * SelectorPlaces);
    }

    private static void Closer(Vector256<int> distance, int index,
        ref Vector256<int> bestDistance, ref Vector256<int> bestIndex)
    {
        var closer = Vector256.LessThan(distance, bestDistance);
        bestDistance = Vector256.ConditionalSelect(closer, distance, bestDistance);
        bestIndex = Vector256.ConditionalSelect(closer, Vector256.Create(index), bestIndex);
    }

    // Stops early once the running error passes errorBound: the error only grows, so
    // the caller rejects such a candidate whatever the remaining pixels add.
    private static (long Error, uint Selectors) EvaluateColorEndpoints(
        ReadOnlySpan<byte> bgra, ushort color0, ushort color1, bool alphaWeighted,
        long errorBound = long.MaxValue)
    {
        Span<byte> palette = stackalloc byte[12];
        UnpackRgb565(color0, palette[0..3]);
        UnpackRgb565(color1, palette[3..6]);
        for (var channel = 0; channel < 3; ++channel)
        {
            palette[6 + channel] = (byte)((2 * palette[channel] + palette[3 + channel]) / 3);
            palette[9 + channel] = (byte)((palette[channel] + 2 * palette[3 + channel]) / 3);
        }
        long total = 0;
        uint selectors = 0;
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var sourceOffset = pixel * 4;
            var bestIndex = 0;
            var bestDistance = int.MaxValue;
            for (var index = 0; index < 4; ++index)
            {
                var paletteOffset = index * 3;
                var red = bgra[sourceOffset + 2] - palette[paletteOffset];
                var green = bgra[sourceOffset + 1] - palette[paletteOffset + 1];
                var blue = bgra[sourceOffset] - palette[paletteOffset + 2];
                var distance = red * red + green * green + blue * blue;
                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    bestIndex = index;
                }
            }
            total += (long)bestDistance *
                (alphaWeighted ? Math.Max(1, (int)bgra[sourceOffset + 3]) : 255);
            selectors |= (uint)bestIndex << (pixel * 2);
            if (total > errorBound)
            {
                return (total, selectors);
            }
        }
        return (total, selectors);
    }

    private static bool TryColorEndpoints(
        in ColorBlock block, ushort color0, ushort color1, bool alphaWeighted,
        ref ushort bestColor0, ref ushort bestColor1, ref uint bestSelectors, ref long bestError)
    {
        NormalizeColorEndpoints(ref color0, ref color1);
        // An equal error wins only with the smaller span, then the lower colors.
        var span = color0 - color1;
        var bestSpan = bestColor0 - bestColor1;
        var winsTie = span < bestSpan || (span == bestSpan &&
            (color0 < bestColor0 || (color0 == bestColor0 && color1 < bestColor1)));
        if (bestError == 0 && !winsTie)
        {
            return false;
        }
        long error;
        uint selectors;
        if (UseVectorScorer)
        {
            var palette = new VectorPalette(color0, color1);
            error = VectorError(block, palette, bestError);
            if (error > bestError || (error == bestError && !winsTie))
            {
                return false;
            }
            selectors = VectorSelectors(block, palette);
        }
        else
        {
            (error, selectors) = EvaluateColorEndpoints(
                block.Bgra, color0, color1, block.AlphaWeighted, bestError);
            if (error > bestError || (error == bestError && !winsTie))
            {
                return false;
            }
        }
        bestColor0 = color0;
        bestColor1 = color1;
        bestSelectors = selectors;
        bestError = error;
        return true;
    }

    private static void NormalizeColorEndpoints(ref ushort color0, ref ushort color1)
    {
        if (color0 < color1)
        {
            (color0, color1) = (color1, color0);
        }
        if (color0 == color1)
        {
            if (color0 < ushort.MaxValue) ++color0;
            else --color1;
        }
    }

    private static int DivideRounded(long numerator, long denominator)
    {
        var sign = numerator < 0 ? -1 : 1;
        var magnitude = Math.Abs(numerator);
        return checked((int)(sign * ((magnitude + denominator / 2) / denominator)));
    }

    // Writes the RGB565 colors one step from color into output; returns how many.
    private static int ColorNeighbors(ushort color, Span<ushort> output)
    {
        var red = (color >> 11) & 31;
        var green = (color >> 5) & 63;
        var blue = color & 31;
        var count = 0;
        if (red > 0) output[count++] = (ushort)(color - (1 << 11));
        if (red < 31) output[count++] = (ushort)(color + (1 << 11));
        if (green > 0) output[count++] = (ushort)(color - (1 << 5));
        if (green < 63) output[count++] = (ushort)(color + (1 << 5));
        if (blue > 0) output[count++] = (ushort)(color - 1);
        if (blue < 31) output[count++] = (ushort)(color + 1);
        return count;
    }

    private static (ushort Color0, ushort Color1) PrincipalAxisEndpoints(
        ReadOnlySpan<byte> bgra, bool alphaWeighted)
    {
        long sumR = 0;
        long sumG = 0;
        long sumB = 0;
        long totalWeight = 0;
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var weight = alphaWeighted ? Math.Max(1, (int)bgra[pixel * 4 + 3]) : 255;
            sumB += bgra[pixel * 4] * weight;
            sumG += bgra[pixel * 4 + 1] * weight;
            sumR += bgra[pixel * 4 + 2] * weight;
            totalWeight += weight;
        }
        if (totalWeight == 0)
        {
            return (0, 0);
        }
        long rr = 0; long rg = 0; long rb = 0;
        long gg = 0; long gb = 0; long bb = 0;
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var weight = alphaWeighted ? Math.Max(1, (int)bgra[pixel * 4 + 3]) : 255;
            var red = bgra[pixel * 4 + 2];
            var green = bgra[pixel * 4 + 1];
            var blue = bgra[pixel * 4];
            rr += weight * red * red; rg += weight * red * green; rb += weight * red * blue;
            gg += weight * green * green; gb += weight * green * blue; bb += weight * blue * blue;
        }
        rr = totalWeight * rr - sumR * sumR;
        rg = totalWeight * rg - sumR * sumG;
        rb = totalWeight * rb - sumR * sumB;
        gg = totalWeight * gg - sumG * sumG;
        gb = totalWeight * gb - sumG * sumB;
        bb = totalWeight * bb - sumB * sumB;
        long axisR = 1 << 20;
        long axisG = 1 << 20;
        long axisB = 1 << 20;
        for (var iteration = 0; iteration < 8; ++iteration)
        {
            var nextR = rr * axisR + rg * axisG + rb * axisB;
            var nextG = rg * axisR + gg * axisG + gb * axisB;
            var nextB = rb * axisR + gb * axisG + bb * axisB;
            var scale = Math.Max(Math.Abs(nextR), Math.Max(Math.Abs(nextG), Math.Abs(nextB)));
            if (scale == 0)
            {
                break;
            }
            nextR = AxisShare(nextR, scale);
            nextG = AxisShare(nextG, scale);
            nextB = AxisShare(nextB, scale);
            if (nextR == axisR && nextG == axisG && nextB == axisB)
            {
                break;   // settled: another round gives the same axis
            }
            (axisR, axisG, axisB) = (nextR, nextG, nextB);
        }
        var minimumProjection = long.MaxValue;
        var maximumProjection = long.MinValue;
        var minimumOffset = 0;
        var maximumOffset = 0;
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var offset = pixel * 4;
            var projection = (bgra[offset + 2] * totalWeight - sumR) * axisR +
                             (bgra[offset + 1] * totalWeight - sumG) * axisG +
                             (bgra[offset] * totalWeight - sumB) * axisB;
            if (projection < minimumProjection)
            {
                minimumProjection = projection;
                minimumOffset = offset;
            }
            if (projection > maximumProjection)
            {
                maximumProjection = projection;
                maximumOffset = offset;
            }
        }
        return (
            PackRgb565(bgra[maximumOffset + 2], bgra[maximumOffset + 1], bgra[maximumOffset]),
            PackRgb565(bgra[minimumOffset + 2], bgra[minimumOffset + 1], bgra[minimumOffset]));
    }

    // value * 2^20 / scale, rounded toward zero, for |value| <= scale < 2^62: a floating-point estimate that
    // is off by one at most, corrected by its remainder. The product may wrap; the remainder cannot.
    private static long AxisShare(long value, long scale)
    {
        var magnitude = Math.Abs(value);
        var share = (long)((double)magnitude * (1 << 20) / scale);
        var remainder = unchecked((magnitude << 20) - share * scale);
        if (remainder < 0) --share;
        else if (remainder >= scale) ++share;
        return value < 0 ? -share : share;
    }

    private static void EncodeAlphaBlock(ReadOnlySpan<byte> bgra, Span<byte> output)
    {
        byte minimum = 255, maximum = 0;
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            minimum = Math.Min(minimum, bgra[pixel * 4 + 3]);
            maximum = Math.Max(maximum, bgra[pixel * 4 + 3]);
        }
        output[0] = maximum;
        output[1] = minimum;
        if (minimum == maximum)
        {
            output.Slice(2, 6).Clear();   // every palette entry is this alpha, and the first one wins
            return;
        }
        Span<byte> palette = stackalloc byte[8];
        palette[0] = maximum;
        palette[1] = minimum;
        for (var index = 2; index < 8; ++index)
        {
            palette[index] = (byte)(((8 - index) * maximum + (index - 1) * minimum) / 7);
        }

        ulong selectors = 0;
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var alpha = bgra[pixel * 4 + 3];
            var bestIndex = 0;
            var bestDistance = int.MaxValue;
            for (var index = 0; index < 8; ++index)
            {
                var distance = Math.Abs(alpha - palette[index]);
                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    bestIndex = index;
                }
            }
            selectors |= (ulong)bestIndex << (pixel * 3);
        }
        for (var index = 0; index < 6; ++index)
        {
            output[2 + index] = (byte)(selectors >> (index * 8));
        }
    }

    private static ushort PackRgb565(byte red, byte green, byte blue) =>
        (ushort)(((red * 31 + 127) / 255 << 11) |
                 ((green * 63 + 127) / 255 << 5) |
                 ((blue * 31 + 127) / 255));

    private static void UnpackRgb565(ushort value, Span<byte> rgb)
    {
        var red = (value >> 11) & 31;
        var green = (value >> 5) & 63;
        var blue = value & 31;
        rgb[0] = (byte)((red << 3) | (red >> 2));
        rgb[1] = (byte)((green << 2) | (green >> 4));
        rgb[2] = (byte)((blue << 3) | (blue >> 2));
    }
}
