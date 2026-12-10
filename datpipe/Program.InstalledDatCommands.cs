using DatPipe.Dat;

namespace DatPipe;

internal static partial class Program
{
    private static int? InstalledDatCommand(string command, CommandLine commandLine)
    {
        string datDir = commandLine.DatDir;
        switch (command)
        {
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
            default:
                return null;
        }
    }
}
