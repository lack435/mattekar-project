using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

namespace DatPipe.Dat;

/// <summary>
/// Turns a <see cref="RenderSurface"/> into a 32-bit ARGB bitmap (issue #3982). Channel layouts are
/// retail's PixelFormatDesc_SetFormat (0x43D290) masks applied to little-endian pixel words; indexed
/// texels take the palette colour verbatim (ImgTex_CopyIntoData 0x53F9C0); DXT blocks follow the
/// public S3TC block format; raw JPEG is decoded by GDI+.
/// </summary>
internal static class ImageDecode
{
    /// <summary>The image as a Format32bppArgb bitmap, an indexed one drawn with its default palette
    /// (or <paramref name="palette"/>). The caller owns the bitmap.</summary>
    public static Bitmap ToBitmap(RenderSurface image, DatPalette? palette = null)
    {
        if (image.Format == PixelFormatId.PFID_CUSTOM_RAW_JPEG)
        {
            using var stream = new MemoryStream(image.SourceData);
            using var decoded = Image.FromStream(stream);
            return new Bitmap(decoded);
        }
        var argb = ToArgb(image, palette);
        return ArgbBitmap(image.Width, image.Height, argb);
    }

    /// <summary>Write the image beside other exported textures: <c>{Id:X8}.jpg</c> with the source
    /// bytes for raw JPEG, else <c>{Id:X8}.png</c>. Returns the written path.</summary>
    public static string Export(RenderSurface image, string directory)
    {
        Directory.CreateDirectory(directory);
        if (image.Format == PixelFormatId.PFID_CUSTOM_RAW_JPEG)
        {
            var jpeg = Path.Combine(directory, $"{image.Id:X8}.jpg");
            File.WriteAllBytes(jpeg, image.SourceData);
            return jpeg;
        }
        var png = Path.Combine(directory, $"{image.Id:X8}.png");
        using var bitmap = ToBitmap(image);
        bitmap.Save(png, ImageFormat.Png);
        return png;
    }

    /// <summary>Pixels as 0xAARRGGBB, row-major, top row first.</summary>
    public static uint[] ToArgb(RenderSurface image, DatPalette? palette = null)
    {
        var width = image.Width;
        var height = image.Height;
        if (width <= 0 || height <= 0)
        {
            throw new InvalidDataException($"texture 0x{image.Id:X8} has no extent ({width}x{height})");
        }
        var count = checked(width * height);
        var data = image.SourceData;
        var output = new uint[count];
        switch (image.Format)
        {
            case PixelFormatId.PFID_A8R8G8B8:
                Require(image, count * 4);
                for (var pixel = 0; pixel < count; ++pixel)
                {
                    output[pixel] = BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(pixel * 4));
                }
                break;
            case PixelFormatId.PFID_X8R8G8B8:
                Require(image, count * 4);
                for (var pixel = 0; pixel < count; ++pixel)
                {
                    output[pixel] = 0xFF000000 | BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(pixel * 4));
                }
                break;
            case PixelFormatId.PFID_R8G8B8:
                Require(image, count * 3);
                for (var pixel = 0; pixel < count; ++pixel)
                {
                    var at = pixel * 3;
                    output[pixel] = 0xFF000000 | (uint)data[at + 2] << 16 | (uint)data[at + 1] << 8 | data[at];
                }
                break;
            case PixelFormatId.PFID_CUSTOM_LSCAPE_R8G8B8:
                // Landscape textures store red first in memory (unlike PFID_R8G8B8's B,G,R).
                Require(image, count * 3);
                for (var pixel = 0; pixel < count; ++pixel)
                {
                    var at = pixel * 3;
                    output[pixel] = 0xFF000000 | (uint)data[at] << 16 | (uint)data[at + 1] << 8 | data[at + 2];
                }
                break;
            case PixelFormatId.PFID_R5G6B5:
                Require(image, count * 2);
                for (var pixel = 0; pixel < count; ++pixel)
                {
                    var packed = BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(pixel * 2));
                    int red = (packed >> 11) & 31, green = (packed >> 5) & 63, blue = packed & 31;
                    output[pixel] = Argb(255, (red << 3) | (red >> 2), (green << 2) | (green >> 4),
                        (blue << 3) | (blue >> 2));
                }
                break;
            case PixelFormatId.PFID_A4R4G4B4:
                Require(image, count * 2);
                for (var pixel = 0; pixel < count; ++pixel)
                {
                    var packed = BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(pixel * 2));
                    output[pixel] = Argb(((packed >> 12) & 15) * 17, ((packed >> 8) & 15) * 17,
                        ((packed >> 4) & 15) * 17, (packed & 15) * 17);
                }
                break;
            case PixelFormatId.PFID_A8:
            case PixelFormatId.PFID_CUSTOM_LSCAPE_ALPHA:
                // A one-channel mask shown as an opaque grey ramp (consumers that want the mask as
                // alpha read SourceData directly).
                Require(image, count);
                for (var pixel = 0; pixel < count; ++pixel)
                {
                    output[pixel] = Argb(255, data[pixel], data[pixel], data[pixel]);
                }
                break;
            case PixelFormatId.PFID_P8:
            case PixelFormatId.PFID_INDEX16:
            {
                var colors = (palette ?? DefaultPalette(image)).Colors;
                var wide = image.Format == PixelFormatId.PFID_INDEX16;
                Require(image, count * (wide ? 2 : 1));
                for (var pixel = 0; pixel < count; ++pixel)
                {
                    int index = wide ? BinaryPrimitives.ReadUInt16LittleEndian(data.AsSpan(pixel * 2)) : data[pixel];
                    if (index >= colors.Count)
                    {
                        throw new InvalidDataException(
                            $"texture 0x{image.Id:X8} indexes colour {index} of a {colors.Count}-colour palette");
                    }
                    output[pixel] = colors[index];
                }
                break;
            }
            case PixelFormatId.PFID_DXT1:
            case PixelFormatId.PFID_DXT3:
            case PixelFormatId.PFID_DXT5:
                DecodeBlocks(image, output);
                break;
            default:
                throw new InvalidDataException($"texture 0x{image.Id:X8} uses unsupported format {image.Format}");
        }
        return output;
    }

    private static DatPalette DefaultPalette(RenderSurface image)
    {
        var id = image.DefaultPaletteId ?? 0;
        if ((id >> 24) != 0x04 || !Dats.Portal.Contains(id))
        {
            throw new InvalidDataException($"texture 0x{image.Id:X8} references missing palette 0x{id:X8}");
        }
        return Dats.Portal.Get<DatPalette>(id);
    }

    private static void Require(RenderSurface image, int bytes)
    {
        if (image.SourceData.Length < bytes)
        {
            throw new InvalidDataException(
                $"texture 0x{image.Id:X8} has {image.SourceData.Length} bytes; {image.Format} needs {bytes}");
        }
    }

    private static void DecodeBlocks(RenderSurface image, uint[] output)
    {
        var width = image.Width;
        var height = image.Height;
        var blockBytes = image.Format == PixelFormatId.PFID_DXT1 ? 8 : 16;
        var blocksWide = (width + 3) / 4;
        var blocksHigh = (height + 3) / 4;
        Require(image, blocksWide * blocksHigh * blockBytes);
        Span<uint> colors = stackalloc uint[4];
        Span<byte> alphas = stackalloc byte[8];
        var data = image.SourceData;
        for (var blockY = 0; blockY < blocksHigh; ++blockY)
        {
            for (var blockX = 0; blockX < blocksWide; ++blockX)
            {
                var block = data.AsSpan((blockY * blocksWide + blockX) * blockBytes, blockBytes);
                var colorBlock = blockBytes == 8 ? block : block[8..];
                var color0 = BinaryPrimitives.ReadUInt16LittleEndian(colorBlock);
                var color1 = BinaryPrimitives.ReadUInt16LittleEndian(colorBlock[2..]);
                var selectors = BinaryPrimitives.ReadUInt32LittleEndian(colorBlock[4..]);
                BlockPalette(color0, color1, image.Format == PixelFormatId.PFID_DXT1 && color0 <= color1, colors);
                if (image.Format == PixelFormatId.PFID_DXT5)
                {
                    AlphaPalette(block[0], block[1], alphas);
                }
                for (var texel = 0; texel < 16; ++texel)
                {
                    var x = blockX * 4 + (texel & 3);
                    var y = blockY * 4 + (texel >> 2);
                    if (x >= width || y >= height)
                    {
                        continue;
                    }
                    var color = colors[(int)(selectors >> (texel * 2)) & 3];
                    if (image.Format == PixelFormatId.PFID_DXT3)
                    {
                        var nibble = (block[texel >> 1] >> ((texel & 1) * 4)) & 0xF;
                        color = (color & 0x00FFFFFF) | (uint)(nibble * 17) << 24;
                    }
                    else if (image.Format == PixelFormatId.PFID_DXT5)
                    {
                        var bits = (int)(ReadUInt48(block[2..8]) >> (texel * 3)) & 7;
                        color = (color & 0x00FFFFFF) | (uint)alphas[bits] << 24;
                    }
                    output[y * width + x] = color;
                }
            }
        }
    }

    private static void BlockPalette(ushort color0, ushort color1, bool threeColor, Span<uint> colors)
    {
        Expand565(color0, out var r0, out var g0, out var b0);
        Expand565(color1, out var r1, out var g1, out var b1);
        colors[0] = Argb(255, r0, g0, b0);
        colors[1] = Argb(255, r1, g1, b1);
        if (threeColor)
        {
            colors[2] = Argb(255, (r0 + r1) / 2, (g0 + g1) / 2, (b0 + b1) / 2);
            colors[3] = 0;
        }
        else
        {
            colors[2] = Argb(255, (2 * r0 + r1) / 3, (2 * g0 + g1) / 3, (2 * b0 + b1) / 3);
            colors[3] = Argb(255, (r0 + 2 * r1) / 3, (g0 + 2 * g1) / 3, (b0 + 2 * b1) / 3);
        }
    }

    private static void AlphaPalette(byte alpha0, byte alpha1, Span<byte> alphas)
    {
        alphas[0] = alpha0;
        alphas[1] = alpha1;
        if (alpha0 > alpha1)
        {
            for (var step = 1; step < 7; ++step)
            {
                alphas[step + 1] = (byte)(((7 - step) * alpha0 + step * alpha1) / 7);
            }
        }
        else
        {
            for (var step = 1; step < 5; ++step)
            {
                alphas[step + 1] = (byte)(((5 - step) * alpha0 + step * alpha1) / 5);
            }
            alphas[6] = 0;
            alphas[7] = 255;
        }
    }

    private static void Expand565(ushort packed, out int red, out int green, out int blue)
    {
        var r = (packed >> 11) & 31;
        var g = (packed >> 5) & 63;
        var b = packed & 31;
        red = Expand5(r);
        green = Expand6(g);
        blue = Expand5(b);
    }

    // 5- and 6-bit channels widen to 8 bits by these fixed-point scales (x * 255/31 and x * 255/63
    // to within the rounding the exported textures have always had; fitted against the previous
    // decoder's output, issue #3982).
    private static int Expand5(int value) => (value * 263 + 16) >> 5;

    private static int Expand6(int value) => (value * 259 + 32) >> 6;

    private static ulong ReadUInt48(ReadOnlySpan<byte> bytes)
    {
        ulong value = 0;
        for (var index = 5; index >= 0; --index)
        {
            value = value << 8 | bytes[index];
        }
        return value;
    }

    private static uint Argb(int alpha, int red, int green, int blue) =>
        (uint)alpha << 24 | (uint)red << 16 | (uint)green << 8 | (uint)blue;

    private static Bitmap ArgbBitmap(int width, int height, uint[] argb)
    {
        var bitmap = new Bitmap(width, height, PixelFormat.Format32bppArgb);
        var data = bitmap.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.WriteOnly,
            PixelFormat.Format32bppArgb);
        try
        {
            // Format32bppArgb rows are little-endian 0xAARRGGBB words, so each row's bytes copy as-is.
            var rowBytes = new byte[width * 4];
            for (var row = 0; row < height; ++row)
            {
                MemoryMarshal.AsBytes(argb.AsSpan(row * width, width)).CopyTo(rowBytes);
                Marshal.Copy(rowBytes, 0, data.Scan0 + row * data.Stride, rowBytes.Length);
            }
        }
        finally
        {
            bitmap.UnlockBits(data);
        }
        return bitmap;
    }
}
