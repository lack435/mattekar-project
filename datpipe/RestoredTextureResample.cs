namespace DatPipe;

// Pillow's separable Lanczos3: clipped support normalized at the image edge,
// float intermediates for mode F and 22-bit fixed-point intermediates for L/RGB.
// Kept separate from the wrapped terrain recipe: icons and sprites do not tile.
internal static class RestoredTextureResample
{
    private sealed record Kernel(int First, double[] Weights);

    private static Kernel[] Kernels(int source, int target)
    {
        var scale = (double)source / target;
        var filterScale = Math.Max(scale, 1.0);
        var support = 3.0 * filterScale;
        var result = new Kernel[target];
        for (var i = 0; i < target; ++i)
        {
            var center = (i + 0.5) * scale;
            var first = Math.Max(0, (int)(center - support + 0.5));
            var end = Math.Min(source, (int)(center + support + 0.5));
            var weights = new double[end - first];
            var sum = 0.0;
            for (var j = 0; j < weights.Length; ++j)
            {
                var x = (j + first - center + 0.5) / filterScale;
                weights[j] = Math.Abs(x) < 3.0 ? Sinc(x) * Sinc(x / 3.0) : 0.0;
                sum += weights[j];
            }
            for (var j = 0; j < weights.Length; ++j) { weights[j] /= sum; }
            result[i] = new Kernel(first, weights);
        }
        return result;
    }

    private static double Sinc(double value) => value == 0.0
        ? 1.0 : Math.Sin(value * Math.PI) / (value * Math.PI);

    internal static float[] ResizeFloat(float[] source, int width, int height, int outWidth, int outHeight)
    {
        var horizontal = source;
        if (width != outWidth)
        {
            horizontal = new float[outWidth * height];
            var kernels = Kernels(width, outWidth);
            for (var y = 0; y < height; ++y)
            {
                for (var x = 0; x < outWidth; ++x)
                {
                    var kernel = kernels[x];
                    var sum = 0.0;
                    for (var j = 0; j < kernel.Weights.Length; ++j)
                    {
                        sum += source[y * width + kernel.First + j] * kernel.Weights[j];
                    }
                    horizontal[y * outWidth + x] = (float)sum;
                }
            }
        }
        if (height == outHeight) { return horizontal; }
        var result = new float[outWidth * outHeight];
        var vertical = Kernels(height, outHeight);
        for (var y = 0; y < outHeight; ++y)
        {
            for (var x = 0; x < outWidth; ++x)
            {
                var kernel = vertical[y];
                var sum = 0.0;
                for (var j = 0; j < kernel.Weights.Length; ++j)
                {
                    sum += horizontal[(kernel.First + j) * outWidth + x] * kernel.Weights[j];
                }
                result[y * outWidth + x] = (float)sum;
            }
        }
        return result;
    }

    internal static byte[] ResizeBytes(byte[] source, int width, int height, int channels,
        int outWidth, int outHeight)
    {
        var horizontal = source;
        if (width != outWidth)
        {
            horizontal = new byte[outWidth * height * channels];
            var kernels = Kernels(width, outWidth);
            for (var y = 0; y < height; ++y)
            {
                for (var x = 0; x < outWidth; ++x)
                {
                    for (var c = 0; c < channels; ++c)
                    {
                        horizontal[(y * outWidth + x) * channels + c] = Sample(
                            source, (y * width + kernels[x].First) * channels + c, channels, kernels[x]);
                    }
                }
            }
        }
        if (height == outHeight) { return horizontal; }
        var result = new byte[outWidth * outHeight * channels];
        var vertical = Kernels(height, outHeight);
        for (var y = 0; y < outHeight; ++y)
        {
            for (var x = 0; x < outWidth; ++x)
            {
                for (var c = 0; c < channels; ++c)
                {
                    result[(y * outWidth + x) * channels + c] = Sample(horizontal,
                        (vertical[y].First * outWidth + x) * channels + c, outWidth * channels, vertical[y]);
                }
            }
        }
        return result;
    }

    private static byte Sample(byte[] source, int offset, int stride, Kernel kernel)
    {
        const int precision = 1 << 22;
        long sum = precision / 2;
        for (var j = 0; j < kernel.Weights.Length; ++j)
        {
            var weight = kernel.Weights[j];
            var fixedWeight = (int)(weight * precision + (weight < 0 ? -0.5 : 0.5));
            sum += (long)source[offset + j * stride] * fixedWeight;
        }
        return (byte)Math.Clamp(sum >> 22, 0, 255);
    }
}
