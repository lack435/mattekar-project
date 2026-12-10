using System.Globalization;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// datpipe -- inspector/exporter for the Asheron's Call .dat files (Phase 5).
/// Reads the user's own client_*.dat with its own DAT reader (DatPipe.Dat) and
/// exports models/textures + a setup_id -> UE asset manifest.
/// </summary>
internal static partial class Program
{
    // The retail install ships the .dat files here by default; override with --dat.
    private const string DefaultDatDir = @"C:\Turbine\Asheron's Call";


    private static int Main(string[] args)
    {
        // The DAT reader decodes Windows-1252 strings; register legacy code pages.
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

        CommandLine commandLine = ParseCommandLine(args);
        DatOverlayDir = commandLine.DatOverlayDir;
        List<string> rest = commandLine.Rest;
        if (rest.Count == 0) { Usage(); return 1; }

        try
        {
            // Each handler owns a disjoint set of command names and returns null for any other,
            // so the chain order is not load-bearing.
            string command = rest[0];
            int? exit = StatsAndInspectCommand(command, commandLine)
                ?? WorldExportCommand(command, commandLine)
                ?? ModelExportCommand(command, commandLine)
                ?? CatalogExportCommand(command, commandLine)
                ?? BiomeAndWaterCommand(command, commandLine)
                ?? DatIndependentSelfTest(command, commandLine.OutDir)
                ?? EnvCellAuditCommand(command, rest, commandLine.DatDir, commandLine.AllBlocks)
                ?? RuntimeContentCommand(command, commandLine)
                ?? RuntimeArtCorpusCommand(command, commandLine.DatDir, commandLine.OutDir)
                ?? InventorySelfTestCommand(command, commandLine)
                ?? PreWorldCommand(command, commandLine)
                ?? ProbeCommand(command, commandLine);
            if (exit is int handled)
            {
                return handled;
            }
            Console.Error.WriteLine($"unknown command '{rest[0]}'");
            Usage();
            return 1;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"error: {ex.Message}");
            return 2;
        }
    }

    /// <summary>The parsed command line: the global --option values plus the positional words
    /// (Rest[0] is the command).</summary>
    private sealed class CommandLine
    {
        public string DatDir = DefaultDatDir;
        public string? DatOverlayDir;   // --dat-overlay: a server's DAT overlay folder (#7539)
        public string OutDir = "out";
        public int Limit = 0;
        public uint Stance = 0x3D;
        public uint MotionTable = 0;
        public int ControlRes = 128;   // export-terrain-world: per-landblock control texels/side (multiple of 8)
        public uint[] Motions = Array.Empty<uint>();
        public bool MotionsExplicit = false;
        public bool DryRun = false;
        public bool ExportShapes = true; // export-envcells: --no-shapes regenerates only the .bin (unchanged meshes skipped)
        public bool AllBlocks = false;   // export-objects/export-envcells: whole 255x255 world, .bin only
        public bool EmitRuntimeAcsm = false; // export-envcells: also emit runtime-envcell-shapes.accontent (ADR 0033 P3)
        public string MapPath = "";
        public string CursorCatalogPath = Path.Combine("tools", "product_data", "cursor-catalog-v1.json");
        public readonly List<string> Rest = new();
    }

    /// <summary>Parse "--dat <dir>", "--out <dir>", "--limit <n>" and the other global options out
    /// of the arg list; every other word lands in Rest.</summary>
    private static CommandLine ParseCommandLine(string[] args)
    {
        var commandLine = new CommandLine();
        for (var i = 0; i < args.Length; i++)
        {
            if (args[i] == "--dat" && i + 1 < args.Length) commandLine.DatDir = args[++i];
            else if (args[i] == "--dat-overlay" && i + 1 < args.Length) commandLine.DatOverlayDir = args[++i];
            else if (args[i] == "--out" && i + 1 < args.Length) commandLine.OutDir = args[++i];
            else if (args[i] == "--limit" && i + 1 < args.Length) commandLine.Limit = int.Parse(args[++i]);
            else if (args[i] == "--workers" && i + 1 < args.Length)
                ParallelExport.Workers = Math.Max(1, int.Parse(args[++i]));
            else if (args[i] == "--control-res" && i + 1 < args.Length) commandLine.ControlRes = int.Parse(args[++i]);
            else if (args[i] == "--stance" && i + 1 < args.Length) commandLine.Stance = ParseId(args[++i]);
            else if (args[i] == "--motion" && i + 1 < args.Length)
            {
                commandLine.Motions = new[] { ParseId(args[++i]) };
                commandLine.MotionsExplicit = true;
            }
            else if (args[i] == "--motions" && i + 1 < args.Length)
            {
                commandLine.Motions = args[++i].Split(',', StringSplitOptions.RemoveEmptyEntries).Select(ParseId).ToArray();
                commandLine.MotionsExplicit = true;
            }
            else if (args[i] == "--motiontable" && i + 1 < args.Length) commandLine.MotionTable = ParseId(args[++i]);
            else if (args[i] == "--map" && i + 1 < args.Length) commandLine.MapPath = args[++i];
            else if (args[i] == "--cursor-catalog" && i + 1 < args.Length) commandLine.CursorCatalogPath = args[++i];
            else if (args[i] == "--all") commandLine.AllBlocks = true;
            else if (args[i] == "--dry-run") commandLine.DryRun = true;
            else if (args[i] == "--no-shapes") commandLine.ExportShapes = false;
            else if (args[i] == "--runtime-acsm") commandLine.EmitRuntimeAcsm = true;
            else commandLine.Rest.Add(args[i]);
        }
        return commandLine;
    }

    /// <summary>The --dat-overlay folder every DAT this run opens is read through, or null.</summary>
    private static string? DatOverlayDir;

    private static void Open(string datDir, bool loadCell = false)
    {
        if (!Directory.Exists(datDir))
            throw new DirectoryNotFoundException($"DAT directory not found: {datDir} (pass --dat <dir>)");
        // loadCell defaults false (models/textures live in client_portal.dat); terrain export sets it
        // true to open client_cell_1.dat. The DATs open on first read (Dats); check the required
        // files exist up front so a wrong folder fails here, not mid-export.
        if (DatOverlayDir is not null && !Directory.Exists(DatOverlayDir))
            throw new DirectoryNotFoundException($"DAT overlay directory not found: {DatOverlayDir}");
        Dat.Dats.Open(datDir, loadCell, DatOverlayDir);
        if (!File.Exists(Path.Combine(datDir, "client_portal.dat")))
            throw new InvalidOperationException($"could not open client_portal.dat in {datDir}");
        if (loadCell && !File.Exists(Path.Combine(datDir, "client_cell_1.dat")))
            throw new InvalidOperationException($"could not open client_cell_1.dat in {datDir}");
    }

    internal static uint ParseId(string s) =>
        s.StartsWith("0x", StringComparison.OrdinalIgnoreCase)
            ? uint.Parse(s.AsSpan(2), NumberStyles.HexNumber)
            : uint.Parse(s, CultureInfo.InvariantCulture);

    private static void Usage() => Console.Error.WriteLine(
        """
        datpipe -- AC DAT inspector/exporter (Phase 5)

        --workers <n> caps the threads the parallel corpus exporters use (default: all logical
        processors; 1 runs them serially).
        --dat-overlay <dir> reads the DATs through a server's DAT overlay folder: the records the native
        client received from a DAT-patching server replace, add to or purge the DATs' own.

        usage:
          datpipe [--dat <dir>] stats               histogram of client_portal.dat by data type
          datpipe [--dat <dir>] inspect <id>        dump a Setup (0x02..) or GfxObj (0x01..)
          datpipe [--dat <dir>] export <id> [--retexture 0x05..=0x05..,...] [--out <dir>]   export a Setup/GfxObj to glTF + textures (retextured: a material, #4293)
          datpipe [--dat <dir>] export-all [--limit <n>] [--out <dir>]   export all Setups + write manifest.json
          datpipe [--dat <dir>] export-spell-icons [--out <dir>]   export unique retail SpellTable icon textures + spell_icons.json
          datpipe [--dat <dir>] export-spell-table [--out <dir>]   write spell_table.json (name, category, power, duration, effects; local, never committed)
          datpipe [--dat <dir>] export-motion-particles [--out <dir>]  write motion_particles_v1.json (motions playing particle-hook animations; local, never committed)
          datpipe [--dat <dir>] export-clothing-icons [--out <dir>]   write clothing_icons.json (each ClothingTable's icon per palette template; local, never committed)
          datpipe [--dat <dir>] export-character-icons [--out <dir>]  write character_icons.json (the skill, attribute and vital icons; local, never committed)
          datpipe [--dat <dir>] export-clothing-tables [--out <dir>]  write clothing_tables.json (every ClothingTable's part swaps per Setup with the GfxObj the client draws, and the CharGen bodies; local, never committed)
          datpipe [--dat <dir>] item-palette-ranges <0x10 table> <0x02 setup>  print the texel count per palette index of each surface a table's swapped parts draw, and its palette templates' sub-palette ranges (JSON)
          datpipe [--dat <dir>] setup-frames <0x02 setup>  print each part's GfxObj and canonical-frame origin in Unreal cm, the rig's part joints (JSON; the garment fit report)
          datpipe [--dat <dir>] export-spell-effects [--out <dir>]   write spell_effects.json (timed spells for estimated effects on nameplates; runtime Local set)
            datpipe [--dat <dir>] export-item-icons [--out <dir>]    export retail item icon layer textures + item_icons.json
            datpipe [--dat <dir>] export-cursors [--cursor-catalog <fixture>] [--out <dir>]   export ADR 0023 cursor sources, deterministic DPI/size variants, and cursor_catalog.json
            datpipe cursor-self-test [--cursor-catalog <fixture>]    validate the DAT-independent cursor fixture and scaling invariants
            datpipe [--dat <dir>] export-preworld-art [--out <dir>]  export the ADR 0020 character-creation presentation set (map + markers, heritage/profession illustrations, page taxonomy, lore) + preworld_art.json; needs client_local_English.dat in --dat
            datpipe [--dat <dir>] export-sounds [--out <dir>]        export all ADR 0025 Wave records and sound_manifest.json
            datpipe [--dat <dir>] export-sound-tables [--out <dir>]  export all retail SoundTables and candidates
            datpipe [--dat <dir>] export-ambient [--out <dir>]       export ADR 0025 ambient profiles and P4 coverage manifests
            datpipe sound-self-test                                 run DAT-independent Wave decode/export fixtures
            datpipe ambient-self-test                               run DAT-independent ambient/interface manifest fixtures
          datpipe preworld-lore-self-test                          run DAT-independent lore and appearance-colour fixtures
          datpipe [--dat <dir>] preworld-probe                     survey the language dat's records and string tables
          datpipe [--dat <dir>] dump-chargen                       dump CharGen start areas, heritage groups, templates, and their icon ids
          datpipe [--dat <dir>] list-layouts                       list the language dat's UI layouts with their client enum names
          datpipe [--dat <dir>] dump-layout <0x21.. id>            dump one UI layout's elements with image ids and resolved strings
          datpipe [--dat <dir>] dump-string-table <0x23.. id> [--limit <n>]   dump a string table's rows
          datpipe [--dat <dir>] find-string <text>                 locate a string in the language dat by content
          datpipe [--dat <dir>] export-landblock <id> [--out <dir>]   export a landblock's terrain heightmesh (needs the client closed)
            datpipe [--dat <dir>] terrain-stats                                     count land landblocks + world extent (scopes the full-world terrain export)
              datpipe [--dat <dir>] check-setup-dats                                  check the installed DAT directories and count missing outdoor landblocks
            datpipe [--dat <dir>] map-source-identity                               compute ADR 0026 compatibility identity directly from retail records without exports
            datpipe [--dat <dir>] world-source-identity                             print the portal-cell-language iteration tuple
            datpipe [--dat <dir>] map-terrain-identity                              print the normalized map terrain and control digests
            datpipe [--dat <dir>] export-map-placements [--out <dir>]              write the map's static placement records
          datpipe [--dat <dir>] envcell-stats                                     count dungeon/interior EnvCells + unique Environments (scopes the dungeon import, ADR 0003 P3)
          datpipe [--dat <dir>] export-terrain-world [--control-res N=128] [--out <dir>]  emit full-world terrain + per-landblock control blobs the UE runtime streams (ADR 0003)
          datpipe [--dat <dir>] bake-original-view-terrain <block> <radius> <retail preference 0..4> [--legacy-bc1] --out <dir>  bake local Original View comparison tiles
          datpipe [--dat <dir>] export-original-view-sky [--out <dir>]  write the Original View sky meshes and textures into runtime-original-view-sky.accontent (issue #5668)
          datpipe [--dat <dir>] export-runtime-original-view-entities <shared archive>... [--out <dir>]  write the Original View entity meshes, textures and metadata the shared archives lack into runtime-original-view-entities.accontent (issue #5680)
          datpipe [--dat <dir>] export-runtime-original-view-scenery <shared archive>... [--out <dir>]  write the world's Original View scenery, placed and building model data the shared archives lack into runtime-original-view-scenery.accontent (issue #5680)
          datpipe [--dat <dir>] export-weather [--out <dir>]   emit semantic global weather profiles + local terrain climates (ADR 0015)
          datpipe [--dat <dir>] export-sky-objects [--out <dir>]   enumerate the RegionDesc celestial cast (sun, moons, stars) + sky-time replacements (issue #1437)
          datpipe [--dat <dir>] export-character-definitions [--out <dir>]   emit ADR 0018 static names, formulas, augmentations, and level thresholds
          datpipe [--dat <dir>] export-title-catalog [--out <dir>]   emit ADR 0036 retail-native title ids and localized names
          datpipe [--dat <dir>] export-character-presentation-inventory [--out <dir>]   emit ADR 0032 P0 direct-DAT Setup/Animation/MotionTable/PhysicsScript source inventory
          datpipe [--dat <dir>] export-water-source-inventory [--out <dir>]   emit ADR 0031 P0-A direct-DAT exterior and EnvCell water-source inventory
          datpipe [--dat <dir>] export-water-reconstruction-source [--out <dir>]   emit ADR 0031 P1 source-bound terrain/control stream for the offline reconstruction producer
          datpipe [--dat <dir>] export-scenery-audit [--out <dir>]   emit the per-model outdoor placement/terrain/bounds/surface source for tools/world_art/audit_unreplaced_scenery.py (issue #1578)
          datpipe [--dat <dir>] export-biome-production-source [<region-origin> <side> | --all] [--out <dir>]   emit ADR 0030 source-bound terrain, footprint, and model-bound proof rings; optional square region (side <= 255) or the whole world
          datpipe [--dat <dir>] export-biome-scenery-footprints [<region-origin> <side> | --all] [--out <dir>]   emit the ADR 0030 per-landblock scene/scenery footprint masks (ACBF, fail-closed per target); optional square region or the whole 255x255 world
          datpipe [--dat <dir>] export-biome-retail-clearance-evidence [--out <dir>]   emit ADR 0030 current-tree retail clearance source-evidence report
          datpipe [--dat <dir>] export-character-presentation-source-catalog [--out <dir>]   emit exact ADR 0032 source record ids for import-coverage comparison
          datpipe [--dat <dir>] export-character-presentation-runtime-inventory [--out <dir>]   emit ADR 0032 direct-DAT geometry, bone, vertex, influence, section, and draw-call maxima
          datpipe character-presentation-inventory-self-test               validate ADR 0032 source-identity canonicalization without retail DATs
          datpipe water-source-inventory-self-test                          validate ADR 0031 source-identity canonicalization without retail DATs
          datpipe water-reconstruction-source-self-test                     validate ADR 0031 P1 ACWS layout and source-water coverage partition
          datpipe biome-production-source-self-test                         validate ADR 0030 P1A ACBS layout and triangle projection fixtures
          datpipe biome-scenery-footprint-self-test                         validate ADR 0030 conservative SceneryGen footprint projection fixtures
          datpipe biome-retail-clearance-evidence-self-test                 validate ADR 0030 source-category and cross-block clearance fixtures
          datpipe weather-self-test                            run DAT-independent weather classification fixtures
          datpipe [--dat <dir>] export-surface-response [--out <dir>]   emit Surface DID weather response classes (ADR 0016)
          datpipe surface-response-self-test                   run DAT-independent response-class fixtures
          datpipe coverage-self-test                           run DAT-independent roof-coverage layer fixtures
          datpipe geometry-self-test                           run DAT-independent polygon-side export fixtures
          datpipe particle-facing-self-test                    run DAT-independent particle facing/degrade export fixtures
          datpipe runtime-content-archive-self-test [--out <dir>]   write a deterministic editorless-content archive fixture
          datpipe [--dat <dir>] export-runtime-texture <id> [--out <dir>]   write one real DAT texture as an editorless ACTX archive
          datpipe [--dat <dir>] export-runtime-texture-corpus [--limit <n>] [--out <dir>]   write and measure the ACTX v2 texture corpus
          datpipe [--dat <dir>] export-runtime-texture-quality-samples [--limit <n>] [--out <dir>]   write a deterministic stratified ACTX/source bundle for independent fidelity scoring
          datpipe [--dat <dir>] export-runtime-spell-icons [--out <dir>]   write the SpellTable-referenced 0x06 icon DIDs as standalone ACTX records into runtime-spell-icons.accontent (ADR 0033 P3 Interface Art)
          datpipe [--dat <dir>] export-runtime-item-icons [--out <dir>]   write the full 0x06 item-icon namespace (default-white key baked in) as standalone ACTX records into runtime-item-icons.accontent (ADR 0033 P3 Interface Art)
          datpipe [--dat <dir>] export-runtime-preworld-art [--out <dir>]   write the bounded pre-world texture DID set (heritage/profession/gender/map art) as standalone ACTX records into runtime-preworld-art.accontent (ADR 0033 P3 Interface Art)
          datpipe [--dat <dir>] export-runtime-celestial-art [--out <dir>]   write the RegionDesc celestial GfxObj disc textures (sun/moons, keyed by gfx_id) into runtime-celestial-art.accontent (issue #1437)
          datpipe [--dat <dir>] export-runtime-cursors [--cursor-catalog <fixture>] [--out <dir>]   write the 272 pre-scaled ADR 0023 cursor variants as uncompressed BGRA8 ACTX records into runtime-cursors.accontent + runtime-cursors.json (ADR 0033 P3 Interface Art, cursors slice)
          datpipe [--dat <dir>] export-runtime-static-mesh <id> [--out <dir>]   write one real DAT model as an editorless ACSM archive
          datpipe [--dat <dir>] export-runtime-static-mesh-corpus [--out <dir>]   write every renderable GfxObj into one deterministic ACSM corpus archive
          datpipe [--dat <dir>] export-runtime-particle-meshes [--out <dir>]   write every particle GfxObj mesh + ACMB/ACTX closure into runtime-particle-meshes.accontent
            datpipe [--dat <dir>] export-runtime-bound-static-mesh <id> [--out <dir>]   write one ACSM plus real ACMB surface bindings and ACTX dependencies
            datpipe [--dat <dir>] export-runtime-bound-static-mesh-corpus [--limit <n>] [--out <dir>]   write every renderable 0x02 Setup (composed from parts) + shared ACMB/ACTX closure into runtime-bound-mesh-corpus.accontent
            datpipe [--dat <dir>] export-runtime-terrain-array [--out <dir>]   write the Classic terrain Texture2DArray slices as one editorless ACTA payload
            datpipe [--dat <dir>] export-runtime-terrain-array-restored [--out <dir>]   write the Restored World Art terrain array (1024px, BC1 + mips, ACTA v2; issue #1682)
            datpipe runtime-terrain-array-self-test               validate the Restored terrain recipe and ACTA v2 layout without retail DATs
            datpipe [--dat <dir>] export-runtime-restored-parts [--map <setup_motiontable.json>] [--out <dir>]   write the Restored Characters joint tables (ACPJ per human Setup, plus every creature Setup in the map) (issue #2722)
            datpipe [--dat <dir>] restored-part-census              count the (Setup, part, DatGfxObj) targets the part export covers
            datpipe restored-part-self-test                       validate the Restored part recipe without retail DATs
            datpipe [--dat <dir>] export-runtime-packaged-stress [--limit <n>] [--out <dir>]   write the deterministic many-entry packaged cache workload and manifest
            datpipe [--dat <dir>] export-runtime-material-binding-corpus [--out <dir>]   write every retail ACMB binding plus unique ACTX dependencies
          datpipe [--dat <dir>] export-runtime-rigid-animation <setup> [--motiontable <id>] [--stance <hex>] [--motion <hex>] [--out <dir>]   write rigid part meshes, an ACRG rig, and shared-record ACAN v2 loop
            datpipe [--dat <dir>] export-runtime-bound-skeletal <setup> [--out <dir>]   write the canonical leasable runtime-skeletal archive for the first slice (ACRG rig + ACAN v2 loop + per-part ACSM; textured deps deferred)
              datpipe [--dat <dir>] export-runtime-rig-corpus [setup ids...] [--map <path>] [--limit <n>] [--out <dir>]   write runtime rigs, raw clips, and local motion descriptors; omit ids for the full corpus
            datpipe [--dat <dir>] export-runtime-sound <0x0A wave id> [--out <dir>]   write one ACWV runtime-sound record (normalized signed-16-bit PCM) as runtime-sound-<id>.accontent
            datpipe [--dat <dir>] export-runtime-sound-corpus [--limit <n>] [--out <dir>]   write every eligible 0x0A Wave as ACWV records into runtime-sounds.accontent
          datpipe [--dat <dir>] export-region <center> [radius=2] [--out <dir>]   export a (2r+1)^2 block of landblocks (needs the client closed)
          datpipe [--dat <dir>] export-objects <center> [radius=7] [--out <dir>]   export static scene objects (buildings + props) and the ones inside a building cell, for a region (needs the client closed)
          datpipe [--dat <dir>] export-building-footprints [--out <dir>]   write building_footprints.bin (ACMF v1): the convex plan outline of every model a building placement uses, world-wide
          datpipe [--dat <dir>] export-building-portals <center> [radius=0] [--out <dir>]   export every building portal aperture (door/window/ceiling polygons in landblock-local metres) for a region as building_portals.json (issue #1325 footpath investigation)
          datpipe [--dat <dir>] export-building-portals --words <file> [--out <dir>]   the same for the landblocks listed in <file>, one id per line (the world town wear scope, issue #2620)
          datpipe [--dat <dir>] export-building-cells --words <file> [--out <dir>]   every surface EnvCell's portals (cell-local polygons, the cell each opens into) and its statics' model bounds, as building_cells.json (prefab light markup, issue #2928)
          datpipe [--dat <dir>] export-envcells <center> [radius=0] [--out <dir>] [--runtime-acsm]  export dungeon/interior geometry + EnvCell placements (ADR 0003 P3); --runtime-acsm also writes runtime-envcell-shapes.accontent (ADR 0033 P3)
          both verbs accept --all instead of <center>: whole-world sweep, packed .bin manifests only (no JSON; see PlacementBin.cs)

        ids are decimal or 0x-hex. default --out: ./out, default --dat: C:\Turbine\Asheron's Call
        """);
}
