using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Exports a landblock's STATIC scene objects -- buildings and props (lamps, tables,
/// signs, fences) -- from client_cell_1.dat's LandblockInfo (file 0xXXYYFFFE).
///
/// These are NOT in the bridge's live object table (CObjectMaint): they're static
/// scenery the client loads straight from the cell DAT when a landblock loads, so the
/// read bridge never publishes them. We emit a placement manifest instead -- a model id
/// + landblock-local Frame (origin + quaternion) per object -- and the UE subsystem
/// places already-imported Setup meshes by it (reusing the setup_id -> mesh pipeline).
///
/// LandblockInfo holds two lists, both { model id, Frame }:
///   Buildings : List&lt;BuildInfo&gt;  (ModelId) -- the structures
///   Objects   : List&lt;Stab&gt;       (Id)      -- static props / clutter
/// Model ids are 0x02 Setups (the common case, already exported) or 0x01 GfxObjs.
/// Frames are in the SAME AC right-handed Z-up landblock-local meters as a dynamic
/// object's origin, so the UE consumer reuses the exact object transform (C=(x,-y,z),
/// FQuat(x,-y,z,-w)) with no special handling.
/// </summary>
internal static class LandblockObjects
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    /// <summary>Re-export every distinct model referenced by a landblock_objects.json manifest (0x01
    /// GfxObj + 0x02 Setup) via the normal exporter. Used to regenerate a region's model meshes after an
    /// exporter change (e.g. high-res textures) without re-exporting all 5,935 setups.</summary>
    public static int ExportReferencedModels(string outDir)
    {
        var models = new SortedSet<uint>();
        var any = false;
        foreach (var name in new[] { "landblock_objects.json", "landblock_scenery.json" }) // buildings + scenery
        {
            var path = Path.Combine(outDir, name);
            if (!File.Exists(path)) continue;
            any = true;
            using var doc = JsonDocument.Parse(File.ReadAllText(path));
            foreach (var block in doc.RootElement.GetProperty("objects").EnumerateObject())
                foreach (var o in block.Value.EnumerateArray())
                    models.Add(Convert.ToUInt32(o.GetProperty("model").GetString()!.AsSpan(2).ToString(), 16));
        }
        if (!any)
        {
            Console.Error.WriteLine($"no manifest found in {outDir} (run export-objects first)");
            return 1;
        }

        int ok = 0;
        foreach (var id in models)
        {
            try { if (Exporter.Export(id, outDir) == 0) ok++; }
            catch (Exception ex) { Console.Error.WriteLine($"  skip 0x{id:X8}: {ex.Message}"); }
        }
        Console.WriteLine($"export-models: re-exported {ok}/{models.Count} referenced models -> {outDir}");
        return ok > 0 ? 0 : 1;
    }

    /// <summary>Read one landblock's static objects (buildings + stabs). Returns null if the landblock
    /// has no LandblockInfo file (no static content -- common for wilderness blocks).</summary>
    internal static List<ScenePlacement>? ReadLandblock(uint lbWord)
    {
        // LandblockInfo is the cell-dat file 0xXXYYFFFE (vs the heightmap's ...FFFF).
        var fileId = (lbWord << 16) | 0xFFFE;
        if (!Dats.Cell!.Contains(fileId)) return null;

        var info = Dats.Cell!.Get<DatLandblockInfo>(fileId);
        var placements = new List<ScenePlacement>(info.Buildings.Count + info.Objects.Count);
        for (int i = 0; i < info.Buildings.Count; ++i)
            Add(placements, info.Buildings[i].ModelId, info.Buildings[i].Frame, 0, (uint)i);
        for (int i = 0; i < info.Objects.Count; ++i)
            Add(placements, info.Objects[i].Id, info.Objects[i].Frame, 1, (uint)i);
        return placements;
    }

    private static void Add(List<ScenePlacement> list, uint modelId, DatFrame frame,
                            uint sourceKind, uint sourceOrdinal)
    {
        // 0xFFFFFFFF and other non-model placeholders occasionally appear; skip them.
        var hi = (byte)(modelId >> 24);
        if (hi != 0x01 && hi != 0x02) return;
        if (Markers.IsMarker(modelId)) return;   // client-hidden spawn/safe-spot markers (see Markers.cs)
        var o = frame.Origin;
        var q = frame.Orientation;
        list.Add(new ScenePlacement
        {
            model = $"0x{modelId:X8}",
            pos = new[] { o.X, o.Y, o.Z },
            rot = new[] { q.W, q.X, q.Y, q.Z },
            SourceKind = sourceKind,
            SourceOrdinal = sourceOrdinal,
        });
    }

    /// <summary>Export static objects for a (2*radius+1)^2 region centered on a landblock into a single
    /// combined manifest (landblock word -> placements). Fast: no geometry/texture baking, just the cell
    /// DAT's placement records. center may be a landblock word (0xXXYY) or a full cell id.
    /// all=true sweeps the entire 255x255 grid (center/radius ignored); the JSON manifests are then
    /// skipped -- a whole-world scenery JSON is ~2 GB -- and only the .bin blobs are written.</summary>
    public static int ExportRegion(uint center, int radius, string outDir, bool all = false)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (needs loadCell=true; close the running client and retry)");
            return 1;
        }
        var c = center <= 0xFFFF ? center : (center >> 16);
        int cx = (int)((c >> 8) & 0xFF), cy = (int)(c & 0xFF);
        if (all) { cx = 0x80; cy = 0x80; radius = 0x80; } // covers 0..0xFF (edges clamp below)
        Directory.CreateDirectory(outDir);

        var region = Dats.Portal.Get<DatRegion>(0x13000000); // for procedural scenery
        var manifest = new SortedDictionary<string, List<ScenePlacement>>();        // buildings + stabs (individual actors)
        var scenery = new SortedDictionary<string, List<ScenePlacement>>();         // procedural scenery (instanced in UE)
        int blocks = 0, totalObjs = 0, sceneryObjs = 0;
        // model-id high-byte histogram (resolves whether models are 0x02 Setups vs 0x01 GfxObjs).
        var byType = new SortedDictionary<byte, int>();
        var distinctModels = new HashSet<string>();
        var gfxObjIds = new SortedSet<uint>(); // 0x01 models referenced (either manifest) -- exported alongside
        // Statics standing inside one of their block's EnvCells (see LandblockObjectCells).
        var objectCells = new SortedDictionary<uint, List<(uint PlacementId, ushort Cell)>>();
        var envCache = new Dictionary<uint, DatEnvironment?>();

        void Tally(ScenePlacement p)
        {
            var id = Convert.ToUInt32(p.model.Substring(2), 16);
            var hi = (byte)(id >> 24);
            byType.TryGetValue(hi, out var n);
            byType[hi] = n + 1;
            distinctModels.Add(p.model);
            if (hi == 0x01) gfxObjIds.Add(id);
        }

        int scanned = 0;
        for (var dx = -radius; dx <= radius; dx++)
            for (var dy = -radius; dy <= radius; dy++)
            {
                int x = cx + dx, y = cy + dy;
                if (x < 0 || x > 0xFF || y < 0 || y > 0xFF) continue;
                if (all && ++scanned % 8192 == 0)
                    Console.WriteLine($"  scan: {scanned:N0}/65,536 blocks ({totalObjs:N0} static, {sceneryObjs:N0} scenery so far)");
                var word = (uint)((x << 8) | y);
                var statics = ReadLandblock(word) ?? new List<ScenePlacement>();

                // Procedural scenery (trees/clutter): generated, suppressed in landcells that hold a building.
                var sceneryHere = SceneryGen.Generate(word, region)
                    .Select((s, i) => new ScenePlacement
                    {
                        model = $"0x{s.ModelId:X8}",
                        pos = new[] { s.Pos.X, s.Pos.Y, s.Pos.Z },
                        rot = new[] { s.Rotation.W, s.Rotation.X, s.Rotation.Y, s.Rotation.Z },
                        scale = s.Scale,
                        SourceKind = 2,
                        SourceOrdinal = (uint)i,
                    }).ToList();

                PlacementBin.AssignStableIds(statics.Concat(sceneryHere));
                var inside = LandblockObjectCells.Classify(word, statics, envCache);
                if (inside.Count > 0) objectCells[word] = inside;

                if (statics.Count == 0 && sceneryHere.Count == 0) continue;
                if (statics.Count > 0) { manifest[$"0x{word:X4}"] = statics; blocks++; }
                if (sceneryHere.Count > 0) scenery[$"0x{word:X4}"] = sceneryHere;
                totalObjs += statics.Count;
                sceneryObjs += sceneryHere.Count;
                foreach (var p in statics) Tally(p);
                foreach (var p in sceneryHere) Tally(p);
            }

        // Packed binaries always (the runtime prefers them; the only format that scales to --all).
        // JSON only for region runs -- debug-friendly, but ~2 GB at whole-world scenery scale.
        var binPath = Path.Combine(outDir, "landblock_objects.bin");
        var objBytes = PlacementBin.WriteScene(binPath, manifest);
        var sceneryBinPath = Path.Combine(outDir, "landblock_scenery.bin");
        var sceneryBytes = PlacementBin.WriteScene(sceneryBinPath, scenery);
        var objectCellsPath = Path.Combine(outDir, "landblock_object_cells.bin");
        var objectCellsBytes = LandblockObjectCells.Write(objectCellsPath, objectCells);
        if (!all)
        {
            var path = Path.Combine(outDir, "landblock_objects.json");
            File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
            {
                ["generator"] = "datpipe",
                ["kind"] = "landblock word -> static scene objects (buildings + stabs)",
                ["center"] = $"0x{c:X4}", ["radius"] = radius, ["blocks"] = blocks,
                ["objects"] = manifest,
            }, Json));
            var sceneryPath = Path.Combine(outDir, "landblock_scenery.json");
            File.WriteAllText(sceneryPath, JsonSerializer.Serialize(new Dictionary<string, object>
            {
                ["generator"] = "datpipe",
                ["kind"] = "landblock word -> procedural scenery (trees/clutter, instanced)",
                ["center"] = $"0x{c:X4}", ["radius"] = radius, ["blocks"] = scenery.Count,
                ["objects"] = scenery,
            }, Json));
            Console.WriteLine($"  -> {path}");
            Console.WriteLine($"  -> {sceneryPath}");
        }

        Console.WriteLine($"export-objects: {(all ? "WHOLE WORLD" : $"center 0x{c:X4} ({cx},{cy}) radius {radius}")} -> {blocks} building blocks ({totalObjs:N0} static) + {scenery.Count} scenery blocks ({sceneryObjs:N0} scenery), {distinctModels.Count:N0} distinct models");
        Console.WriteLine($"  -> {binPath} ({objBytes:N0} bytes)");
        Console.WriteLine($"  -> {sceneryBinPath} ({sceneryBytes:N0} bytes)");
        Console.WriteLine($"  -> {objectCellsPath} ({objectCells.Values.Sum(records => records.Count):N0} statics inside a cell, {objectCellsBytes:N0} bytes)");
        Console.WriteLine("  model-id type histogram:");
        foreach (var (hi, n) in byType)
            Console.WriteLine($"    0x{hi:X2}______ {(hi == 0x02 ? "Setup " : hi == 0x01 ? "GfxObj" : "?")} {n,8:N0}");

        // The 0x02 Setup models are already exported by export-all; the 0x01 GfxObj models are not, so
        // export them here (as gfxobj_0xXXXXXXXX.gltf) -- UE imports them into the same model map and the
        // subsystem resolves scene-object models by full id (0x01.. or 0x02..) with no special handling.
        if (gfxObjIds.Count > 0)
        {
            Console.WriteLine($"  exporting {gfxObjIds.Count} referenced GfxObj (0x01) meshes...");
            int gok = 0;
            foreach (var id in gfxObjIds)
            {
                try { if (Exporter.Export(id, outDir) == 0) gok++; }
                catch (Exception ex) { Console.Error.WriteLine($"    skip 0x{id:X8}: {ex.Message}"); }
            }
            Console.WriteLine($"  exported {gok}/{gfxObjIds.Count} GfxObj meshes");
        }
        return blocks > 0 ? 0 : 1;
    }
}
