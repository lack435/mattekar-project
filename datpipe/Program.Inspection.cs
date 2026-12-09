using System.Globalization;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class Program
{
    // AC data ids are type-tagged in the high byte.
    private static readonly Dictionary<byte, string> TypeNames = new()
    {
        [0x01] = "GfxObj",         [0x02] = "Setup",        [0x03] = "Animation",
        [0x04] = "Palette",        [0x05] = "SurfaceTexture", [0x06] = "Texture",
        [0x07] = "Texture",        [0x08] = "Surface",      [0x09] = "MotionTable",
        [0x0A] = "Sound(Wave)",    [0x0D] = "Environment",  [0x0F] = "PaletteSet",
        [0x10] = "Clothing",       [0x11] = "DegradeInfo",  [0x12] = "Scene",
        [0x13] = "RegionDesc",     [0x20] = "SoundTable",   [0x22] = "EnumMapper",
        [0x25] = "DidMapper",      [0x27] = "DualDidMapper",[0x32] = "DbProperty",
    };

    /// <summary>Read-only DAT statistics and single-record inspectors. Returns null when the
    /// command is not one of them.</summary>
    private static int? StatsAndInspectCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        List<string> rest = commandLine.Rest;
        switch (command)
        {
            case "stats":
                Open(datDir);
                return Stats();
            case "terrain-stats":
                Open(datDir, loadCell: true);
                return TerrainStats();
            case "check-setup-dats":
                return SetupDatCheck.Print(datDir);
            case "map-source-identity":
                Open(datDir, loadCell: true);
                return MapSourceIdentity.PrintObservation();
            case "map-terrain-identity":
                Open(datDir, loadCell: true);
                return MapSourceIdentity.PrintTerrainIdentity();
            case "world-source-identity":
                Open(datDir, loadCell: true);
                uint portalIteration = Dats.Portal.EffectiveIteration;
                uint cellIteration = Dats.Cell?.EffectiveIteration ?? 0;
                DatContainer? language = Dats.Language;
                uint languageIteration = language?.EffectiveIteration ?? 0;
                if (portalIteration == 0 || cellIteration == 0 || (language is not null && languageIteration == 0))
                    throw new InvalidDataException("the DAT directory has no usable world iteration identity");
                Console.WriteLine(FormattableString.Invariant($"{portalIteration}-{cellIteration}-{languageIteration}"));
                return 0;
            case "envcell-stats":
                Open(datDir, loadCell: true);
                return EnvCellStats();
            case "find-static":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe find-static <setup or gfxobj id> [id ...]"); return 1; }
                Open(datDir, loadCell: true);
                return FindStatic(rest.Skip(1).Select(ParseId).ToHashSet());
            case "find-surface":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe find-surface <0x08 surface | 0x05 image | 0x06 texture> [id ...]"); return 1; }
                Open(datDir, loadCell: true);
                return SurfaceUsers.Run(rest.Skip(1).Select(ParseId));
            case "inspect":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe inspect <id>"); return 1; }
                Open(datDir);
                return Inspect(ParseId(rest[1]));
            case "inspect-surface":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe inspect-surface <0x08 surface id> [id ...]"); return 1; }
                Open(datDir);
                return InspectSurface(rest.Skip(1).Select(ParseId));
            case "inspect-cell":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe inspect-cell <full cell id, e.g. 0x016C01C3>"); return 1; }
                Open(datDir, loadCell: true);
                return InspectCell(ParseId(rest[1]));
            case "inspect-landblock":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe inspect-landblock <landblock word, e.g. 0xA9B4>"); return 1; }
                Open(datDir, loadCell: true);
                return InspectLandblock(ParseId(rest[1]));
            default:
                return null;
        }
    }


    private static string Label(byte hi) => TypeNames.TryGetValue(hi, out var n) ? n : "?";

    private static int Stats()
    {
        var portal = Dats.Portal;
        var byType = new SortedDictionary<byte, int>();
        foreach (var id in portal.Ids)
        {
            var hi = (byte)(id >> 24);
            byType.TryGetValue(hi, out var c);
            byType[hi] = c + 1;
        }

        Console.WriteLine($"client_portal.dat -- {portal.Count:N0} records (iteration {portal.Iteration})");
        Console.WriteLine($"  {"range",-10} {"type",-16} {"count",10}");
        foreach (var (hi, count) in byType)
            Console.WriteLine($"  0x{hi:X2}______ {Label(hi),-16} {count,10:N0}");

        if (Dats.Cell is { } cell)
            Console.WriteLine($"\nclient_cell_1.dat -- {cell.Count:N0} records (iteration {cell.Iteration})");
        return 0;
    }

    private static int TerrainStats()
    {
        // Scope the full-world terrain export (Phase 0 of terrain streaming, docs/adr/0003): how many
        // landblocks have terrain, how many carry land vs all-water, the world extent, and how many also
        // have a LandBlockInfo (static scene objects). Landblocks are CellLandblock records keyed
        // 0xXXYYFFFF in the cell DAT; XXYY is the landblock word (X = high byte, Y = low byte).
        var cellDat = Dats.Cell!;
        int total = 0, hasLand = 0, allWater = 0, withInfo = 0;
        int minX = 255, minY = 255, maxX = 0, maxY = 0;
        const int verts = TerrainBaker.VertexDim * TerrainBaker.VertexDim;
        foreach (var key in cellDat.Ids)
        {
            if ((key & 0xFFFF) != 0xFFFF) continue;   // only CellLandblock (landblock) records
            total++;
            uint word = key >> 16;
            int x = (int)((word >> 8) & 0xFF), y = (int)(word & 0xFF);
            if (x < minX) minX = x; if (x > maxX) maxX = x;
            if (y < minY) minY = y; if (y > maxY) maxY = y;

            var cell = Dats.Cell!.Get<DatLandblock>(key);
            bool land = false;
            for (int i = 0; i < verts; i++)
            {
                // Terrain[i]: bits 0-1 road, bits 2-6 type (see TerrainBaker.BuildPcode). Water == 0x10.
                if (((cell.Terrain[i] & 0x7F) >> 2) != TerrainBaker.WaterType) { land = true; break; }
            }
            if (land) hasLand++; else allWater++;
            if (cellDat.Contains((word << 16) | 0xFFFE)) withInfo++;  // 0xXXYYFFFE = LandBlockInfo
        }

        int spanX = total > 0 ? maxX - minX + 1 : 0, spanY = total > 0 ? maxY - minY + 1 : 0;
        Console.WriteLine($"cell DAT landblocks (DatLandblock, 0xXXYYFFFF): {total:N0}");
        Console.WriteLine($"  has land (>=1 non-water vertex): {hasLand:N0}");
        Console.WriteLine($"  all-water (every vertex type 0x10): {allWater:N0}  (NOT a skip list -- coastal/ocean blocks still carry seafloor verts)");
        Console.WriteLine($"  with LandBlockInfo (static objs): {withInfo:N0}");
        Console.WriteLine($"  landblock extent: X[{minX}..{maxX}] Y[{minY}..{maxY}]  ({spanX} x {spanY})");
        Console.WriteLine($"  (full-world heightmesh export = {total:N0} land_*.gltf; control-texture disk = {total:N0} x chosen res)");
        return 0;
    }

    /// <summary>Every EnvCell static placement of the given models, by landblock: where a dungeon fixture
    /// (a retail light marker, a prop) is used across the world.</summary>
    private static int FindStatic(HashSet<uint> ids)
    {
        var cellDat = Dats.Cell!;
        var byModel = ids.ToDictionary(id => id, _ => new SortedDictionary<uint, int>());
        foreach (var key in cellDat.Ids)
        {
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;
            foreach (var stab in Dats.Cell!.Get<DatEnvCell>(key).StaticObjects)
            {
                if (!byModel.TryGetValue(stab.Id, out var blocks)) continue;
                blocks[key >> 16] = blocks.GetValueOrDefault(key >> 16) + 1;
            }
        }
        foreach (var (id, blocks) in byModel)
        {
            Console.WriteLine($"0x{id:X8}: {blocks.Values.Sum()} placements in {blocks.Count} landblocks");
            Console.WriteLine("  " + string.Join(" ", blocks.Select(kv => $"0x{kv.Key:X4}x{kv.Value}")));
        }
        return 0;
    }

    private static int EnvCellStats()
    {
        // Scope the dungeon/interior import (ADR 0003 P3): indoor space is EnvCell records (cell DAT,
        // index 0x0100..0xFFFD; 0xFFFF=CellLandblock, 0xFFFE=LandBlockInfo). Each references an
        // Environment (0x0D...) + CellStructure (which mesh within it), placed by a Frame, with static
        // objects. The unique (Environment, CellStructure) pairs are the geometry to import ONCE; the
        // EnvCells are the placements to stream. This reports both so we know the real cost.
        var cellDat = Dats.Cell!;
        int envCells = 0, staticObjs = 0;
        var dungeonBlocks = new HashSet<uint>();
        var environments = new HashSet<uint>();     // unique 0x0D Environment files
        var geometryPieces = new HashSet<uint>();   // unique (EnvironmentId<<16 | CellStructure)
        // Texture-variant audit: the SAME (Environment, DatCellStruct) shape is reused across dungeons
        // with DIFFERENT Surfaces (tilesets). Baking one mesh per shape with "the first cell's
        // surfaces" is only correct if every user has the same surface list -- count the violators.
        var surfaceVariants = new Dictionary<uint, HashSet<string>>(); // geom key -> distinct surface lists
        foreach (var key in cellDat.Ids)
        {
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;  // EnvCells only
            envCells++;
            dungeonBlocks.Add(key >> 16);
            var ec = Dats.Cell!.Get<DatEnvCell>(key);
            environments.Add(ec.EnvironmentId);
            var geomKey = ((ec.EnvironmentId & 0xFFFF) << 16) | ec.CellStructure;
            geometryPieces.Add(geomKey);
            if (!surfaceVariants.TryGetValue(geomKey, out var variants))
                surfaceVariants[geomKey] = variants = new HashSet<string>();
            variants.Add(string.Join(",", ec.Surfaces.Select(s => s.ToString("X8"))));
            staticObjs += ec.StaticObjects.Count;
        }
        int multiVariant = surfaceVariants.Count(kv => kv.Value.Count > 1);
        int totalVariants = surfaceVariants.Sum(kv => kv.Value.Count);
        Console.WriteLine($"EnvCells (dungeon/interior cells): {envCells:N0}");
        Console.WriteLine($"  landblocks with interiors:       {dungeonBlocks.Count:N0}");
        Console.WriteLine($"  unique Environments (0x0D):       {environments.Count:N0}");
        Console.WriteLine($"  unique (Environment, DatCellStruct) geometry pieces: {geometryPieces.Count:N0}  <- meshes to import once");
        Console.WriteLine($"  static objects placed in interiors: {staticObjs:N0}");
        Console.WriteLine($"  (vs {envCells:N0} EnvCell placements to stream; reuse factor ~{(geometryPieces.Count > 0 ? envCells / (double)geometryPieces.Count : 0):0.#}x)");
        Console.WriteLine($"  geometry keys used with >1 distinct Surfaces (tileset) list: {multiVariant:N0} of {surfaceVariants.Count:N0}");
        Console.WriteLine($"  distinct (geometry, surfaces) variants: {totalVariants:N0}  <- meshes if surfaces join the dedup key");
        return 0;
    }

    private static int Inspect(uint id)
    {
        var portal = Dats.Portal;
        if (!portal.Contains(id))
        {
            Console.Error.WriteLine($"0x{id:X8} not present in client_portal.dat");
            return 1;
        }

        var hi = (byte)(id >> 24);
        switch (hi)
        {
            case 0x02: return InspectSetup(id);
            case 0x01: return InspectGfxObj(id, "");
            case 0x09: return InspectMotionTable(id);
            case 0x03: return InspectAnimation(id);
            default:
                Console.WriteLine($"0x{id:X8} -- type 0x{hi:X2} ({Label(hi)}); inspect currently supports Setup (0x02), GfxObj (0x01), MotionTable (0x09), Animation (0x03).");
                return 0;
        }
    }

    // EnvCell (dungeon interior): dump the cell's shape key + its Surfaces list, resolving each
    // surface to its texture id/format. Lets us compare what surface AC assigns to the floor vs what
    // the mattekar mesh/manifest baked -- the authoritative check for a mistextured dungeon floor.
    private static int InspectCell(uint cellId)
    {
        if (Dats.Cell is null) { Console.Error.WriteLine("cell dat not loaded"); return 1; }
        if (!Dats.Cell!.Contains(cellId)) { Console.WriteLine($"cell 0x{cellId:X8} NOT in cell dat"); return 1; }
        var ec = Dats.Cell!.Get<DatEnvCell>(cellId);
        uint shapeKey = ((ec.EnvironmentId & 0xFFFF) << 16) | ec.CellStructure;
        Console.WriteLine($"=== cell 0x{cellId:X8} ===");
        Console.WriteLine($"  EnvironmentId = 0x{ec.EnvironmentId:X8}  CellStructure = 0x{ec.CellStructure:X4}  -> shapeKey 0x{shapeKey:X8} (mesh envcell_0x{shapeKey:X8})");
		var cellOrigin = ec.Position.Origin;
		var cellRotation = ec.Position.Orientation;
		Console.WriteLine($"  Frame: origin=({cellOrigin.X:F3},{cellOrigin.Y:F3},{cellOrigin.Z:F3}) " +
		                  $"rotation=({cellRotation.W:F4},{cellRotation.X:F4},{cellRotation.Y:F4},{cellRotation.Z:F4})");
        Console.WriteLine($"  Statics ({ec.StaticObjects.Count}):");
        foreach (var stab in ec.StaticObjects)
        {
            var at = stab.Frame.Origin;
            Console.WriteLine($"    0x{stab.Id:X8} at ({at.X:F3},{at.Y:F3},{at.Z:F3})");
        }
        Console.WriteLine($"  Surfaces ({ec.Surfaces.Count}):");
        for (var i = 0; i < ec.Surfaces.Count; i++)
        {
            var sid = ec.Surfaces[i];
            string detail = "";
            try
            {
                var s = Dats.Portal.Get<SurfaceMaterial>(sid);
                uint texId = 0; var hib = (byte)(s.OrigTextureId >> 24);
                if (hib == 0x05 && Dats.Portal.Contains(s.OrigTextureId))
                {
                    var st = Dats.Portal.Get<ImgTex>(s.OrigTextureId);
                    if (st.Textures.Count > 0) texId = st.Textures[0];
                }
                else if (hib == 0x06) texId = s.OrigTextureId;
                var fmt = "";
                if (texId != 0)
                {
                    var inHi = Dats.HighRes?.Contains(texId) ?? false;
                    var tex = Dats.SourceOf(texId).Read<RenderSurface>(texId);
                    fmt = $"tex 0x{texId:X8} {tex.Format} {tex.Width}x{tex.Height} ({(inHi ? "highres" : "portal")})";
                }
                detail = s.Type.HasFlag(SurfaceFlags.Base1Solid)
                    ? $"{s.Type} color=0x{s.ColorValue:X8}"
                    : $"{s.Type} {fmt}";
            }
            catch (Exception ex) { detail = $"(read failed: {ex.Message})"; }
            Console.WriteLine($"    [{i}] 0x{sid:X8}  {detail}");
        }

        // Camera-collision audit: EnvCells deliberately carry distinct drawing and physics
        // polygon sets. Portals are references into the drawing set, not physics walls. A
        // renderer that turns the complete drawing mesh into complex collision will therefore
        // manufacture invisible blockers at portal apertures.
        try
        {
            var env = Dats.Portal.Get<DatEnvironment>(ec.EnvironmentId);
            if (env.Cells.TryGetValue(ec.CellStructure, out var cell) && cell is not null)
            {
                Console.WriteLine($"  Geometry: drawing={cell.Polygons.Count} portals={cell.Portals.Count} physics={cell.PhysicsPolygons.Count}");
                foreach (var portalId in cell.Portals)
                {
                    if (!cell.Polygons.TryGetValue(portalId, out var poly)) continue;
                    Console.WriteLine($"    portal poly[{portalId}] pts={poly.NumPts} sides={poly.SidesType} " +
                                      $"stip={poly.Stippling} posSurface={poly.PosSurface} negSurface={poly.NegSurface}");
					var vertices = poly.VertexIds.Select(id => cell.VertexArray.Vertices[(ushort)id].Origin)
					    .Select(v => $"({v.X:F2},{v.Y:F2},{v.Z:F2})");
					Console.WriteLine($"      vertices={string.Join(" ", vertices)}");
                }
            }
        }
        catch (Exception ex)
        {
            Console.WriteLine($"  Geometry audit unavailable: {ex.Message}");
        }
        return 0;
    }

    // LandblockInfo (0xXXYYFFFE): the AUTHORITATIVE list of what a landblock instantiates -- buildings
    // (exterior ModelId + Frame + door/window portals to interior EnvCells) and static prop stabs. AC
    // renders a building's interior cells only through those portals. Cross-checks the EnvCells actually
    // PRESENT in the cell dat against the cells any building references, flagging ORPHAN cells (present in
    // the dat but not wired to a building -- AC never draws them; a "render every SeenOutside cell"
    // approximation WOULD).
    private static int InspectLandblock(uint word)
    {
        if (Dats.Cell is null) { Console.Error.WriteLine("cell dat not loaded"); return 1; }
        word &= 0xFFFF;
        var infoId = (word << 16) | 0xFFFE;
        Console.WriteLine($"=== landblock 0x{word:X4} (LandblockInfo 0x{infoId:X8}) ===");
        if (!Dats.Cell!.Contains(infoId)) { Console.WriteLine("  no LandblockInfo (wilderness / no static content)"); return 0; }
        var info = Dats.Cell!.Get<DatLandblockInfo>(infoId);
        Console.WriteLine($"  NumCells={info.NumCells}  Objects(stabs)={info.Objects.Count}  Buildings={info.Buildings.Count}");

        var landCellsReferenced = new SortedSet<ushort>();
        for (var bi = 0; bi < info.Buildings.Count; bi++)
        {
            var b = info.Buildings[bi];
            var o = b.Frame.Origin;
            Console.WriteLine($"  building[{bi}] model=0x{b.ModelId:X8}({Label((byte)(b.ModelId >> 24))}) " +
                              $"origin=({o.X:F1},{o.Y:F1},{o.Z:F1}) leaves={b.NumLeaves} portals={b.Portals.Count}");
            foreach (var por in b.Portals)
            {
                var stabs = string.Join(",", por.StabList.Select(s => $"0x{s:X4}"));
                Console.WriteLine($"      portal other=0x{por.OtherCellId:X4} otherPortal=0x{por.OtherPortalId:X4} " +
                                  $"flags={por.Flags} stabs[{por.StabList.Count}]={stabs}");
                if (por.OtherCellId < 0x0100) landCellsReferenced.Add(por.OtherCellId);
                foreach (var s in por.StabList) if (s < 0x0100) landCellsReferenced.Add(s);
            }
        }
        if (landCellsReferenced.Count > 0)
            Console.WriteLine("  OUTDOOR land cells referenced by building portals (candidate cutout cells): " +
                              string.Join(",", landCellsReferenced.Select(c => $"0x{c:X4}")));

        // EnvCells present in the cell dat vs the real set. NumCells is authoritative: the real cells are
        // the contiguous low range 0x0100 .. 0x0100+NumCells-1; anything at or beyond is an ORPHAN the
        // client never instantiates (and datpipe now drops from the export).
        var present = new SortedSet<ushort>();
        foreach (var key in Dats.Cell!.Ids)
            if ((key >> 16) == word && (key & 0xFFFF) >= 0x0100 && (key & 0xFFFF) <= 0xFFFD)
                present.Add((ushort)(key & 0xFFFF));
        var cutoff = 0x0100u + info.NumCells;
        var orphan = present.Where(c => c >= cutoff).ToList();
        Console.WriteLine($"  EnvCells present={present.Count}  NumCells(real)={info.NumCells}  cutoff=0x{cutoff:X4}  ORPHAN={orphan.Count}");
        if (orphan.Count > 0)
            Console.WriteLine("    orphan cells: " + string.Join(",", orphan.Take(40).Select(c => $"0x{c:X4}")) + (orphan.Count > 40 ? " ..." : ""));

        // Terrain cutout footprint (ADR 0003): the 8x8 land-cell mask this block's
        // Terrain cutout (ADR 0003): the block's clipped grass triangles (the 8x8
        // heightmesh minus the building floor footprint; matches landblock_terrain_cut.bin). The runtime
        // renders these instead of generating the terrain, so the floor fills the hole exactly coplanar.
        var clip = EnvCells.ComputeLandblockClipTris(word);
        int clipTriCount = clip.Length / 6;
        Console.WriteLine($"  TERRAIN CUT: {clipTriCount} clipped grass triangles ({(clipTriCount == 0 ? "no building footprint -> full terrain" : "128 base tris minus footprint, retriangulated")})");

        // Diagnostic: distribution of horizontal-surface height offset above terrain (for tuning the
        // FloorZDownTolM / FloorZUpTolM band). Coplanar floor ~ 0; basement ceilings well below.
        var dz = EnvCells.ComputeLandblockFloorDz(word);
        if (dz.Count > 0)
        {
            dz.Sort();
            Console.WriteLine($"  floor-dz above terrain (m): {dz.Count} horizontal tris, " +
                              $"min={dz[0]:F2} p10={dz[dz.Count / 10]:F2} median={dz[dz.Count / 2]:F2} " +
                              $"p90={dz[dz.Count * 9 / 10]:F2} max={dz[^1]:F2}");
            var bands = new (float lo, float hi, string label)[]
            {
                (float.NegativeInfinity, -0.10f, "< -0.10"), (-0.10f, -0.05f, "-0.10..-0.05"),
                (-0.05f, -0.02f, "-0.05..-0.02"), (-0.02f, 0.02f, "-0.02..0.02 (coplanar)"),
                (0.02f, 0.05f, "0.02..0.05"), (0.05f, 0.10f, "0.05..0.10"), (0.10f, float.PositiveInfinity, "> 0.10"),
            };
            foreach (var (lo, hi, label) in bands)
            {
                int n = dz.Count(v => v >= lo && v < hi);
                if (n > 0) Console.WriteLine($"      {label,-24} {n,5}");
            }
        }
        return 0;
    }

    // Surface (0x08): dump the fields that drive texture COLOR, to diagnose palette-decode bugs.
    // The client colors a paletted surface texture with the SURFACE's OrigPaletteId (CSurface.base1pal
    // -> ImgTex_CreateCombinedTexture), NOT the texture's DefaultPaletteId. datpipe's ExportPng decodes
    // with the texture's DefaultPaletteId only, so any surface whose OrigPaletteId differs
    // renders with the wrong palette (right pattern, wrong colors). This flags exactly that case.
    private static int InspectSurface(IEnumerable<uint> ids)
    {
        foreach (var id in ids)
        {
            Console.WriteLine($"=== surface 0x{id:X8} ({Label((byte)(id >> 24))}) ===");
            if (!Dats.Portal.Contains(id)) { Console.WriteLine("  NOT in portal dat"); continue; }
            SurfaceMaterial s;
            try { s = Dats.Portal.Get<SurfaceMaterial>(id); }
            catch (Exception ex) { Console.WriteLine($"  read failed: {ex.Message}"); continue; }
            Console.WriteLine($"  Type          = {s.Type}");
            Console.WriteLine($"  OrigTextureId = 0x{s.OrigTextureId:X8}");
            Console.WriteLine($"  OrigPaletteId = 0x{s.OrigPaletteId:X8} ({Label((byte)(s.OrigPaletteId >> 24))})");
            Console.WriteLine($"  ColorValue    = 0x{s.ColorValue:X8}   Translucency={s.Translucency}  Luminosity={s.Luminosity}  Diffuse={s.Diffuse}");

            var texIds = new List<uint>();
            var hi = (byte)(s.OrigTextureId >> 24);
            if (hi == 0x05 && Dats.Portal.Contains(s.OrigTextureId))
            {
                var st = Dats.Portal.Get<ImgTex>(s.OrigTextureId);
                Console.WriteLine($"  SurfaceTexture 0x{s.OrigTextureId:X8}: Category={st.Category} TextureType={st.TextureType} Textures=[{string.Join(",", st.Textures.Select(t => $"0x{t:X8}"))}]  (datpipe uses [0])");
                texIds.AddRange(st.Textures);
            }
            else if (hi == 0x06) { texIds.Add(s.OrigTextureId); }

            if (texIds.Count == 0) { Console.WriteLine("  (solid-color surface: no texture)"); continue; }
            var texDir = Path.Combine("out", "probe_tex");
            Directory.CreateDirectory(texDir);
            for (var i = 0; i < texIds.Count; i++)
            {
                var texId = texIds[i];
                var inPortal = Dats.Portal.Contains(texId);
                var inHi = Dats.HighRes?.Contains(texId) ?? false;
                Console.WriteLine($"    [{i}] 0x{texId:X8}: portal={inPortal} highres={inHi}");
                foreach (var (src, has, dat) in new[] { ("portal", inPortal, (DatContainer?)Dats.Portal), ("highres", inHi, Dats.HighRes) })
                {
                    if (!has || dat is null) continue;
                    try
                    {
                        var tex = dat.Read<RenderSurface>(texId);
                        Console.WriteLine($"        {src}: Format={tex.Format} {tex.Width}x{tex.Height} DefaultPaletteId=0x{tex.DefaultPaletteId ?? 0:X8}");
                        var tmp = Path.Combine(texDir, "_tmp"); Directory.CreateDirectory(tmp);
                        ImageDecode.Export(tex, tmp);
                        var ext = tex.Format == PixelFormatId.PFID_CUSTOM_RAW_JPEG ? "jpg" : "png";
                        var produced = Path.Combine(tmp, $"{texId:X8}.{ext}");
                        var dest = Path.Combine(texDir, $"{texId:X8}_{src}.{ext}");
                        if (File.Exists(produced)) File.Move(produced, dest, overwrite: true);
                        try { Directory.Delete(tmp, true); } catch { }
                        // Also dump the RAW compressed bytes so an independent decoder can confirm
                        // whether the texture is genuinely this color or ImageDecode mis-decodes it.
                        var raw = Path.Combine(texDir, $"{texId:X8}_{src}_{tex.Width}x{tex.Height}_{tex.Format}.raw");
                        File.WriteAllBytes(raw, tex.SourceData);
                        Console.WriteLine($"        -> {dest}  (+raw {tex.SourceData.Length}B)");
                    }
                    catch (Exception ex) { Console.WriteLine($"        {src}: decode failed: {ex.Message}"); }
                }
            }
        }
        return 0;
    }

    // MotionTable (0x09): the motion->animation lookup. Cycles maps a packed key
    // (stance<<16 | motion&0xFFFFF) to a MotionData = a list of
    // AnimData{AnimId, frame range, framerate} + velocity/omega. Dump enough to pick a
    // motion to bake (its AnimId + frame range feed the skeletal exporter).
    private static int InspectMotionTable(uint id)
    {
        var mt = Dats.Portal.Get<DatMotionTable>(id);
        Console.WriteLine($"MotionTable 0x{id:X8}");
        Console.WriteLine($"  defaultStyle=0x{mt.DefaultStyle:X8}  styleDefaults={mt.StyleDefaults.Count}  " +
                          $"cycles={mt.Cycles.Count}  modifiers={mt.Modifiers.Count}  links={mt.Links.Count}");
        foreach (var (k, v) in mt.StyleDefaults)
            Console.WriteLine($"  styleDefault: stance=0x{k:X8} -> motion=0x{v:X8}");
        var shown = 0;
        foreach (var (key, md) in mt.Cycles)
        {
            DumpMotionData($"cycle key=0x{key:X8} stance=0x{key >> 16:X4} motion=0x{key & 0xFFFFF:X5}", md);
            if (++shown >= 60) { Console.WriteLine($"  ... ({mt.Cycles.Count - shown} more cycles)"); break; }
        }
        // Links = inter-motion TRANSITION animations: motionHash (stance<<16 | fromMotion&0xFFFFF)
        // -> { targetMotion -> MotionData }. This is where unsheathe/sheathe (stance changes) and
        // bow draw (Ready->Aim) live -- the snap-too-fast transitions. Bounded dump.
        Console.WriteLine($"  --- Links ({mt.Links.Count} source motions) ---");
        var lshown = 0;
        foreach (var (motionHash, inner) in mt.Links)
        {
            foreach (var (target, md) in inner)
            {
                DumpMotionData($"link from(stance=0x{motionHash >> 16:X4} motion=0x{motionHash & 0xFFFFF:X5}) " +
                               $"-> target=0x{target:X8}", md);
                if (++lshown >= 80) break;
            }
            if (lshown >= 80) { Console.WriteLine("  ... (more links)"); break; }
        }
        return 0;
    }

    private static void DumpMotionData(string label, DatMotionData md)
    {
        // Velocity is the motion's BASE ground speed (AC units/s; x100 = UE cm/s) -- skill-independent.
        // The clip's stride is authored to it, so it's the foot-lock reference (run skill scales the
        // actual speed on top, which the runtime's speed-matching picks up from measured ground speed).
        var v = md.Velocity;
        var speed = MathF.Sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z);
        Console.WriteLine($"  {label}  anims={md.Anims.Count}  velocity=({v.X:0.##},{v.Y:0.##},{v.Z:0.##}) |v|={speed:0.##} u/s ({speed * 100:0.#} cm/s)");
        foreach (var a in md.Anims)
            Console.WriteLine($"      anim 0x{a.AnimId:X8}  frames[{a.LowFrame}..{a.HighFrame}]  fps={a.Framerate:0.##}");
    }

    // Animation (0x03): NumParts must match the Setup's part count for the per-part frames
    // to pose every part. PartFrames[k].Frames[partIdx] is each part's pose at keyframe k.
    private static int InspectAnimation(uint id)
    {
        var a = Dats.Portal.Get<DatAnimation>(id);
        Console.WriteLine($"Animation 0x{id:X8}");
        Console.WriteLine($"  flags={a.Flags}  numParts={a.NumParts}  numFrames={a.NumFrames}  " +
                          $"posFrames={a.PosFrames.Count}  partFrames={a.PartFrames.Count}");
        if (a.PartFrames.Count > 0)
        {
            var f0 = a.PartFrames[0];
            Console.WriteLine($"  frame[0]: parts-posed={f0.Frames.Count}  hooks={f0.Hooks.Count}");
            for (var i = 0; i < Math.Min(f0.Frames.Count, 4); i++)
            {
                var fr = f0.Frames[i];
                Console.WriteLine($"    part[{i}] origin=({fr.Origin.X:0.###},{fr.Origin.Y:0.###},{fr.Origin.Z:0.###})  " +
                                  $"quat=({fr.Orientation.W:0.###},{fr.Orientation.X:0.###},{fr.Orientation.Y:0.###},{fr.Orientation.Z:0.###})");
            }
            for (var partIndex = 0; partIndex < (int)a.NumParts; ++partIndex)
            {
                var origins = a.PartFrames
                    .Where(frame => frame.Frames.Count > partIndex)
                    .Select(frame => frame.Frames[partIndex].Origin)
                    .ToArray();
                if (origins.Length == 0) continue;
                Console.WriteLine($"  part[{partIndex}] origin range: " +
                                  $"x={origins.Min(v => v.X):0.###}..{origins.Max(v => v.X):0.###}  " +
                                  $"y={origins.Min(v => v.Y):0.###}..{origins.Max(v => v.Y):0.###}  " +
                                  $"z={origins.Min(v => v.Z):0.###}..{origins.Max(v => v.Z):0.###}");
            }
            for (var frameIndex = 0; frameIndex < a.PartFrames.Count; ++frameIndex)
            {
                foreach (var hook in a.PartFrames[frameIndex].Hooks)
                {
                    var detail = hook is DatSetOmegaHook omega
                        ? $" axis=({omega.Axis.X:0.###},{omega.Axis.Y:0.###},{omega.Axis.Z:0.###})"
                        : "";
                    Console.WriteLine($"  frame[{frameIndex}] hook={hook.GetType().Name}{detail}");
                }
            }
        }
        return 0;
    }

    private static int InspectSetup(uint id)
    {
        var s = Dats.Portal.Get<DatSetup>(id);
        Console.WriteLine($"Setup 0x{id:X8}");
        Console.WriteLine($"  flags={s.Flags}  parts={s.Parts.Count}  placementFrames={s.PlacementFrames.Count}");
        Console.WriteLine($"  height={s.Height:0.##}  radius={s.Radius:0.##}  defaultAnim=0x{s.DefaultAnimation:X8}  motionTable=0x{s.DefaultMotionTable:X8}");
        Console.WriteLine($"  physics: hasBsp={s.HasPhysicsBsp} cylinders={s.CylSpheres.Count} spheres={s.Spheres.Count}");
        // Setup-level EFFECTS, independent of the parts' geometry: a static whose mesh degrades to
        // nothing can still light a room or run a particle program (see DegradeVisibility).
        Console.WriteLine($"  effects: lights={s.Lights.Count} defaultScript=0x{s.DefaultScript:X8} scriptTable=0x{s.DefaultScriptTable:X8}");
        foreach (var cylinder in s.CylSpheres)
            Console.WriteLine($"    collision cylinder: origin={cylinder.LowPoint} radius={cylinder.Radius:0.###} height={cylinder.Height:0.###}");
        foreach (var sphere in s.Spheres)
            Console.WriteLine($"    collision sphere: origin={sphere.Center} radius={sphere.Radius:0.###}");
        foreach (var (key, pf) in s.PlacementFrames.OrderBy(k => k.Key))
        {
            Console.WriteLine($"  placement[{key}] ({(key == 0 ? "Default" : key == 101 ? "Resting" : "?")}):");
            var fr = pf;
            for (var i = 0; i < fr.Count; i++)
                Console.WriteLine($"    frame[{i}] origin=({fr[i].Origin.X:0.###},{fr[i].Origin.Y:0.###},{fr[i].Origin.Z:0.###}) " +
                                  $"quat(w,x,y,z)=({fr[i].Orientation.W:0.###},{fr[i].Orientation.X:0.###},{fr[i].Orientation.Y:0.###},{fr[i].Orientation.Z:0.###})");
        }
        for (var i = 0; i < s.Parts.Count; i++)
        {
            var part = s.Parts[i];
            var scale = i < s.DefaultScale.Count
                ? $"  scale=({s.DefaultScale[i].X:0.##},{s.DefaultScale[i].Y:0.##},{s.DefaultScale[i].Z:0.##})"
                : "";
            Console.WriteLine($"  part[{i}] = 0x{part:X8}{scale}");
            if ((part >> 24) == 0x01 && Dats.Portal.Contains(part))
                InspectGfxObj(part, "    ");
        }
        return 0;
    }


    private static int InspectGfxObj(uint id, string indent)
    {
        var g = Dats.Portal.Get<DatGfxObj>(id);
        // flags/physicsPolys matter when triaging "renders in Mattekar, invisible in retail": the
        // client only draws a GfxObj carrying HasDrawing, and a physics-only body is collision.
        Console.WriteLine($"{indent}GfxObj 0x{id:X8}: flags={g.Flags}  verts={g.VertexArray.Vertices.Count}  polys={g.Polygons.Count}  physicsPolys={g.PhysicsPolygons.Count}  surfaces={g.Surfaces.Count}  sortCenter=({g.SortCenter.X:0.##},{g.SortCenter.Y:0.##},{g.SortCenter.Z:0.##})");
        // A HasDIDDegrade GfxObj defers its draw distances to a 0x11 DegradeInfo. An entry whose
        // MaxDist culls at (or near) zero is how retail authors collision-only geometry that a
        // naive exporter would turn into a visible wall.
        if (g.DidDegrade != 0)
        {
            Console.WriteLine($"{indent}  DIDDegrade = 0x{g.DidDegrade:X8}");
            try
            {
                var deg = Dats.Portal.Get<DatDegradeInfo>(g.DidDegrade);
                for (var i = 0; i < deg.Degrades.Count; i++)
                {
                    var d = deg.Degrades[i];
                    Console.WriteLine($"{indent}    degrade[{i}] id=0x{d.GfxObjId:X8} mode={d.DegradeMode} " +
                                      $"min={d.MinDist} ideal={d.IdealDist} max={d.MaxDist}");
                }
            }
            catch (System.Exception ex) { Console.WriteLine($"{indent}    (degrade unreadable: {ex.GetType().Name})"); }
        }
        for (var i = 0; i < g.Surfaces.Count; i++)
            Console.WriteLine($"{indent}  surface[{i}] = 0x{g.Surfaces[i]:X8}");
        foreach (var (pid, poly) in g.Polygons)
        {
            var posSurf = poly.PosSurface >= 0 && poly.PosSurface < g.Surfaces.Count ? g.Surfaces[poly.PosSurface] : 0u;
            var negSurf = poly.NegSurface >= 0 && poly.NegSurface < g.Surfaces.Count ? g.Surfaces[poly.NegSurface] : 0u;
            Console.WriteLine($"{indent}  poly[{pid}] pts={poly.NumPts} sides={poly.SidesType} stip={poly.Stippling} " +
                $"posSurf=0x{posSurf:X8} negSurf=0x{negSurf:X8} " +
                $"V=[{string.Join(",", poly.VertexIds)}] posUV=[{string.Join(",", poly.PosUVIndices)}] negUV=[{string.Join(",", poly.NegUVIndices)}]");
        }
        return 0;
    }

}
