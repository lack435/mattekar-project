namespace DatPipe;

/// <summary>
/// Restored World Art terrain recipe (issue #1682): the C# port of the reviewed
/// tools/world_art/restore_terrain_v1.py, so the player's datpipe can build the Restored
/// terrain array without Python image libraries. It is conservative resampling of one tiling
/// retail ground texture, not a remaster:
///
///   1. treat the source as a 3x3 wrap tiling (the material tiles it, so the resample must be
///      seamless -- an edge-clamped resize leaves a faint seam grid);
///   2. Lanczos-3 resize to the target, separable, horizontal pass first;
///   3. a fixed mild unsharp mask (radius 1.5, 60 percent, threshold 2) on the wrapped result,
///      then keep the centre tile.
///
/// The arithmetic follows Pillow's 8-bit resampler (Resample.c: 22-bit fixed-point weights,
/// uint8 intermediate between passes) and its UnsharpMask (a three-pass extended box blur), so
/// the result matches the Pillow recipe the Restored terrain was reviewed with. Only the centre
/// tile plus a small margin is computed: every output pixel reads its wrapped neighbours, which
/// is exactly what cropping the centre of the full 3x3 image gives. Deterministic: integer
/// pixel arithmetic, with the only floating point in the per-column filter weights.
/// </summary>
internal static class TerrainRestoreRecipe
{
    // Resampled pixels kept on each side of the centre tile. The unsharp blur reads six pixels
    // each way (three box passes of radius 1 plus the fractional far pixel), so its clamped
    // edge handling never reaches the tile that is kept.
    private const int Margin = 16;
    private const int PrecisionBits = 32 - 8 - 2;
    private const double LanczosSupport = 3.0;
    private const float UnsharpRadius = 1.5f;
    private const int UnsharpPercent = 60;
    private const int UnsharpThreshold = 2;
    private const int BlurPasses = 3;

    private sealed record Kernel(int[] First, int[] Count, int[] Weights, int Stride);

    /// <summary>Restore one opaque BGRA8 tile to a target x target BGRA8 tile (alpha 255).</summary>
    internal static byte[] Restore(ReadOnlySpan<byte> bgra, int width, int height, int target)
    {
        if (width <= 0 || height <= 0 || bgra.Length != checked(width * height * 4))
            throw new ArgumentException("terrain source dimensions and bytes are inconsistent");
        if (target <= 0)
            throw new ArgumentException("terrain restore target must be positive");

        var region = target + 2 * Margin;
        var columns = BuildKernel(width, target, region);
        var rows = BuildKernel(height, target, region);

        // Horizontal pass. Every row of the 3x3 tiling repeats a source row, so resample each
        // source row once over the kept columns.
        var horizontal = new byte[checked(height * region * 4)];
        for (var y = 0; y < height; ++y)
        {
            var sourceRow = bgra.Slice(y * width * 4, width * 4);
            for (var x = 0; x < region; ++x)
            {
                int blue = 1 << (PrecisionBits - 1), green = blue, red = blue;
                var weights = columns.Weights.AsSpan(x * columns.Stride, columns.Count[x]);
                for (var tap = 0; tap < weights.Length; ++tap)
                {
                    var offset = Wrap(columns.First[x] + tap, width) * 4;
                    blue += sourceRow[offset] * weights[tap];
                    green += sourceRow[offset + 1] * weights[tap];
                    red += sourceRow[offset + 2] * weights[tap];
                }
                var target4 = (y * region + x) * 4;
                horizontal[target4] = Clip8Fixed(blue);
                horizontal[target4 + 1] = Clip8Fixed(green);
                horizontal[target4 + 2] = Clip8Fixed(red);
                horizontal[target4 + 3] = 255;
            }
        }

        // Vertical pass over the wrapped rows.
        var resampled = new byte[checked(region * region * 4)];
        for (var y = 0; y < region; ++y)
        {
            var weights = rows.Weights.AsSpan(y * rows.Stride, rows.Count[y]);
            for (var x = 0; x < region; ++x)
            {
                int blue = 1 << (PrecisionBits - 1), green = blue, red = blue;
                for (var tap = 0; tap < weights.Length; ++tap)
                {
                    var offset = (Wrap(rows.First[y] + tap, height) * region + x) * 4;
                    blue += horizontal[offset] * weights[tap];
                    green += horizontal[offset + 1] * weights[tap];
                    red += horizontal[offset + 2] * weights[tap];
                }
                var target4 = (y * region + x) * 4;
                resampled[target4] = Clip8Fixed(blue);
                resampled[target4 + 1] = Clip8Fixed(green);
                resampled[target4 + 2] = Clip8Fixed(red);
                resampled[target4 + 3] = 255;
            }
        }

        var blurred = GaussianBlur(resampled, region);
        var output = new byte[checked(target * target * 4)];
        for (var y = 0; y < target; ++y)
        {
            for (var x = 0; x < target; ++x)
            {
                var source = ((y + Margin) * region + x + Margin) * 4;
                var destination = (y * target + x) * 4;
                for (var channel = 0; channel < 3; ++channel)
                {
                    int original = resampled[source + channel];
                    var difference = original - blurred[source + channel];
                    output[destination + channel] = Math.Abs(difference) > UnsharpThreshold
                        ? (byte)Math.Clamp(original + difference * UnsharpPercent / 100, 0, 255)
                        : (byte)original;
                }
                output[destination + 3] = 255;
            }
        }
        return output;
    }

    private static int Wrap(int index, int size)
    {
        var wrapped = index % size;
        return wrapped < 0 ? wrapped + size : wrapped;
    }

    private static byte Clip8Fixed(int value) => (byte)Math.Clamp(value >> PrecisionBits, 0, 255);

    /// <summary>Lanczos-3 weights for the kept output indices [target - Margin, 2 * target +
    /// Margin) of the 3x3 tiling, laid out as Pillow's precompute_coeffs and
    /// normalize_coeffs_8bpc produce them for the full-size resize.</summary>
    private static Kernel BuildKernel(int sourceSize, int target, int region)
    {
        var tiledSource = 3 * sourceSize;
        var scale = (double)tiledSource / (3 * target);
        var filterScale = Math.Max(scale, 1.0);
        var inverseScale = 1.0 / filterScale;
        var support = LanczosSupport * filterScale;
        var stride = (int)Math.Ceiling(support) * 2 + 1;
        var first = new int[region];
        var count = new int[region];
        var weights = new int[region * stride];
        var taps = new double[stride];
        for (var index = 0; index < region; ++index)
        {
            var output = target - Margin + index;
            var center = (output + 0.5) * scale;
            var minimum = Math.Max((int)(center - support + 0.5), 0);
            var maximum = Math.Min((int)(center + support + 0.5), tiledSource) - minimum;
            var total = 0.0;
            for (var tap = 0; tap < maximum; ++tap)
            {
                var weight = Lanczos((tap + minimum - center + 0.5) * inverseScale);
                taps[tap] = weight;
                total += weight;
            }
            for (var tap = 0; tap < maximum; ++tap)
            {
                var weight = total != 0.0 ? taps[tap] / total : taps[tap];
                weights[index * stride + tap] = weight < 0
                    ? (int)(-0.5 + weight * (1 << PrecisionBits))
                    : (int)(0.5 + weight * (1 << PrecisionBits));
            }
            first[index] = minimum;
            count[index] = maximum;
        }
        return new Kernel(first, count, weights, stride);
    }

    private static double Lanczos(double x) =>
        -LanczosSupport <= x && x < LanczosSupport ? Sinc(x) * Sinc(x / LanczosSupport) : 0.0;

    private static double Sinc(double x)
    {
        if (x == 0.0) return 1.0;
        x *= Math.PI;
        return Math.Sin(x) / x;
    }

    /// <summary>Pillow's GaussianBlur(radius, radius, 3): an extended box blur, three
    /// horizontal passes, then three on the transpose.</summary>
    private static byte[] GaussianBlur(byte[] image, int size)
    {
        var radius = GaussianBoxRadius(UnsharpRadius, BlurPasses);
        var result = (byte[])image.Clone();
        for (var pass = 0; pass < BlurPasses; ++pass) BoxBlurRows(result, size, radius);
        Transpose(result, size);
        for (var pass = 0; pass < BlurPasses; ++pass) BoxBlurRows(result, size, radius);
        Transpose(result, size);
        return result;
    }

    // Gwosdek et al. extended box radius for a Gaussian of the given radius over n passes,
    // evaluated with Pillow's float/double mix so the fixed-point box weights match.
    private static float GaussianBoxRadius(float radius, int passes)
    {
        var sigma2 = radius * radius / passes;
        var length = (float)Math.Sqrt(12.0 * sigma2 + 1.0);
        var whole = (float)Math.Floor((length - 1.0) / 2.0);
        var fraction = (2 * whole + 1) * (whole * (whole + 1) - 3 * sigma2);
        fraction /= 6 * (sigma2 - (whole + 1) * (whole + 1));
        return whole + fraction;
    }

    private static void BoxBlurRows(byte[] image, int size, float floatRadius)
    {
        var radius = (int)floatRadius;
        var ww = (uint)((float)(1 << 24) / (floatRadius * 2 + 1));
        var fw = ((1u << 24) - (uint)(radius * 2 + 1) * ww) / 2;
        var edgeA = Math.Min(radius + 1, size);
        var edgeB = Math.Max(size - radius - 1, 0);
        var line = new byte[size * 4];
        Span<uint> accumulator = stackalloc uint[4];
        for (var y = 0; y < size; ++y)
        {
            var input = image.AsSpan(y * size * 4, size * 4);
            BlurLine(input, line, size - 1, radius, edgeA, edgeB, ww, fw, accumulator);
            line.CopyTo(input);
        }
    }

    // Pillow's ImagingLineBoxBlur32, restricted to the edgeA <= edgeB case every kept region
    // satisfies (the region is far wider than the blur radius).
    private static void BlurLine(ReadOnlySpan<byte> input, Span<byte> output, int last, int radius,
        int edgeA, int edgeB, uint ww, uint fw, Span<uint> accumulator)
    {
        if (edgeA > edgeB)
            throw new InvalidOperationException("terrain unsharp region is narrower than its blur");
        for (var channel = 0; channel < 4; ++channel)
        {
            var sum = (uint)(input[channel] * (radius + 1));
            for (var x = 0; x < edgeA - 1; ++x) sum += input[x * 4 + channel];
            sum += (uint)(input[last * 4 + channel] * (radius - edgeA + 1));
            accumulator[channel] = sum;
        }
        for (var x = 0; x <= last; ++x)
        {
            int subtract, add, left, right;
            if (x < edgeA) { subtract = 0; add = x + radius; left = 0; right = x + radius + 1; }
            else if (x < edgeB) { subtract = x - radius - 1; add = x + radius; left = subtract; right = x + radius + 1; }
            else { subtract = x - radius - 1; add = last; left = subtract; right = last; }
            for (var channel = 0; channel < 4; ++channel)
            {
                accumulator[channel] += (uint)(input[add * 4 + channel] - input[subtract * 4 + channel]);
                var bulk = accumulator[channel] * ww +
                    (uint)(input[left * 4 + channel] + input[right * 4 + channel]) * fw;
                output[x * 4 + channel] = (byte)((bulk + (1u << 23)) >> 24);
            }
        }
    }

    private static void Transpose(byte[] image, int size)
    {
        for (var y = 0; y < size; ++y)
        {
            for (var x = y + 1; x < size; ++x)
            {
                var a = (y * size + x) * 4;
                var b = (x * size + y) * 4;
                for (var channel = 0; channel < 4; ++channel)
                    (image[a + channel], image[b + channel]) = (image[b + channel], image[a + channel]);
            }
        }
    }
}
