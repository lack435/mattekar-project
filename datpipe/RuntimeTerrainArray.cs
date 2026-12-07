using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

namespace DatPipe;

/// <summary>Editorless terrain texture-array payloads. Slice index is the terrain type byte
/// consumed by M_AcTerrainSplat; missing types (including generated road 0x20) reuse the
/// largest retail slice, which also sets the Classic array's normalized dimensions.
///
/// Classic (runtime-terrain-array.acta) is ACTA v1: mip 0 in BGRA8, the runtime builds the mips.
/// Restored (runtime-terrain-array-restored.acta, issue #1682) is ACTA v2: every retail type
/// restored by <see cref="TerrainRestoreRecipe"/> to <see cref="RestoredTarget"/>, stored as BC1
/// with its whole mip chain precomputed so the runtime only uploads it.</summary>
internal static class RuntimeTerrainArray
{
    private const int SliceCount = 0x21;
    internal const int RestoredTarget = 1024;
    internal const string RestoredFileName = "runtime-terrain-array-restored.acta";
    private const ushort RestoredVersion = 2;
    private const ushort RestoredHeaderBytes = 32;

    public static int Export(string outDir)
    {
        return WithRetailTypeTextures(outDir, sources =>
        {
            // Arrays require uniform slices. Prefer the largest retail source as the target so a
            // stray smaller type cannot downsample the whole terrain set; smaller slices upscale.
            var fallbackPath = sources.Values
                .Select(path =>
                {
                    using var image = new Bitmap(path);
                    return (Path: path, image.Width, image.Height);
                })
                .OrderByDescending(source => (long)source.Width * source.Height)
                .ThenBy(source => source.Path, StringComparer.Ordinal)
                .First().Path;
            using var fallback = new Bitmap(fallbackPath);
            var width = fallback.Width;
            var height = fallback.Height;
            if (width <= 0 || height <= 0 || width > 4096 || height > 4096)
                throw new InvalidDataException($"invalid terrain slice dimensions {width}x{height}");

            var path = Path.Combine(outDir, "runtime-terrain-array.acta");
            using var stream = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None);
            using var writer = new BinaryWriter(stream);
            writer.Write("ACTA"u8);
            writer.Write((ushort)1);
            writer.Write((ushort)24);
            writer.Write((uint)width);
            writer.Write((uint)height);
            writer.Write((uint)SliceCount);
            writer.Write((uint)1); // BGRA8
            for (var slice = 0; slice < SliceCount; ++slice)
                writer.Write(ReadBgra(sources.GetValueOrDefault(slice, fallbackPath), width, height));
            Console.WriteLine($"export-runtime-terrain-array: {sources.Count} retail types, " +
                              $"{SliceCount} {width}x{height} BGRA8 slices -> {path}");
            return 0;
        });
    }

    /// <summary>The Restored World Art terrain array, generated on the player's machine from
    /// their own DAT terrain textures (a DAT-derived Local artifact, never a Base input).</summary>
    public static int ExportRestored(string outDir)
    {
        return WithRetailTypeTextures(outDir, paths =>
        {
            var sources = new SortedDictionary<int, TypeSource>();
            foreach (var (type, png) in paths)
            {
                using var bitmap = new Bitmap(png);
                sources[type] = new TypeSource(
                    bitmap.Width, bitmap.Height, RuntimeTextureCodec.NormalizeBgra8(bitmap));
            }
            var payload = BuildRestored(sources, RestoredTarget);
            var path = Path.Combine(outDir, RestoredFileName);
            var temporary = path + ".tmp";
            File.WriteAllBytes(temporary, payload);
            File.Move(temporary, path, overwrite: true);
            Console.WriteLine($"export-runtime-terrain-array-restored: {sources.Count} retail types, " +
                              $"{SliceCount} {RestoredTarget}x{RestoredTarget} BC1 slices " +
                              $"({payload.Length} bytes) -> {path}");
            return 0;
        });
    }

    internal sealed record TypeSource(int Width, int Height, byte[] Bgra8);

    /// <summary>Restore every retail type and write the ACTA v2 payload: a 32-byte header
    /// (magic, version 2, header size, width, height, slices, format 2 = BC1, mip count,
    /// reserved 0), then each mip level with every slice in slice order. Missing types reuse the
    /// fallback type exactly as the Classic array does.</summary>
    internal static byte[] BuildRestored(IReadOnlyDictionary<int, TypeSource> sources, int target)
    {
        if (sources.Count == 0)
            throw new InvalidDataException("no retail terrain type textures decoded");
        if (sources.Keys.Any(type => type < 0 || type >= SliceCount))
            throw new InvalidDataException("terrain type is outside the array's slice range");
        var fallbackType = sources
            .OrderByDescending(source => (long)source.Value.Width * source.Value.Height)
            .ThenBy(source => source.Key)
            .First().Key;
        var types = sources.Keys.OrderBy(type => type).ToArray();
        var encoded = ParallelExport.Map(types, type =>
        {
            var source = sources[type];
            var restored = TerrainRestoreRecipe.Restore(
                source.Bgra8, source.Width, source.Height, target);
            return RuntimeTextureCodec.EncodeOpaqueMipChain(
                target, target, restored, RuntimeTexturePixelFormat.Bc1);
        });
        var byType = types.Zip(encoded).ToDictionary(pair => pair.First, pair => pair.Second);
        var mipCount = byType[fallbackType].Length;

        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream))
        {
            writer.Write("ACTA"u8);
            writer.Write(RestoredVersion);
            writer.Write(RestoredHeaderBytes);
            writer.Write((uint)target);
            writer.Write((uint)target);
            writer.Write((uint)SliceCount);
            writer.Write((uint)RuntimeTexturePixelFormat.Bc1);
            writer.Write((uint)mipCount);
            writer.Write(0u);
            for (var mip = 0; mip < mipCount; ++mip)
            {
                for (var slice = 0; slice < SliceCount; ++slice)
                    writer.Write(byType.GetValueOrDefault(slice, byType[fallbackType])[mip]);
            }
        }
        return stream.ToArray();
    }

    private static int WithRetailTypeTextures(string outDir, Func<Dictionary<int, string>, int> body)
    {
        Directory.CreateDirectory(outDir);
        var scratch = Path.Combine(outDir, $".terrain-array-{Guid.NewGuid():N}");
        Directory.CreateDirectory(scratch);
        try
        {
            new TerrainBaker().ExportTypeTextures(scratch);
            var sources = Directory.EnumerateFiles(scratch, "terrain_0x*.png")
                .ToDictionary(
                    path => Convert.ToInt32(Path.GetFileNameWithoutExtension(path)[10..], 16),
                    path => path);
            if (sources.Count == 0)
                throw new InvalidDataException("no retail terrain type textures decoded");
            return body(sources);
        }
        finally
        {
            if (Directory.Exists(scratch)) Directory.Delete(scratch, recursive: true);
        }
    }

    private static byte[] ReadBgra(string path, int width, int height)
    {
        using var source = new Bitmap(path);
        using var image = new Bitmap(width, height, PixelFormat.Format32bppArgb);
        using (var graphics = Graphics.FromImage(image))
        {
            graphics.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;
            graphics.DrawImage(source, 0, 0, width, height);
        }
        var rect = new Rectangle(0, 0, width, height);
        var bits = image.LockBits(rect, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
        try
        {
            var pixels = new byte[checked(width * height * 4)];
            for (var y = 0; y < height; ++y)
                Marshal.Copy(bits.Scan0 + y * bits.Stride, pixels, y * width * 4, width * 4);
            return pixels;
        }
        finally
        {
            image.UnlockBits(bits);
        }
    }

    /// <summary>runtime-terrain-array-self-test: the Restored recipe and ACTA v2 layout on
    /// synthetic tiles, without DATs.</summary>
    internal static int SelfTest()
    {
        const int size = 32;
        const int target = 64;

        // A flat tile stays exactly flat: the recipe invents no colour and no edge.
        var flat = Tile(size, (x, y) => (50, 100, 60));
        var restoredFlat = TerrainRestoreRecipe.Restore(flat, size, size, target);
        for (var pixel = 0; pixel < target * target; ++pixel)
        {
            if (restoredFlat[pixel * 4] != 60 || restoredFlat[pixel * 4 + 1] != 100 ||
                restoredFlat[pixel * 4 + 2] != 50 || restoredFlat[pixel * 4 + 3] != 255)
                return Fail("a flat terrain tile did not restore flat");
        }

        // No wrap seam: the material tiles the texture, so restoring a rolled source must equal
        // rolling the restored original, edges included. A sharp feature sits on the wrap edge,
        // where an edge-clamped resample or unsharp would break the equality.
        Func<int, int, (byte, byte, byte)> feature = (x, y) =>
            x < 3 ? ((byte, byte, byte))(220, 200, 180) :
            y is >= 10 and < 14 ? ((byte, byte, byte))(120, 90, 60) : ((byte, byte, byte))(40, 50, 45);
        const int shift = 10;
        var direct = TerrainRestoreRecipe.Restore(Tile(size, feature), size, size, target);
        var rolled = TerrainRestoreRecipe.Restore(
            Tile(size, (x, y) => feature((x - shift + size) % size, y)), size, size, target);
        var scale = target / size;
        for (var y = 0; y < target; ++y)
        {
            for (var x = 0; x < target; ++x)
            {
                var a = (y * target + x) * 4;
                var b = (y * target + (x + shift * scale) % target) * 4;
                if (!direct.AsSpan(a, 4).SequenceEqual(rolled.AsSpan(b, 4)))
                    return Fail($"restored terrain has a wrap seam at ({x},{y})");
            }
        }

        // Uniform slices, fallback reuse and determinism on the ACTA v2 payload: types 0x01 and
        // 0x05 exist (0x05 is larger, so it is the fallback every missing type reuses).
        var sources = new Dictionary<int, TypeSource>
        {
            [0x01] = new(size, size, Tile(size, feature)),
            [0x05] = new(size * 2, size * 2, Tile(size * 2, (x, y) => ((byte)(x * 3), (byte)(y * 3), 90))),
        };
        var first = BuildRestored(sources, target);
        var second = BuildRestored(sources, target);
        if (!first.AsSpan().SequenceEqual(second))
            return Fail("the Restored terrain array is not deterministic");
        if (!first.AsSpan(0, 4).SequenceEqual("ACTA"u8) ||
            BinaryPrimitives.ReadUInt16LittleEndian(first.AsSpan(4)) != RestoredVersion ||
            BinaryPrimitives.ReadUInt16LittleEndian(first.AsSpan(6)) != RestoredHeaderBytes ||
            BinaryPrimitives.ReadUInt32LittleEndian(first.AsSpan(8)) != target ||
            BinaryPrimitives.ReadUInt32LittleEndian(first.AsSpan(12)) != target ||
            BinaryPrimitives.ReadUInt32LittleEndian(first.AsSpan(16)) != SliceCount ||
            BinaryPrimitives.ReadUInt32LittleEndian(first.AsSpan(20)) != (uint)RuntimeTexturePixelFormat.Bc1 ||
            BinaryPrimitives.ReadUInt32LittleEndian(first.AsSpan(24)) != 7 ||
            BinaryPrimitives.ReadUInt32LittleEndian(first.AsSpan(28)) != 0)
            return Fail("the Restored terrain array header is wrong");
        var expectedBytes = RestoredHeaderBytes;
        var mipSliceBytes = new List<int>();
        for (var level = target; ; level = Math.Max(1, level / 2))
        {
            mipSliceBytes.Add(((level + 3) / 4) * ((level + 3) / 4) * 8);
            if (level == 1) break;
        }
        if (first.Length != expectedBytes + mipSliceBytes.Sum() * SliceCount)
            return Fail("the Restored terrain array slices are not uniform");
        var mip0 = mipSliceBytes[0];
        byte[] SliceMip0(int slice) => first.AsSpan(expectedBytes + slice * mip0, mip0).ToArray();
        if (!SliceMip0(0x00).SequenceEqual(SliceMip0(0x05)) || !SliceMip0(0x20).SequenceEqual(SliceMip0(0x05)))
            return Fail("a missing terrain type did not reuse the fallback slice");
        if (SliceMip0(0x01).SequenceEqual(SliceMip0(0x05)))
            return Fail("a present terrain type was replaced by the fallback slice");
        Console.WriteLine($"runtime-terrain-array-self-test: ok ({first.Length} byte ACTA v2 fixture)");
        return 0;
    }

    private static byte[] Tile(int size, Func<int, int, (byte R, byte G, byte B)> color)
    {
        var bgra = new byte[size * size * 4];
        for (var y = 0; y < size; ++y)
        {
            for (var x = 0; x < size; ++x)
            {
                var (r, g, b) = color(x, y);
                var offset = (y * size + x) * 4;
                bgra[offset] = b;
                bgra[offset + 1] = g;
                bgra[offset + 2] = r;
                bgra[offset + 3] = 255;
            }
        }
        return bgra;
    }

    private static int Fail(string message)
    {
        Console.Error.WriteLine($"runtime-terrain-array-self-test: FAIL: {message}");
        return 1;
    }
}
