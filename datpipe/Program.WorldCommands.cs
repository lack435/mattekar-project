using System.Globalization;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class Program
{
    /// <summary>Landblock, terrain, coverage and EnvCell world exports plus the terrain baker's
    /// debug commands. Returns null when the command is not one of them.</summary>
    private static int? WorldExportCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        string outDir = commandLine.OutDir;
        int controlRes = commandLine.ControlRes;
        bool exportShapes = commandLine.ExportShapes;
        bool allBlocks = commandLine.AllBlocks;
        bool emitRuntimeAcsm = commandLine.EmitRuntimeAcsm;
        List<string> rest = commandLine.Rest;
        switch (command)
        {
            case "export-terrain-world":
                Open(datDir, loadCell: true);
                return TerrainWorld.Export(outDir, controlRes);
            case "export-coverage":
                if (rest.Count < 2 && !allBlocks) { Console.Error.WriteLine("usage: datpipe export-coverage <center landblock|cellid> [radius=0] [--out <dir>]  |  export-coverage --all [--out <dir>]"); return 1; }
                Open(datDir, loadCell: true);
                var crad = rest.Count >= 3 && int.TryParse(rest[2], out var cr) ? cr : 0;
                return Coverage.ExportCoverage(allBlocks ? 0 : ParseId(rest[1]), crad, outDir, allBlocks);
            case "export-building-portals":
                if (rest.Count < 2 || (rest[1] == "--words" && rest.Count < 3)) { Console.Error.WriteLine("usage: datpipe export-building-portals <center landblock|cellid> [radius=0] [--out <dir>]  |  export-building-portals --words <file> [--out <dir>]"); return 1; }
                Open(datDir, loadCell: true);
                if (rest[1] == "--words")
                    return BuildingPortals.ExportWords(rest[2], outDir, datDir);
                var portalRadius = rest.Count >= 3 && int.TryParse(rest[2], out var pr) ? pr : 0;
                return BuildingPortals.Export(ParseId(rest[1]), portalRadius, outDir, datDir);
            case "export-building-cells":
                if (rest.Count < 3 || rest[1] != "--words") { Console.Error.WriteLine("usage: datpipe export-building-cells --words <file> [--all-cells] [--out <dir>]"); return 1; }
                Open(datDir, loadCell: true);
                return BuildingCells.ExportWords(rest[2], outDir, allCells: rest.Contains("--all-cells"));
            case "export-landblock":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-landblock <landblock|cellid> [--out <dir>]"); return 1; }
                Open(datDir, loadCell: true);
                return Exporter.ExportLandblock(ParseId(rest[1]), outDir);
            case "export-region":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-region <center landblock|cellid> [radius=2] [--out <dir>]"); return 1; }
                Open(datDir, loadCell: true);
                var radius = rest.Count >= 3 && int.TryParse(rest[2], out var rr) ? rr : 2;
                return Exporter.ExportRegion(ParseId(rest[1]), radius, outDir);
            case "export-objects":
                if (rest.Count < 2 && !allBlocks) { Console.Error.WriteLine("usage: datpipe export-objects <center landblock|cellid> [radius=7] [--out <dir>]  |  export-objects --all [--out <dir>]"); return 1; }
                Open(datDir, loadCell: true);
                var orad = rest.Count >= 3 && int.TryParse(rest[2], out var or) ? or : 7;
                return LandblockObjects.ExportRegion(allBlocks ? 0 : ParseId(rest[1]), orad, outDir, allBlocks);
            case "export-building-footprints":
                Open(datDir, loadCell: true);
                return BuildingFootprints.Export(outDir);
            case "export-map-placements":
                Open(datDir, loadCell: true);
                return MapSourceIdentity.ExportPlacements(outDir);
            case "export-envcells":
                if (rest.Count < 2 && !allBlocks) { Console.Error.WriteLine("usage: datpipe export-envcells <center landblock|cellid> [radius=0] [--out <dir>]  |  export-envcells --all [--out <dir>]"); return 1; }
                Open(datDir, loadCell: true);
                var erad = rest.Count >= 3 && int.TryParse(rest[2], out var er) ? er : 0;
                return EnvCells.ExportRegion(allBlocks ? 0 : ParseId(rest[1]), erad, outDir, allBlocks,
                    exportShapes, emitRuntimeAcsm ? outDir : null);
            case "terrain-tiling":
            {
                Open(datDir, loadCell: true);
                new TerrainBaker().DumpTypeTiling();
                return 0;
            }
            case "road-debug":
            {
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe road-debug <landblock>"); return 1; }
                Open(datDir, loadCell: true);
                var lbw = ParseId(rest[1]) is var pp && pp <= 0xFFFF ? pp : (pp >> 16);
                new TerrainBaker().RoadDebug(lbw);
                return 0;
            }
            case "tex-probe":
            {
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe tex-probe <gid>"); return 1; }
                Open(datDir);
                TerrainBaker.TexProbe(ParseId(rest[1]));
                return 0;
            }
            case "bake-landblock":
            {
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe bake-landblock <landblock|cellid> [cellTex=64] [--out <dir>]"); return 1; }
                Open(datDir, loadCell: true);
                var lbWord = ParseId(rest[1]) is var pid && pid <= 0xFFFF ? pid : (pid >> 16);
                var cellTex = rest.Count >= 3 && int.TryParse(rest[2], out var ct) ? ct : 64;
                var baker = new TerrainBaker(cellTex);
                var p = baker.Bake(lbWord, Path.Combine(outDir, $"land_0x{lbWord:X4}_ground.png"));
                Console.WriteLine($"baked {baker.Size}x{baker.Size} -> {p}");
                return 0;
            }
            case "bake-original-view-terrain":
            {
                bool exactMipBake = rest.Count == 5 && rest[4] == "--legacy-bc1";
                if (rest.Count != 4 && !exactMipBake) throw new ArgumentException(
                    "usage: datpipe bake-original-view-terrain <block> <radius> <retail preference 0..4> [--legacy-bc1] --out <dir>");
                uint block = ParseId(rest[1]);
                int blockRadius = int.Parse(rest[2], CultureInfo.InvariantCulture);
                int preference = int.Parse(rest[3], CultureInfo.InvariantCulture);
                if (block > 0xfefe || (block & 0xff) == 0xff || blockRadius is < 0 or > 254 || preference is < 0 or > 4)
                    throw new ArgumentException("invalid landblock, radius or landscape detail preference");
                using var legacyBc1 = exactMipBake ? new OriginalViewLegacyBc1() : null;
                Open(datDir, loadCell: true);
                int blockX = (int)(block >> 8);
                int blockY = (int)(block & 0xff);
                int minX = Math.Max(0, blockX - blockRadius);
                int minY = Math.Max(0, blockY - blockRadius);
                var blocks = from x in Enumerable.Range(minX, Math.Min(254, blockX + blockRadius) - minX + 1)
                             from y in Enumerable.Range(minY, Math.Min(254, blockY + blockRadius) - minY + 1)
                             select (uint)((x << 8) | y);
                Directory.CreateDirectory(outDir);
                var baker = new TerrainBaker(strictAlpha: true);
                baker.ExportOriginalView(Path.Combine(outDir, "terrain.bin"), blocks, preference, block, blockRadius);
                return RuntimeContentArchive.ExportOriginalViewScenery(outDir, blocks, legacyBc1);
            }
            case "export-runtime-original-view-entities":
            {
                if (rest.Count < 2)
                    throw new ArgumentException(
                        "usage: datpipe export-runtime-original-view-entities <shared archive>... --out <dir>");
                Open(datDir);
                return RuntimeContentArchive.ExportRuntimeOriginalViewEntities(outDir, rest.Skip(1).ToList());
            }
            case "export-runtime-original-view-scenery":
            {
                if (rest.Count < 2)
                    throw new ArgumentException(
                        "usage: datpipe export-runtime-original-view-scenery <shared archive>... --out <dir>");
                Open(datDir, loadCell: true);
                return RuntimeContentArchive.ExportRuntimeOriginalViewScenery(outDir, rest.Skip(1).ToList());
            }
            case "export-original-view-entities":
            {
                Open(datDir);
                return RuntimeContentArchive.ExportOriginalViewEntities(outDir, rest.Skip(1).Select(ParseId));
            }
            default:
                return null;
        }
    }


    /// <summary>Water and biome source/production exports. Returns null when the command is not one
    /// of them.</summary>
    private static int? BiomeAndWaterCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        string outDir = commandLine.OutDir;
        bool allBlocks = commandLine.AllBlocks;
        List<string> rest = commandLine.Rest;
        switch (command)
        {
            case "export-water-source-inventory":
                Open(datDir, loadCell: true);
                return WaterSourceInventory.Export(outDir);
            case "export-water-reconstruction-source":
                Open(datDir, loadCell: true);
                return WaterReconstructionSource.Export(outDir);
            case "export-scenery-audit":
                Open(datDir, loadCell: true);
                return SceneryAudit.Export(outDir);
            case "export-biome-production-source":
                Open(datDir, loadCell: true);
                return BiomeProductionSource.Export(
                    outDir, allBlocks
                        ? BiomeProductionSource.RegionalTargets(0x0000, 255)
                        : rest.Count >= 3
                            ? BiomeProductionSource.RegionalTargets(
                                ParseId(rest[1]), int.Parse(rest[2]))
                            : null);
            case "export-biome-scenery-footprints":
                Open(datDir, loadCell: true);
                return BiomeSceneryFootprints.Export(
                    outDir, rest.Count >= 3
                        ? BiomeProductionSource.RegionalTargets(
                            ParseId(rest[1]), int.Parse(rest[2]))
                        : null,
                    wholeWorld: allBlocks);
            case "export-biome-retail-clearance-evidence":
                Open(datDir, loadCell: true);
                return BiomeRetailClearanceEvidence.Export(outDir);
            default:
                return null;
        }
    }


    /// <summary>Read-only EnvCell audits. Returns null when the command is not one of them.</summary>
    private static int? EnvCellAuditCommand(
        string command, List<string> rest, string datDir, bool allBlocks)
    {
        switch (command)
        {
            case "envcell-slot-audit":
                // Decides the per-shape envcell mesh design (import perf): can runtime surface
                // overrides key off the canonical variant's slot ids, or do variants distinguish
                // surface indices the canonical bake merges into one slot?
                Open(datDir, loadCell: true);
                return EnvCells.SlotAudit();
            case "envcell-dedupe-audit":
                // Reports what SharedFaceDedupe would drop, writing nothing.
                if (rest.Count < 2 && !allBlocks)
                {
                    Console.Error.WriteLine("usage: datpipe envcell-dedupe-audit <landblock word|cellid>"
                                            + "  |  envcell-dedupe-audit --all");
                    return 1;
                }
                Open(datDir, loadCell: true);
                return SharedFaceDedupe.Audit(allBlocks ? 0 : ParseId(rest[1]), allBlocks);
            default:
                return null;
        }
    }

}
