using System.Globalization;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class Program
{
    /// <summary>The inventory, cursor and pre-world lore self-tests. Returns null when the command
    /// is not one of them.</summary>
    private static int? InventorySelfTestCommand(string command, CommandLine commandLine)
    {
        string cursorCatalogPath = commandLine.CursorCatalogPath;
        switch (command)
        {
            case "character-presentation-inventory-self-test":
                return CharacterPresentationInventory.SelfTest();
            case "water-source-inventory-self-test":
                return WaterSourceInventory.SelfTest();
            case "water-reconstruction-source-self-test":
                return WaterReconstructionSource.SelfTest();
            case "biome-production-source-self-test":
                return BiomeProductionSource.SelfTest();
            case "biome-scenery-footprint-self-test":
                return BiomeSceneryFootprints.SelfTest();
            case "biome-retail-clearance-evidence-self-test":
                return BiomeRetailClearanceEvidence.SelfTest();
            case "cursor-self-test":
                return Cursors.SelfTest(cursorCatalogPath);
            case "preworld-lore-self-test":
                return PreWorldArt.LoreSelfTest() | PreWorldArt.AppearanceSelfTest();
            default:
                return null;
        }
    }

    /// <summary>Pre-world probes and the string-table/layout/chargen dumps. Returns null when
    /// the command is not one of them.</summary>
    private static int? PreWorldCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        int limit = commandLine.Limit;
        List<string> rest = commandLine.Rest;
        switch (command)
        {
            case "preworld-probe":
                Open(datDir);
                return PreWorldArt.Probe();
            case "dump-string-table":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe dump-string-table <0x23.. id> [--limit <n>]"); return 1; }
                Open(datDir);
                return PreWorldArt.DumpStringTable(ParseId(rest[1]), limit);
            case "find-string":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe find-string <text>"); return 1; }
                Open(datDir);
                return PreWorldArt.FindString(rest[1]);
            case "dump-chargen":
                Open(datDir);
                return PreWorldArt.DumpCharGen();
            case "list-layouts":
                Open(datDir);
                return PreWorldArt.ListLayouts();
            case "dump-layout":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe dump-layout <0x21.. id>"); return 1; }
                Open(datDir);
                return PreWorldArt.DumpLayout(ParseId(rest[1]));
            default:
                return null;
        }
    }

    /// <summary>Material, marker, palette, motion-hook and script probes. Returns null when the
    /// command is not one of them.</summary>
    private static int? ProbeCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        string outDir = commandLine.OutDir;
        List<string> rest = commandLine.Rest;
        switch (command)
        {
            case "find-markers":
            {
                // Setups built entirely from the dedicated solid-colour marker textures AC hides.
                // Default = the red/green pair setup 0x02000C39 uses; override with a comma-list.
                Open(datDir);
                var texes = rest.Count >= 2
                    ? rest[1].Split(',', StringSplitOptions.RemoveEmptyEntries).Select(ParseId).ToHashSet()
                    : new HashSet<uint> { 0x060038EAu, 0x060038EBu };
                return MaterialProbe.FindMarkers(texes);
            }
            case "probe-highres":
                Open(datDir);
                return MaterialProbe.ProbeHighres();
            case "texture-velocity-census":
                Open(datDir);
                return TextureVelocityCensus.Run();
            case "dump-script":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe dump-script <0x33 id>"); return 1; }
                Open(datDir);
                return Particles.DumpScript(ParseId(rest[1]));
            case "inspect-palette":
            {
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe inspect-palette <0x04 palette | 0x0F set> [+sub <0x04 id> <offset> <numColors>]"); return 1; }
                Open(datDir);
                return Palettes.Inspect(rest.Skip(1).ToList());
            }
            case "item-palette":
                Open(datDir);
                return ItemPalettes.Compose(rest.Skip(1).ToList());
            case "item-palette-templates":
                Open(datDir);
                return ItemPalettes.ListTemplates(rest.Skip(1).ToList());
            case "item-palette-shades":
                Open(datDir);
                return ItemPalettes.ListShades(rest.Skip(1).ToList());
            case "item-texture-changes":
                Open(datDir);
                return ItemPalettes.ListTextureChanges(rest.Skip(1).ToList());
            case "item-palette-ranges":
                Open(datDir);
                return ItemPaletteRanges.List(rest.Skip(1).ToList());
            case "setup-frames":
                Open(datDir);
                return SetupFrames.Print(rest.Skip(1).ToList());
            case "probe-motion-hooks":
            {
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe probe-motion-hooks <setup|motiontable|anim|script id>"); return 1; }
                Open(datDir);
                return MotionHookProbe.Run(ParseId(rest[1]));
            }
            case "probe-part-detach":
                Open(datDir);
                return PartDetachProbe.Run(rest.Count >= 2 ? ParseId(rest[1]) : null, Path.Combine("re", "tools", "data", "setup_motiontable.world.json"));
            case "dat-reader-self-test":
                return Dat.DatReaderSelfTest.Run();
            case "probe-materials":
            {
                // probe-materials                -> read out/landblock_objects.json's models
                // probe-materials <id,id,...>    -> probe an explicit comma list of model ids
                Open(datDir);
                if (rest.Count >= 2 && rest[1].Contains(','))
                    return MaterialProbe.Run(rest[1].Split(',').Select(ParseId), "explicit ids");
                if (rest.Count >= 2)
                    return MaterialProbe.Detail(ParseId(rest[1]));
                return MaterialProbe.RunFromManifest(Path.Combine(outDir, "landblock_objects.json"));
            }
            default:
                return null;
        }
    }


    /// <summary>Dispatch the DAT-independent self-test commands (no retail files required; CI runs
    /// these on every push). Returns null when the command is not one of them, so Main's handler
    /// chain moves on to the export/inspect handlers.</summary>
    private static int? DatIndependentSelfTest(string command, string outDir)
    {
        switch (command)
        {
            case "weather-self-test": return WeatherProfiles.SelfTest();
            case "sound-self-test": return Sounds.SelfTest();
            case "ambient-self-test": return AmbientProfiles.SelfTest();
            case "title-catalog-self-test": return TitleCatalog.SelfTest();
            case "surface-response-self-test": return SurfaceResponse.SelfTest();
            case "coverage-self-test": return Coverage.SelfTest();
            case "geometry-self-test": return Exporter.GeometrySelfTest() | TerrainCellIntersectionTests.Run() | LandblockObjectCells.SelfTest() | EnvCellArchesTests.Run() | EnvCellTunnelsTests.Run() | EnvCellPortalsTests.Run() | EnvCellPatchesTests.Run() | RoomsBuildingsShowTests.Run() | SceneryGen.FrameSelfTest() | LandSplit.SelfTest() | TerrainBaker.MergeSelfTest() | BuildingFootprintsTests.Run();
            case "degrade-visibility-self-test": return DegradeVisibility.SelfTest();
            case "shared-face-dedupe-self-test": return SharedFaceDedupe.SelfTest();
            case "particle-facing-self-test": return Particles.FacingSelfTest();
            case "particle-program-self-test": return Particles.ProgramSelfTest();
            case "item-palette-self-test": return ItemPalettes.SelfTest() | ItemPaletteRanges.SelfTest();
            case "retexture-self-test": return Exporter.RetextureSelfTest();
            case "runtime-content-archive-self-test": return RuntimeContentArchive.SelfTest(outDir) | RestoredTextureRecipesTests.Run(outDir) | FileReplaceTests.Run();
            case "player-setup-seed-self-test": return Exporter.PlayerSetupSeedSelfTest() | Exporter.PartSiblingSelfTest();
            case "runtime-terrain-array-self-test": return RuntimeTerrainArray.SelfTest();
            default: return null;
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
