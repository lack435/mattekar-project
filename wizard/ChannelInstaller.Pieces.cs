using System.IO;
using System.IO.Compression;
using System.Net;
using System.Net.Http;
using System.Security.Cryptography;
using Microsoft.Win32.SafeHandles;

namespace ACSetupWizard;

/// <summary>What assembling one pieced file did: pieces downloaded (and their stored bytes) and
/// pieces copied from the seed version.</summary>
public readonly record struct PieceTally(int Fetched, long FetchedBytes, int Reused);

public sealed partial class ChannelInstaller
{
    /// <summary>Pieces of one file in flight at once. A pieced file is one large object in the
    /// pass's queue; its pieces (a few hundred KiB each) are fetched beside each other.</summary>
    public const int PieceWorkers = 16;

    /// <summary>Build a pieced file (release format v2, #3510) at path: every piece the seed version
    /// holds is copied from its byte range there (hashed first; a damaged range is downloaded
    /// instead), the rest are downloaded, each written at its offset into a temporary file that
    /// takes path's name only once the whole file matches its SHA-256. progress gets each piece's
    /// size as it lands.</summary>
    private async Task<PieceTally> AssemblePiecedAsync(Uri baseUri, ReleaseFile file, string path, InstallSeed? seed,
                                                       TransferMeter meter, Action<long> progress,
                                                       CancellationToken ct, int? pieceWorkers = null)
    {
        IReadOnlyList<ReleasePiece> pieces = file.Pieces!;
        long[] offsets = new long[pieces.Count];
        for (int index = 1; index < pieces.Count; index++)
        {
            offsets[index] = offsets[index - 1] + pieces[index - 1].Size;
        }
        string partial = TemporaryPath(path);
        int fetched = 0, reused = 0;
        long fetchedBytes = 0;
        try
        {
            using (SafeFileHandle handle = File.OpenHandle(partial, FileMode.CreateNew, FileAccess.Write,
                                                           FileShare.None, FileOptions.Asynchronous, file.Size))
            {
                RandomAccess.SetLength(handle, file.Size);
                ParallelOptions options = new()
                {
                    MaxDegreeOfParallelism = Math.Max(1, pieceWorkers ?? PieceWorkers),
                    CancellationToken = ct,
                };
                await Parallel.ForEachAsync(Enumerable.Range(0, pieces.Count), options, async (index, token) =>
                {
                    ReleasePiece piece = pieces[index];
                    byte[]? content = seed?.PieceBySha256 is { } held && held.TryGetValue(piece.Sha256, out SeedPiece? at)
                        ? await ReadSeedPieceAsync(at, piece, token) : null;
                    if (content is null)
                    {
                        content = await FetchPieceAsync(baseUri, piece, file.Path, meter, token);
                        Interlocked.Increment(ref fetched);
                        Interlocked.Add(ref fetchedBytes, piece.StoredSize);
                    }
                    else
                    {
                        Interlocked.Increment(ref reused);
                    }
                    await RandomAccess.WriteAsync(handle, content, offsets[index], token);
                    progress(piece.Size);
                });
            }
            if (!await HasContentAsync(partial, file, ct))
            {
                long actualLen = File.Exists(partial) ? new FileInfo(partial).Length : -1;
                throw new InvalidDataException(
                    $"{file.Path}: its pieces do not join to its hash (len={actualLen}/{file.Size}, fetched={fetched}, reused={reused})");
            }
            ReplaceName(partial, path);
            return new PieceTally(fetched, fetchedBytes, reused);
        }
        finally
        {
            DeleteIfPresent(partial);
        }
    }

    /// <summary>A piece's bytes from the seed version, or null when they are not there intact.</summary>
    private static async Task<byte[]?> ReadSeedPieceAsync(SeedPiece at, ReleasePiece piece, CancellationToken ct)
    {
        if (at.Size != piece.Size)
        {
            return null;
        }
        try
        {
            using SafeFileHandle handle = File.OpenHandle(at.Path, FileMode.Open, FileAccess.Read, FileShare.Read,
                                                          FileOptions.Asynchronous);
            byte[] content = new byte[piece.Size];
            int filled = 0;
            while (filled < content.Length)
            {
                int read = await RandomAccess.ReadAsync(handle, content.AsMemory(filled), at.Offset + filled, ct);
                if (read == 0)
                {
                    return null;
                }
                filled += read;
            }
            return Convert.ToHexString(SHA256.HashData(content)).ToLowerInvariant() == piece.Sha256 ? content : null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    /// <summary>One piece's content, downloaded and verified, retried as an object is.</summary>
    private async Task<byte[]> FetchPieceAsync(Uri baseUri, ReleasePiece piece, string filePath, TransferMeter meter,
                                               CancellationToken ct)
    {
        Uri source = new(baseUri, $"objects/{piece.Sha256}");
        for (int attempt = 1; ; attempt++)
        {
            try
            {
                return await FetchPieceOnceAsync(source, piece, meter, ct);
            }
            catch (Exception exception) when (!ct.IsCancellationRequested
                                              && exception is HttpRequestException or IOException
                                                  or InvalidDataException or OperationCanceledException)
            {
                string why = exception is OperationCanceledException
                    ? $"no data for {StallTimeout.TotalSeconds:N0} s" : exception.Message;
                if (attempt == Attempts)
                {
                    throw new IOException(
                        $"could not download a piece of {filePath} after {Attempts} attempts: {why}", exception);
                }
                Note?.Invoke($"download: retrying a piece of {filePath} (attempt {attempt} of {Attempts} failed: {why})");
            }
        }
    }

    private async Task<byte[]> FetchPieceOnceAsync(Uri source, ReleasePiece piece, TransferMeter meter,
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
                $"object {piece.Sha256}: HTTP {(int)response.StatusCode}", null, response.StatusCode);
        }
        await using Stream body = await response.Content.ReadAsStreamAsync(stall.Token);
        await using CountingStream stored = new(body, piece.StoredSize, stall, StallTimeout, meter);
        await using Stream content = piece.Gzip
            ? new GZipStream(stored, CompressionMode.Decompress, leaveOpen: true)
            : stored;
        byte[] buffer = new byte[piece.Size];
        int filled = 0;
        int read;
        while (filled < buffer.Length && (read = await content.ReadAsync(buffer.AsMemory(filled), stall.Token)) > 0)
        {
            filled += read;
        }
        // Anything past the piece's size is wrong bytes; drain the rest so the stored size is checked.
        if (filled == buffer.Length && await content.ReadAsync(new byte[1], stall.Token) > 0)
        {
            throw new InvalidDataException($"object {piece.Sha256} is larger than its release entry");
        }
        await stored.CopyToAsync(Stream.Null, stall.Token);
        if (stored.Count != piece.StoredSize || filled != buffer.Length
            || Convert.ToHexString(SHA256.HashData(buffer)).ToLowerInvariant() != piece.Sha256)
        {
            throw new InvalidDataException($"object {piece.Sha256} does not match its hash");
        }
        return buffer;
    }
}
