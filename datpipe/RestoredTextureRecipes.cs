namespace DatPipe;

// Ports of the reviewed developer recipes in tools/{interface_art,effects}.
// Inputs/outputs are straight-alpha BGRA8; source pixels are never modified.
internal static class RestoredTextureRecipes
{
    internal const int Target = 256;

    internal static byte[] RestoreParticle(byte[] bgra, int width, int height, int target = Target)
    {
        Validate(bgra, width, height, target);
        var result = new byte[target * target * 4];
        for (var c = 0; c < 3; ++c)
        {
            var channel = new float[width * height];
            var mean = 0.0;
            for (var i = 0; i < channel.Length; ++i)
            {
                var value = Linear(bgra[i * 4 + c]);
                mean += value;
                channel[i] = (float)value;
            }
            mean /= channel.Length;
            var resized = RestoredTextureResample.ResizeFloat(channel, width, height, target, target);
            var clipped = Array.ConvertAll(resized, value => Math.Clamp((double)value, 0.0, 1.0));
            if (mean <= 0 || clipped.Max() <= 0) { continue; }
            var low = 0.0;
            var high = Math.Max(1.0, mean / Math.Max(clipped.Average(), 1e-12));
            while (ScaledMean(clipped, high) < mean)
            {
                high *= 2.0;
                if (high > 1e8) { throw new InvalidDataException("particle energy normalization failed"); }
            }
            for (var iteration = 0; iteration < 64; ++iteration)
            {
                var middle = (low + high) * 0.5;
                if (ScaledMean(clipped, middle) < mean) { low = middle; }
                else { high = middle; }
            }
            for (var i = 0; i < clipped.Length; ++i)
            {
                var value = Math.Clamp(clipped[i] * high, 0.0, 1.0);
                var encoded = value <= 0.0031308 ? value * 12.92 : 1.055 * Math.Pow(value, 1.0 / 2.4) - 0.055;
                result[i * 4 + c] = (byte)Math.Clamp(Math.Round(encoded * 255.0), 0, 255);
            }
        }
        var alpha = new byte[width * height];
        for (var i = 0; i < alpha.Length; ++i) { alpha[i] = bgra[i * 4 + 3]; }
        alpha = RestoredTextureResample.ResizeBytes(alpha, width, height, 1, target, target);
        for (var i = 0; i < alpha.Length; ++i) { result[i * 4 + 3] = alpha[i]; }
        return result;
    }

    internal static double Linear(byte value)
    {
        var v = value / 255.0;
        return v <= 0.04045 ? v / 12.92 : Math.Pow((v + 0.055) / 1.055, 2.4);
    }

    private static double ScaledMean(double[] channel, double gain)
    {
        var sum = 0.0;
        foreach (var value in channel) { sum += Math.Clamp(value * gain, 0.0, 1.0); }
        return sum / channel.Length;
    }

    internal static (byte[] Pixels, int Width, int Height) RestoreIcon(
        byte[] bgra, int width, int height, int target = Target)
    {
        Validate(bgra, width, height, target);
        var outWidth = Math.Max(1, (int)Math.Round((double)width * target / Math.Max(width, height)));
        var outHeight = Math.Max(1, (int)Math.Round((double)height * target / Math.Max(width, height)));
        var pixels = bgra;
        for (var iteration = 0; iteration < 5 && Math.Max(width, height) < target; ++iteration)
        {
            pixels = Scale2x(pixels, width, height);
            width *= 2;
            height *= 2;
        }
        if (width == outWidth && height == outHeight) { return (pixels, width, height); }
        // Match the reference's float32 premultiply, uint8 truncation, separate RGB/L
        // resamples, and float32 unpremultiply. Transparent colours cannot bleed into edges.
        var premultiplied = new byte[width * height * 3];
        var alpha = new byte[width * height];
        for (var i = 0; i < alpha.Length; ++i)
        {
            alpha[i] = pixels[i * 4 + 3];
            for (var c = 0; c < 3; ++c)
            {
                premultiplied[i * 3 + c] = (byte)(pixels[i * 4 + c] * (alpha[i] / 255.0f));
            }
        }
        premultiplied = RestoredTextureResample.ResizeBytes(premultiplied, width, height, 3, outWidth, outHeight);
        alpha = RestoredTextureResample.ResizeBytes(alpha, width, height, 1, outWidth, outHeight);
        var result = new byte[outWidth * outHeight * 4];
        for (var i = 0; i < alpha.Length; ++i)
        {
            var a = alpha[i] / 255.0f;
            for (var c = 0; c < 3; ++c)
            {
                result[i * 4 + c] = a > 1e-4f
                    ? (byte)Math.Clamp(premultiplied[i * 3 + c] / a, 0.0f, 255.0f) : (byte)0;
            }
            result[i * 4 + 3] = (byte)(a * 255.0f);
        }
        return (result, outWidth, outHeight);
    }

    private static byte[] Scale2x(byte[] pixels, int width, int height)
    {
        var source = System.Runtime.InteropServices.MemoryMarshal.Cast<byte, uint>(pixels.AsSpan());
        var result = new byte[checked(pixels.Length * 4)];
        var destination = System.Runtime.InteropServices.MemoryMarshal.Cast<byte, uint>(result.AsSpan());
        for (var y = 0; y < height; ++y)
        {
            for (var x = 0; x < width; ++x)
            {
                var e = source[y * width + x];
                var b = source[Math.Max(0, y - 1) * width + x];
                var h = source[Math.Min(height - 1, y + 1) * width + x];
                var d = source[y * width + Math.Max(0, x - 1)];
                var f = source[y * width + Math.Min(width - 1, x + 1)];
                var edge = b != h && d != f;
                var index = y * 2 * width * 2 + x * 2;
                destination[index] = edge && d == b ? d : e;
                destination[index + 1] = edge && b == f ? f : e;
                destination[index + width * 2] = edge && d == h ? d : e;
                destination[index + width * 2 + 1] = edge && h == f ? f : e;
            }
        }
        return result;
    }

    // restored-sky-stars-pinpoint-v1, revision 1: the retail star tile (0x060037DA) re-rendered
    // as crisp pinpoints at `scale`x. Every nonzero-RGB texel belongs to a star, and each star
    // is one brightness peak: a texel belongs to the local maximum its steepest ascent reaches
    // (see FindStars), so a faint companion joined to a bright star by dim texels stays its
    // own star. Neighbourhoods are torus-wrapped (the tile repeats across the sky). Each star (per-channel linear flux F_c = sum over its texels) is re-drawn as a circular
    // Gaussian at its flux centroid carrying F_c * S^2 target energy (S = scale; one source
    // texel covers S^2 target texels). The sampled kernel is normalised to that sum exactly:
    //   sigma = max(SigmaMin, sqrt(Fmax * S^2 / (2 pi PeakMax)))   (Fmax = max_c F_c)
    //   peak_c = F_c * S^2 / (2 pi sigma^2), so no channel of a lone star exceeds PeakMax.
    // A source texel index x has its centre at continuous x + 0.5; a target texel index t has
    // its centre at continuous (t + 0.5) / S in source units. A source centroid cx (in texel
    // indices) therefore sits at target index (cx + 0.5) * S - 0.5.
    // Invariants: (1) star positions (flux centroids) are preserved; (2) per-channel linear
    // energy / S^2 equals the source's, up to 8-bit quantisation (and any clip where stars
    // overlap, which the retail tile does not produce); (3) the result tiles seamlessly on
    // the torus; (4) no new stars: output light exists only within ceil(4 sigma) of a source
    // star's centroid.
    internal const double StarSigmaMin = 1.0;
    internal const double StarPeakMax = 1.0;

    internal sealed record StarPoint(double X, double Y, double[] Flux);

    internal sealed record StarRender(byte[] Pixels, int Width, int Height, int StarCount, double PeakLinear);

    internal static byte[] RestoreStars(byte[] bgra, int width, int height, int scale = 8) =>
        RenderStars(bgra, width, height, scale).Pixels;

    internal static StarRender RenderStars(byte[] bgra, int width, int height, int scale = 8)
    {
        if (scale <= 0) { throw new ArgumentException("invalid Restored star scale"); }
        Validate(bgra, width, height, checked(Math.Max(width, height) * scale));
        var targetWidth = width * scale;
        var targetHeight = height * scale;
        var energyScale = (double)scale * scale;
        var accumulated = new double[targetWidth * targetHeight * 3];
        var stars = FindStars(bgra, width, height);
        foreach (var star in stars)
        {
            var sigma = Math.Max(StarSigmaMin,
                Math.Sqrt(star.Flux.Max() * energyScale / (2.0 * Math.PI * StarPeakMax)));
            var radius = (int)Math.Ceiling(4.0 * sigma);
            var centreX = (star.X + 0.5) * scale - 0.5;
            var centreY = (star.Y + 0.5) * scale - 0.5;
            var taps = new List<(int Index, double Weight)>();
            var weightSum = 0.0;
            for (var y = (int)Math.Floor(centreY) - radius; y <= (int)Math.Ceiling(centreY) + radius; ++y)
            {
                for (var x = (int)Math.Floor(centreX) - radius; x <= (int)Math.Ceiling(centreX) + radius; ++x)
                {
                    var distanceSquared = (x - centreX) * (x - centreX) + (y - centreY) * (y - centreY);
                    if (distanceSquared > (double)radius * radius) { continue; }
                    var weight = Math.Exp(-distanceSquared / (2.0 * sigma * sigma));
                    weightSum += weight;
                    taps.Add((Wrap(y, targetHeight) * targetWidth + Wrap(x, targetWidth), weight));
                }
            }
            // Normalise the sampled kernel so its sum is the analytic energy F_c * S^2 exactly.
            foreach (var (index, weight) in taps)
            {
                for (var c = 0; c < 3; ++c)
                {
                    accumulated[index * 3 + c] += star.Flux[c] * energyScale * weight / weightSum;
                }
            }
        }
        var result = new byte[targetWidth * targetHeight * 4];
        var peak = 0.0;
        for (var i = 0; i < targetWidth * targetHeight; ++i)
        {
            for (var c = 0; c < 3; ++c)
            {
                var value = accumulated[i * 3 + c];
                peak = Math.Max(peak, value);
                value = Math.Clamp(value, 0.0, 1.0);
                var encoded = value <= 0.0031308 ? value * 12.92 : 1.055 * Math.Pow(value, 1.0 / 2.4) - 0.055;
                result[i * 4 + c] = (byte)Math.Clamp(Math.Round(encoded * 255.0), 0, 255);
            }
            result[i * 4 + 3] = 255;
        }
        return new StarRender(result, targetWidth, targetHeight, stars.Count, peak);
    }

    // Stars are the basins of the tile's brightness peaks, on the torus. Height is linear-light
    // luminance (Rec. 709: 0.2126 R + 0.7152 G + 0.0722 B of the linear channels); unlit
    // (zero-RGB) texels have height 0 and belong to no star.
    //   - Steepest ascent: each lit texel steps to its brightest 8-neighbour while that
    //     neighbour is strictly brighter. Neighbours are scanned in the fixed order NW, N, NE,
    //     W, E, SW, S, SE (dy = -1..1, then dx = -1..1); among equally bright candidates the
    //     first in that order wins.
    //   - Plateaus: a texel with no strictly brighter neighbour floods its 8-connected set of
    //     equal-height lit texels. If some members have a strictly brighter neighbour (exits),
    //     every other member drains to its nearest exit, breadth-first through the plateau
    //     with the exits seeded in (y, x) order. Otherwise the plateau is ONE peak, represented
    //     by its lowest (y, x) member (unwrapped relative to the flood seed).
    //   - The texels whose ascent ends at the same peak form that star.
    // Stars are listed in raster order of their first texel. Flux is summed per channel;
    // the centroid is linear-flux weighted (sum of channels) over coordinates unwrapped
    // relative to the peak, then wrapped back into [0, width) x [0, height).
    internal static List<StarPoint> FindStars(byte[] bgra, int width, int height)
    {
        var count = width * height;
        var lit = new bool[count];
        var luminance = new double[count];
        for (var i = 0; i < count; ++i)
        {
            lit[i] = bgra[i * 4] != 0 || bgra[i * 4 + 1] != 0 || bgra[i * 4 + 2] != 0;
            luminance[i] = 0.0722 * Linear(bgra[i * 4]) + 0.7152 * Linear(bgra[i * 4 + 1]) +
                0.2126 * Linear(bgra[i * 4 + 2]);
        }
        int Neighbour(int index, int dx, int dy) =>
            Wrap(index / width + dy, height) * width + Wrap(index % width + dx, width);

        // next[i]: the texel i ascends to; -1 marks a peak (or a not-yet-resolved plateau).
        var next = new int[count];
        for (var i = 0; i < count; ++i)
        {
            next[i] = -1;
            if (!lit[i]) { continue; }
            var best = luminance[i];
            for (var dy = -1; dy <= 1; ++dy)
            {
                for (var dx = -1; dx <= 1; ++dx)
                {
                    var n = Neighbour(i, dx, dy);
                    if (lit[n] && luminance[n] > best) { best = luminance[n]; next[i] = n; }
                }
            }
        }
        var plateauDone = new bool[count];
        var queue = new Queue<(int Index, int X, int Y)>();
        for (var seed = 0; seed < count; ++seed)
        {
            if (!lit[seed] || next[seed] != -1 || plateauDone[seed]) { continue; }
            var members = new List<(int Index, int X, int Y)>();
            plateauDone[seed] = true;
            queue.Enqueue((seed, 0, 0));
            while (queue.TryDequeue(out var member))
            {
                members.Add(member);
                for (var dy = -1; dy <= 1; ++dy)
                {
                    for (var dx = -1; dx <= 1; ++dx)
                    {
                        var n = Neighbour(member.Index, dx, dy);
                        if (lit[n] && !plateauDone[n] && luminance[n] == luminance[seed])
                        {
                            plateauDone[n] = true;
                            queue.Enqueue((n, member.X + dx, member.Y + dy));
                        }
                    }
                }
            }
            // Route every stuck member to an adjacent member, breadth-first from the exits (or
            // from the representative), so each star's texels stay 8-connected to its peak.
            members.Sort((a, b) => a.Y != b.Y ? a.Y.CompareTo(b.Y) : a.X.CompareTo(b.X));
            var inPlateau = members.Select(m => m.Index).ToHashSet();
            var exits = members.Where(m => next[m.Index] != -1).Select(m => m.Index).ToList();
            var routed = new HashSet<int>(exits.Count != 0 ? exits : new List<int> { members[0].Index });
            var frontier = new Queue<int>(routed);
            while (frontier.TryDequeue(out var from))
            {
                for (var dy = -1; dy <= 1; ++dy)
                {
                    for (var dx = -1; dx <= 1; ++dx)
                    {
                        var n = Neighbour(from, dx, dy);
                        if (inPlateau.Contains(n) && routed.Add(n))
                        {
                            next[n] = from;
                            frontier.Enqueue(n);
                        }
                    }
                }
            }
        }
        var peakOf = new int[count];
        for (var i = 0; i < count; ++i)
        {
            var peak = i;
            while (lit[peak] && next[peak] != -1) { peak = next[peak]; }
            peakOf[i] = lit[i] ? peak : -1;
        }

        var visited = new bool[count];
        var assigned = 0;
        var stars = new List<StarPoint>();
        var started = new HashSet<int>();
        for (var first = 0; first < count; ++first)
        {
            if (!lit[first] || !started.Add(peakOf[first])) { continue; }
            var root = peakOf[first];
            visited[root] = true;
            queue.Enqueue((root, root % width, root / width));
            var flux = new double[3];
            double weightX = 0.0, weightY = 0.0, weightSum = 0.0;
            int minX = int.MaxValue, maxX = int.MinValue, minY = int.MaxValue, maxY = int.MinValue;
            while (queue.TryDequeue(out var point))
            {
                var weight = 0.0;
                for (var c = 0; c < 3; ++c)
                {
                    var value = Linear(bgra[point.Index * 4 + c]);
                    flux[c] += value;
                    weight += value;
                }
                weightX += weight * point.X;
                weightY += weight * point.Y;
                weightSum += weight;
                ++assigned;
                minX = Math.Min(minX, point.X);
                maxX = Math.Max(maxX, point.X);
                minY = Math.Min(minY, point.Y);
                maxY = Math.Max(maxY, point.Y);
                for (var dy = -1; dy <= 1; ++dy)
                {
                    for (var dx = -1; dx <= 1; ++dx)
                    {
                        var n = Neighbour(point.Index, dx, dy);
                        if (!visited[n] && peakOf[n] == root)
                        {
                            visited[n] = true;
                            queue.Enqueue((n, point.X + dx, point.Y + dy));
                        }
                    }
                }
            }
            if (maxX - minX + 1 >= width || maxY - minY + 1 >= height)
            {
                throw new InvalidDataException("a Restored star wraps the whole tile; it has no centroid");
            }
            stars.Add(new StarPoint(
                WrapCoordinate(weightX / weightSum, width), WrapCoordinate(weightY / weightSum, height), flux));
        }
        if (assigned != lit.Count(value => value))
        {
            throw new InvalidDataException("a Restored star basin is not connected to its peak");
        }
        return stars;
    }

    private static int Wrap(int value, int extent) => ((value % extent) + extent) % extent;

    private static double WrapCoordinate(double value, int extent)
    {
        var wrapped = value % extent;
        wrapped = wrapped < 0 ? wrapped + extent : wrapped;
        return wrapped >= extent ? 0.0 : wrapped;
    }

    private static void Validate(byte[] pixels, int width, int height, int target)
    {
        if (width <= 0 || height <= 0 || target <= 0 || target > 4096 ||
            pixels.Length != checked(width * height * 4))
        {
            throw new ArgumentException("invalid Restored texture extent");
        }
    }
}
