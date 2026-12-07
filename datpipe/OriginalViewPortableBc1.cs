using System.Buffers.Binary;
using System.Numerics;

namespace DatPipe;

// Portable developer bake for the opaque Original View scenery variant.
// The decode and box filter follow the measured x86 reference. The fit
// approximates its endpoint and selector arithmetic.
internal static class OriginalViewPortableBc1
{
    private const int BlockSide = 4;
    private const int BlockBytes = 8;
    private const double RedWeight = 0.2125 / 0.7154;
    private const double BlueWeight = 0.0721 / 0.7154;
    private const double MinimumAxisLengthSquared = 1.0 / 4096;
    private const double GradientCutoff = 1.0 / 256;
    private const double EndpointTieBias = -1e-7;
    private const float SelectorGreenLuminance = 0.7154f;
    private const float SelectorEndpointRedWeight = 0.2125f / SelectorGreenLuminance;
    private const float SelectorEndpointBlueWeight = 0.0721f / SelectorGreenLuminance;
    private const double SelectorSourceRedWeight = 0.2125 / SelectorGreenLuminance;
    private const double SelectorSourceBlueWeight = 0.0721 / SelectorGreenLuminance;

    internal static byte[][]? BakeIfSupported(int width, int height, byte[] authoredBlocks)
    {
        if (!BitOperations.IsPow2(width) || !BitOperations.IsPow2(height) ||
            width > RuntimeTextureCodec.MaxTextureDimension || height > RuntimeTextureCodec.MaxTextureDimension ||
            authoredBlocks.LongLength != ((width + 3L) / 4) * ((height + 3L) / 4) * BlockBytes ||
            HasTransparentTexels(authoredBlocks))
            return null;

        int levelCount = BitOperations.Log2((uint)Math.Max(width, height)) + 1;
        var levels = new byte[levelCount][];
        levels[0] = authoredBlocks;
        for (int level = 1; level < levels.Length; ++level)
        {
            int nextWidth = Math.Max(1, width / 2);
            int nextHeight = Math.Max(1, height / 2);
            Vector3[] filtered = Filter(levels[level - 1], width, height, nextWidth, nextHeight);
            levels[level] = Compress(filtered, nextWidth, nextHeight);
            width = nextWidth;
            height = nextHeight;
        }
        return levels;
    }

    private static bool HasTransparentTexels(ReadOnlySpan<byte> blocks)
    {
        for (int offset = 0; offset < blocks.Length; offset += BlockBytes)
        {
            var block = blocks.Slice(offset, BlockBytes);
            ushort first = BinaryPrimitives.ReadUInt16LittleEndian(block);
            ushort second = BinaryPrimitives.ReadUInt16LittleEndian(block[2..]);
            uint selectors = BinaryPrimitives.ReadUInt32LittleEndian(block[4..]);
            if (first <= second && (selectors & (selectors >> 1) & 0x55555555) != 0)
                return true;
        }
        return false;
    }

    private static Vector3[] Filter(ReadOnlySpan<byte> blocks, int width, int height, int nextWidth, int nextHeight)
    {
        var filtered = new Vector3[checked(nextWidth * nextHeight)];
        Span<Color> palette = stackalloc Color[4];
        int offset = 0;
        for (int blockY = 0; blockY < height; blockY += BlockSide)
        {
            int rows = Math.Min(BlockSide, height - blockY);
            for (int blockX = 0; blockX < width; blockX += BlockSide)
            {
                int columns = Math.Min(BlockSide, width - blockX);
                var block = blocks.Slice(offset, BlockBytes);
                uint selectors = BinaryPrimitives.ReadUInt32LittleEndian(block[4..]);
                DecodePalette(block, palette);
                for (int y = 0; y < rows; y += 2)
                {
                    int below = Math.Min(rows - 1, y + 1);
                    int row = y * BlockSide;
                    int rowBelow = below * BlockSide;
                    for (int x = 0; x < columns; x += 2)
                    {
                        int right = Math.Min(columns - 1, x + 1);
                        Color topLeft = palette[Selector(selectors, row + x)];
                        Color topRight = palette[Selector(selectors, row + right)];
                        Color bottomLeft = palette[Selector(selectors, rowBelow + x)];
                        Color bottomRight = palette[Selector(selectors, rowBelow + right)];
                        filtered[(blockY + y) / 2 * nextWidth + (blockX + x) / 2] =
                            Average(topLeft, topRight, bottomLeft, bottomRight);
                    }
                }
                offset += BlockBytes;
            }
        }
        return filtered;
    }

    private static int Selector(uint word, int pixel) => (int)((word >> (pixel * 2)) & 3u);

    private static Color Unpack565(ushort color) => new Color(
        (color >> 11) * (double)(1f / 31f),
        ((color >> 5) & 63) * (double)(1f / 63f),
        (color & 31) * (double)(1f / 31f)).AsSingle();

    private static void DecodePalette(ReadOnlySpan<byte> block, Span<Color> palette)
    {
        ushort first = BinaryPrimitives.ReadUInt16LittleEndian(block);
        ushort second = BinaryPrimitives.ReadUInt16LittleEndian(block[2..]);
        Color left = Unpack565(first);
        Color right = Unpack565(second);
        palette[0] = left;
        palette[1] = right;
        if (first <= second)
        {
            palette[2] = ((left + right) * 0.5).AsSingle();
            palette[3] = default;
            return;
        }
        Color difference = right - left;
        palette[2] = (left + difference * (1f / 3f)).AsSingle();
        difference = new Color(difference.Red, (float)difference.Green, (float)difference.Blue);
        palette[3] = (left + difference * (2f / 3f)).AsSingle();
    }

    private static Vector3 Average(Color topLeft, Color topRight, Color bottomLeft, Color bottomRight)
    {
        Color firstTwo = topLeft + topRight;
        Color firstThree = firstTwo + bottomLeft;
        var sum = new Color(
            (double)(float)firstThree.Red + bottomRight.Red,
            firstThree.Green + bottomRight.Green,
            (double)(float)firstTwo.Blue + bottomLeft.Blue + bottomRight.Blue);
        return new Vector3((float)(sum.Red * 0.25), (float)(sum.Green * 0.25), (float)(sum.Blue * 0.25));
    }

    private static byte[] Compress(Vector3[] pixels, int width, int height)
    {
        int columns = (width + BlockSide - 1) / BlockSide;
        int rows = (height + BlockSide - 1) / BlockSide;
        var blocks = new byte[checked(columns * rows * BlockBytes)];
        Span<Color> block = stackalloc Color[BlockSide * BlockSide];
        int offset = 0;
        for (int blockY = 0; blockY < height; blockY += BlockSide)
        {
            for (int blockX = 0; blockX < width; blockX += BlockSide)
            {
                // Tiny mip extents repeat within the compressed block.
                for (int y = 0; y < BlockSide; ++y)
                    for (int x = 0; x < BlockSide; ++x)
                    {
                        Vector3 sample = pixels[((blockY + y) % height) * width + (blockX + x) % width];
                        block[y * BlockSide + x] = new Color(sample.X, sample.Y, sample.Z);
                    }
                CompressBlock(block, blocks.AsSpan(offset, BlockBytes));
                offset += BlockBytes;
            }
        }
        return blocks;
    }

    private static void CompressBlock(ReadOnlySpan<Color> source, Span<byte> destination)
    {
        Span<Color> points = stackalloc Color[source.Length];
        for (int pixel = 0; pixel < points.Length; ++pixel)
        {
            Color input = source[pixel];
            var snapped = new Color(
                Math.Floor(input.Red * 31 + 0.5) / 31,
                Math.Floor(input.Green * 63 + 0.5) / 63,
                Math.Floor(input.Blue * 31 + 0.5) / 31);
            points[pixel] = snapped.Weighted().AsSingle();
        }
        var (first, second) = FitEndpoints(points);
        ushort firstCode = Pack565(first);
        ushort secondCode = Pack565(second);
        ushort leftCode = Math.Max(firstCode, secondCode);
        ushort rightCode = Math.Min(firstCode, secondCode);
        BinaryPrimitives.WriteUInt16LittleEndian(destination, leftCode);
        BinaryPrimitives.WriteUInt16LittleEndian(destination[2..], rightCode);
        uint selectors = 0;
        if (leftCode != rightCode)
        {
            // Keep the intermediate storage widths from the measured selector projection.
            Color left = WeightSelectorEndpoint(leftCode);
            Color difference = WeightSelectorEndpoint(rightCode) - left;
            difference = new Color((float)difference.Red, difference.Green, (float)difference.Blue);
            Color axis = (difference * (3 / difference.Dot(difference))).AsSingle();
            ReadOnlySpan<byte> selectorCodes = [0, 2, 3, 1];
            for (int pixel = 0; pixel < source.Length; ++pixel)
            {
                Color input = source[pixel];
                var weighted = new Color((float)(input.Red * SelectorSourceRedWeight),
                    input.Green, input.Blue * SelectorSourceBlueWeight);
                int step = (int)Math.Clamp((weighted - left).Dot(axis) + 0.5, 0, 3);
                selectors |= (uint)selectorCodes[step] << (pixel * 2);
            }
        }
        BinaryPrimitives.WriteUInt32LittleEndian(destination[4..], selectors);
    }

    private static Color WeightSelectorEndpoint(ushort code)
    {
        Color endpoint = Unpack565(code);
        return new Color(endpoint.Red * SelectorEndpointRedWeight, endpoint.Green,
            endpoint.Blue * SelectorEndpointBlueWeight).AsSingle();
    }

    private static (Color First, Color Second) FitEndpoints(ReadOnlySpan<Color> points)
    {
        Color minimum = points[0];
        Color maximum = points[0];
        foreach (Color point in points[1..])
        {
            minimum = Color.Min(minimum, point);
            maximum = Color.Max(maximum, point);
        }
        Color center = (minimum + maximum) * 0.5;
        Color diagonal = maximum - minimum;
        double extent = diagonal.Dot(diagonal);
        if (extent == 0)
            return (minimum, maximum);

        Span<double> variances = stackalloc double[4];
        variances.Clear();
        // Divide each component before scoring the diagonals. Rounding a
        // shared reciprocal first can change a near-tied direction.
        var direction = new Color(diagonal.Red / extent, diagonal.Green / extent, diagonal.Blue / extent);
        foreach (Color point in points)
        {
            Color offset = (point - center).Times(direction);
            for (int sign = 0; sign < variances.Length; ++sign)
            {
                double distance = offset.WithSigns(sign).Sum();
                variances[sign] += distance * distance;
            }
        }
        int best = 0;
        for (int sign = 1; sign < variances.Length; ++sign)
            if (variances[sign] > variances[best])
                best = sign;

        Color first = new(minimum.Red, (best & 2) == 0 ? minimum.Green : maximum.Green,
            (best & 1) == 0 ? minimum.Blue : maximum.Blue);
        Color second = new(maximum.Red, (best & 2) == 0 ? maximum.Green : minimum.Green,
            (best & 1) == 0 ? maximum.Blue : minimum.Blue);
        if (extent < MinimumAxisLengthSquared)
            return (first, second);

        ReadOnlySpan<float> steps = [0, 1f / 3f, 2f / 3f, 1];
        for (int iteration = 0; iteration < 10; ++iteration)
        {
            Color difference = second - first;
            double lengthSquared = (float)difference.Dot(difference);
            if (lengthSquared < MinimumAxisLengthSquared)
                break;
            Color axis = difference * (3 / lengthSquared);
            Color firstGradient = default;
            Color secondGradient = default;
            double firstCurvature = 0;
            double secondCurvature = 0;
            foreach (Color point in points)
            {
                int step = (int)Math.Clamp((point - first).Dot(axis) + 0.5, 0, 3);
                double firstWeight = steps[3 - step];
                double secondWeight = steps[step];
                Color residual = first * firstWeight + second * secondWeight - point;
                firstGradient += residual * firstWeight;
                secondGradient += residual * secondWeight;
                firstCurvature += firstWeight * firstWeight;
                secondCurvature += secondWeight * secondWeight;
            }
            if (firstCurvature > 0)
                first -= firstGradient * (1 / firstCurvature);
            if (secondCurvature > 0)
                second -= secondGradient * (1 / secondCurvature);
            if (firstGradient.MaxAbs() / 8 < GradientCutoff && secondGradient.MaxAbs() / 8 < GradientCutoff)
                break;
        }
        return (first, second);
    }

    private static ushort Pack565(Color weighted)
    {
        // Keep the portable fit's endpoint tie decision separate from the projection tie.
        int red = RoundChannel((float)(weighted.Red * (float)(1 / RedWeight)), 31);
        int green = RoundChannel((float)weighted.Green, 63);
        // Preserve the unweighted blue value through the final half-code decision.
        int blue = RoundChannel(weighted.Blue * (float)(1 / BlueWeight), 31);
        return (ushort)((red << 11) | (green << 5) | blue);
    }

    private static int RoundChannel(double value, int maximum) =>
        (int)(Math.Clamp(value, 0, 1) * maximum + 0.5 + EndpointTieBias);

    private readonly record struct Color(double Red, double Green, double Blue)
    {
        internal Color AsSingle() => new((float)Red, (float)Green, (float)Blue);
        internal Color Weighted() => new(Red * RedWeight, Green, Blue * BlueWeight);
        internal Color WithSigns(int sign) => new(Red, (sign & 2) == 0 ? Green : -Green, (sign & 1) == 0 ? Blue : -Blue);
        internal Color Times(Color right) => new(Red * right.Red, Green * right.Green, Blue * right.Blue);
        internal double Dot(Color right) => Red * right.Red + Green * right.Green + Blue * right.Blue;
        internal double Sum() => Red + Green + Blue;
        internal double MaxAbs() => Math.Max(Math.Abs(Red), Math.Max(Math.Abs(Green), Math.Abs(Blue)));
        internal static Color Min(Color a, Color b) => new(Math.Min(a.Red, b.Red), Math.Min(a.Green, b.Green), Math.Min(a.Blue, b.Blue));
        internal static Color Max(Color a, Color b) => new(Math.Max(a.Red, b.Red), Math.Max(a.Green, b.Green), Math.Max(a.Blue, b.Blue));
        public static Color operator +(Color a, Color b) => new(a.Red + b.Red, a.Green + b.Green, a.Blue + b.Blue);
        public static Color operator -(Color a, Color b) => new(a.Red - b.Red, a.Green - b.Green, a.Blue - b.Blue);
        public static Color operator *(Color a, double scale) => new(a.Red * scale, a.Green * scale, a.Blue * scale);
    }
}
