using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

// Shared DAT discovery and descriptor helpers for the cookless skeletal corpus.
internal static partial class Exporter
{
    /// <summary>Appearance setups the retail client hard-codes per playable body (the barber's
    /// body-style choices), keyed by the CharGen SexCG.SetupID they vary. The DAT's CharGen does not
    /// list them: ClothingTable::BuildObjDesc (0x5A89B0) folds each onto its base setup when the
    /// clothing table has no entry of its own, and these are its six alias groups.
    /// Anakshay (0x02001AA3/0x02001AA4) is left out: it folds onto 0x02000001/0x0200004E, which no
    /// heritage owns here.</summary>
    private static readonly Dictionary<uint, uint[]> ClientHardcodedPlayerSetups = new()
    {
        [0x02001A0E] = [0x02001A0F, 0x02001A9C, 0x02001A9E, 0x02001A9D, 0x02001A96], // Undead male
        [0x02001A0C] = [0x02001A0D, 0x02001AA0, 0x02001A9F, 0x02001AA1, 0x02001AA2], // Undead female
        [0x0200196F] = [0x02001972, 0x02001A5F, 0x02001A6F],                         // Umbraen male
        [0x02001970] = [0x02001A5E, 0x02001A6E],                                     // Umbraen female
        [0x0200196E] = [0x02001971, 0x02001A5D, 0x02001A70],                         // Penumbraen male
        [0x0200196D] = [0x02001A5C, 0x02001A71],                                     // Penumbraen female
    };

    /// <summary>Motion tables the server gives a player body besides its CharGen SexCG.MotionTable,
    /// keyed by that SexCG.SetupID. Server data, not in the client or the DAT: the emulator server swaps
    /// an Empyrean between the float table CharGen names and the bound one (the barber option) without
    /// changing the setup, so the body needs both tables' animations (issue #1731).</summary>
    private static readonly Dictionary<uint, uint[]> ServerAssignedPlayerTables = new()
    {
        [0x02001A16] = [0x0900020E], // Empyrean male: CharGen float 0x0900020B, bound 0x0900020E
        [0x02001A10] = [0x0900020D], // Empyrean female: CharGen float 0x0900020A, bound 0x0900020D
    };

    /// <summary>Every setup a player of one CharGen heritage/sex can wear, each paired with that
    /// sex's motion table: the base SexCG.SetupID, every hair style's AlternateSetup (the body
    /// styles CharGen offers -- Undead skeleton/zombie, Tumerok), and the client-hard-coded barber
    /// variants of the base. The server keeps the sex's MotionTable when it swaps the setup (at
    /// character creation and at the barber), so one table drives the whole family. Each setup is
    /// reported once, under the first source that names it; pairs that are not a 0x02 setup and a
    /// 0x09 table are dropped.</summary>
    internal static IEnumerable<(uint Setup, uint Table, string Source)> PlayerSetupTablePairs(
        uint baseSetup, uint motionTable, IEnumerable<uint> hairStyleAlternateSetups)
    {
        if ((baseSetup >> 24) != 0x02 || (motionTable >> 24) != 0x09) yield break;
        var seen = new HashSet<uint> { baseSetup };
        yield return (baseSetup, motionTable, "base");
        foreach (var alternate in hairStyleAlternateSetups)
            if ((alternate >> 24) == 0x02 && seen.Add(alternate))
                yield return (alternate, motionTable, "hair style");
        if (ClientHardcodedPlayerSetups.TryGetValue(baseSetup, out var variants))
            foreach (var variant in variants)
                if (seen.Add(variant))
                    yield return (variant, motionTable, "barber");
    }

    /// <summary>Seed setup->table pairs for every PLAYABLE body from the DAT's CharGen table
    /// (0x0E000002). Player setups store DefaultMotionTable == 0 (the table lives per-object),
    /// so without this only the bodies that happened to be in-world during a live harvest get a
    /// skeletal export (the Lugian player, and later the Undead skeleton/zombie bodies, rendered
    /// static for exactly that reason). CharGen's per-heritage/per-sex SexCG carries the
    /// authoritative SetupID + DatMotionTable pair; PlayerSetupTablePairs extends it to the alternate
    /// bodies. The player's table becomes the setup's primary; a different world-weenie table for
    /// the same setup (NPC Gear Knights and Empyreans) moves to its alternates, so both are baked
    /// (issue #1731).</summary>
    private static void SeedPlayerRaceTables(RuntimeSkeletalTableMap map)
    {
        if (!Dats.Portal.Contains(DatCharGen.FileId)) return;
        DatCharGen cg;
        try { cg = Dats.Portal.Get<DatCharGen>(DatCharGen.FileId); }
        catch (Exception ex) { Console.Error.WriteLine($"chargen 0x{DatCharGen.FileId:X8}: read failed ({ex.Message}); skipping race seed"); return; }
        int added = 0;
        foreach (var hg in cg.HeritageGroups.Values)
            foreach (var sex in hg.Genders.Values)
            {
                foreach (var (setup, table, source) in PlayerSetupTablePairs(
                             sex.SetupId, sex.MotionTable, sex.HairStyleList.Select(h => h.AlternateSetup)))
                {
                    if (!Dats.Portal.Contains(setup)) continue;
                    var displaced = map.Primary.TryGetValue(setup, out var world) && world != table ? world : 0u;
                    if (!map.SetPlayerPrimary(setup, table)) continue;
                    Console.WriteLine($"  chargen: {hg.Name}/{sex.Name} {source} 0x{setup:X8} -> 0x{table:X8}" +
                                      (displaced != 0 ? $" (world 0x{displaced:X8} kept as alternate)" : ""));
                    added++;
                }
                if (ServerAssignedPlayerTables.TryGetValue(sex.SetupId, out var serverTables))
                    foreach (var table in serverTables)
                        if (Dats.Portal.Contains(table) && map.AddAlternate(sex.SetupId, table))
                            Console.WriteLine($"  chargen: {hg.Name}/{sex.Name} server table 0x{sex.SetupId:X8} +0x{table:X8}");
            }
        if (added > 0) Console.WriteLine($"seeded {added} playable-body setup->table pair(s) from CharGen");
    }

    /// <summary>DAT-independent check of the player seed over the CharGen shapes that matter: the
    /// Undead female hair styles that select the skeleton (0x02001AA0) and zombie (0x02001AA1)
    /// bodies (issue #1676), the barber-only variants, the filters, and the primary/alternate
    /// precedence plus the authoritative-animation union (issue #1731).</summary>
    internal static int PlayerSetupSeedSelfTest()
    {
        var failures = new List<string>();
        void Expect(bool condition, string message) { if (!condition) failures.Add(message); }
        Dictionary<uint, uint> Pairs(uint baseSetup, uint table, params uint[] alternates)
        {
            var pairs = PlayerSetupTablePairs(baseSetup, table, alternates).ToList();
            Expect(pairs.Select(p => p.Setup).Distinct().Count() == pairs.Count,
                $"0x{baseSetup:X8}: a setup must be reported once");
            return pairs.GroupBy(p => p.Setup).ToDictionary(g => g.Key, g => g.First().Table);
        }

        // Undead female: styles 0-23 carry the skeleton body, 24-46 the zombie body.
        var undeadFemaleHair = Enumerable.Repeat(0x02001AA0u, 24).Concat(Enumerable.Repeat(0x02001AA1u, 23)).ToArray();
        var undeadFemale = Pairs(0x02001A0C, 0x09000001, undeadFemaleHair);
        foreach (var setup in new uint[] { 0x02001A0C, 0x02001AA0, 0x02001AA1, 0x02001A9F, 0x02001AA2 })
            Expect(undeadFemale.TryGetValue(setup, out var t) && t == 0x09000001,
                $"Undead female 0x{setup:X8} must map to 0x09000001");
        var undeadMale = Pairs(0x02001A0E, 0x09000001, 0x02001A9C, 0x02001A9D);
        foreach (var setup in new uint[] { 0x02001A9C, 0x02001A9D, 0x02001A9E, 0x02001A96, 0x02001A0F })
            Expect(undeadMale.ContainsKey(setup), $"Undead male 0x{setup:X8} must be seeded");
        // Barber variants take the owning sex's table, not a fixed humanoid one.
        var umbraenFemale = Pairs(0x02001970, 0x090001FF);
        Expect(umbraenFemale.TryGetValue(0x02001A6E, out var voidTable) && voidTable == 0x090001FF,
            "Umbraen female Void 0x02001A6E must map to the Umbraen table 0x090001FF");
        // A heritage without hard-coded variants gets only its base and hair-style bodies.
        var tumerok = Pairs(0x02001A14, 0x09000213, 0x02001A14, 0x02001A14);
        Expect(tumerok.Count == 1 && tumerok[0x02001A14] == 0x09000213, "Tumerok female seeds only its base");
        // Zero / non-setup alternates and a non-table motion id are dropped.
        Expect(Pairs(0x02000001, 0x09000001, 0u, 0x01000001).Count == 1, "zero and non-0x02 alternates are ignored");
        Expect(Pairs(0x02001A0C, 0u, 0x02001AA0).Count == 0, "a sex without a 0x09 motion table seeds nothing");

        // Issue #1731: the player's table becomes the primary and the world-weenie table it displaces
        // stays baked as an alternate; world alternates survive; nothing is listed twice.
        var tables = new RuntimeSkeletalTableMap();
        tables.Primary[0x02001907] = 0x090001A8;                 // Gear Knight NPCs
        tables.AddAlternate(0x02001907, 0x0900020E);             // the one player-table weenie
        tables.Primary[0x02001A16] = 0x09000207;                 // Empyrean NPCs
        tables.AddAlternate(0x02001A16, 0x0900020E);
        tables.AddAlternate(0x02001A16, 0x09000001);
        Expect(tables.SetPlayerPrimary(0x02001907, 0x0900020E), "Gear male takes its CharGen table");
        Expect(tables.Primary[0x02001907] == 0x0900020E &&
               tables.TablesFor(0x02001907).SequenceEqual(new uint[] { 0x0900020E, 0x090001A8 }),
            "Gear male: player primary first, displaced NPC table kept, no duplicate");
        Expect(tables.SetPlayerPrimary(0x02001A16, 0x0900020B), "Empyrean male takes its CharGen table");
        Expect(!tables.AddAlternate(0x02001A16, 0x0900020E), "an existing alternate is not re-added");
        Expect(!tables.AddAlternate(0x02001A16, 0x0900020B), "the primary is never an alternate");
        Expect(tables.TablesFor(0x02001A16).SequenceEqual(new uint[] { 0x0900020B, 0x09000207, 0x0900020E, 0x09000001 }),
            "Empyrean male: float primary, then the world tables in rank order");
        Expect(!tables.SetPlayerPrimary(0x02001907, 0x0900020E), "re-seeding the same pair changes nothing");
        Expect(tables.SetPlayerPrimary(0x02001AA0, 0x09000001) && !tables.Alternates.ContainsKey(0x02001AA0),
            "a body the world map lacks gets a primary and no alternates");
        Expect(!tables.AddAlternate(0x02001907, 0x01000001), "a non-0x09 alternate is refused");
        Expect(!tables.AddAlternate(0x02000001, 0x09000025), "an alternate needs a primary");
        foreach (var (setup, serverTables) in ServerAssignedPlayerTables)
            Expect(serverTables.All(t => (t >> 24) == 0x09), $"0x{setup:X8}: server tables are 0x09");

        // The authoritative union keeps the first table that reaches an animation (the primary).
        var union = UnionAuthoritativeAnims(new (uint, IEnumerable<uint>)[]
        {
            (0x0900020B, new uint[] { 0x03000001, 0x03000002 }),
            (0x09000207, new uint[] { 0x03000002, 0x03000003 }),
        });
        Expect(union.Count == 3 && union[0x03000001] == 0x0900020B && union[0x03000002] == 0x0900020B &&
               union[0x03000003] == 0x09000207, "the union keeps every animation, attributed to its first table");

        // #3380: a Setup's DefaultAnimation joins its raw set, with table 0 when it has no motion table.
        var defaultOnly = WithDefaultAnimation(new SortedDictionary<uint, uint>(), 0x030008D0);
        Expect(defaultOnly.Count == 1 && defaultOnly[0x030008D0] == 0,
            "a default-only Setup gets a raw descriptor for its DefaultAnimation");
        var reached = WithDefaultAnimation(union, 0x03000002);
        Expect(reached.Count == 3 && reached[0x03000002] == 0x0900020B,
            "a DefaultAnimation the tables reach keeps its table");
        var unreached = WithDefaultAnimation(union, 0x03000009);
        Expect(unreached.Count == 4 && unreached[0x03000009] == 0,
            "a DefaultAnimation the Setup's tables do not reach is attributed to table 0");
        Expect(WithDefaultAnimation(union, 0).Count == 3, "no DefaultAnimation adds nothing");

        foreach (var failure in failures) Console.Error.WriteLine($"player-setup-seed-self-test: FAIL {failure}");
        if (failures.Count > 0) return 1;
        Console.WriteLine("player-setup-seed-self-test: PASS");
        return 0;
    }

    /// <summary>Load a setup_id -> motion_table_id map: the world-weenie extract
    /// (re/tools/extract_world_motiontables.py) or a live harvest (re/tools/frida/ac_motiontable_harvest.py).
    /// JSON { "map": { "0x0200....": "0x0900...." }, "alternates": { "0x0200....": ["0x0900....", ...] } };
    /// `alternates` is optional (the harvest has none). Returns an empty map if no path/file.</summary>
    private static RuntimeSkeletalTableMap LoadSetupTableMap(string path)
    {
        var map = new RuntimeSkeletalTableMap();
        if (string.IsNullOrEmpty(path)) return map;
        if (!File.Exists(path)) { Console.Error.WriteLine($"--map {path}: not found; ignoring"); return map; }
        try
        {
            using var doc = JsonDocument.Parse(File.ReadAllText(path));
            if (!doc.RootElement.TryGetProperty("map", out var m)) return map;
            foreach (var kv in m.EnumerateObject())
            {
                var setup = Convert.ToUInt32(kv.Name, 16);
                var table = Convert.ToUInt32(kv.Value.GetString(), 16);
                if ((setup >> 24) == 0x02 && (table >> 24) == 0x09) map.Primary[setup] = table;
            }
            if (doc.RootElement.TryGetProperty("alternates", out var alternates))
                foreach (var kv in alternates.EnumerateObject())
                {
                    var setup = Convert.ToUInt32(kv.Name, 16);
                    foreach (var value in kv.Value.EnumerateArray())
                        map.AddAlternate(setup, Convert.ToUInt32(value.GetString(), 16));
                }
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"--map {path}: parse failed ({ex.Message}); ignoring");
            return new RuntimeSkeletalTableMap();
        }
        return map;
    }

    // Zero-cook world-art A2a: build the setup->motion-table map the runtime rig corpus uses -- the
    // optional harvested map (external json, usually absent zero-cook) plus the CharGen playable-race
    // seed (authoritative for player setups whose DAT record carries no DefaultMotionTable). Creatures
    // resolve via setup.DefaultMotionTable at the use site.
    internal static RuntimeSkeletalTableMap BuildRuntimeSkeletalTableMap(string mapPath)
    {
        var map = LoadSetupTableMap(mapPath);
        SeedPlayerRaceTables(map);
        return map;
    }

    /// <summary>Every raw (0x03) animation reachable from a setup's tables, each attributed to the
    /// first table (in the given order, primary first) that reaches it. The attribution is the
    /// source table the authoritative descriptor records. Sorted for a stable corpus.</summary>
    internal static SortedDictionary<uint, uint> UnionAuthoritativeAnims(
        IEnumerable<(uint Table, IEnumerable<uint> Anims)> tables)
    {
        var union = new SortedDictionary<uint, uint>();
        foreach (var (table, anims) in tables)
            foreach (var anim in anims)
                union.TryAdd(anim, table);
        return union;
    }

    /// <summary>The authoritative set plus the Setup's raw DefaultAnimation, which retail plays with
    /// or without a motion table. An animation the tables already reach keeps its table; one they do
    /// not reach is attributed to table 0, as the default loop is.</summary>
    internal static SortedDictionary<uint, uint> WithDefaultAnimation(
        IReadOnlyDictionary<uint, uint> authoritative, uint defaultAnimation)
    {
        var result = new SortedDictionary<uint, uint>(authoritative.ToDictionary(kv => kv.Key, kv => kv.Value));
        if ((defaultAnimation >> 24) == 0x03)
            result.TryAdd(defaultAnimation, 0u);
        return result;
    }

    // Resolve one Setup's runtime idle: its motion table (harvested/CharGen map -> DefaultMotionTable)
    // and a valid idle cycle in that table. The idle-cycle priority is the table's own default-style
    // default motion, then the humanoid NonCombat Ready idle 0x003D0003, then the first non-degenerate cycle
    // (falling back to any cycle with frames if every cycle is degenerate -- a short idle beats a cube).
    // Returns false (no rig baked, the Setup stays a cube) if the Setup has no usable table or idle.
    // The cycle-key encoding matches MotionTable.GetCycleLength ((stance<<16)|motion, uint-wrapping).
    internal static bool TryResolveRuntimeIdle(
        uint setupId, DatSetup setup, IReadOnlyDictionary<uint, uint> tableMap,
        out uint tableId, out uint idleKey, out DatMotionTable? table, out DatMotionData? idle)
    {
        tableId = 0; idleKey = 0; table = null; idle = null;
        if (tableMap.TryGetValue(setupId, out var mapped)) tableId = mapped;
        else if (setup.DefaultMotionTable != 0) tableId = setup.DefaultMotionTable;
        else return false;
        if ((tableId >> 24) != 0x09 || !Dats.Portal.Contains(tableId)) return false;
        try { table = Dats.Portal.Get<DatMotionTable>(tableId); }
        catch (Exception) { return false; }
        // A2c-0 idle-quality floor: reject a degenerate near-empty cycle (the ~0.033s / few-key stub
        // some tables carry, which TryResolveRuntimeIdle previously baked as the idle) so a real
        // breathing idle is preferred. The floor changes PREFERENCE only: if the priority idles are
        // stubs we scan for a non-degenerate cycle, and if a Setup's ONLY idle is a stub we still bake
        // it (tier 3) rather than regress the Setup to a cube.
        const float minimumIdleSeconds = 0.20f;
        // The idle is baked under the normalized idle alias the runtime falls back to, so it must NEVER be
        // a locomotion GAIT (walk/run/turn/sidestep) -- a gait alias made a character stuck forward-walking
        // on any fallback. Prefer a true Ready cycle (cmd 0x3, a standing pose); when a table has no Ready
        // idle, fall back to any NON-GAIT cycle (a stance-specific rest) rather than a gait, and only if
        // even that is absent does the Setup get no rig.
        static bool IsReadyCycle(uint key) => (key & 0xFFFFu) == 0x0003u;
        static bool IsGaitCycle(uint key)
        {
            switch (key & 0xFFFFu)
            {   // Movement commands (Ready 0x3 is the idle, so it is excluded here)
                case 0x5: case 0x6: case 0x7:            // Walk, WalkBack, Run
                case 0xD: case 0xE: case 0xF: case 0x10: // Turn L/R, SideStep R/L
                    return true;
                default: return false;
            }
        }
        var candidates = new List<uint>();
        if (table.StyleDefaults.TryGetValue(table.DefaultStyle, out var defMotion))
            candidates.Add((table.DefaultStyle << 16) | (defMotion & 0xFFFFF));
        candidates.Add(0x003D0003u); // NonCombat Ready (stance 0x3D | cmd 0x3)
        // 1) a priority Ready idle that clears the quality floor.
        foreach (var key in candidates)
            if (IsReadyCycle(key) && table.Cycles.TryGetValue(key, out var md) && md.Anims.Count > 0 &&
                RuntimeIdleDurationSeconds(md) >= minimumIdleSeconds)
            { idleKey = key; idle = md; return true; }
        // 2) any Ready cycle (stance-ordered) that clears the floor.
        foreach (var kv in table.Cycles.OrderBy(kv => kv.Key))
            if (IsReadyCycle(kv.Key) && kv.Value.Anims.Count > 0 &&
                RuntimeIdleDurationSeconds(kv.Value) >= minimumIdleSeconds)
            { idleKey = kv.Key; idle = kv.Value; return true; }
        // 3) no Ready cycle: the first non-degenerate NON-GAIT cycle (a stance-specific rest, never walk/run).
        foreach (var kv in table.Cycles.OrderBy(kv => kv.Key))
            if (!IsGaitCycle(kv.Key) && kv.Value.Anims.Count > 0 &&
                RuntimeIdleDurationSeconds(kv.Value) >= minimumIdleSeconds)
            { idleKey = kv.Key; idle = kv.Value; return true; }
        // 4) last resort: any non-gait cycle even if degenerate (a short standing pose still beats a cube).
        foreach (var kv in table.Cycles.OrderBy(kv => kv.Key))
            if (!IsGaitCycle(kv.Key) && kv.Value.Anims.Count > 0)
            { idleKey = kv.Key; idle = kv.Value; return true; }
        return false;
    }

    // Playback duration (seconds) of a motion cycle, mirroring the runtime cycle-descriptor's frame
    // accounting in BuildRigidAnimationPayload: each 0x03 Animation segment contributes
    // (HighFrame-LowFrame+1)/fps, and a zero-rate hold contributes one frame at the prior fps. Used
    // only to reject a degenerate near-empty idle in TryResolveRuntimeIdle -- unreadable, empty, or
    // invalid-framerate segments simply contribute nothing (making the cycle read as shorter), which
    // is the safe direction for a quality floor.
    private static float RuntimeIdleDurationSeconds(DatMotionData motionData)
    {
        var duration = 0.0f;
        var previousFps = 30.0f;
        foreach (var animData in motionData.Anims)
        {
            if ((animData.AnimId >> 24) != 0x03 ||
                !Dats.Portal.Contains(animData.AnimId))
                continue;
            DatAnimation animation;
            try { animation = Dats.Portal.Get<DatAnimation>(animData.AnimId); }
            catch (Exception) { continue; }
            if (animation.PartFrames.Count == 0)
                continue;
            var low = Math.Clamp(animData.LowFrame, 0, animation.PartFrames.Count - 1);
            var high = animData.HighFrame < 0 ? animation.PartFrames.Count - 1
                : Math.Clamp(animData.HighFrame, low, animation.PartFrames.Count - 1);
            var zeroRateHold = animData.Framerate == 0.0f;
            var fps = zeroRateHold ? previousFps : MathF.Abs(animData.Framerate);
            if (!float.IsFinite(fps) || fps <= 0.0f)
                continue;
            previousFps = fps;
            var count = zeroRateHold ? 1 : high - low + 1;
            duration += count / fps;
        }
        return duration;
    }

    /// <summary>A2e (authoritative animation route): every distinct raw (0x03) Animation DID a Setup
    /// can render AUTHORITATIVELY -- the union of animation ids across the whole motion table's Cycles
    /// and Links. The bridge publishes the EXACT rendered node as playback_anim_id (a 0x03 DID), which
    /// is how the player's own casts/attacks, spell gestures, and faithful death poses arrive: those
    /// are server-driven exact animations that never surface in the semantic anim_state channel. The
    /// runtime plays the raw clip frozen at the server's authoritative frame cursor (a
    /// SetAuthoritativePose analogue without the cooked path's certified source maps). Motion-table
    /// reachability is the bounded, principled scope -- it covers every cast/attack/gesture/death that
    /// routes through the table (the large majority). Purely SCRIPT-only gestures (spell bodies
    /// referenced outside any motion table) are out of scope here; enumerating them needs the
    /// spell/script tables. Sorted for a stable corpus.</summary>
    internal static SortedSet<uint> BuildAuthoritativeAnimSet(DatMotionTable table)
    {
        var ids = new SortedSet<uint>();
        void Collect(DatMotionData md)
        {
            foreach (var ad in md.Anims)
                if ((ad.AnimId >> 24) == 0x03) ids.Add(ad.AnimId);
        }
        foreach (var md in table.Cycles.Values) Collect(md);
        foreach (var link in table.Links.Values)
            foreach (var md in link.Values) Collect(md);
        return ids;
    }

    /// <summary>Synthesize an AnimData for anims referenced OUTSIDE a MotionTable, i.e.
    /// Setup.DefaultAnimation, which carries no AnimData of its own. highFrame -1 = to-end
    /// (clamped by the baker, same as DAT data). Internal so the corpus baker can synthesize the
    /// A2e authoritative full-clip descriptors (BuildAuthoritativeAnimSet).</summary>
    internal static DatAnimData MakeAnimData(uint animId, int lowFrame, int highFrame, float framerate) =>
        new(animId, lowFrame, highFrame, framerate);

}

/// <summary>The setup -> motion-table resolution the rig corpus bakes from. Primary is the table a
/// setup's idle comes from; Alternates are the other tables the same setup is used with (world
/// weenies that pair it with several tables, and player bodies whose server-side table differs
/// from an NPC's). The corpus bakes the raw animations of every table, so a server-driven
/// animation from any of them has a descriptor (issue #1731). A setup never lists its primary or a
/// table twice.</summary>
internal sealed class RuntimeSkeletalTableMap
{
    public Dictionary<uint, uint> Primary { get; } = new();
    public Dictionary<uint, List<uint>> Alternates { get; } = new();

    /// <summary>Add one more table for a setup that already has a primary. False when it is not a
    /// 0x09 table, the setup has no primary, or the table is already listed.</summary>
    public bool AddAlternate(uint setup, uint table)
    {
        if ((table >> 24) != 0x09 || !Primary.TryGetValue(setup, out var primary) || primary == table)
            return false;
        if (!Alternates.TryGetValue(setup, out var list))
            Alternates[setup] = list = new List<uint>();
        if (list.Contains(table))
            return false;
        list.Add(table);
        return true;
    }

    /// <summary>Make a player body's own table the primary. A different existing primary (a world
    /// weenie's table) is kept as the first alternate. False when nothing changed.</summary>
    public bool SetPlayerPrimary(uint setup, uint table)
    {
        if (Primary.TryGetValue(setup, out var current) && current == table)
            return false;
        Primary[setup] = table;
        if (Alternates.TryGetValue(setup, out var list))
            list.Remove(table);
        if (current != 0)
        {
            if (list is null)
                Alternates[setup] = list = new List<uint>();
            list.Insert(0, current);
        }
        if (list is { Count: 0 })
            Alternates.Remove(setup);
        return true;
    }

    /// <summary>The setup's primary then its alternates, or nothing when it has no primary.</summary>
    public IEnumerable<uint> TablesFor(uint setup)
    {
        if (!Primary.TryGetValue(setup, out var primary))
            yield break;
        yield return primary;
        if (Alternates.TryGetValue(setup, out var list))
            foreach (var table in list)
                yield return table;
    }
}
