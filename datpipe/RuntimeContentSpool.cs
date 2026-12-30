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

    private readonly ReadOnlyMemory<byte> Inline;
    private readonly RuntimeContentSpool? Spool;
    private readonly long SpoolOffset;

    internal RuntimeContentRecord(RuntimeContentKind kind, uint sourceId, uint variant, ReadOnlyMemory<byte> payload)
    {
        Kind = kind;
        SourceId = sourceId;
        Variant = variant;
        PayloadLength = payload.Length;
        PayloadSha256 = SHA256.HashData(payload.Span);
        if (payload.Length < SpoolThresholdBytes)
        {
            Inline = payload;
            return;
        }
        Spool = RuntimeContentSpool.Shared;
        SpoolOffset = Spool.Append(payload.Span);
    }

    internal RuntimeContentKind Kind { get; }

    internal uint SourceId { get; init; }

    internal uint Variant { get; init; }

    internal int PayloadLength { get; }

    internal byte[] PayloadSha256 { get; }

    /// <summary>The whole payload, read back into memory; <see cref="ReadPayload"/> passes it on in pieces.</summary>
    internal ReadOnlyMemory<byte> Payload
    {
        get
        {
            if (Spool is null)
            {
                return Inline;
            }
            var bytes = new byte[PayloadLength];
            Spool.Read(SpoolOffset, bytes);
            return bytes;
        }
    }

    /// <summary>The payload's first bytes, as many as fill <paramref name="start"/> or as there are.</summary>
    internal ReadOnlySpan<byte> PayloadStart(Span<byte> start)
    {
        start = start[..Math.Min(start.Length, PayloadLength)];
        if (Spool is null)
        {
            Inline.Span[..start.Length].CopyTo(start);
        }
        else
        {
            Spool.Read(SpoolOffset, start);
        }
        return start;
    }

    /// <summary>Hand the payload to <paramref name="consume"/> in order, a piece at a time.</summary>
    internal void ReadPayload(ReadOnlySpanAction<byte, object?> consume)
    {
        if (Spool is null)
        {
            consume(Inline.Span, null);
            return;
        }
        var buffer = ArrayPool<byte>.Shared.Rent(Math.Min(PayloadLength, ReadChunkBytes));
        try
        {
            for (var done = 0; done < PayloadLength;)
            {
                var piece = buffer.AsSpan(0, Math.Min(buffer.Length, PayloadLength - done));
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

    internal void AppendPayloadTo(IncrementalHash hash) => ReadPayload((piece, _) => hash.AppendData(piece));

    // Part of runtime-content-archive-self-test: payloads kept in memory and in the file, written from
    // several threads at once, read back as they were, whole and in pieces.
    internal static void SelfTest()
    {
        int[] lengths = [0, 1, SpoolThresholdBytes - 1, SpoolThresholdBytes, ReadChunkBytes, 3 * ReadChunkBytes + 17];
        byte[] Payload(int index)
        {
            var bytes = new byte[lengths[index % lengths.Length]];
            new Random(index).NextBytes(bytes);
            return bytes;
        }
        var records = ParallelExport.Map(Enumerable.Range(0, 48).ToArray(),
            index => new RuntimeContentRecord(default, (uint)index, 0, Payload(index)));
        foreach (var record in records)
        {
            var expected = Payload((int)record.SourceId);
            using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            record.AppendPayloadTo(hash);
            if (!record.PayloadStart(new byte[64]).SequenceEqual(expected.AsSpan(0, Math.Min(64, expected.Length)))
                || !record.Payload.Span.SequenceEqual(expected) || !record.PayloadSha256.AsSpan().SequenceEqual(SHA256.HashData(expected))
                || !hash.GetHashAndReset().AsSpan().SequenceEqual(record.PayloadSha256))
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
