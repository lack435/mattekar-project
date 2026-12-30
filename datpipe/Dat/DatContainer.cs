using System.Buffers;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.IO.Compression;
using Microsoft.Win32.SafeHandles;

namespace DatPipe.Dat;

/// <summary>One directory entry of a DAT file (retail BTEntry, 24 bytes).</summary>
internal readonly record struct DatEntry(
    uint Id, uint Offset, uint Size, bool IsCompressed, ushort Version, uint Date, uint Iteration);

/// <summary>
/// datpipe's own reader for a retail DAT container (issue #3982). Everything here is taken from the
/// retail client's own disk-controller routines (addresses below), not from any other reader:
/// <list type="bullet">
/// <item>File info at 0x140 (DiskFileInfo_t; CLBlockAllocator_OpenDataFile 0x675920): magic 0x5442,
/// block size at 0x144, B-tree root offset at 0x160.</item>
/// <item>Each stored object is a block chain (CLBlockAllocator_Load_Data 0x675480): a block's first
/// dword is the next block's file offset (0 on the last, bit 31 marks a free block, which a read
/// treats as corruption) and the rest is payload.</item>
/// <item>The directory is a B-tree of 0x6B4-byte nodes (BTNode): 62 child offsets, an entry count
/// (at most 61), then 61 24-byte entries; a node whose first child is 0 is a leaf
/// (BTree_Search 0x674160, BTree_Build_Id_List 0x674BC0).</item>
/// <item>An entry with flag bit 0 is compressed (DiskController_Decompress 0x671A20): the payload is
/// the uncompressed length (u32) and a zlib (RFC 1950) stream.</item>
/// </list>
/// The file is opened read-only and shares read and write, so a running client, which holds the
/// DATs for writing while granting read sharing (DiskDev_Open_File 0x677D80), does not block it.
/// Reads are positional and safe from several threads.
/// With an overlay folder (<see cref="DatOverlay"/>, issue #7539), the native client's records from a
/// DAT-patching server lie over the file's: a stored record replaces or adds an entry, a purged one is gone.
/// </summary>
internal sealed class DatContainer : IDisposable
{
    private const int FileInfoOffset = 0x140;
    private const uint FileMagic = 0x5442;
    private const int NodeChildCount = 62;
    private const int NodeEntryLimit = 61;
    private const int EntryBytes = 24;
    private const int NodeBytes = NodeChildCount * 4 + 4 + NodeEntryLimit * EntryBytes;
    private const uint FreeBlockBit = 0x80000000;
    private const uint IterationRecordId = 0xFFFF0001;

    private readonly SafeFileHandle Handle;
    private readonly long FileLength;
    private readonly int BlockSize;
    private readonly SortedDictionary<uint, DatEntry> Entries = new();
    private readonly List<uint> DirectoryWalkIds = new();
    // Parsed objects take several times their stored size, and a world-wide export passes over most of a
    // DAT once: past this many stored bytes the kept objects are dropped and parsed again if asked for (#8044).
    private const long CacheBudgetBytes = 64L << 20;
    private ConcurrentDictionary<uint, object> Cache = new();
    private long CachedBytes;
    private readonly SafeFileHandle? OverlayHandle;
    private readonly Dictionary<uint, long> OverlayOffsets = new();
    private readonly HashSet<uint> PurgedIds = new();
    private readonly DatEntry? InstalledIterationRecord;
    private readonly uint HighestAppliedIteration;

    private DatContainer(string path, SafeFileHandle handle, string? overlayDirectory)
    {
        Path = path;
        Handle = handle;
        FileLength = RandomAccess.GetLength(handle);
        var fileInfo = new byte[0x24];
        ReadExactly(FileInfoOffset, fileInfo);
        if (BinaryPrimitives.ReadUInt32LittleEndian(fileInfo) != FileMagic)
        {
            throw new InvalidDataException($"{path} is not a DAT file (no 0x5442 magic at 0x140)");
        }
        BlockSize = BinaryPrimitives.ReadInt32LittleEndian(fileInfo.AsSpan(0x04));
        if (BlockSize <= 4)
        {
            throw new InvalidDataException($"{path} has an invalid block size {BlockSize}");
        }
        var rootOffset = BinaryPrimitives.ReadUInt32LittleEndian(fileInfo.AsSpan(0x20));
        if (rootOffset != 0)
        {
            LoadDirectory(rootOffset, depth: 0);
        }
        if (Entries.TryGetValue(IterationRecordId, out DatEntry iterationRecord))
        {
            InstalledIterationRecord = iterationRecord;
        }
        if (overlayDirectory is not null && File.Exists(DatOverlay.FileFor(overlayDirectory, path)))
        {
            // The client appends to the overlay while it runs; sharing writes lets the export read it then.
            OverlayHandle = File.OpenHandle(DatOverlay.FileFor(overlayDirectory, path), FileMode.Open, FileAccess.Read,
                FileShare.ReadWrite | FileShare.Delete, FileOptions.RandomAccess);
            ApplyOverlay(DatOverlay.Read(OverlayHandle, out HighestAppliedIteration));
        }
    }

    private void ApplyOverlay(Dictionary<uint, DatOverlay.Record> records)
    {
        foreach (var (id, record) in records.OrderBy(pair => pair.Key))
        {
            if (record.IsPurged)
            {
                PurgedIds.Add(id);
                Entries.Remove(id);
                continue;
            }
            if (!Entries.ContainsKey(id))
            {
                DirectoryWalkIds.Add(id); // an added record follows the file's own walk order
            }
            Entries[id] = new DatEntry(id, 0, record.Size, record.IsCompressed, 0, 0, record.Iteration);
            OverlayOffsets[id] = record.PayloadOffset;
        }
        if (PurgedIds.Count != 0)
        {
            DirectoryWalkIds.RemoveAll(PurgedIds.Contains);
        }
    }

    public string Path { get; }

    public int Count => Entries.Count;

    /// <summary>Every object id in the file, in ascending order.</summary>
    public IEnumerable<uint> Ids => Entries.Keys;

    /// <summary>Every object id in the file in directory walk order: each B-tree node's children
    /// before the node's own entries. Exports that keep the first cell seen (a shape's canonical
    /// surface list, a landblock's cell order) were built on this order; keep it for them so their
    /// output stays the same. Everything else should use the ascending <see cref="Ids"/>.</summary>
    public IReadOnlyList<uint> DirectoryOrderIds => DirectoryWalkIds;

    /// <summary>The file's iteration: the first int32 of its 0xFFFF0001 iteration record (12 bytes:
    /// the iteration, its negation, and 1 on the DATs seen), or 0 when the file has no such record.</summary>
    public int Iteration =>
        TryReadBytes(IterationRecordId) is { Length: >= 4 } record ? BinaryPrimitives.ReadInt32LittleEndian(record) : 0;

    /// <summary>Highest installed or completed patch iteration, matching the native DDD client.</summary>
    public uint EffectiveIteration
    {
        get
        {
            if (InstalledIterationRecord is not DatEntry entry)
            {
                return HighestAppliedIteration;
            }
            byte[] stored = ReadChain(entry.Offset, checked((int)entry.Size));
            byte[] record = entry.IsCompressed ? Decompress(IterationRecordId, stored) : stored;
            return Math.Max(DatIterationSet.ReadHighest(record), HighestAppliedIteration);
        }
    }

    /// <summary>Open a DAT, with the records in <paramref name="overlayDirectory"/>'s overlay for it laid over.</summary>
    public static DatContainer Open(string path, string? overlayDirectory = null)
    {
        var handle = File.OpenHandle(path, FileMode.Open, FileAccess.Read,
            FileShare.ReadWrite | FileShare.Delete, FileOptions.RandomAccess);
        try
        {
            return new DatContainer(path, handle, overlayDirectory);
        }
        catch
        {
            handle.Dispose();
            throw;
        }
    }

    public bool Contains(uint id) => Entries.ContainsKey(id);

    /// <summary>Whether the server's overlay deleted this record, as opposed to the DAT never having it.</summary>
    public bool IsPurged(uint id) => PurgedIds.Contains(id);

    public bool TryGetEntry(uint id, out DatEntry entry) => Entries.TryGetValue(id, out entry);

    /// <summary>The object's bytes, decompressed when the entry is compressed.</summary>
    public byte[] ReadBytes(uint id)
    {
        if (!Entries.TryGetValue(id, out var entry))
        {
            throw new InvalidDataException($"0x{id:X8} is not in {System.IO.Path.GetFileName(Path)}");
        }
        byte[] stored;
        if (OverlayOffsets.TryGetValue(id, out var overlayOffset))
        {
            stored = new byte[checked((int)entry.Size)];
            ReadExactly(OverlayHandle!, overlayOffset, stored);
        }
        else
        {
            stored = ReadChain(entry.Offset, checked((int)entry.Size));
        }
        return entry.IsCompressed ? Decompress(id, stored) : stored;
    }

    /// <summary>The object's bytes, or null when the file has no such id.</summary>
    public byte[]? TryReadBytes(uint id) => Entries.ContainsKey(id) ? ReadBytes(id) : null;

    /// <summary>Parse an object and keep it for later calls, within the cache's budget. Callers share the
    /// instance, so none may change it.</summary>
    public ObjectType Get<ObjectType>(uint id) where ObjectType : class, IDatObject<ObjectType>
    {
        var cache = Volatile.Read(ref Cache);
        if (cache.TryGetValue(id, out var kept))
        {
            return (ObjectType)kept;
        }
        var value = Read<ObjectType>(id);
        if (!cache.TryAdd(id, value))
        {
            return (ObjectType)cache[id];  // another thread read it meanwhile
        }
        if (Interlocked.Add(ref CachedBytes, Entries[id].Size) > CacheBudgetBytes &&
            Interlocked.CompareExchange(ref Cache, new ConcurrentDictionary<uint, object>(), cache) == cache)
        {
            Interlocked.Exchange(ref CachedBytes, 0);
        }
        return value;
    }

    /// <summary>Parse an object without keeping it (for large, rarely repeated reads).</summary>
    public ObjectType Read<ObjectType>(uint id) where ObjectType : class, IDatObject<ObjectType> =>
        Parse<ObjectType>(id, ReadBytes(id));

    /// <summary>Parse an object from bytes the caller already read from this file.</summary>
    public ObjectType Parse<ObjectType>(uint id, byte[] bytes) where ObjectType : class, IDatObject<ObjectType>
    {
        var cursor = new DatCursor(bytes);
        try
        {
            var value = ObjectType.Unpack(id, ref cursor);
            // Every layout accounts for its whole record; trailing bytes mean the layout is wrong.
            if (cursor.Remaining != 0)
            {
                throw new InvalidDataException($"{cursor.Remaining} byte(s) left after the record");
            }
            return value;
        }
        catch (InvalidDataException exception)
        {
            throw new InvalidDataException(
                $"0x{id:X8} in {System.IO.Path.GetFileName(Path)} ({typeof(ObjectType).Name}): " +
                exception.Message, exception);
        }
    }

    public void Dispose()
    {
        Handle.Dispose();
        OverlayHandle?.Dispose();
    }

    private static byte[] Decompress(uint id, byte[] stored)
    {
        if (stored.Length < 16)
        {
            throw new InvalidDataException($"compressed 0x{id:X8} is too short ({stored.Length} bytes)");
        }
        var length = checked((int)BinaryPrimitives.ReadUInt32LittleEndian(stored));
        var output = new byte[length];
        using var zlib = new ZLibStream(new MemoryStream(stored, 4, stored.Length - 4), CompressionMode.Decompress);
        zlib.ReadExactly(output);
        return output;
    }

    private void LoadDirectory(uint nodeOffset, int depth)
    {
        if (depth > 32)
        {
            throw new InvalidDataException($"{Path}: directory is deeper than any valid B-tree");
        }
        var node = ReadChain(nodeOffset, NodeBytes);
        var count = BinaryPrimitives.ReadInt32LittleEndian(node.AsSpan(NodeChildCount * 4));
        if (count < 0 || count > NodeEntryLimit)
        {
            throw new InvalidDataException($"{Path}: directory node at 0x{nodeOffset:X} has {count} entries");
        }
        var isLeaf = BinaryPrimitives.ReadUInt32LittleEndian(node) == 0;
        var nodeIds = new uint[count];
        for (var index = 0; index <= count; ++index)
        {
            if (!isLeaf)
            {
                var child = BinaryPrimitives.ReadUInt32LittleEndian(node.AsSpan(index * 4));
                // Some DAT editing tools write a leaf with garbage child slots (0xCDCDCDCD, the MSVC
                // debug fill) instead of zero (#7538). Retail only searches the tree, so following
                // such a slot is a failed read there, i.e. a miss; skip one that lies outside the file.
                if (child != 0 && IsInFile(child))
                {
                    LoadDirectory(child, depth + 1);
                }
            }
            if (index == count)
            {
                break;
            }
            var raw = node.AsSpan(NodeChildCount * 4 + 4 + index * EntryBytes, EntryBytes);
            var flags = BinaryPrimitives.ReadUInt32LittleEndian(raw);
            var entry = new DatEntry(
                Id: BinaryPrimitives.ReadUInt32LittleEndian(raw[4..]),
                Offset: BinaryPrimitives.ReadUInt32LittleEndian(raw[8..]),
                Size: BinaryPrimitives.ReadUInt32LittleEndian(raw[12..]),
                IsCompressed: (flags & 1) != 0,
                Version: (ushort)(flags >> 16),
                Date: BinaryPrimitives.ReadUInt32LittleEndian(raw[16..]),
                Iteration: BinaryPrimitives.ReadUInt32LittleEndian(raw[20..]));
            Entries[entry.Id] = entry;
            nodeIds[index] = entry.Id;
        }
        DirectoryWalkIds.AddRange(nodeIds);
    }

    private bool IsInFile(uint offset) => offset + 4L <= FileLength;

    // The most a chain read takes in one go.
    private const int ReadAheadBytes = 256 * 1024;

    /// <summary>An object's payload, gathered from its block chain. A chain nearly always lies in one piece in
    /// the file, so the blocks still to come are read along with the one asked for and used while the links
    /// follow on; one read per block made every thread wait on the one file handle (issue #8044). After a
    /// jump the read-ahead starts small again, so a scattered chain costs little more than its own blocks.</summary>
    private byte[] ReadChain(uint offset, int size)
    {
        var output = new byte[size];
        var written = 0;
        var next = offset;
        byte[]? window = null;
        long windowStart = 0;
        var windowBytes = 0;
        try
        {
            while (written < size)
            {
                var take = Math.Min(BlockSize - 4, size - written);
                if (next == 0 || (next & FreeBlockBit) != 0 || next + 4L + take > FileLength)
                {
                    throw new InvalidDataException(
                        $"{Path}: block chain from 0x{offset:X} breaks at 0x{next:X} after {written} of {size} bytes");
                }
                if (next < windowStart || next + 4L + take > windowStart + windowBytes)
                {
                    var jumped = window is not null && next != windowStart + windowBytes;
                    var blocksLeft = (size - written + BlockSize - 5) / (BlockSize - 4);
                    var blocks = Math.Min(blocksLeft, jumped ? 4 : Math.Max(1, ReadAheadBytes / BlockSize));
                    // The last block's payload may end before the block does.
                    var wanted = Math.Min((long)blocks * BlockSize, size - written + 4L * blocks);
                    window ??= ArrayPool<byte>.Shared.Rent(checked((int)wanted));
                    windowStart = next;
                    windowBytes = (int)Math.Min(Math.Min(wanted, window.Length), FileLength - next);
                    ReadExactly(next, window.AsSpan(0, windowBytes));
                }
                var span = window.AsSpan((int)(next - windowStart), 4 + take);
                span[4..].CopyTo(output.AsSpan(written));
                written += take;
                next = BinaryPrimitives.ReadUInt32LittleEndian(span);
            }
        }
        finally
        {
            if (window is not null) ArrayPool<byte>.Shared.Return(window);
        }
        return output;
    }

    private void ReadExactly(long offset, Span<byte> destination) => ReadExactly(Handle, offset, destination);

    private void ReadExactly(SafeFileHandle handle, long offset, Span<byte> destination)
    {
        var done = 0;
        while (done < destination.Length)
        {
            var read = RandomAccess.Read(handle, destination[done..], offset + done);
            if (read <= 0)
            {
                throw new EndOfStreamException($"{Path}: read past the end at 0x{offset + done:X}");
            }
            done += read;
        }
    }
}

/// <summary>A DAT object type datpipe parses itself.</summary>
internal interface IDatObject<SelfType> where SelfType : class, IDatObject<SelfType>
{
    static abstract SelfType Unpack(uint id, ref DatCursor cursor);
}
