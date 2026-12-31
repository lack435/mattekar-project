using System.Buffers;
using System.Security.Cryptography;
using Microsoft.Win32.SafeHandles;

namespace DatPipe;

/// <summary>
/// One archive record. Its payload waits in <see cref="RuntimeContentSpool"/>'s temporary file until the
/// archive is written, so a corpus of a gigabyte of textures does not have to fit in memory (issue #8044).
/// </summary>
internal sealed record RuntimeContentRecord
{
    // A smaller payload costs less in memory than a file read does.
    private const int SpoolThresholdBytes = 1024;
    private const int ReadChunkBytes = 256 * 1024;
    // More attempts than this save little for the time they take (#10448).
    private const int PackAttempts = 4;

    private readonly ReadOnlyMemory<byte> Inline;
    private readonly RuntimeContentSpool? Spool;
    private readonly long SpoolOffset;

    internal RuntimeContentRecord(RuntimeContentKind kind, uint sourceId, uint variant, ReadOnlyMemory<byte> payload)
    {
        Kind = kind;
        SourceId = sourceId;
        Variant = variant;
        PayloadLength = payload.Length;
        // Not worth unpacking for less than 1 part in 32.
        var buffer = ArrayPool<byte>.Shared.Rent(payload.Length);
        try
        {
            var packed = Lz4Block.Compress(payload.Span, buffer.AsSpan(0, payload.Length - payload.Length / 32), PackAttempts);
            IsPacked = packed > 0;
            var stored = IsPacked ? buffer.AsSpan(0, packed) : payload.Span;
            StoredLength = stored.Length;
            StoredSha256 = SHA256.HashData(stored);
            if (StoredLength < SpoolThresholdBytes)
            {
                Inline = IsPacked ? stored.ToArray() : payload;
                return;
            }
            Spool = RuntimeContentSpool.Shared;
            SpoolOffset = Spool.Append(stored);
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
    }

    internal RuntimeContentKind Kind { get; }

    internal uint SourceId { get; init; }

    internal uint Variant { get; init; }

    internal int PayloadLength { get; }

    /// <summary>Whether the stored bytes are an LZ4 block of the payload (<see cref="Lz4Block"/>), or the payload itself.</summary>
    internal bool IsPacked { get; }

    internal int StoredLength { get; }

    /// <summary>Of the stored bytes. Equal payloads have equal stored bytes.</summary>
    internal byte[] StoredSha256 { get; }

    /// <summary>The whole payload, read back into memory.</summary>
    internal ReadOnlyMemory<byte> Payload
    {
        get
        {
            var stored = Inline;
            if (Spool is not null)
            {
                var bytes = new byte[StoredLength];
                Spool.Read(SpoolOffset, bytes);
                stored = bytes;
            }
            if (!IsPacked)
            {
                return stored;
            }
            var payload = new byte[PayloadLength];
            Lz4Block.Decompress(stored.Span, payload);
            return payload;
        }
    }

    /// <summary>The payload's first bytes, as many as fill <paramref name="start"/> or as there are.</summary>
    internal ReadOnlySpan<byte> PayloadStart(Span<byte> start)
    {
        start = start[..Math.Min(start.Length, PayloadLength)];
        if (IsPacked)
        {
            Payload.Span[..start.Length].CopyTo(start);
        }
        else if (Spool is null)
        {
            Inline.Span[..start.Length].CopyTo(start);
        }
        else
        {
            Spool.Read(SpoolOffset, start);
        }
        return start;
    }

    /// <summary>Hand the stored bytes to <paramref name="consume"/> in order, a piece at a time.</summary>
    internal void ReadStored(ReadOnlySpanAction<byte, object?> consume)
    {
        if (Spool is null)
        {
            consume(Inline.Span, null);
            return;
        }
        var buffer = ArrayPool<byte>.Shared.Rent(Math.Min(StoredLength, ReadChunkBytes));
        try
        {
            for (var done = 0; done < StoredLength;)
            {
                var piece = buffer.AsSpan(0, Math.Min(buffer.Length, StoredLength - done));
                Spool.Read(SpoolOffset + done, piece);
                consume(piece, null);
                done += piece.Length;
            }
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
    }

    /// <summary>
    /// Add the payload to an archive's content id. Never the stored bytes: the id names what the archive holds,
    /// however it is packed, and the game folds the cursors' id again from the payloads it reads.
    /// </summary>
    internal void AppendPayloadTo(IncrementalHash hash)
    {
        if (!IsPacked)
        {
            ReadStored((piece, _) => hash.AppendData(piece));
            return;
        }
        var stored = ArrayPool<byte>.Shared.Rent(StoredLength);
        var payload = ArrayPool<byte>.Shared.Rent(PayloadLength);
        try
        {
            if (Spool is null)
            {
                Inline.Span.CopyTo(stored);
            }
            else
            {
                Spool.Read(SpoolOffset, stored.AsSpan(0, StoredLength));
            }
            Lz4Block.Decompress(stored.AsSpan(0, StoredLength), payload.AsSpan(0, PayloadLength));
            hash.AppendData(payload, 0, PayloadLength);
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(payload);
            ArrayPool<byte>.Shared.Return(stored);
        }
    }

    // Part of runtime-content-archive-self-test: payloads kept in memory and in the file, written from
    // several threads at once, read back as they were, whole and in pieces.
    internal static void SelfTest()
    {
        int[] lengths = [0, 1, 12, 13, 64, SpoolThresholdBytes - 1, SpoolThresholdBytes, ReadChunkBytes, 3 * ReadChunkBytes + 17];
        byte[] Payload(int index)
        {
            var bytes = new byte[lengths[index % lengths.Length]];
            // Half of them with nothing to pack, half with runs and repeats.
            new Random(index).NextBytes(index % 2 == 0 ? bytes : bytes.AsSpan(0, bytes.Length / 3));
            return bytes;
        }
        var records = ParallelExport.Map(Enumerable.Range(0, 48).ToArray(),
            index => new RuntimeContentRecord(default, (uint)index, 0, Payload(index)));
        foreach (var record in records)
        {
            var expected = Payload((int)record.SourceId);
            using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            record.AppendPayloadTo(hash);
            var payloadSha256 = hash.GetHashAndReset();
            record.ReadStored((piece, _) => hash.AppendData(piece));
            if (!record.PayloadStart(new byte[64]).SequenceEqual(expected.AsSpan(0, Math.Min(64, expected.Length)))
                || !record.Payload.Span.SequenceEqual(expected) || !payloadSha256.AsSpan().SequenceEqual(SHA256.HashData(expected))
                || !hash.GetHashAndReset().AsSpan().SequenceEqual(record.StoredSha256)
                || record.IsPacked != (record.SourceId % 2 == 1 && expected.Length >= 64))
            {
                throw new InvalidOperationException($"runtime content record {record.SourceId} did not read back as written");
            }
        }
    }
}

/// <summary>
/// The temporary file this process's finished payloads wait in. Windows deletes it when the process ends,
/// however it ends. Appends and reads are safe from several threads.
/// </summary>
internal sealed class RuntimeContentSpool
{
    private static readonly Lazy<RuntimeContentSpool> Instance = new(() => new RuntimeContentSpool());

    private readonly SafeFileHandle Handle;
    private long Length;

    private RuntimeContentSpool()
    {
        System.IO.Directory.CreateDirectory(Directory);
        var path = Path.Combine(Directory, $".runtime-content.{Guid.NewGuid():N}.spool.tmp");
        Handle = File.OpenHandle(path, FileMode.CreateNew, FileAccess.ReadWrite, FileShare.Read | FileShare.Delete,
            FileOptions.DeleteOnClose);
    }

    /// <summary>Where the file goes: the export's output folder, whose drive has to hold the archive anyway.</summary>
    internal static string Directory { get; set; } = Path.GetTempPath();

    internal static RuntimeContentSpool Shared => Instance.Value;

    internal long Append(ReadOnlySpan<byte> bytes)
    {
        var offset = Interlocked.Add(ref Length, bytes.Length) - bytes.Length;
        RandomAccess.Write(Handle, bytes, offset);
        return offset;
    }

    internal void Read(long offset, Span<byte> bytes)
    {
        while (!bytes.IsEmpty)
        {
            var count = RandomAccess.Read(Handle, bytes, offset);
            if (count == 0)
            {
                throw new EndOfStreamException("a finished payload is missing from the temporary file");
            }
            bytes = bytes[count..];
            offset += count;
        }
    }
}
