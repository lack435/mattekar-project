using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

internal static class SetupDatCheck
{
    private const uint WorldSide = 255;
    private static readonly string[] RequiredFiles =
        ["client_portal.dat", "client_cell_1.dat", "client_highres.dat", "client_local_English.dat"];

    internal static int Print(string directory)
    {
        int missing = 0;
        var examples = new List<string>();
        foreach (string name in RequiredFiles)
        {
            try
            {
                // Check the files as installed, independently of any server's patch overlay.
                using DatContainer dat = DatContainer.Open(Path.Combine(directory, name));
                if (name == "client_portal.dat")
                {
                    DatRegion region = dat.Get<DatRegion>(0x13000000);
                    if (region.LandHeightTable.Any(height => !float.IsFinite(height)))
                    {
                        throw new InvalidDataException("the world height table is invalid");
                    }
                }
                if (name == "client_local_English.dat" && dat.Count == 0)
                {
                    throw new InvalidDataException("the English DAT contains no records");
                }
                if (name != "client_cell_1.dat")
                {
                    continue;
                }
                (missing, examples) = CountMissingLandblocks(dat);
                if (missing == WorldSide * WorldSide)
                {
                    throw new InvalidDataException("no outdoor landblocks are present");
                }
            }
            catch (Exception exception) when (
                exception is IOException or UnauthorizedAccessException or InvalidDataException or OverflowException)
            {
                Console.WriteLine(JsonSerializer.Serialize(new { invalid_file = name, detail = exception.Message }));
                return 2;
            }
        }
        Console.WriteLine(JsonSerializer.Serialize(new { missing, expected = WorldSide * WorldSide, examples }));
        return 0;
    }

    internal static (int Missing, List<string> Examples) CountMissingLandblocks(DatContainer dat)
    {
        int missing = 0;
        var examples = new List<string>();
        for (uint x = 0; x < WorldSide; ++x)
        {
            for (uint y = 0; y < WorldSide; ++y)
            {
                uint word = (x << 8) | y;
                if (dat.Contains((word << 16) | 0xFFFF))
                {
                    continue;
                }
                ++missing;
                if (examples.Count < 8)
                {
                    examples.Add($"0x{word:X4}");
                }
            }
        }
        return (missing, examples);
    }
}
