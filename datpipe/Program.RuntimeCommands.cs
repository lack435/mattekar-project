using System.Globalization;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class Program
{
    /// <summary>Runtime content archive (.accontent) exports. Returns null when the command is not
    /// one of them.</summary>
    private static int? RuntimeContentCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        string outDir = commandLine.OutDir;
        int limit = commandLine.Limit;
        uint stance = commandLine.Stance;
        uint motionTable = commandLine.MotionTable;
        uint[] motions = commandLine.Motions;
        bool motionsExplicit = commandLine.MotionsExplicit;
        string mapPath = commandLine.MapPath;
        string cursorCatalogPath = commandLine.CursorCatalogPath;
        List<string> rest = commandLine.Rest;
        switch (command)
        {
            case "export-runtime-texture":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-runtime-texture <0x05 or 0x06 texture id> [--out <dir>]"); return 1; }
                Open(datDir);
                return RuntimeContentArchive.ExportTexture(ParseId(rest[1]), outDir);
            case "export-runtime-texture-corpus":
                Open(datDir);
                return RuntimeContentArchive.ExportTextureCorpus(outDir, limit);
            case "export-runtime-texture-quality-samples":
                Open(datDir);
                return RuntimeTextureQualitySamples.Export(outDir, limit);
            case "export-runtime-cursors":
                Open(datDir);
                return RuntimeContentArchive.ExportRuntimeCursors(outDir, cursorCatalogPath);
            case "export-runtime-static-mesh":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-runtime-static-mesh <0x01 or 0x02 model id> [--out <dir>]"); return 1; }
                Open(datDir);
                return RuntimeContentArchive.ExportStaticMesh(ParseId(rest[1]), outDir);
            case "export-runtime-static-mesh-corpus":
                Open(datDir);
                return RuntimeContentArchive.ExportStaticMeshCorpus(outDir);
            case "export-runtime-particle-meshes":
                Open(datDir);
                return RuntimeContentArchive.ExportParticleMeshCorpus(outDir);
            case "export-runtime-bound-static-mesh":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-runtime-bound-static-mesh <0x01 or 0x02 model id> [--out <dir>]"); return 1; }
                Open(datDir);
                return RuntimeContentArchive.ExportBoundStaticMesh(ParseId(rest[1]), outDir);
            case "export-runtime-bound-static-mesh-corpus":
                Open(datDir);
                return RuntimeContentArchive.ExportBoundStaticMeshCorpus(outDir, limit);
            case "export-runtime-packaged-stress":
                Open(datDir);
                return RuntimeContentArchive.ExportPackagedStress(outDir, limit);
            case "export-runtime-material-binding-corpus":
                Open(datDir);
                return RuntimeContentArchive.ExportMaterialBindingCorpus(outDir);
            case "export-runtime-rigid-animation":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-runtime-rigid-animation <0x02 setup id> [--motiontable <0x09..>] [--stance <hex>] [--motion <hex>] [--out <dir>]"); return 1; }
                if (!motionsExplicit || motions.Length == 0) { Console.Error.WriteLine("export-runtime-rigid-animation requires a nonempty --motion or --motions value"); return 1; }
                Open(datDir);
                return RuntimeContentArchive.ExportRigidAnimation(
                    ParseId(rest[1]), motionTable, stance, motions[0], outDir);
            case "export-runtime-bound-skeletal":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-runtime-bound-skeletal <0x02 setup id> [--out <dir>]"); return 1; }
                Open(datDir);
                return RuntimeContentArchive.ExportBoundSkeletal(ParseId(rest[1]), outDir);
            case "export-runtime-restored-parts":
                Open(datDir);
                return RuntimeContentArchive.ExportRestoredParts(outDir, mapPath);
            case "restored-part-self-test":
                return RuntimeContentArchive.RestoredPartSelfTest();
            case "restored-part-census":
                Open(datDir);
                return RuntimeContentArchive.RestoredPartCensus(rest.Skip(1).Select(ParseId).ToArray());
            case "export-runtime-rig-corpus":
                Open(datDir);
                return RuntimeContentArchive.ExportRigidAnimationCorpus(
                    outDir, limit, mapPath, rest.Skip(1).Select(ParseId).ToArray());
            case "export-runtime-sound":
                if (rest.Count < 2) { Console.Error.WriteLine("usage: datpipe export-runtime-sound <0x0A wave id> [--out <dir>]"); return 1; }
                Open(datDir);
                return RuntimeContentArchive.ExportSound(ParseId(rest[1]), outDir);
            case "export-runtime-sound-corpus":
                Open(datDir);
                return RuntimeContentArchive.ExportSoundCorpus(outDir, limit);
            default:
                return null;
        }
    }


    /// <summary>Dispatch the zero-argument runtime-art corpus exporters (each just opens the
    /// portal DAT and writes one corpus to outDir). Returns null when the command is not one of
    /// them, so Main's handler chain moves on.</summary>
    private static int? RuntimeArtCorpusCommand(string command, string datDir, string outDir)
    {
        switch (command)
        {
            case "export-runtime-restored-textures": Open(datDir); return RuntimeContentArchive.ExportRestoredTextures(outDir);
            case "export-restored-texture-preview": Open(datDir); return RestoredTexturePreview.Export(outDir);
            case "export-runtime-spell-icons": Open(datDir); return RuntimeContentArchive.ExportSpellIconCorpus(outDir);
            case "export-runtime-item-icons": Open(datDir); return RuntimeContentArchive.ExportItemIconCorpus(outDir);
            case "export-runtime-preworld-art": Open(datDir); return RuntimeContentArchive.ExportPreWorldArtCorpus(outDir);
            case "export-runtime-celestial-art": Open(datDir); return RuntimeContentArchive.ExportCelestialArtCorpus(outDir);
            case "export-runtime-terrain-array": Open(datDir); return RuntimeTerrainArray.Export(outDir);
            case "export-runtime-terrain-array-restored": Open(datDir); return RuntimeTerrainArray.ExportRestored(outDir);
            default: return null;
        }
    }

}
