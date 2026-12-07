using System.Numerics;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Exports the room structure the exported cell meshes do not carry, for the prefab light markup
/// (tools/lighting/prefab_markup.py, issue #2928): every surface (SeenOutside) EnvCell's portals in
/// the listed landblocks, and the model-local bounds of every static those cells hold, including the
/// landblock statics standing inside them (LandblockObjectCells, #3088).
///
/// A portal is the opening polygon of the cell's CellStruct that its EnvCell links to another cell
/// (OtherCellId) or to the outside (0xFFFF): doorways between rooms, stair and ceiling links, and
/// the doors out. Vertices are cell-local AC metres, so they are the same for every copy of a
/// building (a building's cells share its frame). Bounds are each model's axis-aligned box over its
/// drawn triangles in its own frame (a Setup's parts at their default placement), AC metres; the
/// landblock placement export carries positions only.
///
/// Output: building_cells.json -- {"blocks": {"0xWWWW": {"cells": [{"cell", "shape", "portals"}]}},
/// "models": {"0x0XXXXXXX": {"min", "max"}}}.
/// </summary>
internal static class BuildingCells
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };
    private const ushort Outside = 0xFFFF;

    /// <param name="allCells">Every real EnvCell, dungeon cells included, not only SeenOutside ones
    /// (the dungeon space survey, #3398).</param>
    public static int ExportWords(string wordsPath, string outDir, bool allCells = false)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (needs loadCell=true; close the running client and retry)");
            return 1;
        }
        var words = File.ReadAllLines(wordsPath).Select(line => line.Trim()).Where(line => line.Length > 0)
            .Select(line => Program.ParseId(line)).Select(id => id <= 0xFFFF ? id : id >> 16)
            .Distinct().OrderBy(word => word).ToList();
        if (words.Count == 0) { Console.Error.WriteLine($"export-building-cells: {wordsPath} lists no landblocks"); return 1; }
        Directory.CreateDirectory(outDir);
        var envCache = new Dictionary<uint, DatEnvironment?>();
        var models = new SortedSet<uint>();
        var blocks = new SortedDictionary<string, object>();
        int cellCount = 0, portalCount = 0;
        foreach (var word in words)
        {
            var cells = ReadBlock(word, envCache, models, allCells, ref portalCount);
            if (cells.Count == 0) continue;
            blocks[$"0x{word:X4}"] = new Dictionary<string, object> { ["cells"] = cells };
            cellCount += cells.Count;
        }
        var bounds = new SortedDictionary<string, object>();
        foreach (var model in models)
        {
            if (ModelBounds(model) is { } box)
                bounds[$"0x{model:X8}"] = new Dictionary<string, float[]>
                {
                    ["min"] = new[] { box.Min.X, box.Min.Y, box.Min.Z },
                    ["max"] = new[] { box.Max.X, box.Max.Y, box.Max.Z },
                };
        }
        var document = new Dictionary<string, object>
        {
            ["schema"] = "mattekar.building-cells.v2",
            ["generator"] = "datpipe",
            ["units"] = "AC metres, right-handed Z-up; portal vertices cell-local, model bounds model-local",
            ["words"] = words.Select(word => $"0x{word:X4}").ToArray(),
            ["blocks"] = blocks,
            ["models"] = bounds,
        };
        var path = Path.Combine(outDir, "building_cells.json");
        File.WriteAllText(path, JsonSerializer.Serialize(document, Json));
        Console.WriteLine($"export-building-cells: {words.Count} listed landblocks -> {cellCount} surface cells, "
            + $"{portalCount} portals, {bounds.Count}/{models.Count} model bounds");
        Console.WriteLine($"  -> {path}");
        return 0;
    }

    private static List<object> ReadBlock(uint word, Dictionary<uint, DatEnvironment?> envCache,
        SortedSet<uint> models, bool allCells, ref int portalCount)
    {
        var result = new List<object>();
        var statics = LandblockObjects.ReadLandblock(word) ?? new List<ScenePlacement>();
        PlacementBin.AssignStableIds(statics);
        var inside = LandblockObjectCells.Classify(word, statics, envCache).Select(record => record.PlacementId).ToHashSet();
        foreach (var placement in statics.Where(p => inside.Contains(p.placement_id))) models.Add(placement.ModelId);
        // Only the real cells: an orphan past NumCells is never instantiated (EnvCells.RealCellCutoff).
        var cutoff = EnvCells.RealCellCutoff(word) ?? 0xFFFEu;
        for (uint index = 0x0100; index < cutoff; index++)
        {
            var key = (word << 16) | index;
            if (!Dats.Cell!.Contains(key)) continue;
            var ec = Dats.Cell!.Get<DatEnvCell>(key);
            if (!ec.SeenOutside && !allCells) continue;
            var cs = CellStruct(ec, envCache);
            var portals = new List<object>();
            foreach (var portal in ec.CellPortals)
            {
                var record = new Dictionary<string, object?>
                {
                    ["polygon"] = portal.PolygonId,
                    ["other_cell"] = $"0x{portal.OtherCellId:X4}",
                    ["outside"] = portal.OtherCellId == Outside,
                };
                var vertices = cs is null ? null : PolygonVertices(cs, portal.PolygonId);
                // A polygon the CellStruct lacks is reported without geometry, never guessed.
                if (vertices is not null) record["vertices"] = vertices;
                portals.Add(record);
                portalCount++;
            }
            foreach (var stab in ec.StaticObjects)
            {
                if ((stab.Id >> 24) is 0x01 or 0x02) models.Add(stab.Id);
            }
            result.Add(new Dictionary<string, object>
            {
                ["cell"] = $"0x{index:X4}",
                ["shape"] = $"0x{((ec.EnvironmentId & 0xFFFF) << 16) | ec.CellStructure:X8}",
                ["portals"] = portals,
            });
        }
        return result;
    }

    private static DatCellStruct? CellStruct(DatEnvCell ec,
        Dictionary<uint, DatEnvironment?> envCache)
    {
        if (!envCache.TryGetValue(ec.EnvironmentId, out var env))
        {
            try { env = Dats.Portal.Get<DatEnvironment>(ec.EnvironmentId); }
            catch { env = null; }
            envCache[ec.EnvironmentId] = env;
        }
        return env is not null && env.Cells.TryGetValue(ec.CellStructure, out var cs) ? cs : null;
    }

    private static float[][]? PolygonVertices(DatCellStruct cs, ushort polygonId)
    {
        if (!cs.Polygons.TryGetValue(polygonId, out var polygon) || polygon.VertexIds.Count < 3) return null;
        var vertices = new float[polygon.VertexIds.Count][];
        for (int i = 0; i < vertices.Length; i++)
        {
            if (!cs.VertexArray.Vertices.TryGetValue((ushort)polygon.VertexIds[i], out var vertex)) return null;
            vertices[i] = new[] { vertex.Origin.X, vertex.Origin.Y, vertex.Origin.Z };
        }
        return vertices;
    }

    /// <summary>The model's box over its drawn triangles, or null for a marker or a model with no
    /// readable geometry (the markup then treats that prop as a point).</summary>
    private static (Vector3 Min, Vector3 Max)? ModelBounds(uint model)
    {
        IReadOnlyList<Vector3> points;
        try { points = BiomeProductionSource.ModelVertices(model); }
        catch (Exception) { return null; }
        if (points.Count == 0) return null;
        var min = new Vector3(float.MaxValue);
        var max = new Vector3(float.MinValue);
        foreach (var point in points)
        {
            min = Vector3.Min(min, point);
            max = Vector3.Max(max, point);
        }
        return (min, max);
    }
}
