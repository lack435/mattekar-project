using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Who draws a surface: every GfxObj and Setup whose parts draw it, their static placements (dungeon and
/// interior statics and landblock objects) per landblock, and the EnvCells whose own room surfaces include
/// it. An inventory for a remaster that keys on what is drawn rather than on a known Setup (#4977: placed
/// acid). Read-only:
///
///   datpipe find-surface &lt;0x08 surface | 0x05 image texture | 0x06 texture&gt; [id ...]
///
/// A 0x05 or 0x06 id stands for every surface that draws it, so a texture shared by several surfaces is
/// found once. Server-spawned objects are not in the DATs; look their Setups up in the server's data.
/// </summary>
internal static class SurfaceUsers
{
    public static int Run(IEnumerable<uint> ids)
    {
        Skipped.Clear();
        var wanted = ids.ToHashSet();
        var surfaces = new SortedSet<uint>(wanted.Where(id => id >> 24 == 0x08));
        var images = wanted.Where(id => id >> 24 == 0x05).ToHashSet();
        var textures = wanted.Where(id => id >> 24 == 0x06).ToHashSet();
        if (images.Count > 0 || textures.Count > 0)
        {
            foreach (var id in Dats.Portal.Ids.Where(key => key >> 24 == 0x08))
            {
                if (TryGet(id, out SurfaceMaterial? surface) && surface!.OrigTextureId != 0 &&
                    (images.Contains(surface.OrigTextureId) ||
                     (textures.Count > 0 && TryGet(surface.OrigTextureId, out ImgTex? image) &&
                      image!.Textures.Any(textures.Contains))))
                {
                    surfaces.Add(id);
                }
            }
        }
        Console.WriteLine($"surfaces: {string.Join(" ", surfaces.Select(id => $"0x{id:X8}"))}");
        if (surfaces.Count == 0)
        {
            return ReportSkipped();
        }

        var models = new SortedSet<uint>();
        foreach (var id in Dats.Portal.Ids.Where(key => key >> 24 == 0x01))
        {
            if (TryGet(id, out DatGfxObj? model) && model!.Surfaces.Any(surfaces.Contains))
            {
                models.Add(id);
            }
        }
        var setups = new SortedDictionary<uint, List<uint>>();
        foreach (var id in Dats.Portal.Ids.Where(key => key >> 24 == 0x02))
        {
            if (TryGet(id, out DatSetup? setup))
            {
                var parts = setup!.Parts.Where(models.Contains).Distinct().ToList();
                if (parts.Count > 0)
                {
                    setups[id] = parts;
                }
            }
        }

        // Static placements of each model or Setup, and the EnvCells that draw a surface in their own rooms.
        var placed = new Dictionary<uint, SortedDictionary<uint, int>>();
        var rooms = new SortedDictionary<uint, List<uint>>();
        var examples = new Dictionary<uint, string>();
        void Count(uint objectId, uint landblock, uint cellId, DatFrame frame)
        {
            if (models.Contains(objectId) || setups.ContainsKey(objectId))
            {
                // One placement to visit: the cell and landblock-local position @teleloc takes.
                examples.TryAdd(objectId, $"@teleloc 0x{cellId:X8} [{frame.Origin.X:0.##} {frame.Origin.Y:0.##} {frame.Origin.Z:0.##}]");
                if (!placed.TryGetValue(objectId, out var blocks))
                {
                    placed[objectId] = blocks = new SortedDictionary<uint, int>();
                }
                blocks[landblock] = blocks.GetValueOrDefault(landblock) + 1;
            }
        }
        foreach (var key in Dats.Cell!.Ids)
        {
            var index = key & 0xFFFF;
            if (index == 0xFFFE)
            {
                if (TryGet(key, out DatLandblockInfo? info, Dats.Cell))
                {
                    foreach (var stab in info!.Objects)
                    {
                        var outdoorCell = (uint)Math.Clamp((int)(stab.Frame.Origin.X / 24f), 0, 7) * 8 +
                            (uint)Math.Clamp((int)(stab.Frame.Origin.Y / 24f), 0, 7) + 1;
                        Count(stab.Id, (key >> 16) | Outdoor, (key & 0xFFFF0000) | outdoorCell, stab.Frame);
                    }
                }
                continue;
            }
            if (index < 0x0100 || index > 0xFFFD || !TryGet(key, out DatEnvCell? cell, Dats.Cell))
            {
                continue;
            }
            foreach (var stab in cell!.StaticObjects)
            {
                Count(stab.Id, key >> 16, key, stab.Frame);
            }
            if (cell.Surfaces.Any(surfaces.Contains))
            {
                var shape = ((cell.EnvironmentId & 0xFFFF) << 16) | cell.CellStructure;
                if (!rooms.TryGetValue(shape, out var cells))
                {
                    rooms[shape] = cells = new List<uint>();
                }
                cells.Add(key);
            }
        }

        foreach (var id in models)
        {
            var users = setups.Where(pair => pair.Value.Contains(id)).Select(pair => $"0x{pair.Key:X8}");
            Console.WriteLine($"gfxobj 0x{id:X8}: setups {string.Join(" ", users.DefaultIfEmpty("-"))}");
            PrintPlacements(id, placed, examples);
        }
        foreach (var (id, parts) in setups)
        {
            var setup = Dats.Portal.Get<DatSetup>(id);
            Console.WriteLine($"setup 0x{id:X8}: parts {string.Join(" ", parts.Select(part => $"0x{part:X8}"))} " +
                $"of {setup.Parts.Count}, defaultScript 0x{setup.DefaultScript:X8}");
            PrintPlacements(id, placed, examples);
        }
        foreach (var (shape, cells) in rooms)
        {
            Console.WriteLine($"room shape 0x{shape:X8}: {cells.Count} cells, e.g. " +
                string.Join(" ", cells.Take(6).Select(cell => $"0x{cell:X8}")));
        }
        return ReportSkipped();
    }

    /// <summary>Records the scan could not decode: the inventory is incomplete without them.</summary>
    private static readonly List<string> Skipped = new();

    private static int ReportSkipped()
    {
        if (Skipped.Count == 0)
        {
            return 0;
        }
        Console.Error.WriteLine($"INCOMPLETE: {Skipped.Count} records failed to decode and were not searched:");
        foreach (var line in Skipped.Take(20))
        {
            Console.Error.WriteLine($"  {line}");
        }
        return 1;
    }

    /// <summary>Marks a landblock object's count apart from its landblock's cell statics.</summary>
    private const uint Outdoor = 0x10000;

    private static void PrintPlacements(uint id, Dictionary<uint, SortedDictionary<uint, int>> placed,
        Dictionary<uint, string> examples)
    {
        if (examples.TryGetValue(id, out var example))
        {
            Console.WriteLine($"  e.g. {example}");
        }
        if (placed.TryGetValue(id, out var blocks))
        {
            Console.WriteLine($"  {blocks.Values.Sum()} static placements in {blocks.Count} landblocks: " +
                string.Join(" ", blocks.Select(pair => (pair.Key & Outdoor) != 0
                    ? $"0x{pair.Key & 0xFFFF:X4}(outdoor)x{pair.Value}" : $"0x{pair.Key:X4}x{pair.Value}")));
        }
    }

    private static bool TryGet<ObjectType>(uint id, out ObjectType? value, DatContainer? container = null)
        where ObjectType : class, IDatObject<ObjectType>
    {
        try
        {
            value = (container ?? Dats.Portal).Get<ObjectType>(id);
            return true;
        }
        catch (Exception error)
        {
            Skipped.Add($"0x{id:X8} as {typeof(ObjectType).Name}: {error.Message}");
            value = null;
            return false;
        }
    }
}
