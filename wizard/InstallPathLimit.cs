using System.IO;
using Microsoft.Win32;

namespace ACSetupWizard;

/// <summary>Thrown before download when the install root is too long for the release (#1907).
/// Its message is what the player reads; setup exits 2 (bad input).</summary>
public sealed class InstallRootTooLongException(string message) : SetupRefusalException(message) { }

/// <summary>
/// Windows' path limit (MAX_PATH, 260 including the terminating NUL) for an installed release.
/// Setup itself writes long paths fine, but the game's files are loaded by the engine, the OS
/// loader and third-party code, which need the machine's long-path opt-in
/// (HKLM\SYSTEM\CurrentControlSet\Control\FileSystem LongPathsEnabled; off by default, admin-only
/// to change) to open a path of 260 characters or more (#1907). The Local rendition set under
/// Rendition\Local\Sets\ is generated at install and long-path safe since #1894, so it does not
/// count.
/// </summary>
public static class InstallPathLimit
{
    public const int MaxPath = 260;

    private const string LocalSets = "Rendition/Local/Sets/";
    // The bundled Python opens this scratch file before the Local set is activated.
    // Budget the 32 hex characters and the tempfile suffix used by dat_source_v1.py
    // and stage_production_group_v1.py, even on a repair or an update with cached data.
    private const string LongestCooklessCachePath = "cache/dat-sources/00000000000000000000000000000000/"
        + "AcAssets/payload/environment/biome-production-00000000/semantic_clearance_registry.acbr";

    /// <summary>What to tell the player when a release file or generated map or export path would
    /// reach MAX_PATH with long paths off; null when everything fits or long paths are on.
    /// Pure: no disk or registry access.</summary>
    public static string? Problem(string root, string version, IEnumerable<string> releasePaths,
                                  bool longPathsEnabled)
    {
        if (longPathsEnabled)
        {
            return null;
        }
        string full = Path.GetFullPath(root);
        string trimmed = Path.TrimEndingDirectorySeparator(full);
        // What follows the root: \versions\<version>\<path> (a drive root keeps its own '\').
        int separator = trimmed.EndsWith(Path.DirectorySeparatorChar) ? 0 : 1;
        int longestFile = releasePaths.Where(path => !IsLocalSet(path))
                                      .Select(path => path.Length).DefaultIfEmpty(0).Max();
        int mapPath = Path.Combine("game", MapArtifactDownloader.LongestValidatorRelativePath).Length;
        int versioned = "versions".Length + 1 + version.Length + 1 + Math.Max(longestFile, mapPath);
        int longest = separator + Math.Max(versioned, LongestCooklessCachePath.Length);
        if (trimmed.Length + longest < MaxPath)
        {
            return null;
        }
        int allowed = MaxPath - 1 - longest;
        return $"The install folder {trimmed} is too long for Windows' path limit. Choose a shorter install "
             + $"folder (at most {allowed} characters; this one has {trimmed.Length}), or turn on Windows long "
             + "paths.";
    }

    /// <summary>Whether the machine's long-path opt-in is on. Read-only; a missing or unreadable
    /// value counts as off (the Windows default).</summary>
    public static bool LongPathsEnabled()
    {
        try
        {
            using RegistryKey? key = Registry.LocalMachine.OpenSubKey(
                @"SYSTEM\CurrentControlSet\Control\FileSystem", writable: false);
            return key?.GetValue("LongPathsEnabled") is int value && value == 1;
        }
        catch (Exception exception) when (exception is System.Security.SecurityException or IOException
                                                     or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static bool IsLocalSet(string releasePath) =>
        releasePath.StartsWith(LocalSets, StringComparison.OrdinalIgnoreCase)
        || releasePath.Contains("/" + LocalSets, StringComparison.OrdinalIgnoreCase);
}
