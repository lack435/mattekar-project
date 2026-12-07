using System.IO;

namespace ACSetupWizard;

/// <summary>The player's UI mods (ADR 0050): the folders in &lt;root&gt;\Mods, each with what the
/// host did with it the last time Mattekar started, from the current version's MattekarHost.log
/// (loaded, or skipped and why). Setup only shows them; the host decides at every launch.</summary>
public static class PlayerMods
{
    public const string FolderName = "Mods";
    private const string HostLogName = "MattekarHost.log";
    private const string NotePrefix = "[host] mods: ";
    /// <summary>Why the host loaded no mod at all, as bridge/tools/mod_scan.h and achost.cpp word
    /// it ("&lt;reason&gt;; none ..."). Only these: a mod's own name is never read as one.</summary>
    private static readonly string[] NoneLoadedReasons =
        ["-nomods given", "turned off in setup", "this build has no readable shipped_plugins.json"];

    /// <summary>One installed mod and a sentence for the player about its last launch.</summary>
    public sealed record Mod(string Name, string Status);

    public static string Folder(string root) => Path.Combine(root, FolderName);

    /// <summary>The installed mods by name, with their status; none when the folder is missing.</summary>
    public static IReadOnlyList<Mod> List(string root)
    {
        string folder = Folder(root);
        if (!Directory.Exists(folder))
        {
            return [];
        }
        IReadOnlyList<string> notes = LastLaunchNotes(root);
        return Directory.GetDirectories(folder)
            .Select(Path.GetFileName)
            .OfType<string>()
            .OrderBy(name => name, StringComparer.OrdinalIgnoreCase)
            .Select(name => new Mod(name, Status(name, notes)))
            .ToList();
    }

    /// <summary>What the last launch's notes ("loading X", "skipped X: why", "...; none loaded
    /// from ...") say about the mod Name.</summary>
    internal static string Status(string name, IReadOnlyList<string> notes)
    {
        foreach (string note in notes)
        {
            if (note.Equals($"loading {name}", StringComparison.OrdinalIgnoreCase))
            {
                return "Loaded the last time Mattekar started.";
            }
            string skipped = $"skipped {name}: ";
            if (note.StartsWith(skipped, StringComparison.OrdinalIgnoreCase))
            {
                return $"Not loaded the last time Mattekar started: {note[skipped.Length..]}.";
            }
        }
        foreach (string note in notes)
        {
            foreach (string reason in NoneLoadedReasons)
            {
                if (note.StartsWith(reason + "; none", StringComparison.Ordinal))
                {
                    return $"Not loaded the last time Mattekar started: {reason}.";
                }
            }
        }
        return "Not used yet: Mattekar loads it the next time it starts.";
    }

    /// <summary>The "mods:" notes of the last launch: the current version's host rewrites its log
    /// each time it starts. None before the first launch.</summary>
    internal static IReadOnlyList<string> LastLaunchNotes(string root)
    {
        string? version = PlayerLayout.CurrentVersion(root);
        if (version is null)
        {
            return [];
        }
        string log = Path.Combine(root, "versions", version, "game", HostLogName);
        try
        {
            // The host may be running and still writing it.
            using FileStream stream = new(log, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using StreamReader reader = new(stream);
            List<string> notes = [];
            while (reader.ReadLine() is string line)
            {
                int at = line.IndexOf(NotePrefix, StringComparison.Ordinal);
                if (at >= 0)
                {
                    notes.Add(line[(at + NotePrefix.Length)..]);
                }
            }
            return notes;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return [];
        }
    }
}
