using System.Buffers;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Cryptography;

namespace ACSetupWizard;

public sealed partial class ChannelInstaller
{
    private async Task DownloadObjectAsync(Uri baseUri, ReleaseFile file, string path, TransferMeter meter,
                                           CancellationToken ct)
    {
        string partial = TemporaryPath(path);
        // A resumable object's stored bytes, kept across attempts. A raw object's stored bytes are
        // its content, so they are the partial itself.
        bool resumable = file.StoredSize >= ResumableObjectBytes;
        string stored = resumable && file.Gzip ? TemporaryPath(path) : partial;
        Uri source = new(baseUri, $"objects/{file.Sha256}");
        try
        {
            for (int attempt = 1; ; attempt++)
            {
                try
                {
                    if (resumable)
                    {
                        await FetchStoredAsync(source, file, stored, meter, ct);
                        await FinishStoredAsync(file, stored, partial, ct);
                    }
                    else
                    {
                        await FetchVerifiedAsync(source, file, partial, meter, ct);
                    }
                    ReplaceName(partial, path);
                    return;
                }
                catch (Exception exception) when (!ct.IsCancellationRequested
                                                  && exception is HttpRequestException or IOException
                                                      or InvalidDataException or OperationCanceledException)
                {
                    // A dropped connection or a stall: fetch the object again, resuming a resumable
                    // one where it stopped. Wrong bytes: start it again from nothing.
                    if (exception is InvalidDataException)
                    {
                        DeleteIfPresent(stored);
                    }
                    string why = exception is OperationCanceledException
                        ? $"no data for {StallTimeout.TotalSeconds:N0} s" : exception.Message;
                    if (attempt == Attempts)
                    {
                        throw new IOException(
                            $"could not download {file.Path} after {Attempts} attempts: {why}", exception);
                    }
                    string resume = resumable && File.Exists(stored)
                        ? $"; resuming at {new FileInfo(stored).Length:N0} of {file.StoredSize:N0} bytes" : "";
                    Note?.Invoke($"download: retrying {file.Path} (attempt {attempt} of {Attempts} failed: {why}{resume})");
                }
                finally
                {
                    if (stored != partial)
                    {
                        DeleteIfPresent(partial);
                    }
                }
            }
        }
        finally
        {
            DeleteIfPresent(partial);
            DeleteIfPresent(stored);
        }
    }

    private static void DeleteIfPresent(string path)
    {
        if (File.Exists(path))
        {
            File.Delete(path);
        }
    }

    /// <summary>Bring a resumable object's stored bytes on disk up to its stored size: a Range
    /// request from what an earlier attempt kept, or the whole object when nothing is kept or the
    /// server ignores Range (200). The bytes are verified once complete (FinishStoredAsync).</summary>
    private async Task FetchStoredAsync(Uri source, ReleaseFile file, string stored, TransferMeter meter,
                                        CancellationToken ct)
    {
        long offset = File.Exists(stored) ? new FileInfo(stored).Length : 0;
        if (offset == file.StoredSize)
        {
            return;
        }
        using CancellationTokenSource stall = CancellationTokenSource.CreateLinkedTokenSource(ct);
        stall.CancelAfter(StallTimeout);
        using HttpRequestMessage request = new(HttpMethod.Get, source);
        if (offset > 0)
        {
            request.Headers.Range = new RangeHeaderValue(offset, null);
        }
        using HttpResponseMessage response = await _http.SendAsync(
            request, HttpCompletionOption.ResponseHeadersRead, stall.Token);
        RequireSameOrigin(source, response);
        if (offset > 0 && response.StatusCode == HttpStatusCode.PartialContent)
        {
            ContentRangeHeaderValue? range = response.Content.Headers.ContentRange;
            if (range is null || range.From != offset || (range.HasLength && range.Length != file.StoredSize))
            {
                throw new InvalidDataException($"object {file.Sha256}: resumed at the wrong range ({range})");
            }
        }
        else if (response.StatusCode == HttpStatusCode.OK)
        {
            offset = 0;   // the whole object, whatever was asked for
        }
        else if (response.StatusCode == HttpStatusCode.RequestedRangeNotSatisfiable)
        {
            throw new InvalidDataException($"object {file.Sha256}: the server refused to resume at {offset:N0}");
        }
        else
        {
            throw new HttpRequestException(
                $"object {file.Sha256}: HTTP {(int)response.StatusCode}", null, response.StatusCode);
        }
        await using Stream body = await response.Content.ReadAsStreamAsync(stall.Token);
        await using CountingStream counted = new(body, file.StoredSize - offset, stall, StallTimeout, meter);
        byte[] buffer = ArrayPool<byte>.Shared.Rent(TransferBufferBytes);
        try
        {
            await using FileStream output = new(stored, offset == 0 ? FileMode.Create : FileMode.Append,
                                                FileAccess.Write, FileShare.None, 0, FileOptions.Asynchronous);
            int read;
            while ((read = await counted.ReadAsync(buffer, stall.Token)) > 0)
            {
                await output.WriteAsync(buffer.AsMemory(0, read), stall.Token);
            }
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
        if (offset + counted.Count != file.StoredSize)
        {
            // Short, not wrong: what arrived is kept and the next attempt resumes after it.
            throw new IOException($"object {file.Sha256}: the transfer ended early");
        }
    }

    /// <summary>A resumable object's complete stored bytes, verified into the partial the caller
    /// renames: a raw object is hashed where it is, a gzip one decompressed beside it.</summary>
    private static async Task FinishStoredAsync(ReleaseFile file, string stored, string partial, CancellationToken ct)
    {
        if (!file.Gzip)
        {
            if (!await HasContentAsync(stored, file, ct))
            {
                throw new InvalidDataException($"object {file.Sha256} does not match its hash");
            }
            return;
        }
        await using FileStream input = new(stored, FileMode.Open, FileAccess.Read, FileShare.Read,
                                           TransferBufferBytes, FileOptions.Asynchronous | FileOptions.SequentialScan);
        await using GZipStream content = new(input, CompressionMode.Decompress);
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        long written = await WriteContentAsync(content, file, partial, hash, ct);
        if (written != file.Size
            || Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant() != file.Sha256)
        {
            throw new InvalidDataException($"object {file.Sha256} does not match its hash");
        }
    }

    /// <summary>Write an object's content to its partial, hashing it, refusing more than its size.</summary>
    private static async Task<long> WriteContentAsync(Stream content, ReleaseFile file, string partial,
                                                      IncrementalHash hash, CancellationToken ct)
    {
        long written = 0;
        // Unbuffered: every write is already a whole chunk. The chunk buffer is pooled and no
        // larger than the object, so thousands of small objects cost no large allocations.
        byte[] buffer = ArrayPool<byte>.Shared.Rent((int)Math.Clamp(file.Size, 4096, TransferBufferBytes));
        try
        {
            await using FileStream output = new(partial, FileMode.Create, FileAccess.Write, FileShare.None,
                                                0, FileOptions.Asynchronous);
            int read;
            while ((read = await content.ReadAsync(buffer, ct)) > 0)
            {
                written += read;
                if (written > file.Size)
                {
                    throw new InvalidDataException($"object {file.Sha256} is larger than its release entry");
                }
                hash.AppendData(buffer, 0, read);
                await output.WriteAsync(buffer.AsMemory(0, read), ct);
            }
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
        return written;
    }

    private async Task FetchVerifiedAsync(Uri source, ReleaseFile file, string partial, TransferMeter meter,
                                          CancellationToken ct)
    {
        using CancellationTokenSource stall = CancellationTokenSource.CreateLinkedTokenSource(ct);
        stall.CancelAfter(StallTimeout);
        using HttpResponseMessage response = await _http.GetAsync(
            source, HttpCompletionOption.ResponseHeadersRead, stall.Token);
        RequireSameOrigin(source, response);
        if (response.StatusCode != HttpStatusCode.OK)
        {
            throw new HttpRequestException(
                $"object {file.Sha256}: HTTP {(int)response.StatusCode}", null, response.StatusCode);
        }
        await using Stream body = await response.Content.ReadAsStreamAsync(stall.Token);
        await using CountingStream stored = new(body, file.StoredSize, stall, StallTimeout, meter);
        await using Stream content = file.Gzip
            ? new GZipStream(stored, CompressionMode.Decompress, leaveOpen: true)
            : stored;
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        long written = await WriteContentAsync(content, file, partial, hash, stall.Token);
        // Drain what gzip left unread so the stored-size check sees the whole object.
        await stored.CopyToAsync(Stream.Null, stall.Token);
        if (stored.Count != file.StoredSize)
        {
            throw new InvalidDataException($"object {file.Sha256} has the wrong stored size");
        }
        if (written != file.Size
            || Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant() != file.Sha256)
        {
            throw new InvalidDataException($"object {file.Sha256} does not match its hash");
        }
    }

    /// <summary>Counts the stored bytes read (into the pass's meter too), refuses more than the
    /// release says, and restarts the stall timer on every read.</summary>
    private sealed class CountingStream(
        Stream inner, long limit, CancellationTokenSource stall, TimeSpan stallTimeout, TransferMeter meter)
        : Stream
    {
        public long Count { get; private set; }
        public override bool CanRead => true;
        public override bool CanSeek => false;
        public override bool CanWrite => false;
        public override long Length => throw new NotSupportedException();
        public override long Position
        {
            get => Count;
            set => throw new NotSupportedException();
        }

        public override int Read(byte[] buffer, int offset, int count) =>
            ReadAsync(buffer.AsMemory(offset, count)).AsTask().GetAwaiter().GetResult();

        public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct = default)
        {
            BandwidthThrottle? throttle = meter.Throttle;
            Memory<byte> slice = throttle is not null && buffer.Length > BandwidthThrottle.ThrottledChunkBytes
                ? buffer[..throttle.MaxReadSize(buffer.Length)]
                : buffer;
            long readStart = throttle is not null ? Stopwatch.GetTimestamp() : 0;
            int read = await inner.ReadAsync(slice, ct);
            double readSeconds = throttle is not null ? Stopwatch.GetElapsedTime(readStart).TotalSeconds : 0.0;
            Count += read;
            meter.Add(read);
            if (Count > limit)
            {
                throw new InvalidDataException("an object is larger than its release entry");
            }
            stall.CancelAfter(stallTimeout);
            if (throttle is not null && read > 0)
            {
                await throttle.PaceAsync(read, ct, readSeconds);
                stall.CancelAfter(stallTimeout);
            }
            return read;
        }

        public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken ct) =>
            ReadAsync(buffer.AsMemory(offset, count), ct).AsTask();

        public override void Flush() { }
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
    }
}
