using System.Diagnostics;

namespace ACSetupWizard;

/// <summary>
/// Shared adaptive token-bucket rate limiter for background release downloads (#9913).
///
/// Caps aggregate bytes/sec across all download workers (whole objects and pieced files) so a
/// quiet download while playing never saturates the player's line. If measured throughput across
/// active windows stays below <see cref="BackoffRatio"/> of the current cap (indicating a slower
/// or contested link), the cap halves down to <see cref="MinimumBytesPerSecond"/> so game server
/// traffic keeps headroom.
/// </summary>
public sealed class BandwidthThrottle
{
    /// <summary>Default playing-time download cap: 1 MB/s (~8 Mbit/s).</summary>
    public const long DefaultBytesPerSecond = 1_000_000;

    /// <summary>Lowest cap after adaptive backoff: 100 KB/s (~0.8 Mbit/s).</summary>
    public const long MinimumBytesPerSecond = 100_000;

    /// <summary>Maximum bytes read per throttled stream chunk so pacing stays smooth on slow lines.</summary>
    public const int ThrottledChunkBytes = 8_192;

    /// <summary>Smaller read slice once backed off onto a slow line so each pacing tick stays tiny.</summary>
    public const int SlowLineChunkBytes = 4_096;

    private const long SlowLineThresholdBytesPerSecond = 500_000;

    private const double BackoffRatio = 0.75;
    private const double BackoffHeadroomFraction = 0.65;
    private const double BurstSeconds = 0.04;
    private const int ConsecutiveSlowWindowsToBackoff = 2;
    private const double DefaultWindowSeconds = 1.5;
    private const double MaxWindowGapSeconds = 15.0;

    private readonly object _gate = new();
    private readonly Func<double> _nowSeconds;
    private readonly double _windowSeconds;
    private readonly Action<string>? _note;

    private long _bytesPerSecond;
    private bool _enabled;
    private double _nextSlotSeconds;
    private double _windowStartSeconds;
    private double _windowActiveReadSeconds;
    private long _windowBytes;
    private int _slowWindows;

    public BandwidthThrottle(long bytesPerSecond = DefaultBytesPerSecond,
                             Action<string>? note = null,
                             Func<double>? nowSeconds = null,
                             double windowSeconds = DefaultWindowSeconds)
    {
        if (bytesPerSecond <= 0)
        {
            throw new ArgumentOutOfRangeException(nameof(bytesPerSecond), "rate limit must be positive");
        }
        _bytesPerSecond = bytesPerSecond;
        _enabled = true;
        _note = note;
        _nowSeconds = nowSeconds ?? DefaultClock;
        _windowSeconds = Math.Max(0.1, windowSeconds);
        double now = _nowSeconds();
        _nextSlotSeconds = now;
        _windowStartSeconds = now;
    }

    private static double DefaultClock() => Stopwatch.GetTimestamp() / (double)Stopwatch.Frequency;

    /// <summary>Whether pacing is currently active (disabled when the player quits mid-download).</summary>
    public bool Enabled
    {
        get { lock (_gate) { return _enabled; } }
    }

    /// <summary>The current cap in bytes per second.</summary>
    public long CurrentBytesPerSecond
    {
        get { lock (_gate) { return _bytesPerSecond; } }
    }

    /// <summary>Maximum slice size for one stream read while throttling is active.</summary>
    public int MaxReadSize(int requested)
    {
        lock (_gate)
        {
            if (!_enabled)
            {
                return requested;
            }
            int limit = _bytesPerSecond <= SlowLineThresholdBytesPerSecond
                ? SlowLineChunkBytes
                : ThrottledChunkBytes;
            return Math.Min(requested, limit);
        }
    }

    /// <summary>Lift the playing-time cap (e.g. after the player quits the game mid-download).</summary>
    public void Disable()
    {
        lock (_gate)
        {
            _enabled = false;
        }
    }

    /// <summary>Reset pacing timestamps after an OS sleep/resume so a wall-clock jump never looks
    /// like a slow line or stalls the bucket.</summary>
    public void OnSystemResumed()
    {
        lock (_gate)
        {
            double now = _nowSeconds();
            _nextSlotSeconds = now;
            _windowStartSeconds = now;
            _windowActiveReadSeconds = 0;
            _windowBytes = 0;
            _slowWindows = 0;
        }
    }

    /// <summary>Account for <paramref name="bytes"/> just received from the network (after spending
    /// <paramref name="activeReadSeconds"/> blocked in the socket read), adapt the cap if a saturated
    /// line could not sustain it, and delay if ahead of the token bucket.</summary>
    public async ValueTask PaceAsync(int bytes, CancellationToken ct, double activeReadSeconds = -1.0)
    {
        if (bytes <= 0)
        {
            return;
        }
        double delaySeconds = 0.0;
        string? backoffNote = null;
        lock (_gate)
        {
            if (!_enabled)
            {
                return;
            }
            double now = _nowSeconds();
            backoffNote = ObserveWindowLocked(now, bytes, activeReadSeconds);
            double rate = _bytesPerSecond;
            if (_nextSlotSeconds < now - BurstSeconds)
            {
                _nextSlotSeconds = now - BurstSeconds;
            }
            _nextSlotSeconds += bytes / rate;
            if (_nextSlotSeconds > now)
            {
                delaySeconds = _nextSlotSeconds - now;
            }
        }
        if (backoffNote is not null)
        {
            _note?.Invoke(backoffNote);
        }
        if (delaySeconds > 0.001)
        {
            // Cap a single wait so cancellation/disable stays responsive even after a cap drop.
            double remaining = delaySeconds;
            while (remaining > 0.001 && Enabled)
            {
                double step = Math.Min(remaining, 0.25);
                await Task.Delay(TimeSpan.FromSeconds(step), ct);
                remaining -= step;
            }
        }
    }

    /// <summary>Observe active-window throughput and halve the cap if two consecutive saturated
    /// windows delivered less than <see cref="BackoffRatio"/> of the current cap. Exposed for fast
    /// unit tests without real wall-clock waits.</summary>
    internal string? ObserveWindowForTest(double nowSeconds, int bytes, double activeReadSeconds = -1.0)
    {
        lock (_gate)
        {
            return ObserveWindowLocked(nowSeconds, bytes, activeReadSeconds);
        }
    }

    private string? ObserveWindowLocked(double now, int bytes, double activeReadSeconds)
    {
        double elapsed = now - _windowStartSeconds;
        if (elapsed < 0 || elapsed > MaxWindowGapSeconds)
        {
            // Ignore sleep/resume jumps or long idle pauses between objects.
            _windowStartSeconds = now;
            _windowActiveReadSeconds = activeReadSeconds > 0 ? activeReadSeconds : 0;
            _windowBytes = bytes;
            _slowWindows = 0;
            return null;
        }
        _windowBytes += bytes;
        _windowActiveReadSeconds += activeReadSeconds >= 0 ? activeReadSeconds : elapsed;
        if (elapsed < _windowSeconds)
        {
            return null;
        }
        double measured = _windowBytes / elapsed;
        double activeRatio = _windowActiveReadSeconds / elapsed;
        _windowStartSeconds = now;
        _windowActiveReadSeconds = 0;
        _windowBytes = 0;

        // Only treat a low-throughput window as a slow network line when workers spent at least
        // half the window actively waiting on socket reads (not idle copying seed pieces on disk).
        if (activeRatio < 0.5)
        {
            _slowWindows = 0;
            return null;
        }

        if (_bytesPerSecond > MinimumBytesPerSecond && measured < _bytesPerSecond * BackoffRatio)
        {
            _slowWindows++;
            if (_slowWindows >= ConsecutiveSlowWindowsToBackoff)
            {
                long previous = _bytesPerSecond;
                long halved = previous / 2;
                long headroomTarget = (long)(measured * BackoffHeadroomFraction);
                _bytesPerSecond = Math.Max(MinimumBytesPerSecond, Math.Min(halved, headroomTarget));
                _slowWindows = 0;
                return $"background download: measured {measured / 1e6:N2} MB/s below {previous / 1e6:N2} MB/s limit; backing off to {_bytesPerSecond / 1e6:N2} MB/s";
            }
        }
        else
        {
            _slowWindows = 0;
        }
        return null;
    }
}
