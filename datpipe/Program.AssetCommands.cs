using System.Globalization;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class Program
{
    /// <summary>GfxObj/Setup glTF exports, part defaults and texture-by-id exports. Returns null
    /// when the command is not one of them.</summary>
    private static int? ModelExportCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        string outDir = commandLine.OutDir;
        int limit = commandLine.Limit;
        bool dryRun = commandLine.DryRun;
        bool allBlocks = commandLine.AllBlocks;
        List<string> rest = commandLine.Rest;
        switch (command)
        {
            case "export":
            {
                // --retexture old=new,...: the Setup drawn in a weenie's texture changes (a material, #4293).
                var retextureAt = rest.IndexOf("--retexture");
                Dictionary<uint, uint>? retexture = null;
                if (rest.Count < 2 || retextureAt == 1 ||
                    (retextureAt > 0 && (retextureAt + 1 >= rest.Count ||
                        (retexture = Exporter.ParseRetexture(rest[retextureAt + 1])) == null)))
                {
                    Console.Error.WriteLine("usage: datpipe export <id> [--retexture 0x05..=0x05..,...] [--out <dir>]");
                    return 1;
                }
                Open(datDir);
                return Exporter.Export(ParseId(rest[1]), outDir, retexture);
            }
            case "export-all":
                Open(datDir);
                return Exporter.ExportAll(outDir, limit);
            case "export-gfx-all":
                Open(datDir);
                return Exporter.ExportGfxAll(outDir, limit, dryRun);
            case "export-part-defaults":
                Open(datDir);
                return Exporter.ExportPartDefaults(outDir);
            case "find-part-gfx":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe find-part-gfx <gfxobj_id>"); return 1; }
                Open(datDir);
                return Exporter.FindPartGfx(ParseId(rest[1]));
            case "export-textures":
            {
                // Decode SurfaceTexture (0x05) or Texture (0x06) ids to PNG named by the
                // GIVEN id, into <out>/textures/. Used to materialize runtime texture-map
                // override targets (the bridge's override new_tex, a 0x05 id) for UE import.
                // --all exports EVERY 0x05 SurfaceTexture in the portal dat: the complete
                // override-target pool (any TextureChange the server can send names a 0x05
                // id that exists in the dat), so the UE side never lacks a target texture.
                if (rest.Count < 2 && !allBlocks) { Console.Error.WriteLine("usage: datpipe export-textures <id,id,...> [--out <dir>]  |  export-textures --all [--out <dir>]"); return 1; }
                Open(datDir);
                var ids = allBlocks
                    ? Dats.Portal.Ids.Where(k => (k >> 24) == 0x05)
                        .OrderBy(k => k).Select(k => $"0x{k:X8}").ToArray()
                    : rest[1].Split(',', StringSplitOptions.RemoveEmptyEntries);
                int tok = 0;
                foreach (var s in ids)
                    try { if (Exporter.ExportTextureById(ParseId(s), outDir)) tok++; }
                    catch (Exception ex) { Console.Error.WriteLine($"  skip {s}: {ex.Message}"); }
                Console.WriteLine($"export-textures: {tok}/{ids.Length} -> {Path.Combine(outDir, "textures")}");
                return tok > 0 ? 0 : 1;
            }
            case "export-models":
                Open(datDir);
                return LandblockObjects.ExportReferencedModels(outDir);
            case "export-ids":
            {
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-ids <id,id,...> [--out <dir>]"); return 1; }
                Open(datDir);
                int eok = 0; var ids = rest[1].Split(',', StringSplitOptions.RemoveEmptyEntries);
                foreach (var s in ids)
                    try { if (Exporter.Export(ParseId(s), outDir) == 0) eok++; }
                    catch (Exception ex) { Console.Error.WriteLine($"  skip {s}: {ex.Message}"); }
                Console.WriteLine($"export-ids: {eok}/{ids.Length} -> {outDir}");
                return eok > 0 ? 0 : 1;
            }
            default:
                return null;
        }
    }

    /// <summary>Portal-DAT catalog exports (lights, weather, sky, character presentation, audio,
    /// icons, cursors, particles). Returns null when the command is not one of them.</summary>
    private static int? CatalogExportCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        string outDir = commandLine.OutDir;
        string cursorCatalogPath = commandLine.CursorCatalogPath;
        switch (command)
        {
            case "export-setup-lights":
                Open(datDir);
                return SetupLights.Export(outDir);
            case "export-weather":
                Open(datDir);
                return WeatherProfiles.Export(outDir);
            case "export-sky-objects":
                Open(datDir);
                return SkyObjects.Export(outDir);
            case "export-original-view-sky":
                Open(datDir);
                return RuntimeContentArchive.ExportOriginalViewSky(outDir);
            case "export-surface-response":
                Open(datDir);
                return SurfaceResponse.Export(outDir);
            case "export-character-definitions":
                Open(datDir);
                return CharacterDefinitions.Export(outDir);
            case "export-title-catalog":
                Open(datDir);
                return TitleCatalog.Export(outDir);
            case "export-character-presentation-inventory":
                Open(datDir);
                return CharacterPresentationInventory.Export(outDir);
            case "export-character-presentation-source-catalog":
                Open(datDir);
                return CharacterPresentationSourceCatalog.Export(outDir);
            case "export-character-presentation-runtime-inventory":
                Open(datDir);
                return CharacterPresentationRuntimeInventory.Export(outDir);
            case "export-sound-tables":
                Open(datDir);
                return SoundTables.Export(outDir);
            case "export-ambient":
                Open(datDir);
                return AmbientProfiles.Export(outDir);
            case "export-sounds":
                Open(datDir);
                return Sounds.Export(outDir);
            case "export-spell-icons":
                Open(datDir);
                return SpellIcons.Export(outDir);
            case "export-spell-table":
                Open(datDir);
                return SpellTableExport.Export(outDir);
            case "export-clothing-icons":
                Open(datDir);
                return ClothingIconsExport.Export(outDir);
            case "export-character-icons":
                Open(datDir);
                return CharacterIconsExport.Export(outDir);
            case "export-clothing-tables":
                Open(datDir);
                return ClothingTablesExport.Export(outDir);
            case "export-spell-effects":
                Open(datDir);
                return SpellTableExport.ExportEffects(outDir);
            case "export-item-icons":
                Open(datDir);
                return ItemIcons.Export(outDir);
            case "export-cursors":
                Open(datDir);
                return Cursors.Export(outDir, cursorCatalogPath);
            case "export-particles":
                Open(datDir);
                return Particles.ExportAll(outDir);
            case "export-particle-programs":
                Open(datDir);
                return Particles.ExportPrograms(outDir);
            case "export-motion-particles":
                Open(datDir);
                return MotionParticles.Export(outDir);
            case "export-scripts-all":
                Open(datDir);
                return Particles.ExportScriptsAll(outDir);
            default:
                return null;
        }
    }

}
