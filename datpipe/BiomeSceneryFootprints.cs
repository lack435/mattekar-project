using System.Buffers.Binary;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Projects the current-tree scene/scenery ground contact into per-landblock exclusion
/// bitmasks for the biome producers and writes them as the ACBF artifact: a SceneryGen
/// placement's bounded disc, a static's opaque geometry near the terrain (#4469), and a
/// building's walls, plus its disc when it has a portal.
///
/// Every target landblock carries its own status. A target fails closed (status
/// nonzero, no masks) only when one of the nine source blocks in its Moore closure
/// could not be read, generated, validated, or referenced a model whose footprint is
/// missing or wider than the closure guarantees. Other targets are unaffected, so a
/// whole-world run degrades block by block instead of hiding the world.
/// </summary>
internal static partial class BiomeSceneryFootprints
{
    public const string ArtifactFileName = "biome_scenery_footprints_v1.acbf";

    private const string ProducerRevision =
        "adr-0030-scene-and-scenery-footprint-v6";
    private const int GridSide = 8;
    private const float CellMeters = 24.0f;
    private const float BlockMeters = GridSide * CellMeters;
    private const int WorldSide = 0xFF;
    private const int MaximumTargetBlocks = WorldSide * WorldSide;
    private const int MaximumPlacementsPerBlock = 1024;
    private static readonly int[] FineGridSides = { 32, 64, 128 };
    private static readonly uint[] ProofCenters = BiomeProductionSource.CenterWords;

    private static readonly byte[] Magic = "ACBF"u8.ToArray();
    private const ushort FormatVersion = 1;
    private const int HeaderBytes = 104;
    private const int DirectoryEntryBytes = 20;
    // coarse 8x8 (1 word) + 32x32 (16) + 64x64 (64) + 128x128 (256) = 337 words.
    private const int RecordWords = 1 + 16 + 64 + 256;
    private const int RecordBytes = RecordWords * 8;

    /// <summary>Per-target outcome. Zero is complete; every other value fails the target closed.</summary>
    internal enum TargetStatus : byte
    {
        Complete = 0,
        SourceMissing = 1,
        SourceGenerationFailed = 2,
        PlacementCapExceeded = 3,
        PlacementInvalid = 4,
        ModelMissing = 5,
        FootprintExceedsClosure = 6,
    }

    /// <summary>`ContactTriangles` holds the model's opaque triangles (three model-local
    /// corners each, metres), the geometry a static's ground contact is cut from (#4469).</summary>
    internal readonly record struct CertifiedFootprint(
        uint ModelId,
        Vector2 CenterMeters,
        float RadiusMeters,
        byte[] SourceHash,
        Vector3[]? ContactTriangles = null);

    /// <summary>The value is the byte the input hash records (scenery was 1 and statics 0).</summary>
    internal enum PlacementKind : byte
    {
        Static = 0,
        Scenery = 1,
        Building = 2,
    }

    /// <summary>`Rotation` poses a static's or building's contact geometry; SceneryGen rows
    /// stamp a heading-invariant disc and leave it the identity.</summary>
    internal readonly record struct Placement(
        uint SourceWord,
        uint SourceOrdinal,
        uint ModelId,
        Vector3 PositionMeters,
        float HeadingDegrees,
        float Scale,
        PlacementKind Kind)
    {
        public Quaternion Rotation { get; init; } = Quaternion.Identity;
    }

    internal sealed class ProjectionResult
    {
        public required bool Complete { get; init; }
        public required string FailureCode { get; init; }
        /// <summary>Status per target, in ascending word order; every target is present.</summary>
        public required SortedDictionary<uint, TargetStatus> Statuses { get; init; }
        /// <summary>Coarse 8x8 masks for complete targets only.</summary>
        public required SortedDictionary<uint, ulong> Masks { get; init; }
        /// <summary>Fine masks by grid side, for complete targets only.</summary>
        public required SortedDictionary<int, SortedDictionary<uint, ulong[]>> FineMasks
        {
            get;
            init;
        }
        public required byte[] InputHash { get; init; }
        public required int PlacementCount { get; init; }
        public required int ModelCount { get; init; }
        public required int SourceBlockCount { get; init; }

        public int CompleteCount => Statuses.Values.Count(status => status == TargetStatus.Complete);
    }

    /// <summary>Every exterior landblock word, ascending.</summary>
    internal static uint[] WorldTargets()
    {
        var words = new uint[MaximumTargetBlocks];
        int index = 0;
        for (int x = 0; x < WorldSide; ++x)
        {
            for (int y = 0; y < WorldSide; ++y)
            {
                words[index++] = checked((uint)((x << 8) | y));
            }
        }
        return words;
    }

    public static int Export(
        string outDir,
        IReadOnlyCollection<uint>? targetWords = null,
        bool wholeWorld = false)
    {
        if (Dats.Cell is null)
        {
            throw new InvalidOperationException("client_cell_1.dat is not loaded");
        }
        DatRegion region = Dats.Portal.Get<DatRegion>(0x13000000);
        uint[] targets;
        if (wholeWorld)
        {
            targets = WorldTargets();
        }
        else if (targetWords is null)
        {
            targets = ProofCenters;
        }
        else
        {
            targets = BiomeProductionSource.RegionalTargets(
                targetWords.Min(), checked((int)Math.Sqrt(targetWords.Count)));
            if (!targets.SequenceEqual(targetWords.Order()))
            {
                throw new InvalidDataException("biome scenery region must be one canonical square");
            }
        }
        ProjectionResult result = ProjectCurrentTree(targets, region);
        byte[] artifact = Serialize(result);

        Directory.CreateDirectory(outDir);
        string path = Path.Combine(outDir, ArtifactFileName);
        FileReplace.WriteAtomic(path, temporary => File.WriteAllBytes(temporary, artifact));

        int failed = result.Statuses.Count - result.CompleteCount;
        var failureCounts = result.Statuses.Values
            .Where(status => status != TargetStatus.Complete)
            .GroupBy(status => status)
            .OrderBy(group => group.Key)
            .Select(group => $"{group.Key}={group.Count()}");
        Console.WriteLine(
            $"biome scenery footprints: {result.CompleteCount:N0}/{result.Statuses.Count:N0} targets complete" +
            (failed > 0 ? $" ({string.Join(", ", failureCounts)})" : "") +
            $"; {result.PlacementCount:N0} placements, {result.ModelCount:N0} models, " +
            $"{artifact.Length:N0} bytes -> {path}");
        return result.CompleteCount > 0 ? 0 : 1;
    }

    internal static ProjectionResult Project(
        IReadOnlyCollection<uint> targetWords,
        IReadOnlyDictionary<uint, IReadOnlyList<Placement>> sourceBlocks,
        IReadOnlyDictionary<uint, CertifiedFootprint> footprints,
        IReadOnlyDictionary<uint, TargetStatus>? sourceFailures = null,
        Func<float, float, float>? groundHeight = null)
    {
        // World metres -> terrain height; flat zero for the DAT-free fixtures.
        groundHeight ??= (_, _) => 0.0f;
        uint[] targets = ValidateTargets(targetWords);
        SortedSet<uint> requiredSources = RequiredSourceWords(targets);

        // Taint every source block independently; a target inherits the first taint
        // in its closure (ascending word order) so the status is deterministic.
        var sourceTaint = new Dictionary<uint, TargetStatus>();
        int placementCount = 0;
        var referencedModels = new SortedSet<uint>();
        foreach (uint word in requiredSources)
        {
            if (sourceFailures is not null && sourceFailures.TryGetValue(word, out TargetStatus failure) &&
                failure != TargetStatus.Complete)
            {
                sourceTaint[word] = failure;
                continue;
            }
            if (!sourceBlocks.TryGetValue(word, out IReadOnlyList<Placement>? rows) || rows is null)
            {
                sourceTaint[word] = TargetStatus.SourceMissing;
                continue;
            }
            if (rows.Count > MaximumPlacementsPerBlock)
            {
                sourceTaint[word] = TargetStatus.PlacementCapExceeded;
                continue;
            }
            uint[] ordinals = rows.Select(row => row.SourceOrdinal).Order().ToArray();
            if (ordinals.Length != ordinals.Distinct().Count() ||
                ordinals.Where((ordinal, index) => ordinal != checked((uint)index)).Any())
            {
                sourceTaint[word] = TargetStatus.PlacementInvalid;
                continue;
            }
            bool valid = true;
            foreach (Placement row in rows)
            {
                if (row.SourceWord != word || !ValidWord(row.SourceWord) ||
                    !Finite(row.PositionMeters) ||
                    !Finite(row.Rotation) ||
                    !float.IsFinite(row.HeadingDegrees) ||
                    !float.IsFinite(row.Scale) || row.Scale <= 0.0f ||
                    row.PositionMeters.X < 0.0f || row.PositionMeters.X >= BlockMeters ||
                    row.PositionMeters.Y < 0.0f || row.PositionMeters.Y >= BlockMeters)
                {
                    valid = false;
                    break;
                }
            }
            if (!valid)
            {
                sourceTaint[word] = TargetStatus.PlacementInvalid;
                continue;
            }
            placementCount = checked(placementCount + rows.Count);
            foreach (Placement row in rows)
            {
                referencedModels.Add(row.ModelId);
            }
        }

        var modelTaint = new Dictionary<uint, TargetStatus>();
        foreach (uint modelId in referencedModels)
        {
            if (!footprints.TryGetValue(modelId, out CertifiedFootprint footprint) ||
                footprint.ModelId != modelId ||
                !Finite(footprint.CenterMeters) ||
                !float.IsFinite(footprint.RadiusMeters) || footprint.RadiusMeters <= 0.0f ||
                footprint.SourceHash is not { Length: 32 } || footprint.SourceHash.All(value => value == 0))
            {
                modelTaint[modelId] = TargetStatus.ModelMissing;
                continue;
            }
            float originReach = footprint.CenterMeters.Length() + footprint.RadiusMeters;
            if (!float.IsFinite(originReach) || originReach >= BlockMeters)
            {
                modelTaint[modelId] = TargetStatus.FootprintExceedsClosure;
            }
        }

        // A source whose rows reference a tainted model, or whose scaled reach leaves
        // the closure, taints every target around it.
        foreach (uint word in requiredSources)
        {
            if (sourceTaint.ContainsKey(word))
            {
                continue;
            }
            foreach (Placement row in sourceBlocks[word].OrderBy(value => value.SourceOrdinal))
            {
                if (modelTaint.TryGetValue(row.ModelId, out TargetStatus taint))
                {
                    sourceTaint[word] = taint;
                    break;
                }
                CertifiedFootprint footprint = footprints[row.ModelId];
                float reach = (footprint.CenterMeters.Length() + footprint.RadiusMeters) * row.Scale;
                if (!float.IsFinite(reach) || reach >= BlockMeters)
                {
                    sourceTaint[word] = TargetStatus.FootprintExceedsClosure;
                    break;
                }
            }
        }

        var statuses = new SortedDictionary<uint, TargetStatus>();
        foreach (uint targetWord in targets)
        {
            TargetStatus status = TargetStatus.Complete;
            foreach (uint word in RequiredSourceWords(new[] { targetWord }))
            {
                if (sourceTaint.TryGetValue(word, out TargetStatus taint))
                {
                    status = taint;
                    break;
                }
            }
            statuses[targetWord] = status;
        }

        var completeTargets = new HashSet<uint>(
            statuses.Where(pair => pair.Value == TargetStatus.Complete).Select(pair => pair.Key));
        var masks = new SortedDictionary<uint, ulong>(
            completeTargets.ToDictionary(word => word, _ => 0UL));
        var fineMasks = new SortedDictionary<int, SortedDictionary<uint, ulong[]>>();
        foreach (int side in FineGridSides)
        {
            int wordCount = checked((side * side + 63) / 64);
            fineMasks[side] = new SortedDictionary<uint, ulong[]>(
                completeTargets.ToDictionary(word => word, _ => new ulong[wordCount]));
        }
        // Static and building contact (#4469) lands on the finest grid; the coarser grids take
        // it below, a coarse cell holding any contact cell.
        var contactMasks = new Dictionary<uint, ulong[]>();
        foreach (uint sourceWord in requiredSources)
        {
            // Every target a tainted source can reach is itself failed, so its rows
            // have nowhere valid to land.
            if (sourceTaint.ContainsKey(sourceWord))
            {
                continue;
            }
            foreach (Placement row in sourceBlocks[sourceWord].OrderBy(value => value.SourceOrdinal))
            {
                CertifiedFootprint footprint = footprints[row.ModelId];
                int sourceX = checked((int)(sourceWord >> 8));
                int sourceY = checked((int)(sourceWord & 0xFF));
                Vector3 worldOrigin = new(
                    sourceX * BlockMeters + row.PositionMeters.X,
                    sourceY * BlockMeters + row.PositionMeters.Y,
                    row.PositionMeters.Z);
                if (row.Kind != PlacementKind.Scenery)
                {
                    StampContact(completeTargets, contactMasks, footprint, row, worldOrigin, groundHeight);
                }
                if (row.Kind == PlacementKind.Static)
                {
                    // A static clears exactly its ground contact: a canopy, a raised top
                    // or an alpha-cut leaf leaves the grass under it.
                    continue;
                }
                // SceneryGen trunks and rocks keep the bounded per-instance disc, which
                // avoids clearing whole tree canopies from the grass carpet. A building
                // keeps its disc beside its walls' contact: its floors are EnvCells, not
                // shell geometry.
                float radius = row.Kind == PlacementKind.Scenery
                    ? Math.Clamp(footprint.RadiusMeters * row.Scale * 0.18f + 0.45f, 0.55f, 1.70f)
                    : Math.Clamp(footprint.RadiusMeters * row.Scale * 0.35f + 0.45f, 0.75f, 4.50f);
                StampDisc(completeTargets, masks, fineMasks,
                    new Vector2(worldOrigin.X, worldOrigin.Y), radius);
            }
        }
        foreach ((uint targetWord, ulong[] contact) in contactMasks)
        {
            MergeContact(contact, masks, fineMasks, targetWord);
        }

        var presentSources = new SortedDictionary<uint, IReadOnlyList<Placement>>();
        foreach (uint word in requiredSources)
        {
            if (sourceBlocks.TryGetValue(word, out IReadOnlyList<Placement>? rows) && rows is not null)
            {
                presentSources[word] = rows;
            }
        }
        var presentModels = referencedModels.Where(footprints.ContainsKey).ToArray();
        TargetStatus firstFailure = statuses.Values.FirstOrDefault(
            status => status != TargetStatus.Complete, TargetStatus.Complete);
        return new ProjectionResult
        {
            Complete = firstFailure == TargetStatus.Complete,
            FailureCode = firstFailure == TargetStatus.Complete ? "none" : firstFailure.ToString(),
            Statuses = statuses,
            Masks = masks,
            FineMasks = fineMasks,
            InputHash = HashInputs(targets, presentSources, footprints, presentModels, statuses),
            PlacementCount = placementCount,
            ModelCount = referencedModels.Count,
            SourceBlockCount = presentSources.Count,
        };
    }

    /// <summary>
    /// ACBF v1, little-endian. Header (104 bytes): magic "ACBF", u16 version, u16 header
    /// bytes, u32 target count, u32 complete count, u32 source block count, u32 placement
    /// count, u32 model count, 32-byte input SHA-256, u32 directory offset, u32 payload
    /// offset, u32 payload bytes, 32-byte payload SHA-256. Directory: one 20-byte entry per
    /// target in ascending word order: u32 word, u8 status, u8 reserved, u16 reserved, u32
    /// record offset within the payload, u32 compressed bytes, u32 raw bytes. A complete
    /// target's record is the zlib stream of 337 u64 words: the 8x8 mask, then the 32x32,
    /// 64x64 and 128x128 masks row-major with bit (y * side + x) in word (bit / 64). A failed
    /// target has no record (all three sizes zero).
    /// </summary>
    internal static byte[] Serialize(ProjectionResult result)
    {
        var payload = new MemoryStream();
        var directory = new MemoryStream();
        byte[] entry = new byte[DirectoryEntryBytes];
        foreach ((uint word, TargetStatus status) in result.Statuses)
        {
            uint recordOffset = checked((uint)payload.Length);
            uint compressedBytes = 0;
            uint rawBytes = 0;
            if (status == TargetStatus.Complete)
            {
                byte[] raw = new byte[RecordBytes];
                int cursor = 0;
                BinaryPrimitives.WriteUInt64LittleEndian(raw.AsSpan(cursor), result.Masks[word]);
                cursor += 8;
                foreach (int side in FineGridSides)
                {
                    foreach (ulong value in result.FineMasks[side][word])
                    {
                        BinaryPrimitives.WriteUInt64LittleEndian(raw.AsSpan(cursor), value);
                        cursor += 8;
                    }
                }
                if (cursor != RecordBytes)
                {
                    throw new InvalidDataException("scenery footprint record width is inconsistent");
                }
                byte[] compressed = ZlibCompress(raw);
                payload.Write(compressed);
                compressedBytes = checked((uint)compressed.Length);
                rawBytes = RecordBytes;
            }
            BinaryPrimitives.WriteUInt32LittleEndian(entry.AsSpan(0), word);
            entry[4] = (byte)status;
            entry[5] = 0;
            BinaryPrimitives.WriteUInt16LittleEndian(entry.AsSpan(6), 0);
            BinaryPrimitives.WriteUInt32LittleEndian(entry.AsSpan(8), recordOffset);
            BinaryPrimitives.WriteUInt32LittleEndian(entry.AsSpan(12), compressedBytes);
            BinaryPrimitives.WriteUInt32LittleEndian(entry.AsSpan(16), rawBytes);
            directory.Write(entry);
        }
        byte[] payloadBytes = payload.ToArray();
        byte[] directoryBytes = directory.ToArray();
        uint directoryOffset = HeaderBytes;
        uint payloadOffset = checked((uint)(HeaderBytes + directoryBytes.Length));

        byte[] header = new byte[HeaderBytes];
        Magic.CopyTo(header, 0);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(4), FormatVersion);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(6), HeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(8), checked((uint)result.Statuses.Count));
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(12), checked((uint)result.CompleteCount));
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(16), checked((uint)result.SourceBlockCount));
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(20), checked((uint)result.PlacementCount));
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(24), checked((uint)result.ModelCount));
        result.InputHash.CopyTo(header, 28);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(60), directoryOffset);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(64), payloadOffset);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(68), checked((uint)payloadBytes.Length));
        SHA256.HashData(payloadBytes).CopyTo(header, 72);

        byte[] artifact = new byte[HeaderBytes + directoryBytes.Length + payloadBytes.Length];
        header.CopyTo(artifact, 0);
        directoryBytes.CopyTo(artifact, HeaderBytes);
        payloadBytes.CopyTo(artifact, payloadOffset);
        return artifact;
    }

    /// <summary>Strict reader for the self-test round trip; the production consumer is Python.</summary>
    internal static ProjectionResult Parse(byte[] artifact)
    {
        if (artifact.Length < HeaderBytes || !artifact.AsSpan(0, 4).SequenceEqual(Magic) ||
            BinaryPrimitives.ReadUInt16LittleEndian(artifact.AsSpan(4)) != FormatVersion ||
            BinaryPrimitives.ReadUInt16LittleEndian(artifact.AsSpan(6)) != HeaderBytes)
        {
            throw new InvalidDataException("ACBF header is invalid");
        }
        uint targetCount = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(8));
        uint completeCount = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(12));
        uint sourceBlockCount = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(16));
        uint placementCount = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(20));
        uint modelCount = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(24));
        byte[] inputHash = artifact.AsSpan(28, 32).ToArray();
        uint directoryOffset = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(60));
        uint payloadOffset = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(64));
        uint payloadBytes = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(68));
        if (targetCount == 0 || targetCount > MaximumTargetBlocks ||
            completeCount > targetCount ||
            sourceBlockCount > (1u << 24) || placementCount > (1u << 24) || modelCount > (1u << 24) ||
            inputHash.All(value => value == 0) ||
            directoryOffset != HeaderBytes ||
            payloadOffset != HeaderBytes + targetCount * (ulong)DirectoryEntryBytes ||
            payloadOffset + (ulong)payloadBytes != (ulong)artifact.Length ||
            !SHA256.HashData(artifact.AsSpan((int)payloadOffset, (int)payloadBytes))
                .AsSpan().SequenceEqual(artifact.AsSpan(72, 32)))
        {
            throw new InvalidDataException("ACBF layout or payload identity is invalid");
        }
        var statuses = new SortedDictionary<uint, TargetStatus>();
        var masks = new SortedDictionary<uint, ulong>();
        var fineMasks = new SortedDictionary<int, SortedDictionary<uint, ulong[]>>(
            FineGridSides.ToDictionary(side => side, _ => new SortedDictionary<uint, ulong[]>()));
        long previousWord = -1;
        uint expectedOffset = 0;
        uint complete = 0;
        for (uint index = 0; index < targetCount; ++index)
        {
            int entry = checked((int)(directoryOffset + index * DirectoryEntryBytes));
            uint word = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(entry));
            byte status = artifact[entry + 4];
            uint recordOffset = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(entry + 8));
            uint compressedBytes = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(entry + 12));
            uint rawBytes = BinaryPrimitives.ReadUInt32LittleEndian(artifact.AsSpan(entry + 16));
            if (word <= previousWord || !ValidWord(word) || artifact[entry + 5] != 0 ||
                BinaryPrimitives.ReadUInt16LittleEndian(artifact.AsSpan(entry + 6)) != 0 ||
                !Enum.IsDefined(typeof(TargetStatus), status) || recordOffset != expectedOffset)
            {
                throw new InvalidDataException("ACBF directory is noncanonical");
            }
            previousWord = word;
            var targetStatus = (TargetStatus)status;
            statuses[word] = targetStatus;
            if (targetStatus != TargetStatus.Complete)
            {
                if (compressedBytes != 0 || rawBytes != 0)
                {
                    throw new InvalidDataException("ACBF failed target carries a record");
                }
                continue;
            }
            if (rawBytes != RecordBytes || compressedBytes == 0 ||
                recordOffset + (ulong)compressedBytes > payloadBytes)
            {
                throw new InvalidDataException("ACBF record extents are invalid");
            }
            byte[] raw = ZlibDecompress(
                artifact.AsSpan(checked((int)(payloadOffset + recordOffset)), (int)compressedBytes).ToArray(),
                RecordBytes);
            int cursor = 0;
            masks[word] = BinaryPrimitives.ReadUInt64LittleEndian(raw.AsSpan(cursor));
            cursor += 8;
            foreach (int side in FineGridSides)
            {
                int wordCount = checked((side * side + 63) / 64);
                var words = new ulong[wordCount];
                for (int i = 0; i < wordCount; ++i)
                {
                    words[i] = BinaryPrimitives.ReadUInt64LittleEndian(raw.AsSpan(cursor));
                    cursor += 8;
                }
                fineMasks[side][word] = words;
            }
            expectedOffset = checked(recordOffset + compressedBytes);
            ++complete;
        }
        if (complete != completeCount || expectedOffset != payloadBytes)
        {
            throw new InvalidDataException("ACBF counts or payload length are inconsistent");
        }
        return new ProjectionResult
        {
            Complete = complete == targetCount,
            FailureCode = complete == targetCount ? "none" : statuses.Values.First(
                status => status != TargetStatus.Complete).ToString(),
            Statuses = statuses,
            Masks = masks,
            FineMasks = fineMasks,
            InputHash = inputHash,
            PlacementCount = checked((int)placementCount),
            ModelCount = checked((int)modelCount),
            SourceBlockCount = checked((int)sourceBlockCount),
        };
    }

    private static byte[] ZlibCompress(byte[] raw)
    {
        using var output = new MemoryStream();
        using (var zlib = new System.IO.Compression.ZLibStream(
            output, System.IO.Compression.CompressionLevel.Optimal, leaveOpen: true))
        {
            zlib.Write(raw);
        }
        return output.ToArray();
    }

    private static byte[] ZlibDecompress(byte[] compressed, int expectedBytes)
    {
        // The source hands the inflater one byte per read, so the bytes it consumed are
        // exactly the zlib stream (deflate blocks plus the Adler-32 trailer). Anything left
        // over is unused compressed input, the same rule the Python reader enforces.
        using var input = new ByteAtATimeStream(compressed);
        using var zlib = new System.IO.Compression.ZLibStream(
            input, System.IO.Compression.CompressionMode.Decompress);
        byte[] raw = new byte[expectedBytes];
        int total = 0;
        while (total < expectedBytes)
        {
            int read = zlib.Read(raw, total, expectedBytes - total);
            if (read <= 0)
            {
                throw new InvalidDataException("ACBF record is truncated");
            }
            total += read;
        }
        if (zlib.ReadByte() != -1)
        {
            throw new InvalidDataException("ACBF record has trailing bytes");
        }
        if (input.Served != compressed.Length)
        {
            throw new InvalidDataException("ACBF record has unused compressed input");
        }
        return raw;
    }

    /// <summary>Read-only stream that serves at most one byte per Read and counts them.</summary>
    private sealed class ByteAtATimeStream : Stream
    {
        private readonly byte[] _data;
        private int _position;

        public ByteAtATimeStream(byte[] data) => _data = data;

        public int Served => _position;
        public override bool CanRead => true;
        public override bool CanSeek => false;
        public override bool CanWrite => false;
        public override long Length => _data.Length;
        public override long Position
        {
            get => _position;
            set => throw new NotSupportedException();
        }

        public override int Read(byte[] buffer, int offset, int count)
        {
            if (count <= 0 || _position >= _data.Length)
            {
                return 0;
            }
            buffer[offset] = _data[_position++];
            return 1;
        }

        public override int Read(Span<byte> buffer)
        {
            if (buffer.Length == 0 || _position >= _data.Length)
            {
                return 0;
            }
            buffer[0] = _data[_position++];
            return 1;
        }

        public override void Flush()
        {
        }

        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
    }

    public static int SelfTest()
    {
        const uint target = 0x1010;
        var footprint = new CertifiedFootprint(
            0x01000001, new Vector2(2.0f, 0.0f), 0.5f,
            SHA256.HashData("fixture-model"u8));
        var footprints = new Dictionary<uint, CertifiedFootprint>
        {
            [footprint.ModelId] = footprint,
        };
        Dictionary<uint, IReadOnlyList<Placement>> sources = EmptyClosure(target);
        sources[target] = new Placement[]
        {
            new(target, 1, footprint.ModelId, new Vector3(40.0f, 40.0f, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery),
            new(target, 0, footprint.ModelId, new Vector3(20.0f, 20.0f, 0.0f), 90.0f, 2.0f, PlacementKind.Scenery),
        };
        ProjectionResult first = Project(new[] { target }, sources, footprints);
        if (!first.Complete || first.Masks[target] != 0x201UL)
        {
            throw new InvalidDataException("scenery conservative scale projection fixture failed");
        }
        if (first.FineMasks[32][target].Length != 16 ||
            first.FineMasks[64][target].Length != 64 ||
            first.FineMasks.Values.Any(grid => grid[target].All(value => value == 0)))
        {
            throw new InvalidDataException("scenery fine-grid projection fixture failed");
        }

        Dictionary<uint, IReadOnlyList<Placement>> zeroHeading = EmptyClosure(target);
        zeroHeading[target] = new Placement[]
        {
            sources[target][0],
            sources[target][1] with { HeadingDegrees = 0.0f },
        };
        ProjectionResult headingInvariant = Project(new[] { target }, zeroHeading, footprints);
        if (!headingInvariant.Complete || headingInvariant.Masks[target] != first.Masks[target] ||
            headingInvariant.InputHash.SequenceEqual(first.InputHash))
        {
            throw new InvalidDataException("scenery conservative heading-invariance fixture failed");
        }

        Dictionary<uint, IReadOnlyList<Placement>> shuffled = EmptyClosure(target, reverse: true);
        shuffled[target] = sources[target].Reverse().ToArray();
        ProjectionResult second = Project(new[] { target }, shuffled, footprints);
        if (!second.Complete || !first.InputHash.SequenceEqual(second.InputHash) ||
            first.Masks[target] != second.Masks[target])
        {
            throw new InvalidDataException("scenery projection is not permutation invariant");
        }

        uint west = 0x0F10;
        Dictionary<uint, IReadOnlyList<Placement>> crossing = EmptyClosure(target);
        crossing[west] = new Placement[]
        {
            new(west, 0, footprint.ModelId, new Vector3(191.5f, 12.0f, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery),
        };
        ProjectionResult crossed = Project(new[] { target }, crossing, footprints);
        if (!crossed.Complete || crossed.Masks[target] != 1UL)
        {
            throw new InvalidDataException("scenery cross-landblock projection fixture failed");
        }

        // Per-target fail-closed: each defect taints only the targets whose closure
        // holds the defective source, and the failed target carries no masks.
        Dictionary<uint, IReadOnlyList<Placement>> missingClosure = EmptyClosure(target);
        missingClosure.Remove(missingClosure.Keys.Min());
        AssertTargetFailed(
            Project(new[] { target }, missingClosure, footprints), target,
            TargetStatus.SourceMissing, "source closure");

        AssertTargetFailed(
            Project(new[] { target }, sources, new Dictionary<uint, CertifiedFootprint>()), target,
            TargetStatus.ModelMissing, "missing footprint");

        Dictionary<uint, IReadOnlyList<Placement>> invalid = EmptyClosure(target);
        invalid[target] = new Placement[]
        {
            new(target, 0, footprint.ModelId,
                new Vector3(float.NaN, 0.0f, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery),
        };
        AssertTargetFailed(
            Project(new[] { target }, invalid, footprints), target,
            TargetStatus.PlacementInvalid, "nonfinite transform");

        Dictionary<uint, IReadOnlyList<Placement>> duplicateOrdinal = EmptyClosure(target);
        duplicateOrdinal[target] = new Placement[]
        {
            new(target, 0, footprint.ModelId,
                new Vector3(1.0f, 1.0f, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery),
            new(target, 0, footprint.ModelId,
                new Vector3(2.0f, 2.0f, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery),
        };
        AssertTargetFailed(
            Project(new[] { target }, duplicateOrdinal, footprints), target,
            TargetStatus.PlacementInvalid, "duplicate ordinal");

        var oversized = new CertifiedFootprint(
            footprint.ModelId, Vector2.Zero, BlockMeters,
            SHA256.HashData("oversized-model"u8));
        AssertTargetFailed(
            Project(new[] { target }, sources,
                new Dictionary<uint, CertifiedFootprint> { [oversized.ModelId] = oversized }),
            target, TargetStatus.FootprintExceedsClosure, "oversized footprint");

        var scalable = new CertifiedFootprint(
            footprint.ModelId, Vector2.Zero, BlockMeters * 0.75f,
            SHA256.HashData("scalable-model"u8));
        Dictionary<uint, IReadOnlyList<Placement>> scaledOverflow = EmptyClosure(target);
        scaledOverflow[target] = new Placement[]
        {
            new(target, 0, footprint.ModelId,
                new Vector3(1.0f, 1.0f, 0.0f), 0.0f, 2.0f, PlacementKind.Scenery),
        };
        AssertTargetFailed(
            Project(new[] { target }, scaledOverflow,
                new Dictionary<uint, CertifiedFootprint> { [scalable.ModelId] = scalable }),
            target, TargetStatus.FootprintExceedsClosure, "scaled footprint overflow");

        Dictionary<uint, IReadOnlyList<Placement>> overflow = EmptyClosure(target);
        overflow[target] = Enumerable.Range(0, MaximumPlacementsPerBlock + 1)
            .Select(index => new Placement(
                target, checked((uint)index), footprint.ModelId,
                  new Vector3(1.0f, 1.0f, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery))
            .ToArray();
        AssertTargetFailed(
            Project(new[] { target }, overflow, footprints), target,
            TargetStatus.PlacementCapExceeded, "placement overflow");

        // A defective source fails only the targets whose closure contains it: with
        // 0x1011 failed, 0x1010 is failed and 0x1013 (two blocks away) is complete.
        uint[] apart = { 0x1010, 0x1013 };
        var apartSources = RequiredSourceWords(apart).ToDictionary(
            word => word, _ => (IReadOnlyList<Placement>)Array.Empty<Placement>());
        apartSources[0x1013] = new Placement[]
        {
            new(0x1013, 0, footprint.ModelId, new Vector3(40.0f, 40.0f, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery),
        };
        var generationFailure = new Dictionary<uint, TargetStatus>
        {
            [0x1011] = TargetStatus.SourceGenerationFailed,
        };
        ProjectionResult partial = Project(apart, apartSources, footprints, generationFailure);
        if (partial.Complete || partial.CompleteCount != 1 ||
            partial.Statuses[0x1010] != TargetStatus.SourceGenerationFailed ||
            partial.Statuses[0x1013] != TargetStatus.Complete ||
            partial.Masks.ContainsKey(0x1010) || partial.Masks[0x1013] != 0x200UL ||
            partial.FailureCode != "SourceGenerationFailed")
        {
            throw new InvalidDataException("scenery per-target fail-closed fixture failed");
        }
        // The artifact round-trips statuses, masks, counts, and identity exactly.
        ProjectionResult reparsed = Parse(Serialize(partial));
        if (!reparsed.Statuses.SequenceEqual(partial.Statuses) ||
            !reparsed.Masks.SequenceEqual(partial.Masks) ||
            !reparsed.InputHash.SequenceEqual(partial.InputHash) ||
            reparsed.PlacementCount != partial.PlacementCount ||
            reparsed.ModelCount != partial.ModelCount ||
            reparsed.SourceBlockCount != partial.SourceBlockCount ||
            FineGridSides.Any(side =>
                reparsed.FineMasks[side].Count != partial.FineMasks[side].Count ||
                reparsed.FineMasks[side].Any(pair => !pair.Value.SequenceEqual(partial.FineMasks[side][pair.Key]))))
        {
            throw new InvalidDataException("scenery ACBF round trip diverged");
        }
        byte[] tampered = Serialize(partial);
        tampered[^1] ^= 0x01;
        try
        {
            Parse(tampered);
            throw new InvalidDataException("scenery ACBF accepted a corrupted payload");
        }
        catch (InvalidDataException exception) when (exception.Message.Contains("payload identity"))
        {
        }
        byte[] padded = Serialize(partial);
        {
            int payloadOffset = (int)BinaryPrimitives.ReadUInt32LittleEndian(padded.AsSpan(64));
            int entry = HeaderBytes + Array.IndexOf(partial.Statuses.Keys.ToArray(), 0x1013u) * DirectoryEntryBytes;
            uint compressedBytes = BinaryPrimitives.ReadUInt32LittleEndian(padded.AsSpan(entry + 12));
            int recordEnd = payloadOffset + (int)compressedBytes;
            // Unused input after a record must be rejected whatever it contains: a stray
            // zero byte, or a replay of the stream's own four Adler-32 trailer bytes.
            foreach (byte[] suffix in new[] { new byte[] { 0x00 }, padded.AsSpan(recordEnd - 4, 4).ToArray() })
            {
                byte[] grown = new byte[padded.Length + suffix.Length];
                padded.AsSpan(0, recordEnd).CopyTo(grown);
                suffix.CopyTo(grown.AsSpan(recordEnd));
                padded.AsSpan(recordEnd).CopyTo(grown.AsSpan(recordEnd + suffix.Length));
                BinaryPrimitives.WriteUInt32LittleEndian(grown.AsSpan(entry + 12), compressedBytes + (uint)suffix.Length);
                BinaryPrimitives.WriteUInt32LittleEndian(grown.AsSpan(68), (uint)(grown.Length - payloadOffset));
                SHA256.HashData(grown.AsSpan(payloadOffset)).CopyTo(grown.AsSpan(72));
                try
                {
                    Parse(grown);
                    throw new InvalidDataException("scenery ACBF accepted unused compressed input");
                }
                catch (InvalidDataException exception) when (exception.Message.Contains("unused compressed input"))
                {
                }
            }
        }

        Dictionary<uint, IReadOnlyList<Placement>> worldEdge = EmptyClosure(0x0000);
        worldEdge[0x0000] = new Placement[]
        {
            new(0x0000, 0, footprint.ModelId,
                  new Vector3(0.5f, 0.5f, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery),
        };
        ProjectionResult edge = Project(new[] { 0x0000u }, worldEdge, footprints);
        if (!edge.Complete || edge.SourceBlockCount != 4 || edge.Masks[0x0000] != 1UL)
        {
            throw new InvalidDataException("scenery world-edge closure fixture failed");
        }

        // Bounded stamping must be bit-identical to the exhaustive per-target rasterizer,
        // including discs that straddle block edges and corners.
        uint[] pair = { 0x1010, 0x1011 };
        // A wide model whose building disc saturates the 4.50 m clamp at scale 1
        // (0.35 * 20 + 0.45 = 7.45 m before clamping).
        var wide = new CertifiedFootprint(
            0x01000002, Vector2.Zero, 20.0f, SHA256.HashData("wide-model"u8));
        var mixedFootprints = new Dictionary<uint, CertifiedFootprint>
        {
            [footprint.ModelId] = footprint,
            [wide.ModelId] = wide,
        };
        float[] edges = { 0.0f, BlockMeters - 0.001f };
        var random = new Random(0x0030);
        var randomSources = new Dictionary<uint, IReadOnlyList<Placement>>();
        foreach (uint word in RequiredSourceWords(pair))
        {
            var rows = new List<Placement>();
            // Every corner of every closure block, once at the maximum static radius
            // and once as a small instanced disc.
            foreach (float cornerX in edges)
            {
                foreach (float cornerY in edges)
                {
                    rows.Add(new Placement(
                        word, checked((uint)rows.Count), wide.ModelId,
                        new Vector3(cornerX, cornerY, 0.0f), 0.0f, 1.0f, PlacementKind.Building));
                    rows.Add(new Placement(
                        word, checked((uint)rows.Count), footprint.ModelId,
                        new Vector3(cornerX, cornerY, 0.0f), 0.0f, 1.0f, PlacementKind.Scenery));
                }
            }
            for (int index = 0; index < 48; ++index)
            {
                float x = random.NextSingle() * BlockMeters;
                float y = random.NextSingle() * BlockMeters;
                if (index % 4 == 0) x = edges[random.Next(2)];
                if (index % 4 == 1) y = edges[random.Next(2)];
                rows.Add(new Placement(
                    word, checked((uint)rows.Count), index % 5 == 0 ? wide.ModelId : footprint.ModelId,
                    new Vector3(x, y, 0.0f), 0.0f, 0.5f + random.NextSingle() * 8.0f,
                    index % 3 != 0 ? PlacementKind.Scenery : PlacementKind.Building));
            }
            randomSources[word] = rows;
        }
        ProjectionResult bounded = Project(pair, randomSources, mixedFootprints);
        if (!bounded.Complete)
        {
            throw new InvalidDataException("scenery equivalence fixture did not complete");
        }
        bool clampReached = false;
        foreach (uint targetWord in pair)
        {
            ulong coarse = 0UL;
            var fine = FineGridSides.ToDictionary(
                side => side, side => new ulong[checked((side * side + 63) / 64)]);
            foreach (Placement row in randomSources.Values.SelectMany(rows => rows))
            {
                CertifiedFootprint rowFootprint = mixedFootprints[row.ModelId];
                float radius = row.Kind == PlacementKind.Scenery
                    ? Math.Clamp(rowFootprint.RadiusMeters * row.Scale * 0.18f + 0.45f, 0.55f, 1.70f)
                    : Math.Clamp(rowFootprint.RadiusMeters * row.Scale * 0.35f + 0.45f, 0.75f, 4.50f);
                clampReached |= radius == 4.50f;
                Vector2 worldCenter = new(
                    (row.SourceWord >> 8) * BlockMeters + row.PositionMeters.X,
                    (row.SourceWord & 0xFF) * BlockMeters + row.PositionMeters.Y);
                coarse |= ProjectCircle(targetWord, worldCenter, radius);
                foreach (int side in FineGridSides)
                {
                    ulong[] projected = ProjectCircle(targetWord, worldCenter, radius, side);
                    for (int index = 0; index < projected.Length; ++index)
                    {
                        fine[side][index] |= projected[index];
                    }
                }
            }
            if (!clampReached || coarse == 0UL || bounded.Masks[targetWord] != coarse ||
                FineGridSides.Any(side => !bounded.FineMasks[side][targetWord].SequenceEqual(fine[side])))
            {
                throw new InvalidDataException(
                    $"bounded scenery stamping diverges from exhaustive projection at 0x{targetWord:X4}");
            }
        }
        ProjectionResult boundedRoundTrip = Parse(Serialize(bounded));
        if (!boundedRoundTrip.Complete || !boundedRoundTrip.Masks.SequenceEqual(bounded.Masks) ||
            FineGridSides.Any(side => pair.Any(word =>
                !boundedRoundTrip.FineMasks[side][word].SequenceEqual(bounded.FineMasks[side][word]))))
        {
            throw new InvalidDataException("scenery ACBF dense round trip diverged");
        }

        ContactSelfTest();
        Console.WriteLine("biome-scenery-footprint-self-test: PASS");
        return 0;
    }

    /// <summary>A placement's kind for projection. A building keeps its disc only when it has a
    /// portal: the disc stands in for the EnvCell floors behind it. A building with none (a fence
    /// side, a wall, a gate arch) has no floor, and its origin often sits in an opening, so it
    /// clears just its walls' contact, like a static.</summary>
    private static PlacementKind PlacementKindFor(ScenePlacement row, IReadOnlyList<DatBuilding> buildings)
    {
        if (row.SourceKind != 0)
        {
            return PlacementKind.Static;
        }
        return buildings[checked((int)row.SourceOrdinal)].Portals.Count > 0
            ? PlacementKind.Building
            : PlacementKind.Static;
    }

    private static ProjectionResult ProjectCurrentTree(
        IReadOnlyCollection<uint> targets,
        DatRegion region)
    {
        uint[] validatedTargets = ValidateTargets(targets);
        SortedSet<uint> required = RequiredSourceWords(validatedTargets);
        var sourceBlocks = new Dictionary<uint, IReadOnlyList<Placement>>();
        var sourceFailures = new Dictionary<uint, TargetStatus>();
        var footprints = new Dictionary<uint, CertifiedFootprint>();
        foreach (uint word in required)
        {
            uint cellId = (word << 16) | 0xFFFF;
            if (!Dats.Cell!.Contains(cellId))
            {
                // Project() marks every target around an absent source as SourceMissing.
                continue;
            }
            try
            {
                List<ScenePlacement> statics = LandblockObjects.ReadLandblock(word) ?? new();
                List<SceneryGen.Placement> generated = SceneryGen.Generate(word, region);
                IReadOnlyList<DatBuilding> buildings = statics.Count > 0
                    ? Dats.Cell!.Get<DatLandblockInfo>((word << 16) | 0xFFFE).Buildings
                    : Array.Empty<DatBuilding>();
                var rows = new List<Placement>(statics.Count + generated.Count);
                foreach (ScenePlacement row in statics)
                {
                    rows.Add(new Placement(
                        word, checked((uint)rows.Count), row.ModelId,
                        row.Position,
                        0.0f, row.scale,
                        PlacementKindFor(row, buildings))
                    {
                        Rotation = row.Rotation,
                    });
                }
                foreach (SceneryGen.Placement row in generated)
                {
                    rows.Add(new Placement(
                        word, checked((uint)rows.Count), row.ModelId, row.Pos,
                        row.HeadingDeg, row.Scale, PlacementKind.Scenery));
                }
                sourceBlocks[word] = rows;
            }
            catch (Exception exception) when (RecoverableProjectionFailure(exception))
            {
                Console.Error.WriteLine(
                    $"biome scenery footprint: source 0x{word:X4} failed: {exception.Message}");
                sourceFailures[word] = TargetStatus.SourceGenerationFailed;
            }
        }
        foreach (uint modelId in sourceBlocks.Values
            .SelectMany(rows => rows).Select(row => row.ModelId).Distinct().Order())
        {
            try
            {
                footprints.Add(modelId, BiomeProductionSource.ReadSceneryFootprint(modelId));
            }
            catch (Exception exception) when (RecoverableProjectionFailure(exception))
            {
                Console.Error.WriteLine(
                    $"biome scenery footprint: missing 0x{modelId:X8}: {exception.Message}");
            }
        }
        return Project(validatedTargets, sourceBlocks, footprints, sourceFailures,
            RetailGroundHeight(region));
    }

    private static ulong ProjectCircle(uint targetWord, Vector2 center, float radius)
    {
        return ProjectCircle(targetWord, center, radius, GridSide)[0];
    }

    /// <summary>
    /// Stamp one ground-contact disc into every target block it can touch, testing only
    /// the cells under the disc's bounding box. Bit-identical to running ProjectCircle
    /// against every target at every grid side: a cell whose box misses the disc's box
    /// cannot pass the nearest-point test, and every cell inside the box still takes it.
    /// The range is widened by one cell so float rounding at a cell edge cannot skip one.
    /// </summary>
    private static void StampDisc(
        HashSet<uint> targetSet,
        SortedDictionary<uint, ulong> masks,
        SortedDictionary<int, SortedDictionary<uint, ulong[]>> fineMasks,
        Vector2 center,
        float radius)
    {
        float minimumX = center.X - radius;
        float maximumX = center.X + radius;
        float minimumY = center.Y - radius;
        float maximumY = center.Y + radius;
        int firstBlockX = Math.Clamp((int)MathF.Floor(minimumX / BlockMeters), 0, 0xFE);
        int lastBlockX = Math.Clamp((int)MathF.Floor(maximumX / BlockMeters), 0, 0xFE);
        int firstBlockY = Math.Clamp((int)MathF.Floor(minimumY / BlockMeters), 0, 0xFE);
        int lastBlockY = Math.Clamp((int)MathF.Floor(maximumY / BlockMeters), 0, 0xFE);
        float radiusSquared = radius * radius;
        for (int blockX = firstBlockX; blockX <= lastBlockX; ++blockX)
        {
            for (int blockY = firstBlockY; blockY <= lastBlockY; ++blockY)
            {
                uint targetWord = checked((uint)((blockX << 8) | blockY));
                if (!targetSet.Contains(targetWord))
                {
                    continue;
                }
                float blockLeft = blockX * BlockMeters;
                float blockBottom = blockY * BlockMeters;
                masks[targetWord] |= StampDiscCells(
                    blockLeft, blockBottom, GridSide, center, radiusSquared,
                    minimumX, maximumX, minimumY, maximumY, null);
                foreach (int side in FineGridSides)
                {
                    StampDiscCells(
                        blockLeft, blockBottom, side, center, radiusSquared,
                        minimumX, maximumX, minimumY, maximumY, fineMasks[side][targetWord]);
                }
            }
        }
    }

    private static ulong StampDiscCells(
        float blockLeft,
        float blockBottom,
        int gridSide,
        Vector2 center,
        float radiusSquared,
        float minimumX,
        float maximumX,
        float minimumY,
        float maximumY,
        ulong[]? words)
    {
        float cellMeters = BlockMeters / gridSide;
        int firstX = Math.Clamp((int)MathF.Floor((minimumX - blockLeft) / cellMeters) - 1, 0, gridSide - 1);
        int lastX = Math.Clamp((int)MathF.Floor((maximumX - blockLeft) / cellMeters) + 1, 0, gridSide - 1);
        int firstY = Math.Clamp((int)MathF.Floor((minimumY - blockBottom) / cellMeters) - 1, 0, gridSide - 1);
        int lastY = Math.Clamp((int)MathF.Floor((maximumY - blockBottom) / cellMeters) + 1, 0, gridSide - 1);
        ulong coarse = 0UL;
        for (int y = firstY; y <= lastY; ++y)
        {
            for (int x = firstX; x <= lastX; ++x)
            {
                float left = blockLeft + x * cellMeters;
                float bottom = blockBottom + y * cellMeters;
                float nearestX = Math.Clamp(center.X, left, left + cellMeters);
                float nearestY = Math.Clamp(center.Y, bottom, bottom + cellMeters);
                float dx = center.X - nearestX;
                float dy = center.Y - nearestY;
                if (dx * dx + dy * dy <= radiusSquared)
                {
                    int bit = checked(y * gridSide + x);
                    if (words is null)
                    {
                        coarse |= 1UL << bit;
                    }
                    else
                    {
                        words[bit / 64] |= 1UL << (bit % 64);
                    }
                }
            }
        }
        return coarse;
    }

    /// <summary>Exhaustive per-block rasterizer, retained as the self-test oracle for StampDisc.</summary>
    private static ulong[] ProjectCircle(
        uint targetWord, Vector2 center, float radius, int gridSide)
    {
        if (gridSide < GridSide || gridSide % GridSide != 0)
        {
            throw new InvalidDataException("scenery projection grid side is invalid");
        }
        int blockX = checked((int)(targetWord >> 8));
        int blockY = checked((int)(targetWord & 0xFF));
        float blockLeft = blockX * BlockMeters;
        float blockBottom = blockY * BlockMeters;
        float cellMeters = BlockMeters / gridSide;
        ulong[] words = new ulong[checked((gridSide * gridSide + 63) / 64)];
        for (int y = 0; y < gridSide; ++y)
        {
            for (int x = 0; x < gridSide; ++x)
            {
                float left = blockLeft + x * cellMeters;
                float bottom = blockBottom + y * cellMeters;
                float nearestX = Math.Clamp(center.X, left, left + cellMeters);
                float nearestY = Math.Clamp(center.Y, bottom, bottom + cellMeters);
                float dx = center.X - nearestX;
                float dy = center.Y - nearestY;
                if (dx * dx + dy * dy <= radius * radius)
                {
                    int bit = checked(y * gridSide + x);
                    words[bit / 64] |= 1UL << (bit % 64);
                }
            }
        }
        return words;
    }

    private static byte[] HashInputs(
        IReadOnlyList<uint> targets,
        IReadOnlyDictionary<uint, IReadOnlyList<Placement>> presentSources,
        IReadOnlyDictionary<uint, CertifiedFootprint> footprints,
        IReadOnlyList<uint> presentModels,
        IReadOnlyDictionary<uint, TargetStatus> statuses)
    {
        // Hashed as it is written: a world's input is over 100 MB (issue #8044).
        using var hash = SHA256.Create();
        using var hashing = new CryptoStream(Stream.Null, hash, CryptoStreamMode.Write);
        using var stream = new BufferedStream(hashing, 64 * 1024);
        // V3 (#4469): statics and buildings carry their kind and rotation, and each model its
        // contact geometry. The terrain the contact is tested against binds through the payload.
        stream.Write("MATTEKAR-BIOME-SCENERY-FOOTPRINT-V3\0"u8);
        WriteUInt32(stream, checked((uint)targets.Count));
        foreach (uint target in targets)
        {
            WriteUInt32(stream, target);
            stream.WriteByte((byte)statuses[target]);
        }
        WriteUInt32(stream, checked((uint)presentSources.Count));
        foreach ((uint word, IReadOnlyList<Placement> rows) in presentSources)
        {
            WriteUInt32(stream, word);
            WriteUInt32(stream, checked((uint)rows.Count));
            foreach (Placement row in rows.OrderBy(value => value.SourceOrdinal))
            {
                WriteUInt32(stream, row.SourceOrdinal);
                WriteUInt32(stream, row.ModelId);
                WriteFloat(stream, row.PositionMeters.X);
                WriteFloat(stream, row.PositionMeters.Y);
                WriteFloat(stream, row.PositionMeters.Z);
                WriteFloat(stream, row.HeadingDegrees);
                WriteFloat(stream, row.Scale);
                stream.WriteByte((byte)row.Kind);
                if (row.Kind != PlacementKind.Scenery)
                {
                    WriteFloat(stream, row.Rotation.X);
                    WriteFloat(stream, row.Rotation.Y);
                    WriteFloat(stream, row.Rotation.Z);
                    WriteFloat(stream, row.Rotation.W);
                }
            }
        }
        WriteUInt32(stream, checked((uint)presentModels.Count));
        foreach (uint modelId in presentModels)
        {
            CertifiedFootprint footprint = footprints[modelId];
            WriteUInt32(stream, modelId);
            WriteFloat(stream, footprint.CenterMeters.X);
            WriteFloat(stream, footprint.CenterMeters.Y);
            WriteFloat(stream, footprint.RadiusMeters);
            stream.Write(footprint.SourceHash);
            Vector3[] contact = footprint.ContactTriangles ?? Array.Empty<Vector3>();
            WriteUInt32(stream, checked((uint)contact.Length));
            foreach (Vector3 corner in contact)
            {
                WriteFloat(stream, corner.X);
                WriteFloat(stream, corner.Y);
                WriteFloat(stream, corner.Z);
            }
        }
        stream.Flush();
        hashing.FlushFinalBlock();
        return hash.Hash!;
    }

    private static void WriteUInt32(Stream stream, uint value)
    {
        Span<byte> bytes = stackalloc byte[4];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, value);
        stream.Write(bytes);
    }

    private static void WriteFloat(Stream stream, float value) =>
        WriteUInt32(stream, BitConverter.SingleToUInt32Bits(value));

    private static uint[] ValidateTargets(IReadOnlyCollection<uint> targetWords)
    {
        if (targetWords.Count == 0 || targetWords.Count > MaximumTargetBlocks)
        {
            throw new InvalidDataException("scenery footprint target count is outside the bounded contract");
        }
        uint[] targets = targetWords.Order().ToArray();
        if (targets.Distinct().Count() != targets.Length || targets.Any(word => !ValidWord(word)))
        {
            throw new InvalidDataException("scenery footprint targets are duplicate or outside the retail world");
        }
        return targets;
    }

    private static SortedSet<uint> RequiredSourceWords(IEnumerable<uint> targets)
    {
        var words = new SortedSet<uint>();
        foreach (uint target in targets)
        {
            int centerX = checked((int)(target >> 8));
            int centerY = checked((int)(target & 0xFF));
            for (int dx = -1; dx <= 1; ++dx)
            {
                for (int dy = -1; dy <= 1; ++dy)
                {
                    int x = centerX + dx;
                    int y = centerY + dy;
                    if (x >= 0 && x <= 0xFE && y >= 0 && y <= 0xFE)
                    {
                        words.Add(checked((uint)((x << 8) | y)));
                    }
                }
            }
        }
        return words;
    }

    private static Dictionary<uint, IReadOnlyList<Placement>> EmptyClosure(
        uint target,
        bool reverse = false)
    {
        IEnumerable<uint> words = RequiredSourceWords(new[] { target });
        if (reverse) words = words.Reverse();
        return words.ToDictionary(word => word, _ => (IReadOnlyList<Placement>)Array.Empty<Placement>());
    }

    private static void AssertTargetFailed(
        ProjectionResult result, uint target, TargetStatus expected, string fixture)
    {
        if (result.Complete || result.Statuses[target] != expected ||
            result.Masks.ContainsKey(target) ||
            result.FineMasks.Values.Any(grid => grid.ContainsKey(target)) ||
            result.FailureCode != expected.ToString())
        {
            throw new InvalidDataException($"scenery {fixture} did not fail the target closed as {expected}");
        }
    }

    private static bool ValidWord(uint word) =>
        word <= 0xFFFF && (word >> 8) <= 0xFE && (word & 0xFF) <= 0xFE;

    private static bool Finite(Vector2 value) =>
        float.IsFinite(value.X) && float.IsFinite(value.Y);

    private static bool Finite(Quaternion value) =>
        float.IsFinite(value.X) && float.IsFinite(value.Y) && float.IsFinite(value.Z) && float.IsFinite(value.W);

    private static bool Finite(Vector3 value) =>
        float.IsFinite(value.X) && float.IsFinite(value.Y) && float.IsFinite(value.Z);

    private static bool RecoverableProjectionFailure(Exception exception) =>
        exception is not OutOfMemoryException && exception is not StackOverflowException;
}
