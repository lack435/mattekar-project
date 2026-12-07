using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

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
        return new MipLevel(width, height, output);
    }

    private static int Linear(byte value, bool sRgb) =>
        sRgb ? SrgbToLinear[value] : (int)((long)value * LinearScale / 255);

    private static byte EncodeLinear(long value, bool sRgb)
    {
        value = Math.Clamp(value, 0, LinearScale);
        if (!sRgb)
        {
            return (byte)((value * 255 + LinearScale / 2) / LinearScale);
        }
        var low = 0;
        var high = 255;
        while (low < high)
        {
            var middle = (low + high) / 2;
            if (SrgbToLinear[middle] < value) low = middle + 1;
            else high = middle;
        }
        if (low > 0 && value - SrgbToLinear[low - 1] <= SrgbToLinear[low] - value) --low;
        return (byte)low;
    }

    private static void BleedTransparentRgb(int width, int height, byte[] bgra8)
    {
        var pixelCount = checked(width * height);
        var nearest = Enumerable.Repeat(-1, pixelCount).ToArray();
        var queue = new Queue<int>(pixelCount);
        for (var pixel = 0; pixel < pixelCount; ++pixel)
        {
            if (bgra8[pixel * 4 + 3] == 0) continue;
            nearest[pixel] = pixel;
            queue.Enqueue(pixel);
        }
        while (queue.Count != 0)
        {
            var pixel = queue.Dequeue();
            var x = pixel % width;
            var y = pixel / width;
            void Visit(int neighbor)
            {
                if (neighbor < 0 || nearest[neighbor] >= 0) return;
                nearest[neighbor] = nearest[pixel];
                queue.Enqueue(neighbor);
            }
            Visit(y > 0 ? pixel - width : -1);
            Visit(x > 0 ? pixel - 1 : -1);
            Visit(x + 1 < width ? pixel + 1 : -1);
            Visit(y + 1 < height ? pixel + width : -1);
        }
        for (var pixel = 0; pixel < pixelCount; ++pixel)
        {
            if (bgra8[pixel * 4 + 3] != 0 || nearest[pixel] < 0) continue;
            bgra8.AsSpan(nearest[pixel] * 4, 3).CopyTo(bgra8.AsSpan(pixel * 4, 3));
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

    private static void EncodeColorBlock(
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
        var (bestError, bestSelectors) = EvaluateColorEndpoints(
            bgra, bestColor0, bestColor1, alphaWeighted);

        // A covariance-axis seed handles blocks whose color range is diagonal rather
        // than aligned with the RGB bounding box. A small coordinate descent in RGB565
        // space then captures most of the quality of a much more expensive cluster fit.
        var (axisColor0, axisColor1) = PrincipalAxisEndpoints(bgra, alphaWeighted);
        TryColorEndpoints(bgra, axisColor0, axisColor1, alphaWeighted,
            ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError);
        for (var iteration = 0; iteration < 8; ++iteration)
        {
            if (!RefineColorEndpoints(bgra, alphaWeighted,
                ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError))
            {
                break;
            }
        }
        for (var iteration = 0; iteration < 8; ++iteration)
        {
            var improved = false;
            foreach (var candidate0 in ColorNeighbors(bestColor0))
            {
                improved |= TryColorEndpoints(bgra, candidate0, bestColor1, alphaWeighted,
                    ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError);
            }
            foreach (var candidate1 in ColorNeighbors(bestColor1))
            {
                improved |= TryColorEndpoints(bgra, bestColor0, candidate1, alphaWeighted,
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
        ReadOnlySpan<byte> bgra, bool alphaWeighted,
        ref ushort bestColor0, ref ushort bestColor1, ref uint bestSelectors, ref long bestError)
    {
        long aa = 0;
        long ab = 0;
        long bb = 0;
        Span<long> at = stackalloc long[3];
        Span<long> bt = stackalloc long[3];
        ReadOnlySpan<int> endpoint0Weights = [3, 0, 2, 1];
        ReadOnlySpan<int> endpoint1Weights = [0, 3, 1, 2];
        for (var pixel = 0; pixel < 16; ++pixel)
        {
            var offset = pixel * 4;
            var weight = alphaWeighted ? Math.Max(1, (int)bgra[offset + 3]) : 255;
            var selector = (int)((bestSelectors >> (pixel * 2)) & 3);
            var a = endpoint0Weights[selector];
            var b = endpoint1Weights[selector];
            aa += weight * a * a;
            ab += weight * a * b;
            bb += weight * b * b;
            for (var channel = 0; channel < 3; ++channel)
            {
                var target = bgra[offset + 2 - channel] * 3;
                at[channel] += weight * a * target;
                bt[channel] += weight * b * target;
            }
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
        return TryColorEndpoints(bgra,
            PackRgb565(endpoint0[0], endpoint0[1], endpoint0[2]),
            PackRgb565(endpoint1[0], endpoint1[1], endpoint1[2]),
            alphaWeighted, ref bestColor0, ref bestColor1, ref bestSelectors, ref bestError);
    }

    private static (long Error, uint Selectors) EvaluateColorEndpoints(
        ReadOnlySpan<byte> bgra, ushort color0, ushort color1, bool alphaWeighted)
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
        }
        return (total, selectors);
    }

    private static bool TryColorEndpoints(
        ReadOnlySpan<byte> bgra, ushort color0, ushort color1, bool alphaWeighted,
        ref ushort bestColor0, ref ushort bestColor1, ref uint bestSelectors, ref long bestError)
    {
        NormalizeColorEndpoints(ref color0, ref color1);
        var (error, selectors) = EvaluateColorEndpoints(bgra, color0, color1, alphaWeighted);
        var span = color0 - color1;
        var bestSpan = bestColor0 - bestColor1;
        if (error > bestError || (error == bestError &&
            (span > bestSpan || (span == bestSpan &&
             (color0 > bestColor0 || (color0 == bestColor0 && color1 >= bestColor1))))))
        {
            return false;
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

    private static IEnumerable<ushort> ColorNeighbors(ushort color)
    {
        var red = (color >> 11) & 31;
        var green = (color >> 5) & 63;
        var blue = color & 31;
        if (red > 0) yield return (ushort)(color - (1 << 11));
        if (red < 31) yield return (ushort)(color + (1 << 11));
        if (green > 0) yield return (ushort)(color - (1 << 5));
        if (green < 63) yield return (ushort)(color + (1 << 5));
        if (blue > 0) yield return (ushort)(color - 1);
        if (blue < 31) yield return (ushort)(color + 1);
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
            axisR = (long)((Int128)nextR * (1 << 20) / scale);
            axisG = (long)((Int128)nextG * (1 << 20) / scale);
            axisB = (long)((Int128)nextB * (1 << 20) / scale);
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
