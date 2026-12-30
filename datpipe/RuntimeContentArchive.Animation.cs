using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Imaging;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    // One export owns these successful encodings. Failed descriptors never publish partial records,
    // and a failed encoding is not cached. Shared payload arrays are immutable after construction.
    // Shared by the corpus's parallel Setup bakes: a clip or part mesh is a pure function of its DID,
    // so two threads that race to encode one store identical bytes. The reuse counts only feed the log.
    private sealed class RigidExportCache
    {
        // Records, not payloads: thousands of Setups share a clip, and a record made for each of them would
        // put every copy into the temporary file (4.2 GB for a 0.2 GB archive, issue #8044).
        public readonly System.Collections.Concurrent.ConcurrentDictionary<uint, RuntimeContentRecord> Clips = new();
        public readonly System.Collections.Concurrent.ConcurrentDictionary<uint, (RuntimeContentRecord Record, int Triangles, SortedSet<uint> Surfaces)> Meshes = new();
        public int ClipReuses;
        public int MeshReuses;
        public long ReusedPayloadBytes;

        public void CountReuse(ref int counter, int bytes)
        {
            Interlocked.Increment(ref counter);
            Interlocked.Add(ref ReusedPayloadBytes, bytes);
        }

        // Two threads may encode the same clip or mesh; only the first may make the record, as making it
        // writes the temporary file.
        public static TEntry Keep<TEntry>(
            System.Collections.Concurrent.ConcurrentDictionary<uint, TEntry> entries, uint id, Func<TEntry> make)
        {
            lock (entries)
            {
                return entries.TryGetValue(id, out var kept) ? kept : entries[id] = make();
            }
        }
    }

    private static RuntimeContentRecord EncodeRigidClip(uint animationId, DatAnimation animation, RigidExportCache? cache)
    {
        if (cache is not null && cache.Clips.TryGetValue(animationId, out var cached))
        {
            cache.CountReuse(ref cache.ClipReuses, cached.PayloadLength);
            return cached;
        }
        var payload = BuildRigidAnimationClipPayload(animationId, animation);
        RuntimeContentRecord Make() => new(RuntimeContentKind.Animation, animationId, 0, payload);
        return cache is null ? Make() : RigidExportCache.Keep(cache.Clips, animationId, Make);
    }

    internal static int ExportRigidAnimation(
        uint setupId, uint motionTableId, uint stance, uint motion, string outDir)
    {
        if ((setupId >> 24) != 0x02 || !Dats.Portal.Contains(setupId))
            throw new ArgumentException("runtime rigid animation needs a valid 0x02 Setup id");
        var setup = Dats.Portal.Get<DatSetup>(setupId);
        var tableId = motionTableId != 0 ? motionTableId : setup.DefaultMotionTable;
        if ((tableId >> 24) != 0x09 || !Dats.Portal.Contains(tableId))
            throw new InvalidDataException($"setup 0x{setupId:X8} has no usable MotionTable");
        var table = Dats.Portal.Get<DatMotionTable>(tableId);
        var motionKey = (stance << 16) | (motion & 0xFFFFF);
        if (motionKey == 0)
            throw new ArgumentException("runtime rigid animation motion key must be nonzero");
        if (!table.Cycles.TryGetValue(motionKey, out var motionData) || motionData.Anims.Count == 0)
            throw new InvalidDataException(
                $"MotionTable 0x{tableId:X8} has no cycle 0x{motionKey:X8}");
        if (setup.Parts.Count == 0 || setup.Parts.Count > 1024)
            throw new InvalidDataException("runtime rigid rig part count is outside supported bounds");

        var records = new List<RuntimeContentRecord>();
        var candidateGfx = new SortedSet<uint>(setup.Parts.Where(id =>
            (id >> 24) == 0x01 && Dats.Portal.Contains(id)));
        var uniqueGfx = new SortedSet<uint>();
        var skippedEmptyMeshes = 0;
        long triangleCount = 0;
        foreach (var gfxId in candidateGfx)
        {
            try
            {
                var meshPayload = BuildStaticMeshPayload(
                    gfxId, out _, out var triangles, out _, out _, out _);
                triangleCount += triangles;
                records.Add(new RuntimeContentRecord(
                    RuntimeContentKind.StaticMesh, gfxId, 0, meshPayload));
                uniqueGfx.Add(gfxId);
            }
            catch (EmptyRuntimeMeshException)
            {
                ++skippedEmptyMeshes;
            }
        }
        if (uniqueGfx.Count == 0)
            throw new InvalidDataException($"setup 0x{setupId:X8} has no renderable GfxObj parts");

        var rigPayload = BuildRigidRigPayload(setup, setupId, uniqueGfx);
        var animationPayload = BuildRigidAnimationPayload(
            setupId, tableId, motionKey, motionData.Anims, /*looping:*/ true, records,
            out var sourceAnimationIds, out var sampleCount, out var durationSeconds);
        records.Add(new RuntimeContentRecord(RuntimeContentKind.Animation,
            setupId, motionKey, animationPayload));
        records.Add(new RuntimeContentRecord(RuntimeContentKind.Skeleton,
            setupId, 0, rigPayload));

        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("AC-RIGID-ANIMATION-SOURCE-V2\0"u8);
        Span<byte> number = stackalloc byte[sizeof(uint)];
        foreach (var id in new[] { setupId, tableId }.Concat(uniqueGfx).Concat(sourceAnimationIds))
        {
            BinaryPrimitives.WriteUInt32LittleEndian(number, id);
            identity.AppendData(number);
        }
        foreach (var record in records.OrderBy(record => (ushort)record.Kind)
                     .ThenBy(record => record.SourceId).ThenBy(record => record.Variant))
        {
            BinaryPrimitives.WriteUInt32LittleEndian(number, (uint)record.Kind);
            identity.AppendData(number);
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.SourceId);
            identity.AppendData(number);
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.Variant);
            identity.AppendData(number);
            record.AppendPayloadTo(identity);
        }
        var archivePath = Path.Combine(outDir,
            $"runtime-rig-0x{setupId:X8}-0x{motionKey:X8}.accontent");
        Write(archivePath, records, identity.GetHashAndReset());
        Console.WriteLine($"export-runtime-rigid-animation: setup=0x{setupId:X8} " +
                          $"motion_table=0x{tableId:X8} motion=0x{motionKey:X8} " +
                          $"parts={setup.Parts.Count} unique_meshes={uniqueGfx.Count} " +
                          $"skipped_empty_meshes={skippedEmptyMeshes} " +
                          $"triangles={triangleCount} samples={sampleCount} " +
                          $"duration={durationSeconds:F3}s -> {archivePath}");
        return 0;
    }

    // The normalized lookup motion key every Setup's idle is stored under in the rig corpus, so the
    // runtime consumer requests (liveSetupId, this) uniformly without a per-Setup key map. The baked
    // clip is each Setup's own resolved idle; only the lookup key is normalized. It is a RESERVED,
    // synthetic (stance<<16 | cmd) value -- stance 0xFFFF never occurs in a real motion table (real
    // stances are 0x3C-0x49, 0xE8-0xE9, 0x13B-0x13C), cmd 0x3 = Ready -- so it can never collide with a
    // real cycle. The prior 0x003D0005 was NonCombat-Walk itself, so a fallback to the alias played
    // WALK instead of idle (a character stuck forward-walking); this reserved key fixes that.
    internal const uint RuntimeSkeletalCorpusIdleKey = 0xFFFF0003;

    // Reserved lookup key for Setup.DefaultAnimation. These table-less ambient loops are not motion-table
    // cycles, but the runtime renderer consumes the same rigid-animation descriptor and sequence format.
    // Keep the key synthetic (stance 0xFFFF is never retail-authored) so a world placement can identify and
    // request the default loop without carrying a separate Setup metadata manifest at runtime.
    internal const uint RuntimeSkeletalCorpusDefaultAnimationKey = 0xFFFF0004;

    // A2e: the framerate the authoritative full-clip descriptors bake at (AC's default AnimSequenceNode
    // rate). It only sets the baked sequence's time axis; the runtime maps the server's authoritative
    // frame cursor by frame-fraction, so any positive fps yields the same held pose.
    private const float DefaultAnimationFps = 30.0f;

    // Zero-cook world-art A2a/A2b: one consolidated rig corpus over every renderable skeletal Setup, so
    // live characters/creatures render as animated bodies instead of cubes. A Setup's motion-table idle
    // is baked under RuntimeSkeletalCorpusIdleKey; its standalone Setup.DefaultAnimation (when present)
    // is also baked under RuntimeSkeletalCorpusDefaultAnimationKey for static ambient world art.
    // per-part ACSM meshes and shared source ACAN clips dedup across setups by (Kind, DID, variant).
    // A2b adds the part meshes' surface closure -- one ACMB per section surface and one deduped ACTX
    // per distinct textured binding -- so the rigs render textured, not grey (materialized once across
    // the corpus, mirroring the bound-mesh corpus). Setups with neither a usable table/idle nor a
    // default animation, or with no renderable parts, are skipped. --limit bounds a test sweep. Dynamic part/palette
    // composition for part-composed chargen rigs (no bakeable base geometry) remains A2b's second half.
    internal static int ExportRigidAnimationCorpus(string outDir, int limit, string mapPath,
        IReadOnlyCollection<uint>? requestedSetups = null)
    {
        var started = System.Diagnostics.Stopwatch.StartNew();
        var encoded = new RigidExportCache();
        Directory.CreateDirectory(outDir);
        // The harvested setup->table map (re/tools/data/setup_motiontable.world.json) is authoritative
        // for the many creature setups the DAT stores no DefaultMotionTable for -- without it coverage
        // collapses to ~the playable races + DefaultMotionTable creatures. Its alternates (a setup the
        // world pairs with several tables, and player bodies) widen each rig's raw-animation set.
        var tableMap = Exporter.BuildRuntimeSkeletalTableMap(mapPath);
        IEnumerable<uint> setupIds = Dats.Portal.Ids
            .Where(id => (id >> 24) == 0x02).OrderBy(id => id);
        if (requestedSetups is { Count: > 0 })
        {
            var selected = requestedSetups.ToHashSet();
            if (selected.Any(id => (id >> 24) != 0x02 || !Dats.Portal.Contains(id)))
                throw new InvalidDataException("requested runtime rig Setup is absent or is not a 0x02 DID");
            setupIds = setupIds.Where(selected.Contains);
        }
        if (limit > 0) setupIds = setupIds.Take(limit);

        var byKey = new SortedDictionary<(ushort Kind, uint SourceId, uint Variant), RuntimeContentRecord>();
        // A2b: the part meshes' surface closure (one ACMB per surface, one deduped ACTX per distinct
        // textured binding), materialized once across the whole corpus so a body/skin surface shared by
        // many Setups is read and encoded a single time. RuntimeMaterialBindingCodec.Build reads the
        // Surface (0x08) DAT and EncodeBoundTexture decodes/encodes the bitmap, both expensive, so these
        // caches (not just the record-level byKey dedup) are what keep the textured corpus affordable.
        var boundSurfaces = new HashSet<uint>();
        var boundTextures = new HashSet<(uint SourceId, uint Variant)>();
        var surfaceOrder = new List<uint>();
        var setups = 0;
        var skippedNoAnimation = 0;
        var skippedNoParts = 0;
        var texturedBindings = 0;
        var paletteIndexMaps = 0;
        var totalMotions = 0;
        var totalAuthoritative = 0;
        var alternateTables = 0;
        var alternateOnlyAnims = 0;
        long triangles = 0;
        // Each Setup bakes on its own (issue #8044), and the results merge in Setup order, so the
        // counts, the surface order and the archive are what a serial loop gives. Every record is
        // keyed by (kind, DID, variant) and a pure function of that key, so first-wins is order-free.
        foreach (var rig in ParallelExport.Map(setupIds.ToArray(), setupId => BakeCorpusSetup(setupId, tableMap, encoded)))
        {
            alternateTables += rig.AlternateTables;
            alternateOnlyAnims += rig.AlternateOnlyAnims;
            if (rig.Outcome == CorpusSetupOutcome.NoAnimation) { ++skippedNoAnimation; continue; }
            if (rig.Outcome == CorpusSetupOutcome.NoParts) { ++skippedNoParts; continue; }
            triangles += rig.Triangles;
            totalMotions += rig.Motions;
            totalAuthoritative += rig.Authoritative;
            foreach (var record in rig.Records)
                byKey.TryAdd(((ushort)record.Kind, record.SourceId, record.Variant), record);
            foreach (var surfaceId in rig.Surfaces)
                if (boundSurfaces.Add(surfaceId))
                    surfaceOrder.Add(surfaceId);
            ++setups;
        }

        // The surface closure: bind every surface, then encode each distinct texture once (first
        // binding to reach it wins, as before), both fanned out.
        var bindings = ParallelExport.Map(surfaceOrder, RuntimeMaterialBindingCodec.Build);
        var newTextures = new List<RuntimeMaterialBindingDefinition>();
        for (var index = 0; index < surfaceOrder.Count; ++index)
        {
            var surfaceId = surfaceOrder[index];
            var binding = bindings[index];
            byKey.TryAdd(((ushort)RuntimeContentKind.MaterialBinding, surfaceId, 0u),
                new RuntimeContentRecord(RuntimeContentKind.MaterialBinding, surfaceId, 0, binding.Payload));
            if (binding.TextureSourceId == 0)
                continue;
            ++texturedBindings;
            if (boundTextures.Add((binding.TextureSourceId, binding.TextureVariant)))
                newTextures.Add(binding);
        }
        // A2b-2b: pair a palette index buffer with the flattened ACTX for palette-indexed surfaces, so
        // the runtime can recolor the rig to a live composed palette. Absent for unpaletted/solid
        // surfaces (they keep the flattened ACTX).
        var encodedTextures = ParallelExport.Map(newTextures,
            binding => (Texture: EncodeBoundTexture(binding), IndexMap: EncodePaletteIndexMap(binding)));
        for (var index = 0; index < newTextures.Count; ++index)
        {
            var (sourceId, variant) = (newTextures[index].TextureSourceId, newTextures[index].TextureVariant);
            byKey.TryAdd(((ushort)RuntimeContentKind.Texture2D, sourceId, variant), encodedTextures[index].Texture);
            if (encodedTextures[index].IndexMap is not { } indexMap)
                continue;
            ++paletteIndexMaps;
            byKey.TryAdd(((ushort)RuntimeContentKind.PaletteIndex, sourceId, variant), indexMap);
        }
        if (setups == 0)
            throw new InvalidDataException("no skeletal Setup produced a runtime rig");

        var records = byKey.Values.ToList();
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("AC-RIG-CORPUS-V1\0"u8);
        Span<byte> number = stackalloc byte[sizeof(uint)];
        foreach (var record in records)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(number, (uint)record.Kind);
            identity.AppendData(number);
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.SourceId);
            identity.AppendData(number);
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.Variant);
            identity.AppendData(number);
            record.AppendPayloadTo(identity);
        }
        var archivePath = Path.Combine(outDir, "runtime-rig-corpus.accontent");
        Write(archivePath, records, identity.GetHashAndReset());
        Console.WriteLine($"export-runtime-rig-corpus: setups={setups} motions={totalMotions} " +
                          $"authoritative={totalAuthoritative} alternate_tables={alternateTables} " +
                          $"alternate_only_anims={alternateOnlyAnims} " +
                          $"skipped_no_animation={skippedNoAnimation} skipped_no_parts={skippedNoParts} " +
                          $"surfaces={boundSurfaces.Count} textured={texturedBindings} " +
                          $"textures={boundTextures.Count} palidx={paletteIndexMaps} records={records.Count} " +
                          $"triangles={triangles} -> {archivePath}");
        Console.WriteLine($"rig encoding: clips={encoded.Clips.Count} clip_reuses={encoded.ClipReuses} " +
                          $"meshes={encoded.Meshes.Count} mesh_reuses={encoded.MeshReuses} " +
                          $"reused_payload_bytes={encoded.ReusedPayloadBytes} elapsed_ms={started.ElapsedMilliseconds}");
        return 0;
    }

    private enum CorpusSetupOutcome { Baked, NoAnimation, NoParts }

    private sealed record CorpusSetupRig(
        CorpusSetupOutcome Outcome, List<RuntimeContentRecord> Records, SortedSet<uint> Surfaces,
        long Triangles, int Motions, int Authoritative, int AlternateTables, int AlternateOnlyAnims);

    /// <summary>One Setup's rig for the corpus: its records and part surfaces, or why it is skipped.</summary>
    private static CorpusSetupRig BakeCorpusSetup(uint setupId, RuntimeSkeletalTableMap tableMap,
                                                  RigidExportCache encoded)
    {
        int alternateTables = 0, alternateOnlyAnims = 0;
        CorpusSetupRig Skip(CorpusSetupOutcome outcome) =>
            new(outcome, new List<RuntimeContentRecord>(), new SortedSet<uint>(), 0, 0, 0,
                alternateTables, alternateOnlyAnims);
        DatSetup setup;
        try { setup = Dats.Portal.Get<DatSetup>(setupId); }
        catch (Exception) { return Skip(CorpusSetupOutcome.NoAnimation); }

        uint tableId = 0;
        var motions = new List<(uint key, List<DatAnimData> anims, bool looping)>();
        IReadOnlyDictionary<uint, uint> authoritativeAnims = new SortedDictionary<uint, uint>();
        if (Exporter.TryResolveRuntimeIdle(setupId, setup, tableMap.Primary,
                out tableId, out _, out var table, out var idle))
        {
            // The normalized idle is the spawn/preview carrier. Live playback resolves raw DIDs;
            // semantic stance/motion descriptors have no runtime consumer.
            motions.Add((RuntimeSkeletalCorpusIdleKey, idle!.Anims.ToList(), true));
            // A2e: every raw animation the setup's tables can render authoritatively
            // (playback_anim_id channel) -- the idle's table first, then each alternate table the
            // server pairs this setup with (#1731), so an NPC's or a player's own clips both bind.
            var sources = new List<(uint Table, IEnumerable<uint> Anims)>
            {
                (tableId, Exporter.BuildAuthoritativeAnimSet(table!)),
            };
            if (tableMap.Alternates.TryGetValue(setupId, out var alternates))
                foreach (var alternateId in alternates)
                {
                    if (alternateId == tableId || !Dats.Portal.Contains(alternateId))
                        continue;
                    DatMotionTable alternate;
                    try { alternate = Dats.Portal.Get<DatMotionTable>(alternateId); }
                    catch (Exception) { continue; }
                    sources.Add((alternateId, Exporter.BuildAuthoritativeAnimSet(alternate)));
                    ++alternateTables;
                }
            var union = Exporter.UnionAuthoritativeAnims(sources);
            alternateOnlyAnims += union.Count(kv => kv.Value != tableId);
            authoritativeAnims = union;
        }

        // Retail PartArray initialization auto-plays Setup.DefaultAnimation even when the Setup has no
        // motion table. Bake that clip under a reserved runtime key so static world placements such as
        // birds, flags, and waterwheels can opt into animation while ordinary scenery remains instanced.
        if ((setup.DefaultAnimation >> 24) == 0x03 &&
            Dats.Portal.Contains(setup.DefaultAnimation))
        {
            motions.Add((RuntimeSkeletalCorpusDefaultAnimationKey,
                new List<DatAnimData>
                {
                    Exporter.MakeAnimData(setup.DefaultAnimation, 0, -1, DefaultAnimationFps),
                },
                looping: true));
            // A live object with this Setup publishes the default clip as its playback cursor, so it
            // also needs the raw descriptor its tables would have given it (#3380): a Setup with no
            // motion table otherwise stays a static mirror. Table 0 when no table reaches it.
            authoritativeAnims = Exporter.WithDefaultAnimation(authoritativeAnims, setup.DefaultAnimation);
        }
        if (motions.Count == 0)
            return Skip(CorpusSetupOutcome.NoAnimation);
        var setupRecords = new List<RuntimeContentRecord>();
        try
        {
            if (!TryAppendSetupRig(setup, setupId, tableId, motions, authoritativeAnims,
                    setupRecords, out _, out var tri, out var motionCount,
                    out var authoritativeCount, out var surfaceIds, encoded))
                return Skip(CorpusSetupOutcome.NoParts);
            return new CorpusSetupRig(CorpusSetupOutcome.Baked, setupRecords, surfaceIds, tri, motionCount,
                authoritativeCount, alternateTables, alternateOnlyAnims);
        }
        catch (InvalidDataException)
        {
            // A malformed rig for this Setup (bad scale) -- skip and count it, exactly as the static
            // corpus drops degenerate setups. Malformed individual motions are dropped per-motion
            // inside TryAppendSetupRig, not here.
            return Skip(CorpusSetupOutcome.NoParts);
        }
    }

    // Append one Setup's rig records (per-part ACSM meshes, one ACAN cycle per motion keyed by its real
    // (stance<<16|cmd) motion key, one ACRG rig) to `records`. A2c bakes the whole motion set (idle +
    // loco + curated actions) so the runtime resolves a live anim_state directly; a single malformed
    // motion is dropped (not the Setup), and a Setup with zero bakeable motions or no renderable GfxObj
    // parts returns false (appending nothing). Shared part meshes and source clips are keyed by DID; the
    // corpus dedups them across setups, so the many motion cycles cost far less than their count.
    private static bool TryAppendSetupRig(
        DatSetup setup, uint setupId, uint tableId,
        IReadOnlyList<(uint key, List<DatAnimData> anims, bool looping)> motions,
        IReadOnlyDictionary<uint, uint> authoritativeAnims,
        List<RuntimeContentRecord> records, out int uniqueMeshCount, out long triangleCount,
        out int bakedMotionCount, out int bakedAuthoritativeCount, out SortedSet<uint> surfaceIds,
        RigidExportCache encoded)
    {
        uniqueMeshCount = 0;
        triangleCount = 0;
        bakedMotionCount = 0;
        bakedAuthoritativeCount = 0;
        surfaceIds = new SortedSet<uint>();
        if (setup.Parts.Count == 0 || setup.Parts.Count > 1024)
            return false;
        var candidateGfx = new SortedSet<uint>(setup.Parts.Where(id =>
            (id >> 24) == 0x01 && Dats.Portal.Contains(id)));
        var uniqueGfx = new SortedSet<uint>();
        var meshRecords = new List<RuntimeContentRecord>();
        foreach (var gfxId in candidateGfx)
        {
            try
            {
                if (!encoded.Meshes.TryGetValue(gfxId, out var mesh))
                {
                    var payload = BuildStaticMeshPayload(
                        gfxId, out _, out var tri, out _, out _, out var surfaces);
                    mesh = RigidExportCache.Keep(encoded.Meshes, gfxId,
                        () => (new RuntimeContentRecord(RuntimeContentKind.StaticMesh, gfxId, 0, payload), tri, surfaces));
                }
                else
                {
                    encoded.CountReuse(ref encoded.MeshReuses, mesh.Record.PayloadLength);
                }
                triangleCount += mesh.Triangles;
                meshRecords.Add(mesh.Record);
                uniqueGfx.Add(gfxId);
                // A2b: carry each part mesh's section surfaces so the corpus can emit their ACMB/ACTX
                // closure (the rig slice was untextured in A2a). The material/texture records are
                // materialized once per corpus at the caller, keyed like the bound-mesh corpus.
                surfaceIds.UnionWith(mesh.Surfaces);
            }
            catch (EmptyRuntimeMeshException)
            {
                // A degenerate part mesh -- rigidly skinned parts tolerate a missing slot (the rig
                // records gfx=0 for it, and the runtime assembly skips gfx=0 parts), so drop this part
                // and keep composing the rest.
            }
            catch (InvalidDataException)
            {
                // A malformed part mesh (missing vertex, out-of-bounds geometry) -- same graceful
                // degradation: drop just this part (rig slot becomes gfx=0), keep the rest. Without this
                // the whole rig was discarded at the setup level -> the character rendered as a cube.
                // Setup-level animation/rig errors below stay fatal to the Setup (that is correct).
            }
        }
        if (uniqueGfx.Count == 0)
        {
            surfaceIds.Clear();
            return false;
        }
        var rigPayload = BuildRigidRigPayload(setup, setupId, uniqueGfx);
        // BuildRigidAnimationPayload appends the shared source-clip records; build into a per-setup
        // staging list so a throwing/invalid animation leaves the corpus records untouched.
        var staged = new List<RuntimeContentRecord>(meshRecords);
        // A2c: one cycle-descriptor record per motion (loco/idle/action), keyed by its real motion key.
        // A malformed clip (bad framerate/segment) drops just THAT motion, not the whole Setup -- the
        // rig + its healthy motions still bake (same graceful degradation as the per-part mesh drop
        // above). Each motion stages into its own list so a throw leaves no partial records behind.
        foreach (var (key, anims, looping) in motions)
        {
            var motionStaged = new List<RuntimeContentRecord>();
            byte[] animationPayload;
            try
            {
                animationPayload = BuildRigidAnimationPayload(
                    setupId, tableId, key, anims, looping, motionStaged, out _, out _, out _, encoded);
            }
            catch (InvalidDataException)
            {
                continue;
            }
            motionStaged.Add(new RuntimeContentRecord(RuntimeContentKind.Animation, setupId, key, animationPayload));
            staged.AddRange(motionStaged);
            ++bakedMotionCount;
        }
        // A2e: one authoritative full-clip descriptor per raw (0x03) animation the Setup's tables can
        // render, keyed (DatAnimation, setupId, animId) and recording the table that reaches it. The runtime plays these frozen at the server's
        // playback_frame cursor for casts/attacks/gestures/death (see BuildAuthoritativeAnimSet). The
        // animId (0x03......) as the record variant never collides with a real motion key (stance<<16 |
        // cmd tops out ~0x013C0007). Each descriptor is a single full-range segment (MakeAnimData
        // low 0/high -1) built by the shared BuildRigidAnimationPayload, which also appends the deduped
        // role-1 clip; a malformed/absent animation drops just that descriptor. Reuses the rig baked
        // above, so no extra mesh/rig cost.
        foreach (var (animId, sourceTableId) in authoritativeAnims)
        {
            // Emit a full raw descriptor even when the idle/default carrier already references this
            // animation. Its variant is distinct; the shared source clip record deduplicates.
            var authoritativeStaged = new List<RuntimeContentRecord>();
            byte[] authoritativePayload;
            try
            {
                // Retail updates min(anim parts, setup parts). The runtime samples that prefix;
                // a partial raw clip binds only with a matching retained-part capture for its suffix.
                // Guard missing DAT keys:
                // ReadFromDat otherwise returns an empty default rather than throwing.
                if (!Dats.Portal.Contains(animId))
                    continue;
                var animation = Dats.Portal.Get<DatAnimation>(animId);
                if (!IsAuthoritativeClipCompatible(
                        animation.NumParts, (uint)setup.Parts.Count, animation.PartFrames.Count))
                    continue;
                authoritativePayload = BuildRigidAnimationPayload(
                    setupId, sourceTableId, animId,
                    new[] { Exporter.MakeAnimData(animId, 0, -1, DefaultAnimationFps) },
                    /*looping:*/ false, authoritativeStaged, out _, out _, out _, encoded);
            }
            // Isolate the WHOLE per-descriptor build (the DAT read, the compatibility gate, and the payload
            // build -- which re-reads the anim and whose checked() allocation can throw OverflowException on
            // an oversized clip). Skip just this descriptor on any expected data/stream/overflow failure so
            // a single malformed raw anim never aborts the corpus (the outer per-setup handler only catches
            // InvalidDataException). Mirrors the census's broad per-animation guard.
            catch (Exception ex) when (ex is InvalidDataException or OverflowException
                or EndOfStreamException or IOException or ArgumentException)
            {
                continue;
            }
            authoritativeStaged.Add(new RuntimeContentRecord(
                RuntimeContentKind.Animation, setupId, animId, authoritativePayload));
            staged.AddRange(authoritativeStaged);
            ++bakedAuthoritativeCount;
        }
        // A rig with zero bakeable motions cannot render a pose -- skip it (it stays a cube), matching
        // the "no renderable parts" skip above rather than emitting a motionless rig.
        if (bakedMotionCount == 0)
        {
            surfaceIds.Clear();
            return false;
        }
        staged.Add(new RuntimeContentRecord(RuntimeContentKind.Skeleton, setupId, 0, rigPayload));
        records.AddRange(staged);
        uniqueMeshCount = uniqueGfx.Count;
        return true;
    }

    private static bool IsAuthoritativeClipCompatible(
        uint animationPartCount, uint setupPartCount, int frameCount) =>
        animationPartCount > 0 && setupPartCount > 0 && frameCount > 0;

    private static byte[] BuildRigidRigPayload(
        DatSetup setup, uint setupId, IReadOnlySet<uint> renderableGfx)
    {
        const int headerBytes = 64;
        const int partBytes = 64;
        var payload = new byte[checked(headerBytes + setup.Parts.Count * partBytes)];
        "ACRG"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), partBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), (uint)setup.Parts.Count);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), setupId);
        var bind = Exporter.CanonicalFrames(setup);
        for (var partIndex = 0; partIndex < setup.Parts.Count; ++partIndex)
        {
            var offset = headerBytes + partIndex * partBytes;
            var gfxId = setup.Parts[partIndex];
            if (!renderableGfx.Contains(gfxId))
                gfxId = 0;
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(offset, 4), gfxId);
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(offset + 4, 4), (uint)partIndex);
            var scale = partIndex < setup.DefaultScale.Count
                ? setup.DefaultScale[partIndex] : Vector3.One;
            if (!float.IsFinite(scale.X) || !float.IsFinite(scale.Y) ||
                !float.IsFinite(scale.Z) || MathF.Abs(scale.X) <= MinimumScaleMagnitude ||
                MathF.Abs(scale.Y) <= MinimumScaleMagnitude ||
                MathF.Abs(scale.Z) <= MinimumScaleMagnitude)
                throw new InvalidDataException(
                    $"setup 0x{setupId:X8} part {partIndex} has an invalid scale");
            var frame = bind is not null && partIndex < bind.Count ? bind[partIndex] : null;
            WriteVector3(payload, offset + 8, scale);
            WriteVector3(payload, offset + 20,
                ToUnrealPosition(frame?.Origin ?? Vector3.Zero));
            WriteQuaternion(payload, offset + 32,
                ToUnrealRotation(frame?.Orientation ?? Quaternion.Identity));
        }
        return payload;
    }

    private readonly record struct RuntimeRigidSegment(
        uint AnimationId, int LowFrame, int HighFrame, int SampleCount,
        float FramesPerSecond, float StartSeconds, float DurationSeconds, uint Flags);

    // Retail's static-object path executes SetOmega hooks and then rotates the object's world frame
    // once per animation update. A constant omega established on the first sampled frame is enough
    // to reproduce ambient orbiters such as setup 0x02000494 without exporting the full hook VM.
    private static bool TryResolveStaticAngularVelocity(
        uint motionKey, IReadOnlyList<RuntimeRigidSegment> segments,
        IReadOnlyDictionary<uint, DatAnimation> animations, out Vector3 angularVelocity)
    {
        angularVelocity = Vector3.Zero;
        if (motionKey != RuntimeSkeletalCorpusDefaultAnimationKey || segments.Count == 0)
            return false;

        var firstSegment = segments[0];
        if (!animations.TryGetValue(firstSegment.AnimationId, out var firstAnimation))
            return false;
        var firstFrame = (firstSegment.Flags & 1u) != 0
            ? firstSegment.HighFrame : firstSegment.LowFrame;
        if (firstFrame < 0 || firstFrame >= firstAnimation.PartFrames.Count)
            return false;

        var initial = firstAnimation.PartFrames[firstFrame].Hooks
            .OfType<DatSetOmegaHook>()
            .Select(hook => (Vector3?)hook.Axis)
            .FirstOrDefault();
        if (initial is null || !float.IsFinite(initial.Value.X) ||
            !float.IsFinite(initial.Value.Y) || !float.IsFinite(initial.Value.Z))
            return false;

        foreach (var segment in segments)
        {
            var animation = animations[segment.AnimationId];
            for (var frameIndex = segment.LowFrame; frameIndex <= segment.HighFrame; ++frameIndex)
            {
                foreach (var hook in animation.PartFrames[frameIndex].Hooks.OfType<DatSetOmegaHook>())
                {
                    if (Vector3.DistanceSquared(hook.Axis, initial.Value) > 1.0e-10f)
                        return false;
                }
            }
        }

        // Retail SetOmegaHook_Execute passes Axis straight to CPhysicsObj_set_omega, which assigns
        // m_omegaVector verbatim. CPhysicsObj_animate_static_object then calls Frame_grotate(frame,
        // &m_omegaVector) once per animation update WITHOUT delta-time scaling (unlike the dynamic
        // physics path). The DAT value is therefore an angular step, despite the field's velocity
        // name. Convert the axial vector through AC->UE's reflected basis and the 30 Hz animation
        // update into the radians/sec rate consumed by UE's delta-time tick.
        angularVelocity = new Vector3(-initial.Value.X, initial.Value.Y, -initial.Value.Z)
            * firstSegment.FramesPerSecond;
        return angularVelocity.LengthSquared() > 1.0e-10f;
    }

    private static byte[] BuildRigidAnimationPayload(
        uint setupId, uint motionTableId, uint motionKey, IReadOnlyList<DatAnimData> anims, bool looping,
        List<RuntimeContentRecord> records, out SortedSet<uint> sourceAnimationIds,
        out int sampleCount, out float durationSeconds, RigidExportCache? encoded = null)
    {
        sourceAnimationIds = new SortedSet<uint>();
        var segments = new List<RuntimeRigidSegment>();
        var animations = new SortedDictionary<uint, DatAnimation>();
        var cursor = 0.0f;
        var previousFps = 30.0f;
        foreach (var animData in anims)
        {
            if ((animData.AnimId >> 24) != 0x03 ||
                !Dats.Portal.Contains(animData.AnimId))
                continue;
            sourceAnimationIds.Add(animData.AnimId);
            var animation = Dats.Portal.Get<DatAnimation>(animData.AnimId);
            if (animation.PartFrames.Count == 0)
                continue;
            animations.TryAdd(animData.AnimId, animation);
            var low = Math.Clamp(animData.LowFrame, 0, animation.PartFrames.Count - 1);
            var high = animData.HighFrame < 0 ? animation.PartFrames.Count - 1
                : Math.Clamp(animData.HighFrame, low, animation.PartFrames.Count - 1);
            var zeroRateHold = animData.Framerate == 0.0f;
            var fps = zeroRateHold ? previousFps : MathF.Abs(animData.Framerate);
            if (!float.IsFinite(fps) || fps <= 0.0f)
                throw new InvalidDataException("runtime rigid animation has an invalid framerate");
            previousFps = fps;
            var reverse = animData.Framerate < 0.0f;
            var count = zeroRateHold ? 1 : high - low + 1;
            var segmentDuration = count / fps;
            var nextCursor = cursor + segmentDuration;
            if (!float.IsFinite(segmentDuration) || segmentDuration <= 0.0f ||
                !float.IsFinite(nextCursor) || nextCursor <= cursor)
                throw new InvalidDataException(
                    "runtime rigid animation has an invalid segment duration");
            var flags = (reverse ? 1u : 0u) | (zeroRateHold ? 2u : 0u);
            segments.Add(new RuntimeRigidSegment(
                animData.AnimId, low, high, count, fps, cursor, segmentDuration, flags));
            cursor = nextCursor;
        }
        if (segments.Count == 0 || sourceAnimationIds.Count == 0)
            throw new InvalidDataException("runtime rigid animation resolved no source frames");
        foreach (var pair in animations)
        {
            records.Add(EncodeRigidClip(pair.Key, pair.Value, encoded));
        }
        sampleCount = checked(segments.Sum(segment => segment.SampleCount) + 1);
        durationSeconds = cursor;
        const int headerBytes = 64;
        const int descriptorBytes = 32;
        var payload = new byte[checked(headerBytes + segments.Count * descriptorBytes)];
        "ACAN"u8.CopyTo(payload);
        var hasStaticAngularVelocity = TryResolveStaticAngularVelocity(
            motionKey, segments, animations, out var staticAngularVelocity);
        BinaryPrimitives.WriteUInt16LittleEndian(
            payload.AsSpan(4, 2), hasStaticAngularVelocity ? (ushort)3 : (ushort)2);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), 2); // cycle descriptor
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), descriptorBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), setupId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), motionTableId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), motionKey);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(32, 4), (uint)segments.Count);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(36, 4), headerBytes);
        WriteFloat(payload, 40, durationSeconds);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(44, 4), looping ? 1u : 0u); // loop vs one-shot
        if (hasStaticAngularVelocity)
        {
            WriteVector3(payload, 48, staticAngularVelocity);
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(60, 4), 1u);
        }
        for (var segmentIndex = 0; segmentIndex < segments.Count; ++segmentIndex)
        {
            var segment = segments[segmentIndex];
            var offset = headerBytes + segmentIndex * descriptorBytes;
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(offset, 4), segment.AnimationId);
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(offset + 4, 4), (uint)segment.LowFrame);
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(offset + 8, 4), (uint)segment.HighFrame);
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(offset + 12, 4), (uint)segment.SampleCount);
            WriteFloat(payload, offset + 16, segment.FramesPerSecond);
            WriteFloat(payload, offset + 20, segment.StartSeconds);
            WriteFloat(payload, offset + 24, segment.DurationSeconds);
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(offset + 28, 4), segment.Flags);
        }
        return payload;
    }

    private static byte[] BuildRigidAnimationClipPayload(uint animationId, DatAnimation animation)
    {
        const int headerBytes = 64;
        const int transformBytes = 28;
        var partCount = checked((int)animation.NumParts);
        var frameCount = animation.PartFrames.Count;
        if (partCount <= 0 || partCount > 1024 || frameCount <= 0 || frameCount > 1_000_000)
            throw new InvalidDataException(
                $"animation 0x{animationId:X8} dimensions are outside supported bounds");
        var payload = new byte[checked(headerBytes + frameCount * partCount * transformBytes)];
        "ACAN"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 2);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), 1); // shared clip
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), transformBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), animationId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), (uint)partCount);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), (uint)frameCount);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(32, 4), headerBytes);
        for (var frameIndex = 0; frameIndex < frameCount; ++frameIndex)
        {
            var frames = animation.PartFrames[frameIndex].Frames;
            if (frames.Count < partCount)
                throw new InvalidDataException(
                    $"animation 0x{animationId:X8} frame {frameIndex} has too few parts");
            for (var partIndex = 0; partIndex < partCount; ++partIndex)
            {
                var offset = headerBytes +
                    (frameIndex * partCount + partIndex) * transformBytes;
                WriteVector3(payload, offset, ToUnrealPosition(frames[partIndex].Origin));
                WriteQuaternion(payload, offset + 12,
                    ToUnrealRotation(frames[partIndex].Orientation));
            }
        }
        return payload;
    }

}
