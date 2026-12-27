using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text;

namespace ACSetupWizard;

/// <summary>
/// Durable run log (<c>MattekarSetup.log</c>) with timestamped lines and one-generation rotation
/// to <c>MattekarSetup.previous.log</c> so the prior run survives a follow-up install or repair.
/// </summary>
internal sealed class SetupRunLog : IDisposable
{
    private readonly StreamWriter? _writer;
    private readonly Func<DateTime> _clock;
    private readonly object _gate = new();

    private SetupRunLog(StreamWriter? writer, Func<DateTime> clock)
    {
        _writer = writer;
        _clock = clock;
    }

    internal static SetupRunLog Open(string root, Func<DateTime>? clock = null,
                                     string fileName = PlayerLayout.LogFileName,
                                     string previousFileName = PlayerLayout.PreviousLogFileName)
    {
        clock ??= static () => DateTime.Now;
        string current = Path.Combine(root, fileName);
        string previous = Path.Combine(root, previousFileName);
        PathKind kind = InspectPath(current);
        if (kind == PathKind.Blocked)
        {
            return new SetupRunLog(null, clock);
        }
        if (kind == PathKind.ReparseFile)
        {
            if (!CacheAccess.SetAsideFile(current) || InspectPath(current) != PathKind.Missing)
            {
                return new SetupRunLog(null, clock);
            }
        }
        else if (kind == PathKind.RegularFile)
        {
            RotatePrevious(current, previous);
        }
        StreamWriter? writer = TryOpenWriter(current);
        if (writer is null && InspectPath(current) == PathKind.RegularFile && CacheAccess.SetAsideFile(current))
        {
            writer = TryOpenWriter(current);
        }
        return new SetupRunLog(writer, clock);
    }

    internal static string FormatLine(DateTime timestamp, string line) =>
        $"{timestamp.ToString("yyyy-MM-dd HH:mm:ss.fff", CultureInfo.InvariantCulture)} {line}";

    internal void WriteLine(string line) => WriteTimestampedLine(_clock(), line);

    internal void WriteTimestampedLine(DateTime timestamp, string line)
    {
        if (_writer is null)
        {
            return;
        }
        string formatted = FormatLine(timestamp, line);
        lock (_gate)
        {
            try
            {
                _writer.WriteLine(formatted);
            }
            catch (IOException)
            {
            }
            catch (ObjectDisposedException)
            {
            }
        }
    }

    public void Dispose()
    {
        lock (_gate)
        {
            _writer?.Dispose();
        }
    }

    private enum PathKind
    {
        Missing,
        RegularFile,
        ReparseFile,
        Blocked,
    }

    private static void RotatePrevious(string current, string previous)
    {
        try
        {
            if (InspectPath(current) != PathKind.RegularFile || new FileInfo(current).Length == 0)
            {
                return;
            }
            PathKind previousKind = InspectPath(previous);
            if (previousKind == PathKind.Blocked)
            {
                return;
            }
            if (previousKind == PathKind.ReparseFile
                && (!CacheAccess.SetAsideFile(previous) || InspectPath(previous) != PathKind.Missing))
            {
                return;
            }
            CacheAccess.ReplaceFile(current, previous, restoreOnFailure: true);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            // Rotation is best-effort; never block Setup from opening a new log.
        }
    }

    private static StreamWriter? TryOpenWriter(string path)
    {
        PathKind kind = InspectPath(path);
        if (kind is not (PathKind.Missing or PathKind.RegularFile))
        {
            return null;
        }
        try
        {
            FileMode mode = kind == PathKind.Missing ? FileMode.CreateNew : FileMode.Create;
            FileStream stream = new(path, mode, FileAccess.Write, FileShare.Read);
            return new StreamWriter(stream, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false))
            {
                AutoFlush = true,
            };
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private static PathKind InspectPath(string path)
    {
        try
        {
            FileAttributes attributes = File.GetAttributes(path);
            if (attributes.HasFlag(FileAttributes.Directory))
            {
                return PathKind.Blocked;
            }
            return attributes.HasFlag(FileAttributes.ReparsePoint)
                ? PathKind.ReparseFile
                : PathKind.RegularFile;
        }
        catch (Exception exception) when (exception is FileNotFoundException or DirectoryNotFoundException)
        {
            return PathKind.Missing;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return PathKind.Blocked;
        }
    }
}

/// <summary>
/// Records per-stage wall-clock durations for an install or update run and formats the summary
/// table at the end of <c>MattekarSetup.log</c>.
/// </summary>
internal sealed class SetupStageTimer
{
    private readonly Stopwatch _total = Stopwatch.StartNew();
    private readonly List<(string Stage, TimeSpan Duration, bool Completed)> _stages = [];
    private readonly object _gate = new();

    internal TimeSpan Elapsed => _total.Elapsed;

    internal T Time<T>(string stage, Func<T> action, Action<string> log)
    {
        Stopwatch watch = Stopwatch.StartNew();
        bool completed = false;
        try
        {
            T result = action();
            completed = true;
            return result;
        }
        finally
        {
            Record(stage, watch.Elapsed, log, completed);
        }
    }

    internal void Time(string stage, Action action, Action<string> log)
    {
        Stopwatch watch = Stopwatch.StartNew();
        bool completed = false;
        try
        {
            action();
            completed = true;
        }
        finally
        {
            Record(stage, watch.Elapsed, log, completed);
        }
    }

    internal async Task<T> TimeAsync<T>(string stage, Func<Task<T>> action, Action<string> log)
    {
        Stopwatch watch = Stopwatch.StartNew();
        bool completed = false;
        try
        {
            T result = await action();
            completed = true;
            return result;
        }
        finally
        {
            Record(stage, watch.Elapsed, log, completed);
        }
    }

    internal async Task TimeAsync(string stage, Func<Task> action, Action<string> log)
    {
        Stopwatch watch = Stopwatch.StartNew();
        bool completed = false;
        try
        {
            await action();
            completed = true;
        }
        finally
        {
            Record(stage, watch.Elapsed, log, completed);
        }
    }

    internal void Record(string stage, TimeSpan duration, Action<string> log, bool completed = true)
    {
        lock (_gate)
        {
            _stages.Add((stage, duration, completed));
        }
        string seconds = duration.TotalSeconds.ToString("F1", CultureInfo.InvariantCulture);
        log(completed
            ? $"[wizard] stage {stage}: {seconds}s"
            : $"[wizard] stage {stage}: {seconds}s (stopped)");
    }

    internal void WriteSummary(Action<string> log)
    {
        (string Stage, TimeSpan Duration, bool Completed)[] snapshot;
        lock (_gate)
        {
            snapshot = [.. _stages];
        }
        log("[wizard] ---- setup stages ----");
        foreach ((string stage, TimeSpan duration, bool completed) in snapshot)
        {
            string seconds = duration.TotalSeconds.ToString("F1", CultureInfo.InvariantCulture).PadLeft(7);
            log(completed
                ? $"[wizard] {seconds}s  {stage}"
                : $"[wizard] {seconds}s  {stage} (stopped)");
        }
        string total = _total.Elapsed.TotalSeconds.ToString("F1", CultureInfo.InvariantCulture).PadLeft(7);
        log($"[wizard] {total}s  TOTAL");
    }
}
