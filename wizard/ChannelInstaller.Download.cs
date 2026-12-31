using System.Collections.Concurrent;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Runtime.ExceptionServices;

namespace ACSetupWizard;

/// <summary>How far a download pass is. Done and Total count the files' installed size, whether fetched or
/// already here. A world component pass counts the network too: Received of Download, which is the size its
/// update prompt gives. A release's pass leaves Download null.</summary>
public readonly record struct DownloadProgress(long Done, long Total, string Label, long Received = 0, long? Download = null)
{
    /// <summary>For the bar: how much of the download is here, or of the files when nothing is downloaded.</summary>
    internal double Percent => Download is > 0 ? 100.0 * Math.Min(Received, Download.Value) / Download.Value
        : Total > 0 ? 100.0 * Done / Total : 0;

    /// <summary>The progress line's text: the megabytes first, as the largest files finish last and most of the
    /// files are done long before most of the download is. No megabytes when nothing is downloaded.</summary>
    internal string Describe()
    {
        // Rounded as the prompt rounds, so the two show the same total.
        static string MegaBytes(long bytes) => Math.Round(bytes / (double)(1 << 20)).ToString("N0");
        return Download switch
        {
            null => $"{Done >> 20:N0} of {Total >> 20:N0} MB ({Label})",
            0 => Label,
            < 1 << 20 => $"under 1 MB ({Label})",
            long download => $"{MegaBytes(Math.Min(Received, download))} of {MegaBytes(download)} MB ({Label})",
        };
    }
}

public sealed partial class ChannelInstaller
{
    /// <summary>Put every file of the release in versionDirectory, verified. An object the seed
    /// version already has is hardlinked from it; objects shared by several paths are fetched
    /// once and linked to the rest. Each transfer is written beside its target under a random
    /// temporary name (TemporaryPath) and renamed into place only once verified. Up to workers
    /// objects are in flight, at most LargeObjectWorkers of them large (largest first), so the
    /// large objects fill the link while the small ones share it (#1940). The first failure
    /// stops the pass and is what it throws.</summary>
    public Task<DownloadSummary> DownloadAsync(ReleasePlan plan, string versionDirectory, int workers,
                                               CancellationToken ct, InstallSeed? seed = null,
                                               BandwidthThrottle? throttle = null, int? pieceWorkers = null)
    {
        // versions\ and everything under it are setup's own: never a junction (the root itself
        // is the player's choice).
        string versionFull = Path.TrimEndingDirectorySeparator(Path.GetFullPath(versionDirectory));
        string versions = Path.GetDirectoryName(versionFull)!;
        RequireInstallPathFits(plan, versionFull);
        Directory.CreateDirectory(versions);
        RequireNoReparsePoint(versions);
        return DownloadFilesAsync(plan.BaseUri, plan.Release.Files, versionDirectory, workers, ct, seed,
                                  throttle, pieceWorkers);
    }

    internal void RequireInstallPathFits(ReleasePlan plan, string versionDirectory)
    {
        // Refused before anything is written, so an update that would not fit leaves the installed
        // version as it was.
        string versions = Path.GetDirectoryName(versionDirectory)!;
        if (InstallPathLimit.Problem(Path.GetDirectoryName(versions)!, Path.GetFileName(versionDirectory),
                                     plan.Release.Files.Select(file => file.Path), LongPathsEnabled) is string problem)
        {
            throw new InstallRootTooLongException(problem);
        }
    }

    private async Task<DownloadSummary> DownloadFilesAsync(Uri baseUri, IReadOnlyList<ReleaseFile> files,
        string destination, int workers, CancellationToken ct, InstallSeed? seed,
        BandwidthThrottle? throttle = null, int? pieceWorkers = null, BlockFetch? blocks = null, bool countDownload = false)
    {
        throttle ??= Throttle;
        Directory.CreateDirectory(destination);
        RequireNoReparsePoint(destination);
        RemoveTemporaryFiles(destination, files);
        ConcurrentDictionary<string, bool> checkedFolders = new(StringComparer.OrdinalIgnoreCase);
        List<IGrouping<string, ReleaseFile>> objects = files
            .GroupBy(file => file.Sha256, StringComparer.Ordinal).ToList();
        ObjectQueue queue = new(objects, throttle is null ? LargeObjectWorkers : Math.Min(LargeObjectWorkers, Math.Max(1, workers)));
        long total = files.Sum(file => file.Size);
        long done = 0;
        long lastReport = 0;
        int completed = 0;
        int kept = 0, linked = 0, fetched = 0, reused = 0;
        long fetchedBytes = 0;
        TransferMeter meter = new(throttle);
        long? download = null;
        void Report(string label)
        {
            long received = meter.Received;
            // A file that has to be fetched after all (a damaged installed one) adds to the total.
            Progress?.Invoke(new(Volatile.Read(ref done), total, label, received,
                                 download is long planned ? Math.Max(planned, received) : null));
        }
        void ReportFiles() => Report($"{Volatile.Read(ref completed):N0} of {objects.Count:N0} files");
        // Files built from blocks finish in bunches; the megabytes keep moving between them.
        async Task ReportDownloadAsync(PeriodicTimer timer)
        {
            while (await timer.WaitForNextTickAsync())
            {
                lock (_progressLock)
                {
                    ReportFiles();
                }
            }
        }
        // A pieced file reports its bytes piece by piece, then finishes with the rest.
        void Advance(long bytes, bool finished = true)
        {
            long now = Interlocked.Add(ref done, bytes);
            int count = finished ? Interlocked.Increment(ref completed) : Volatile.Read(ref completed);
            lock (_progressLock)
            {
                if (now - lastReport >= 32L << 20 || count == objects.Count)
                {
                    lastReport = now;
                    ReportFiles();
                }
            }
        }

        async Task InstallObjectAsync(IGrouping<string, ReleaseFile> group, CancellationToken token)
        {
            // Paths sharing an object: keep an intact copy, else hardlink the seed's, else
            // download it once; then link it to the rest.
            ReleaseFile first = group.First();
            List<(string Path, bool Intact)> targets = new();
            foreach (ReleaseFile file in group)
            {
                string path = TargetPath(destination, file.Path);
                CreateParents(destination, path, checkedFolders);
                bool intact = HasInstalledContent(path, file, token);
                targets.Add((path, intact));
                if (intact)
                {
                    Interlocked.Increment(ref kept);
                }
            }
            string? source = targets.FirstOrDefault(target => target.Intact).Path;
            if (source is null && seed is not null
                && seed.PathBySha256.TryGetValue(group.Key, out string? seeded)
                && File.Exists(seeded))
            {
                // Hashing the new link hashes the seed's bytes: a damaged or unreadable seed file is
                // treated as a cache miss and replaced by a download, never trusted.
                try
                {
                    LinkOrCopy(seeded, targets[0].Path);
                    if (HasInstalledContent(targets[0].Path, first, token))
                    {
                        source = targets[0].Path;
                        targets[0] = (source, true);
                        Interlocked.Increment(ref linked);
                    }
                }
                catch (Exception exception) when (CacheAccess.IsAccessDenied(exception))
                {
                    CacheAccess.DeleteOrSetAsideFile(targets[0].Path);
                }
            }
            long reported = 0;
            if (source is null && first.Pieced)
            {
                source = targets[0].Path;
                PieceTally tally = await AssemblePiecedAsync(baseUri, first, source, seed, meter,
                                                             bytes =>
                                                             {
                                                                 Interlocked.Add(ref reported, bytes);
                                                                 Advance(bytes, finished: false);
                                                             }, token, pieceWorkers);
                targets[0] = (source, true);
                Interlocked.Add(ref fetched, tally.Fetched);
                Interlocked.Add(ref fetchedBytes, tally.FetchedBytes);
                Interlocked.Add(ref reused, tally.Reused);
            }
            else if (source is null && blocks is not null
                     && await TryAssembleBlocksAsync(baseUri, first, targets[0].Path, blocks, meter, token) is PieceTally built)
            {
                source = targets[0].Path;
                targets[0] = (source, true);
                Interlocked.Increment(ref fetched);
                Interlocked.Add(ref fetchedBytes, built.FetchedBytes);
                Interlocked.Add(ref reused, built.Reused);
            }
            else if (source is null)
            {
                source = targets[0].Path;
                await DownloadObjectAsync(baseUri, first, source, meter, token);
                targets[0] = (source, true);
                Interlocked.Increment(ref fetched);
                Interlocked.Add(ref fetchedBytes, first.StoredSize);
            }
            foreach ((string path, bool intact) in targets)
            {
                if (!intact)
                {
                    LinkOrCopy(source, path);
                    Interlocked.Increment(ref linked);
                }
            }
            Advance(group.Sum(file => file.Size) - Interlocked.Read(ref reported));
        }

        // Each worker takes the next object until none is left for it; the first failure stops
        // the others (the cancellations it causes are not the failure).
        using CancellationTokenSource stop = CancellationTokenSource.CreateLinkedTokenSource(ct);
        Exception? failure = null;
        async Task WorkAsync()
        {
            try
            {
                while (!stop.Token.IsCancellationRequested
                       && queue.TryTake(out IGrouping<string, ReleaseFile>? group, out bool large))
                {
                    try
                    {
                        await InstallObjectAsync(group, stop.Token);
                    }
                    finally
                    {
                        queue.Release(large);
                    }
                }
                stop.Token.ThrowIfCancellationRequested();
            }
            catch (Exception exception)
            {
                Interlocked.CompareExchange(ref failure, exception, null);
                stop.Cancel();
                throw;
            }
        }

        // Sizing the download already receives some of it.
        Stopwatch clock = Stopwatch.StartNew();
        if (countDownload)
        {
            download = await PendingBytesAsync(baseUri, files, destination, seed?.PathBySha256, blocks, meter, ct);
        }
        Report($"checking {objects.Count:N0} files");
        using PeriodicTimer tick = new(ThroughputInterval);
        Task reporting = ReportThroughputAsync(tick, clock, meter, () => Volatile.Read(ref completed),
                                               objects.Count);
        using PeriodicTimer downloadTick = new(TimeSpan.FromSeconds(0.5));
        Task reportingDownload = countDownload ? ReportDownloadAsync(downloadTick) : Task.CompletedTask;
        Task[] running = Enumerable.Range(0, Math.Max(1, workers)).Select(_ => Task.Run(WorkAsync)).ToArray();
        try
        {
            await Task.WhenAll(running);
        }
        catch when (failure is not null and not OperationCanceledException && !ct.IsCancellationRequested)
        {
            ExceptionDispatchInfo.Throw(failure);
        }
        finally
        {
            tick.Dispose();
            downloadTick.Dispose();
            await Task.WhenAll(reporting, reportingDownload);
        }
        return new DownloadSummary(kept, linked, fetched, fetchedBytes, meter.Received, clock.Elapsed, reused);
    }

    /// <summary>Note the pass's objects, bytes and rate on every tick until the timer is
    /// disposed.</summary>
    private async Task ReportThroughputAsync(PeriodicTimer tick, Stopwatch clock, TransferMeter meter,
                                             Func<int> completed, int objectCount)
    {
        long lastBytes = 0;
        TimeSpan lastTime = TimeSpan.Zero;
        while (await tick.WaitForNextTickAsync())
        {
            long bytes = meter.Received;
            TimeSpan now = clock.Elapsed;
            Note?.Invoke(
                $"download: {bytes / 1e6:N0} MB received in {now.TotalSeconds:N0} s ({completed():N0} of "
                + $"{objectCount:N0} objects done): {DescribeRate(bytes - lastBytes, now - lastTime)} over the last "
                + $"{(now - lastTime).TotalSeconds:N0} s, {DescribeRate(bytes, now)} overall");
            lastBytes = bytes;
            lastTime = now;
        }
    }

    /// <summary>A network rate as the run log writes it: decimal megabytes a second, and megabits
    /// (what Task Manager and speed tests show).</summary>
    public static string DescribeRate(long bytes, TimeSpan elapsed)
    {
        double seconds = Math.Max(elapsed.TotalSeconds, 0.001);
        return $"{bytes / 1e6 / seconds:N1} MB/s ({bytes * 8 / 1e6 / seconds:N0} Mbit/s)";
    }

    /// <summary>Hands a download pass's objects to its workers: the large ones (largest first) to
    /// at most largeWidth workers at a time, the rest in release order to any worker. A worker
    /// that finds nothing it may take stops; those holding a large slot take the remaining large
    /// objects.</summary>
    private sealed class ObjectQueue
    {
        private readonly object _lock = new();
        private readonly Queue<IGrouping<string, ReleaseFile>> _large;
        private readonly Queue<IGrouping<string, ReleaseFile>> _small;
        private readonly int _largeWidth;
        private int _largeActive;

        public ObjectQueue(IReadOnlyList<IGrouping<string, ReleaseFile>> objects, int largeWidth)
        {
            _large = new(objects.Where(IsLarge).OrderByDescending(group => Weight(group.First())));
            _small = new(objects.Where(group => !IsLarge(group)));
            _largeWidth = Math.Max(1, largeWidth);
        }

        // A pieced file is large: it is the release's biggest work, its pieces fetched in parallel.
        private static long Weight(ReleaseFile file) => file.Pieced ? file.Size : file.StoredSize;

        private static bool IsLarge(IGrouping<string, ReleaseFile> group) =>
            Weight(group.First()) >= LargeObjectBytes;

        public bool TryTake([NotNullWhen(true)] out IGrouping<string, ReleaseFile>? group, out bool large)
        {
            lock (_lock)
            {
                large = _large.Count > 0 && _largeActive < _largeWidth;
                if (large)
                {
                    _largeActive++;
                    group = _large.Dequeue();
                    return true;
                }
                return _small.TryDequeue(out group);
            }
        }

        public void Release(bool large)
        {
            if (large)
            {
                lock (_lock)
                {
                    _largeActive--;
                }
            }
        }
    }

    /// <summary>The stored bytes a pass has received, retries included, plus optional rate limit.</summary>
    private sealed class TransferMeter(BandwidthThrottle? throttle = null)
    {
        private long _received;

        public long Received => Interlocked.Read(ref _received);
        public BandwidthThrottle? Throttle => throttle;

        public void Add(int bytes) => Interlocked.Add(ref _received, bytes);
    }
}
