using System.Collections.Concurrent;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using Microsoft.Win32.SafeHandles;

namespace ACSetupWizard;

/// <summary>
/// World set files built from the blocks installed sets already hold (#10013). A new coverage or
/// dressing file differs from an installed one in a few landblocks, so Setup reads its block list,
/// copies the blocks any installed set holds, and fetches the rest as byte ranges of the same
/// published object. The result must match the signed manifest's SHA-256; whatever goes wrong, the
/// caller downloads the whole object as before. Installed files are only read.
/// </summary>
public sealed partial class ChannelInstaller
{
    /// <summary>Range requests in flight at once over a whole pass. Most ranges are one or two blocks
    /// (some 30 KB), whose cost is the round trip.</summary>
    internal const int BlockRequestWorkers = 32;
    /// <summary>Neighbouring blocks share a request up to this size, which is also what a dropped
    /// connection can lose.</summary>
    private const int MaximumBlockRunBytes = 4 << 20;

    /// <summary>One pass's block fetching: the sets to copy from, the shared request limit, and tallies.</summary>
    private sealed class BlockFetch(IReadOnlyList<InstalledWorldSet> installed)
    {
        private int _filesBuilt;
        private int _requests;
        private volatile bool _refused;

        public IReadOnlyList<InstalledWorldSet> Installed => installed;
        public SemaphoreSlim Requests { get; } = new(BlockRequestWorkers);
        /// <summary>What sizing the pass found, by object, until the pass takes the file: null means whole.</summary>
        public ConcurrentDictionary<string, BlockPlan?> Planned { get; } = new(StringComparer.Ordinal);
        public int FilesBuilt => Volatile.Read(ref _filesBuilt);
        public int RequestCount => Volatile.Read(ref _requests);
        /// <summary>The host answered a range request with the whole object: ask for no more ranges.</summary>
        public bool Refused { get => _refused; set => _refused = value; }

        public void CountFile() => Interlocked.Increment(ref _filesBuilt);
        public void CountRequest() => Interlocked.Increment(ref _requests);
    }

    private sealed record HeldBlock(string Path, long Offset);

    /// <summary>A published file's head and block list, and where installed sets hold its blocks.</summary>
    private sealed record BlockPlan(byte[] Head, WorldSetBlockList List, IReadOnlyDictionary<string, HeldBlock> Held);

    private sealed record BlockRun(long Offset, int Size, IReadOnlyList<WorldSetBlock> Blocks);

    /// <summary>Build file at path from installed blocks and ranges of its object. Null when it has to be
    /// downloaded whole; nothing is left at path then.</summary>
    private async Task<PieceTally?> TryAssembleBlocksAsync(Uri baseUri, ReleaseFile file, string path, BlockFetch fetch,
        TransferMeter meter, CancellationToken ct)
    {
        string partial = TemporaryPath(path);
        try
        {
            if (!fetch.Planned.TryRemove(file.Sha256, out BlockPlan? plan))
            {
                plan = await PlanBlocksAsync(baseUri, file, fetch, meter, ct);
            }
            if (plan is null)
            {
                return null;
            }
            int copied;
            IReadOnlyList<BlockRun> runs;
            using (SafeFileHandle output = File.OpenHandle(partial, FileMode.CreateNew, FileAccess.Write,
                                                           FileShare.None, FileOptions.Asynchronous, file.Size))
            {
                List<WorldSetBlock> missing = await CopyHeldBlocksAsync(plan, output, ct);
                copied = plan.List.Blocks.Count - missing.Count;
                if (IsMostlyMissing(missing, file))
                {
                    return null;
                }
                runs = BlockRuns(missing);
                Uri source = new(baseUri, $"objects/{file.Sha256}");
                ParallelOptions options = new() { MaxDegreeOfParallelism = BlockRequestWorkers, CancellationToken = ct };
                await Parallel.ForEachAsync(runs, options, async (run, token) =>
                {
                    byte[] content = await FetchRangeAsync(source, file, run.Offset, run.Size, fetch, meter, token);
                    foreach (WorldSetBlock block in run.Blocks)
                    {
                        if (!block.Matches(content.AsSpan((int)(block.Offset - run.Offset), block.Size)))
                        {
                            throw new InvalidDataException("a fetched block does not match its digest");
                        }
                    }
                    await RandomAccess.WriteAsync(output, content, run.Offset, token);
                });
                await RandomAccess.WriteAsync(output, plan.Head, 0, ct);
            }
            if (!await HasContentAsync(partial, file, ct))
            {
                throw new InvalidDataException("its blocks do not join to its hash");
            }
            ReplaceName(partial, path);
            fetch.CountFile();
            return new PieceTally(runs.Count, plan.Head.Length + runs.Sum(run => (long)run.Size), copied);
        }
        catch (Exception exception) when (!ct.IsCancellationRequested && IsBlockFailure(exception))
        {
            Note?.Invoke($"world set: fetching {file.Path} whole ({exception.Message})");
            return null;
        }
        finally
        {
            DeleteIfPresent(partial);
        }
    }

    /// <summary>What installing file would download: its block list and missing blocks, or the whole
    /// object where TryAssembleBlocksAsync would not build it.</summary>
    private async Task<long> PendingBlockBytesAsync(Uri baseUri, ReleaseFile file, BlockFetch fetch,
        TransferMeter meter, CancellationToken ct)
    {
        try
        {
            BlockPlan? plan = await PlanBlocksAsync(baseUri, file, fetch, meter, ct);
            fetch.Planned[file.Sha256] = plan;
            if (plan is not null)
            {
                List<WorldSetBlock> missing =
                    [.. plan.List.Blocks.Where(block => !plan.Held.ContainsKey(block.Digest))];
                long list = plan.Head.Length;
                return list + (IsMostlyMissing(missing, file) ? file.StoredSize : missing.Sum(block => (long)block.Size));
            }
        }
        catch (Exception exception) when (!ct.IsCancellationRequested && IsBlockFailure(exception))
        {
            // Installing takes the whole object too, without asking a failing host again.
            fetch.Planned[file.Sha256] = null;
            Note?.Invoke($"world set: fetching {file.Path} whole ({exception.Message})");
        }
        return file.StoredSize;
    }

    private static bool IsBlockFailure(Exception exception) => exception is HttpRequestException or IOException
        or InvalidDataException or UnauthorizedAccessException or OperationCanceledException;

    // One request for everything beats many ranges once little is left to save.
    private static bool IsMostlyMissing(List<WorldSetBlock> missing, ReleaseFile file) =>
        missing.Sum(block => (long)block.Size) > file.Size / 4 * 3;

    /// <summary>Read the published file's block list and find its blocks in the installed sets; null when no
    /// installed set has a readable file of that name, or ranges are no use here.</summary>
    private async Task<BlockPlan?> PlanBlocksAsync(Uri baseUri, ReleaseFile file, BlockFetch fetch,
        TransferMeter meter, CancellationToken ct)
    {
        if (fetch.Refused || file.Gzip || !WorldSetBlockList.AppliesTo(file.Path))
        {
            return null;
        }
        var held = new Dictionary<string, HeldBlock>(StringComparer.Ordinal);
        int expected = 0;
        foreach (InstalledWorldSet set in fetch.Installed)
        {
            string path = TargetPath(set.Seed.VersionDirectory, file.Path);
            if (WorldSetBlockList.ReadInstalled(path) is WorldSetBlockList list)
            {
                expected = Math.Max(expected, list.HeadBytes);
                foreach (WorldSetBlock block in list.Blocks)
                {
                    held.TryAdd(block.Digest, new(path, block.Offset));
                }
            }
        }
        if (expected == 0 || expected >= file.Size)
        {
            return null;
        }
        // The new list is almost always as long as the installed one, so one request reads it.
        Uri source = new(baseUri, $"objects/{file.Sha256}");
        byte[] head = await FetchRangeAsync(source, file, 0, expected, fetch, meter, ct);
        if (WorldSetBlockList.ReadHeadBytes(head) is not int headBytes || headBytes >= file.Size)
        {
            throw new InvalidDataException("its block list is not one this Setup reads");
        }
        if (headBytes > head.Length)
        {
            head = [.. head, .. await FetchRangeAsync(source, file, head.Length, headBytes - head.Length, fetch, meter, ct)];
        }
        else if (headBytes < head.Length)
        {
            head = head[..headBytes];
        }
        return WorldSetBlockList.Parse(head, file.Size) is WorldSetBlockList parsed
            ? new BlockPlan(head, parsed, held)
            : throw new InvalidDataException("its block list does not describe the file");
    }

    /// <summary>Copy the blocks installed sets hold, each checked against its digest; returns those left
    /// to fetch. One damaged or unreadable gives the file up: the caller downloads it whole.</summary>
    private static async Task<List<WorldSetBlock>> CopyHeldBlocksAsync(BlockPlan plan, SafeFileHandle output,
        CancellationToken ct)
    {
        var missing = new List<WorldSetBlock>();
        var sources = new Dictionary<string, SafeFileHandle>(StringComparer.OrdinalIgnoreCase);
        byte[] buffer = new byte[plan.List.Blocks.Max(block => block.Size)];
        try
        {
            foreach (WorldSetBlock block in plan.List.Blocks)
            {
                Memory<byte> content = buffer.AsMemory(0, block.Size);
                if (!plan.Held.TryGetValue(block.Digest, out HeldBlock? at))
                {
                    missing.Add(block);
                    continue;
                }
                await ReadHeldAsync(sources, at, content, ct);
                if (!block.Matches(content.Span))
                {
                    throw new InvalidDataException("an installed block does not match its digest");
                }
                await RandomAccess.WriteAsync(output, content, block.Offset, ct);
            }
        }
        finally
        {
            foreach (SafeFileHandle source in sources.Values)
            {
                source.Dispose();
            }
        }
        return missing;
    }

    private static async Task ReadHeldAsync(Dictionary<string, SafeFileHandle> sources, HeldBlock at,
        Memory<byte> content, CancellationToken ct)
    {
        if (!sources.TryGetValue(at.Path, out SafeFileHandle? source))
        {
            source = sources[at.Path] = File.OpenHandle(at.Path, FileMode.Open, FileAccess.Read,
                FileShare.Read | FileShare.Delete, FileOptions.Asynchronous | FileOptions.SequentialScan);
        }
        int filled = 0;
        while (filled < content.Length)
        {
            int read = await RandomAccess.ReadAsync(source, content[filled..], at.Offset + filled, ct);
            if (read == 0)
            {
                throw new EndOfStreamException("an installed file ends early");
            }
            filled += read;
        }
    }

    /// <summary>The blocks to fetch, in file order, with neighbours joined into one request.</summary>
    private static IReadOnlyList<BlockRun> BlockRuns(List<WorldSetBlock> missing)
    {
        var runs = new List<BlockRun>();
        var blocks = new List<WorldSetBlock>();
        int size = 0;
        void Close()
        {
            if (blocks.Count > 0)
            {
                runs.Add(new(blocks[0].Offset, size, [.. blocks]));
                blocks.Clear();
                size = 0;
            }
        }
        foreach (WorldSetBlock block in missing)
        {
            if (blocks.Count > 0
                && (blocks[^1].Offset + blocks[^1].Size != block.Offset || size + block.Size > MaximumBlockRunBytes))
            {
                Close();
            }
            blocks.Add(block);
            size += block.Size;
        }
        Close();
        return runs;
    }

    /// <summary>One byte range of an object, retried as an object is. Its content is not verified here.</summary>
    private async Task<byte[]> FetchRangeAsync(Uri source, ReleaseFile file, long offset, int size, BlockFetch fetch,
        TransferMeter meter, CancellationToken ct)
    {
        for (int attempt = 1; ; attempt++)
        {
            if (fetch.Refused)
            {
                throw new InvalidDataException("the server does not serve parts of files");
            }
            await fetch.Requests.WaitAsync(ct);
            try
            {
                fetch.CountRequest();
                return await FetchRangeOnceAsync(source, file, offset, size, fetch, meter, ct);
            }
            // Wrong answers (InvalidDataException) are not asked for again: the whole object is.
            catch (Exception exception) when (!ct.IsCancellationRequested && attempt < Attempts
                && exception is HttpRequestException or OperationCanceledException
                    or IOException)
            {
                Note?.Invoke($"world set: retrying part of {file.Path} (attempt {attempt} of {Attempts} failed: "
                    + $"{exception.Message})");
            }
            finally
            {
                fetch.Requests.Release();
            }
        }
    }

    private async Task<byte[]> FetchRangeOnceAsync(Uri source, ReleaseFile file, long offset, int size, BlockFetch fetch,
        TransferMeter meter, CancellationToken ct)
    {
        using CancellationTokenSource stall = CancellationTokenSource.CreateLinkedTokenSource(ct);
        stall.CancelAfter(StallTimeout);
        using HttpRequestMessage request = new(HttpMethod.Get, source);
        request.Headers.Range = new RangeHeaderValue(offset, offset + size - 1);
        using HttpResponseMessage response = await _http.SendAsync(
            request, HttpCompletionOption.ResponseHeadersRead, stall.Token);
        RequireSameOrigin(source, response);
        if (response.StatusCode == HttpStatusCode.OK)
        {
            fetch.Refused = true;
            throw new InvalidDataException("the server does not serve parts of files");
        }
        if (response.StatusCode != HttpStatusCode.PartialContent)
        {
            throw new HttpRequestException(
                $"object {file.Sha256}: HTTP {(int)response.StatusCode}", null, response.StatusCode);
        }
        ContentRangeHeaderValue? range = response.Content.Headers.ContentRange;
        if (range is null || range.From != offset || range.To != offset + size - 1
            || (range.HasLength && range.Length != file.StoredSize))
        {
            throw new InvalidDataException($"the server answered with the wrong range ({range})");
        }
        await using Stream body = await response.Content.ReadAsStreamAsync(stall.Token);
        await using CountingStream counted = new(body, size, stall, StallTimeout, meter);
        byte[] content = new byte[size];
        await counted.ReadExactlyAsync(content, stall.Token);
        return content;
    }
}
