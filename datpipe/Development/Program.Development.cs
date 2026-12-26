namespace DatPipe;

internal static partial class Program
{
    static partial void DispatchDevelopmentCommand(string command, CommandLine commandLine, ref int? exit)
    {
        exit = StatsAndInspectCommand(command, commandLine)
            ?? DatIndependentSelfTest(command, commandLine.OutDir)
            ?? EnvCellAuditCommand(command, commandLine.Rest, commandLine.DatDir, commandLine.AllBlocks)
            ?? InventorySelfTestCommand(command, commandLine)
            ?? PreWorldCommand(command, commandLine)
            ?? ProbeCommand(command, commandLine)
            ?? AuthoringExportCommand(command, commandLine)
            ?? DiagnosticExportCommand(command, commandLine);
    }

    private static int? AuthoringExportCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        string outDir = commandLine.OutDir;
        switch (command)
        {
            case "export-character-icons":
                Open(datDir);
                return CharacterIconsExport.Export(outDir);
            case "export-spell-icons":
                Open(datDir);
                return SpellIcons.Export(outDir);
            case "export-spell-table":
                Open(datDir);
                return SpellTableExport.Export(outDir);
            case "export-clothing-icons":
                Open(datDir);
                return ClothingIconsExport.Export(outDir);
            case "export-clothing-tables":
                Open(datDir);
                return ClothingTablesExport.Export(outDir);
            case "export-item-icons":
                Open(datDir);
                return ItemIcons.Export(outDir);
            case "export-motion-particles":
                Open(datDir);
                return MotionParticles.Export(outDir);
            default:
                return null;
        }
    }

    private static int? DiagnosticExportCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        string outDir = commandLine.OutDir;
        int limit = commandLine.Limit;
        List<string> rest = commandLine.Rest;
        switch (command)
        {
            case "export-water-source-inventory":
                Open(datDir, loadCell: true);
                return WaterSourceInventory.Export(outDir);
            case "export-scenery-audit":
                Open(datDir, loadCell: true);
                return SceneryAudit.Export(outDir);
            case "export-biome-retail-clearance-evidence":
                Open(datDir, loadCell: true);
                return BiomeRetailClearanceEvidence.Export(outDir);
            case "export-runtime-texture-quality-samples":
                Open(datDir);
                return RuntimeTextureQualitySamples.Export(outDir, limit);
            case "restored-part-self-test":
                return RuntimeContentArchive.RestoredPartSelfTest();
            case "restored-part-census":
                Open(datDir);
                return RuntimeContentArchive.RestoredPartCensus(rest.Skip(1).Select(ParseId).ToArray());
            case "export-restored-texture-preview": Open(datDir); return RestoredTexturePreview.Export(outDir);
            default:
                return null;
        }
    }

    static partial void WriteDevelopmentUsage() => Console.Error.WriteLine(
        """

        Development commands:
          datpipe [--dat <dir>] export-character-icons [--out <dir>]  write character_icons.json (skills, attributes and vitals)
          datpipe [--dat <dir>] stats               histogram of client_portal.dat by data type
          datpipe [--dat <dir>] inspect <id>        dump a Setup (0x02..) or GfxObj (0x01..)
          datpipe [--dat <dir>] export-spell-icons [--out <dir>]   export unique retail SpellTable icon textures + spell_icons.json
          datpipe [--dat <dir>] export-spell-table [--out <dir>]   write spell_table.json (name, category, power, duration, effects; local, never committed)
          datpipe [--dat <dir>] export-motion-particles [--out <dir>]  write motion_particles_v1.json (motions playing particle-hook animations; local, never committed)
          datpipe [--dat <dir>] export-clothing-icons [--out <dir>]   write clothing_icons.json (each ClothingTable's icon per palette template; local, never committed)
          datpipe [--dat <dir>] export-clothing-tables [--out <dir>]  write clothing_tables.json (every ClothingTable's part swaps per Setup with the GfxObj the client draws, and the CharGen bodies; local, never committed)
          datpipe [--dat <dir>] item-palette-ranges <0x10 table> <0x02 setup>  print the texel count per palette index of each surface a table's swapped parts draw, and its palette templates' sub-palette ranges (JSON)
          datpipe [--dat <dir>] item-palette-shades <0x10 table> <offset> <count>  print the colours each palette template can hold in one palette range (JSON)
          datpipe [--dat <dir>] setup-frames <0x02 setup>  print each part's GfxObj and canonical-frame origin in Unreal cm, the rig's part joints (JSON; the garment fit report)
          datpipe [--dat <dir>] export-item-icons [--out <dir>]    export retail item icon layer textures + item_icons.json
          datpipe cursor-self-test [--cursor-catalog <fixture>]    validate the DAT-independent cursor fixture and scaling invariants
          datpipe sound-self-test                                 run DAT-independent Wave decode/export fixtures
          datpipe ambient-self-test                               run DAT-independent ambient/interface manifest fixtures
          datpipe preworld-lore-self-test                          run DAT-independent lore and appearance-colour fixtures
          datpipe [--dat <dir>] preworld-probe                     survey the language dat's records and string tables
          datpipe [--dat <dir>] dump-chargen                       dump CharGen start areas, heritage groups, templates, and their icon ids
          datpipe [--dat <dir>] list-layouts                       list the language dat's UI layouts with their client enum names
          datpipe [--dat <dir>] dump-layout <0x21.. id>            dump one UI layout's elements with image ids and resolved strings
          datpipe [--dat <dir>] dump-string-table <0x23.. id> [--limit <n>]   dump a string table's rows
          datpipe [--dat <dir>] find-string <text>                 locate a string in the language dat by content
          datpipe [--dat <dir>] terrain-stats                                     count land landblocks + world extent (scopes the full-world terrain export)
          datpipe [--dat <dir>] envcell-stats                                     count dungeon/interior EnvCells + unique Environments (scopes the dungeon import, ADR 0003 P3)
          datpipe [--dat <dir>] export-water-source-inventory [--out <dir>]   emit ADR 0031 P0-A direct-DAT exterior and EnvCell water-source inventory
          datpipe [--dat <dir>] export-scenery-audit [--out <dir>]   emit the per-model outdoor placement/terrain/bounds/surface source for tools/world_art/audit_unreplaced_scenery.py (issue #1578)
          datpipe [--dat <dir>] export-biome-retail-clearance-evidence [--out <dir>]   emit ADR 0030 current-tree retail clearance source-evidence report
          datpipe character-presentation-inventory-self-test               validate ADR 0032 source-identity canonicalization without retail DATs
          datpipe water-source-inventory-self-test                          validate ADR 0031 source-identity canonicalization without retail DATs
          datpipe water-reconstruction-source-self-test                     validate ADR 0031 P1 ACWS layout and source-water coverage partition
          datpipe biome-production-source-self-test                         validate ADR 0030 P1A ACBS layout and triangle projection fixtures
          datpipe biome-scenery-footprint-self-test                         validate ADR 0030 conservative SceneryGen footprint projection fixtures
          datpipe biome-retail-clearance-evidence-self-test                 validate ADR 0030 source-category and cross-block clearance fixtures
          datpipe weather-self-test                            run DAT-independent weather classification fixtures
          datpipe surface-response-self-test                   run DAT-independent response-class fixtures
          datpipe coverage-self-test                           run DAT-independent roof-coverage layer fixtures
          datpipe geometry-self-test                           run DAT-independent polygon-side export fixtures
          datpipe particle-facing-self-test                    run DAT-independent particle facing/degrade export fixtures
          datpipe runtime-content-archive-self-test [--out <dir>]   write a deterministic editorless-content archive fixture
          datpipe [--dat <dir>] export-runtime-texture-quality-samples [--limit <n>] [--out <dir>]   write a deterministic stratified ACTX/source bundle for independent fidelity scoring
          datpipe runtime-terrain-array-self-test               validate the Restored terrain recipe and ACTA v2 layout without retail DATs
          datpipe [--dat <dir>] restored-part-census              count the (Setup, part, DatGfxObj) targets the part export covers
          datpipe restored-part-self-test                       validate the Restored part recipe without retail DATs
        """);
}
