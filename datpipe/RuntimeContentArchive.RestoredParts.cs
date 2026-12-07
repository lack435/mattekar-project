using System.Buffers.Binary;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    internal const string RestoredPartRecipe = "restored-part-v1";
    // Revision 2: pieces are rounded in the game as characters come into view
    // (AcRestoredPartRounding), so the install writes only the joint tables. Revision 3: every
    // creature Setup is a part provider, the drudge included (install-time fused skins are retired).
    // Revision 4: two joints whose children an animation makes trade sockets are cut, so those
    // parts stay rigid as retail draws them (#4343: the Olthoi Worker's scythe blades trade forearms
    // in its fidget, and blending each blade with its rest forearm welded the two together).
    internal const int RestoredPartRecipeRevision = 4;
    // A child sits in a socket while its pivot, seen from that socket's parent, is within this share of
    // the socket's rest offset of where the socket's own child rests. A socket shorter than the minimum
    // (a pivot at its parent's origin) is not distinctive enough to recognise a trade by.
    private const float JointSocketFraction = 0.15f;
    private const float JointSocketMinimumMeters = 0.05f;

    /// <summary>
    /// The human Setups (issue #2722): every character-generation body Setup and hair-style
    /// alternate Setup. Creatures come from the runtime rig corpus's Setup map.
    /// </summary>
    internal static SortedSet<uint> RestoredPartSetups()
    {
        var setups = new SortedSet<uint>();
        foreach (var (_, heritage) in Dats.Portal.Get<DatCharGen>(DatCharGen.FileId).HeritageGroups)
        {
            foreach (var (_, sex) in heritage.Genders)
            {
                setups.Add(sex.SetupId);
                foreach (var hair in sex.HairStyleList)
                {
                    if ((hair.AlternateSetup >> 24) == 0x02)
                    {
                        setups.Add(hair.AlternateSetup);
                    }
                }
            }
        }
        setups.RemoveWhere(id => !Dats.Portal.Contains(id));
        return setups;
    }

    /// <summary>
    /// Every (Setup, part, DatGfxObj) the given Setups can wear: their own parts, every ClothingTable
    /// base effect for them (equipment), and character generation's body and hair part changes.
    /// The client resolves an outfit to exactly one GfxObj per part, so a piece per GfxObj covers
    /// every outfit.
    /// </summary>
    internal static SortedSet<(uint Setup, int Part, uint Gfx)> RestoredPartTargets(IReadOnlySet<uint> setups)
    {
        var targets = new SortedSet<(uint, int, uint)>();
        void Add(uint setup, int part, uint gfx)
        {
            if (setups.Contains(setup) && (gfx >> 24) == 0x01 && part is >= 0 and < 256 &&
                Dats.Portal.Contains(gfx))
            {
                targets.Add((setup, part, gfx));
            }
        }
        foreach (uint setupId in setups)
        {
            var setup = Dats.Portal.Get<DatSetup>(setupId);
            for (int part = 0; part < setup.Parts.Count; ++part)
            {
                Add(setupId, part, setup.Parts[part]);
            }
        }
        foreach (var clothingId in Dats.Portal.Ids.Where(k => (k >> 24) == 0x10))
        {
            DatClothingTable clothing;
            try { clothing = Dats.Portal.Read<DatClothingTable>(clothingId); }
            catch { continue; }
            foreach (var (setup, baseEffect) in clothing.ClothingBaseEffects)
            {
                foreach (var objectEffect in baseEffect.CloObjectEffects)
                {
                    Add(setup, (int)objectEffect.Index, objectEffect.ModelId);
                }
            }
        }
        foreach (var (_, heritage) in Dats.Portal.Get<DatCharGen>(DatCharGen.FileId).HeritageGroups)
        {
            foreach (var (_, sex) in heritage.Genders)
            {
                foreach (var change in sex.BaseObjDesc.AnimPartChanges)
                {
                    Add(sex.SetupId, change.PartIndex, change.PartId);
                }
                foreach (var hair in sex.HairStyleList)
                {
                    foreach (var change in hair.ObjDesc.AnimPartChanges)
                    {
                        Add(sex.SetupId, change.PartIndex, change.PartId);
                    }
                }
            }
        }
        return targets;
    }

    /// <summary>
    /// export-runtime-restored-parts (issue #2722): one ACPJ v1 joint table (Kind Skeleton, variant
    /// 1) -- the hierarchy the runtime rig does not carry -- for every character and creature
    /// Setup: the human heritages plus every Setup the runtime rig corpus animates (the world
    /// Setup->motion-table map at mapPath, when given). Written to runtime-restored-parts.accontent
    /// with runtime-restored-parts.json (recipe identity and one provider row per Setup). The
    /// pieces themselves are each part's Classic mesh, rounded in the game the first time a
    /// character wears it, so any outfit is covered at no install cost; the game presents outfits
    /// for creatures only (doors and other animated objects in the map stay Classic).
    /// </summary>
    internal static int ExportRestoredParts(string outDir, string? mapPath = null)
    {
        Directory.CreateDirectory(outDir);
        var started = System.Diagnostics.Stopwatch.StartNew();
        var setups = RestoredPartSetups();
        RuntimeSkeletalTableMap? tableMap = null;
        if (!string.IsNullOrEmpty(mapPath))
        {
            tableMap = Exporter.BuildRuntimeSkeletalTableMap(mapPath);
            setups.UnionWith(tableMap.Primary.Keys
                .Where(id => (id >> 24) == 0x02 && Dats.Portal.Contains(id)));
        }
        // Each Setup's joints decode its part meshes (the orphan fallback measures geometry), so
        // build them in parallel; records and rows are assembled in Setup order afterwards.
        var built = new System.Collections.Concurrent.ConcurrentDictionary<uint, (DatSetup Setup, byte[] Joints)>();
        Parallel.ForEach(setups, setupId =>
        {
            DatSetup setup;
            try { setup = Dats.Portal.Get<DatSetup>(setupId); }
            catch { return; }
            if (setup.Parts.Count < 2 || setup.ParentIndex.Count != setup.Parts.Count)
            {
                return;
            }
            built[setupId] = (setup, EncodeRestoredPartJoints(setupId, setup,
                RestoredPartJointParents(setupId, setup, SetupAnimationPoses(setupId, setup, tableMap))));
        });
        var records = new List<RuntimeContentRecord>();
        var setupRows = new SortedDictionary<string, object>();
        foreach (uint setupId in built.Keys.OrderBy(id => id))
        {
            var (setup, joints) = built[setupId];
            records.Add(new RuntimeContentRecord(RuntimeContentKind.Skeleton, setupId, 1, joints));
            using var source = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            source.AppendData(Encoding.ASCII.GetBytes($"{RestoredPartRecipe}/{RestoredPartRecipeRevision}/{setupId:X8}\0"));
            source.AppendData(joints);
            setupRows.Add($"0x{setupId:X8}", new Dictionary<string, object>
            {
                ["path"] = $"/Game/AcAssets/RuntimeRestored/CharacterParts/{setupId:X8}.{setupId:X8}",
                ["source_sha256"] = Convert.ToHexString(source.GetHashAndReset()).ToLowerInvariant(),
                ["authoring_sha256"] = Convert.ToHexString(SHA256.HashData(joints)).ToLowerInvariant(),
                ["recipe_id"] = RestoredPartRecipe,
                ["recipe_revision"] = RestoredPartRecipeRevision,
                ["parts"] = setup.Parts.Count,
            });
        }
        if (records.Count == 0)
        {
            throw new InvalidDataException("no character Setup produced a joint table");
        }
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("AC-RESTORED-PARTS-V2\0"u8);
        foreach (var record in records.OrderBy(r => r.SourceId))
        {
            identity.AppendData(record.Payload.Span);
        }
        string archivePath = Path.Combine(outDir, "runtime-restored-parts.accontent");
        Write(archivePath, records, identity.GetHashAndReset());
        CharacterPresentationInventory.WriteJsonAtomic(Path.Combine(outDir, "runtime-restored-parts.json"),
            new Dictionary<string, object>
            {
                ["schema"] = "mattekar.runtime-restored-parts.v1",
                ["recipe_id"] = RestoredPartRecipe,
                ["recipe_revision"] = RestoredPartRecipeRevision,
                ["setups"] = setupRows,
            });
        Console.WriteLine($"export-runtime-restored-parts: setups={records.Count} of {setups.Count} " +
                          $"bytes={new FileInfo(archivePath).Length} elapsed_ms={started.ElapsedMilliseconds} -> {archivePath}");
        return 0;
    }

    /// <summary>
    /// ACPJ v1 (little-endian), a Setup's part hierarchy for the runtime's joint blending.
    /// Header 32: "ACPJ", u16 major 1, u16 minor 0, u32 header_bytes 32, u32 entry_bytes 4,
    /// u32 part_count, u32 setup_id, 8 reserved zero bytes. Then part_count entries: i16 parent
    /// part (-1 = none; never the part itself), u16 reserved 0.
    /// </summary>
    /// <summary>Each part's joint parent for blending: the joints the Setup's default renderable
    /// parts form (<see cref="RenderablePartJoints"/>), else the raw Setup.ParentIndex -- a part
    /// that is empty by default may be swapped onto at runtime.</summary>
    internal static int[] RestoredPartJointParents(uint setupId, DatSetup setup,
        IEnumerable<IReadOnlyList<DatFrame>> poses)
    {
        int count = setup.Parts.Count;
        var parents = new int[count];
        for (int part = 0; part < count; ++part)
        {
            long raw = part < setup.ParentIndex.Count ? setup.ParentIndex[part] : -1;
            parents[part] = raw >= 0 && raw < count && raw != part ? (int)raw : -1;
        }
        if (RenderablePartJoints(setup) is { } joints)
        {
            foreach (var (parent, child) in joints)
            {
                if (child >= 0 && child < count && parent != child)
                {
                    parents[child] = parent;
                }
            }
        }
        // Children the Setup's own animations make trade sockets are free pieces, not limbs: blending
        // either across its rest joint stretches the seam when they trade. Retail parts are rigid, so
        // cut those joints and keep the pieces rigid.
        var linked = Enumerable.Range(0, count).Where(part => parents[part] >= 0)
            .Select(part => (parents[part], part)).ToList();
        foreach (int child in SeparatingJointChildren(linked, Exporter.CanonicalFrames(setup), poses))
        {
            parents[child] = -1;
        }
        // A cycle cannot come from the DAT hierarchy, but the orphan fallback could in principle
        // close one; break any by clearing the offending link.
        for (int part = 0; part < count; ++part)
        {
            int walk = parents[part];
            for (int guard = 0; walk >= 0 && guard <= count; ++guard)
            {
                if (walk == part)
                {
                    parents[part] = -1;
                    break;
                }
                walk = parents[walk];
            }
        }
        return parents;
    }

    /// <summary>The part frames of every raw animation a Setup's motion tables (the world map's
    /// primary and alternates, else the Setup's own) and its default animation can play.</summary>
    private static List<IReadOnlyList<DatFrame>> SetupAnimationPoses(uint setupId, DatSetup setup,
        RuntimeSkeletalTableMap? tableMap)
    {
        var tables = new List<uint>();
        if (tableMap is not null && tableMap.Primary.TryGetValue(setupId, out uint primary))
        {
            tables.Add(primary);
        }
        else if (setup.DefaultMotionTable != 0)
        {
            tables.Add(setup.DefaultMotionTable);
        }
        if (tableMap is not null && tableMap.Alternates.TryGetValue(setupId, out var alternates))
        {
            tables.AddRange(alternates);
        }
        var animations = new SortedSet<uint>();
        foreach (uint tableId in tables.Distinct())
        {
            if (!Dats.Portal.Contains(tableId))
            {
                continue;
            }
            try
            {
                animations.UnionWith(Exporter.BuildAuthoritativeAnimSet(Dats.Portal.Get<DatMotionTable>(tableId)));
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidCastException)
            {
            }
        }
        if ((setup.DefaultAnimation >> 24) == 0x03)
        {
            animations.Add(setup.DefaultAnimation);
        }
        var poses = new List<IReadOnlyList<DatFrame>>();
        foreach (uint animationId in animations)
        {
            if (!Dats.Portal.Contains(animationId))
            {
                continue;
            }
            DatAnimation animation;
            try
            {
                animation = Dats.Portal.Get<DatAnimation>(animationId);
            }
            catch (Exception ex) when (ex is InvalidDataException or InvalidCastException)
            {
                continue;
            }
            foreach (var frame in animation.PartFrames)
            {
                poses.Add(frame.Frames);
            }
        }
        return poses;
    }

    /// <summary>The children of joints that some pose makes trade sockets: each child's pivot, seen from
    /// the other joint's parent, sits where that joint's own child rests (within
    /// <see cref="JointSocketFraction"/> of the rest offset). Retail animates such parts as free pieces
    /// changing places (the Olthoi Worker's blades swap forearms in its fidget), so a blend across either
    /// rest joint would stretch the seam across the body. A joint whose child merely strays, as AC's
    /// humans do at the hips and shoulders, keeps its blend. A pose that does not frame the parts says
    /// nothing about them.</summary>
    internal static SortedSet<int> SeparatingJointChildren(IEnumerable<(int Parent, int Child)> joints,
        IReadOnlyList<DatFrame>? bind, IEnumerable<IReadOnlyList<DatFrame>> poses)
    {
        var cut = new SortedSet<int>();
        if (bind is null)
        {
            return cut;
        }
        static Vector3 Offset(DatFrame parent, DatFrame child) => Vector3.Transform(child.Origin - parent.Origin,
            Quaternion.Conjugate(Quaternion.Normalize(parent.Orientation)));
        var sockets = new List<(int Parent, int Child, Vector3 Offset, float Tolerance)>();
        foreach (var (parent, child) in joints)
        {
            if (parent >= 0 && child >= 0 && parent < bind.Count && child < bind.Count && parent != child)
            {
                var offset = Offset(bind[parent], bind[child]);
                if (offset.Length() >= JointSocketMinimumMeters)
                {
                    sockets.Add((parent, child, offset, JointSocketFraction * offset.Length()));
                }
            }
        }
        bool InSocket(IReadOnlyList<DatFrame> pose, int part, (int Parent, int Child, Vector3 Offset, float Tolerance) socket) =>
            (Offset(pose[socket.Parent], pose[part]) - socket.Offset).Length() <= socket.Tolerance;
        foreach (var pose in poses)
        {
            for (int a = 0; a < sockets.Count; ++a)
            {
                for (int b = a + 1; b < sockets.Count; ++b)
                {
                    var first = sockets[a];
                    var second = sockets[b];
                    if (first.Child == second.Child || first.Parent == second.Child || second.Parent == first.Child ||
                        Math.Max(Math.Max(first.Parent, first.Child), Math.Max(second.Parent, second.Child)) >= pose.Count)
                    {
                        continue;
                    }
                    if (!InSocket(pose, first.Child, first) && !InSocket(pose, second.Child, second) &&
                        InSocket(pose, first.Child, second) && InSocket(pose, second.Child, first))
                    {
                        cut.Add(first.Child);
                        cut.Add(second.Child);
                    }
                }
            }
        }
        return cut;
    }

    internal static byte[] EncodeRestoredPartJoints(uint setupId, DatSetup setup)
    {
        var raw = new int[setup.Parts.Count];
        for (int part = 0; part < raw.Length; ++part)
        {
            long parent = part < setup.ParentIndex.Count ? setup.ParentIndex[part] : -1;
            raw[part] = parent >= 0 && parent < raw.Length && parent != part ? (int)parent : -1;
        }
        return EncodeRestoredPartJoints(setupId, setup, raw);
    }

    internal static byte[] EncodeRestoredPartJoints(uint setupId, DatSetup setup, int[] parents)
    {
        const int headerBytes = 32, entryBytes = 4;
        int count = setup.Parts.Count;
        var payload = new byte[headerBytes + count * entryBytes];
        var span = payload.AsSpan();
        "ACPJ"u8.CopyTo(span);
        BinaryPrimitives.WriteUInt16LittleEndian(span[4..], 1);
        BinaryPrimitives.WriteUInt16LittleEndian(span[6..], 0);
        BinaryPrimitives.WriteUInt32LittleEndian(span[8..], headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(span[12..], entryBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(span[16..], (uint)count);
        BinaryPrimitives.WriteUInt32LittleEndian(span[20..], setupId);
        for (int part = 0; part < count; ++part)
        {
            int parent = parents[part];
            short value = parent >= 0 && parent < count && parent != part ? (short)parent : (short)-1;
            BinaryPrimitives.WriteInt16LittleEndian(span[(headerBytes + part * entryBytes)..], value);
        }
        return payload;
    }

    /// <summary>restored-part-census: how many Restored pieces a human-scope export builds.</summary>
    internal static int RestoredPartCensus(uint[] probe)
    {
        // Where each probed GfxObj is referenced: ClothingTable (setup, part) entries and Setup parts.
        foreach (uint probed in probe)
        {
            var where = new List<string>();
            foreach (var clothingId in Dats.Portal.Ids.Where(k => (k >> 24) == 0x10))
            {
                DatClothingTable clothing;
                try { clothing = Dats.Portal.Read<DatClothingTable>(clothingId); }
                catch { continue; }
                foreach (var (setup, baseEffect) in clothing.ClothingBaseEffects)
                    foreach (var effect in baseEffect.CloObjectEffects.Where(e => e.ModelId == probed))
                        where.Add($"clothing 0x{clothingId:X8} setup 0x{setup:X8} part {effect.Index}");
            }
            foreach (var setupId in Dats.Portal.Ids.Where(k => (k >> 24) == 0x02))
            {
                DatSetup setup;
                try { setup = Dats.Portal.Get<DatSetup>(setupId); }
                catch { continue; }
                for (int part = 0; part < setup.Parts.Count; ++part)
                    if (setup.Parts[part] == probed) where.Add($"setup 0x{setupId:X8} part {part}");
            }
            Console.WriteLine($"restored-part-census: 0x{probed:X8}: {where.Count} refs; " +
                              string.Join("; ", where.Take(8)));
        }
        int animated = 0, hierarchical = 0;
        foreach (var id in Dats.Portal.Ids.Where(k => (k >> 24) == 0x02))
        {
            DatSetup candidate;
            try { candidate = Dats.Portal.Get<DatSetup>(id); }
            catch { continue; }
            if (candidate.DefaultMotionTable == 0 || candidate.Parts.Count < 2) continue;
            ++animated;
            if (candidate.ParentIndex.Count == candidate.Parts.Count) ++hierarchical;
        }
        Console.WriteLine($"restored-part-census: animated multi-part setups={animated} with hierarchy={hierarchical}");
        var setups = RestoredPartSetups();
        var targets = RestoredPartTargets(setups);
        var gfx = targets.Select(t => t.Gfx).Distinct().ToList();
        Console.WriteLine($"restored-part-census: setups={setups.Count} targets={targets.Count} gfx={gfx.Count} " +
                          $"[{string.Join(" ", setups.Select(h => h.ToString("X8")))}]");
        return 0;
    }

    /// <summary>restored-part-self-test: a DAT-independent check that the joint table encodes
    /// parents canonically -- none for a root, none for a self or out-of-range parent.</summary>
    internal static int RestoredPartSelfTest()
    {
        var setup = DatTestRecords.Setup(new uint[] { 0x01000001, 0x01000002, 0x01000003, 0x01000004 },
            new uint[] { uint.MaxValue, 0, 2, 9 });
        var payload = EncodeRestoredPartJoints(0x02FFFFF0, setup);
        short Parent(int part) => BinaryPrimitives.ReadInt16LittleEndian(payload.AsSpan(32 + part * 4));
        if (payload.Length != 32 + 4 * 4 || Parent(0) != -1 || Parent(1) != 0 || Parent(2) != -1 || Parent(3) != -1)
        {
            throw new InvalidOperationException("restored part self-test: the joint table is not canonical");
        }

        // A human's ParentIndex chains its upper body (chest, left arm, left hand, right arm, head);
        // the right arm and the head must join the chest they sit on, not the part before them.
        static (Vector3[] Positions, int[] Triangles) Box(Vector3 min, Vector3 max)
        {
            var positions = new Vector3[8];
            for (int corner = 0; corner < 8; ++corner)
            {
                positions[corner] = new Vector3((corner & 1) != 0 ? max.X : min.X,
                    (corner & 2) != 0 ? max.Y : min.Y, (corner & 4) != 0 ? max.Z : min.Z);
            }
            int[] triangles = { 0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1,
                                2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3 };
            return (positions, triangles);
        }
        var body = new Dictionary<int, (Vector3[] Positions, int[] Triangles)>
        {
            [0] = Box(new(-15, -10, 85), new(15, 10, 105)),    // pelvis
            [1] = Box(new(-20, -10, 105), new(20, 10, 145)),   // chest
            [2] = Box(new(-30, -5, 100), new(-20, 5, 145)),    // left arm
            [3] = Box(new(-30, -5, 85), new(-22, 5, 100)),     // left hand
            [4] = Box(new(20, -5, 100), new(30, 5, 145)),      // right arm
            [5] = Box(new(22, -5, 85), new(30, 5, 100)),       // right hand
            [6] = Box(new(-10, -10, 148), new(10, 10, 172)),   // head
            [7] = Box(new(200, -5, 100), new(210, 5, 110)),    // a part touching nothing
        };
        Vector3[] pivots = { new(0, 0, 96), new(0, 0, 106), new(-23, 0, 146), new(-26, 0, 100),
                             new(23, 0, 146), new(26, 0, 100), new(0, 0, 148), new(205, 0, 105) };
        // The part touching nothing is cut, not left on the raw parent it was refused.
        var joints = JoinRenderableParts(new uint[] { uint.MaxValue, 0, 1, 2, 3, 4, 5, 3 }, body, pivots);
        var expected = new SortedSet<(int, int)> { (0, 1), (1, 2), (2, 3), (1, 4), (4, 5), (1, 6), (-1, 7) };
        if (joints is null || !joints.SetEquals(expected))
        {
            throw new InvalidOperationException("restored part self-test: a chained ParentIndex joined " +
                $"{(joints is null ? "nothing" : string.Join(" ", joints))}, not the parts each pivot sits on");
        }
        // Two blades that trade forearms in an animation are cut from them; a hinge that only turns and
        // a neck that strays keep their blends (#4343).
        var bind = new[]
        {
            new DatFrame(new Vector3(0, 0, 1), Quaternion.Identity),          // trunk
            new DatFrame(new Vector3(-0.3f, 0.5f, 1), Quaternion.Identity),   // left forearm
            new DatFrame(new Vector3(0.3f, 0.5f, 1), Quaternion.Identity),    // right forearm
            new DatFrame(new Vector3(-0.3f, 0.9f, 1), Quaternion.Identity),   // left blade
            new DatFrame(new Vector3(0.3f, 0.9f, 1), Quaternion.Identity),    // right blade
            new DatFrame(new Vector3(0, 0, 1.4f), Quaternion.Identity),       // head on a 40 cm neck
        };
        var turn = Quaternion.CreateFromAxisAngle(Vector3.UnitZ, 0.6f);
        var pose = new[]
        {
            bind[0],
            new DatFrame(bind[1].Origin, turn),                               // the left forearm turns
            bind[2],
            bind[4],                                                          // left blade in the right socket
            new DatFrame(bind[1].Origin + Vector3.Transform(new Vector3(0, 0.4f, 0), turn), turn),
                                                                              // right blade on the turned left forearm
            new DatFrame(new Vector3(0, 0.25f, 1.5f), Quaternion.Identity),   // the neck strays 27 cm
        };
        var separating = SeparatingJointChildren(new[] { (0, 1), (0, 2), (1, 3), (2, 4), (0, 5) }, bind, new[] { pose });
        if (!separating.SetEquals(new[] { 3, 4 }))
        {
            throw new InvalidOperationException("restored part self-test: separating joints were " +
                $"[{string.Join(" ", separating)}], expected the two blades that trade forearms");
        }
        Console.WriteLine("restored-part-self-test: ok");
        return 0;
    }
}
