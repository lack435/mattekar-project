using System.IO;

namespace ACSetupWizard;

/// <summary>#9771: some servers' files are passed around as the portal and cell DATs alone. The other two
/// come from the player's normal Asheron's Call folder; a file the server's folder has is never replaced.</summary>
internal static class DatCompanions
{
    private static readonly string[] OwnDats = ["client_portal.dat", "client_cell_1.dat"];
    private static readonly string[] CompanionDats = ["client_highres.dat", "client_local_English.dat"];

    /// <summary>The companion files a folder with its own portal and cell DATs lacks; empty for a complete
    /// folder and for one that is not a DAT folder at all.</summary>
    internal static string[] Missing(string directory) =>
        OwnDats.All(name => File.Exists(Path.Combine(directory, name)))
            ? CompanionDats.Where(name => !File.Exists(Path.Combine(directory, name))).ToArray()
            : [];

    /// <summary>The first normal game folder that has every file named, or null.</summary>
    internal static string? Source(IEnumerable<string?> candidates, string directory, string[] missing) =>
        candidates.FirstOrDefault(candidate => !string.IsNullOrWhiteSpace(candidate)
            && !DatFolderSlots.SamePath(candidate, directory)
            && missing.All(name => File.Exists(Path.Combine(candidate, name))));

    internal static string Copied(string[] names) =>
        $"Copied {string.Join(" and ", names)} from your normal Asheron's Call folder.";

    internal static string NoSource(string[] missing) =>
        $"This folder needs {string.Join(" and ", missing)}, and Setup did not find them in your normal "
        + "Asheron's Call folder. Copy them in, then add the folder again.";

    /// <summary>Copies the missing files in. Each appears under its name only once whole.</summary>
    internal static void Copy(string source, string directory, string[] missing, CancellationToken ct)
    {
        try
        {
            DiskSpace.Require(directory, missing.Sum(name => new FileInfo(Path.Combine(source, name)).Length));
            foreach (string name in missing)
            {
                ct.ThrowIfCancellationRequested();
                string partial = Path.Combine(directory, name + ".mattekar-partial");
                try
                {
                    File.Copy(Path.Combine(source, name), partial, overwrite: true);
                    File.SetAttributes(partial, FileAttributes.Normal);
                    File.Move(partial, Path.Combine(directory, name), overwrite: false);
                }
                catch
                {
                    File.Delete(partial);
                    throw;
                }
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            throw new InvalidDataException($"Setup could not copy {string.Join(" and ", missing)} into this folder. "
                + $"Copy them in yourself from {source}, then add the folder again.", error);
        }
    }
}
