using System.IO;
using System.Text.Json;

namespace ACSetupWizard;

/// <summary>
/// Moving an install to another folder or drive (#10392, ADR 0047 "Moving an install"). A move is an install of the
/// channel's release into the new folder that reuses the old one's files, then brings the player's own state over. The
/// old install is only read, so a move stopped at any point leaves it playable; the new one becomes an install at its
/// current.json, as any other does. &lt;new root&gt;\move.json says where it came from. The old copy goes only once the
/// player has played from the new folder and closed the game (<see cref="Finish"/>, run by the front door).
/// </summary>
internal sealed record InstallMove(string From, DateTime? CopiedUtc)
{
    internal const string FileName = "move.json";
    internal const string LogFileName = "move.log";

    /// <summary>The game's note that it was closed normally from the new folder (AcInstallMove.cpp): with it the front
    /// door finishes the move whatever the exit code (#10453).</summary>
    internal const string PlayedFileName = "move.played";

    /// <summary>`--finish-move`, run by the front door.</summary>
    internal const string FinishOption = "--finish-move";

    /// <summary>What at an install root is the player's.</summary>
    private static readonly string[] PlayerItems =
        [Uninstaller.SavedDirectoryName, Uninstaller.LobbyDirectoryName, PlayerMods.FolderName, PlayerLayout.HostConfigName];

    /// <summary>World files the game fetched from servers that patch the DATs; only the server can send them again.</summary>
    private static readonly string ServerPatches = Path.Combine("cache", "dat-overlay");

    internal static InstallMove? Read(string root)
    {
        try
        {
            using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(root, FileName)));
            string? from = document.RootElement.GetProperty("from").GetString();
            DateTime? copied = document.RootElement.GetProperty("copied") is { ValueKind: JsonValueKind.String } value
                ? value.GetDateTime().ToUniversalTime() : null;
            return from is not null && Path.IsPathFullyQualified(from) ? new InstallMove(Uninstaller.FullRoot(from), copied) : null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException
                                                     or InvalidOperationException or KeyNotFoundException or FormatException)
        {
            return null;
        }
    }

    internal void Write(string root) => PlayerLayout.WriteAtomically(Path.Combine(root, FileName),
        JsonSerializer.SerializeToUtf8Bytes(new { from = From, copied = CopiedUtc }));

    /// <summary>Why the install at from cannot move to `to`, or null. A folder an interrupted move of the same install
    /// left is taken up again; one with an install or settings of its own is not overwritten.</summary>
    internal static string? Problem(string from, string to)
    {
        from = Uninstaller.FullRoot(from);
        to = Uninstaller.FullRoot(to);
        if (Uninstaller.SamePath(from, to))
        {
            return $"Mattekar is already in {to}.";
        }
        if (Uninstaller.IsUnder(to, from) || Uninstaller.IsUnder(from, to))
        {
            return $"Choose a folder outside {from}, where Mattekar is now.";
        }
        bool taken = PlayerLayout.CurrentVersion(to) is not null
            || PlayerItems.Any(item => Path.Exists(Path.Combine(to, item)));
        return taken && !(Read(to) is { } earlier && Uninstaller.SamePath(earlier.From, from)
                          && PlayerLayout.CurrentVersion(to) is null)
            ? $"{to} already has a Mattekar install or its settings in it. Choose another folder."
            : null;
    }

    /// <summary>Start (or take up) the move: the folder is marked as this move's, with the old install's update settings,
    /// which name the game data folders to prepare.</summary>
    internal static void Begin(string from, string to)
    {
        if (Problem(from, to) is string problem)
        {
            throw new SetupRefusalException(problem);
        }
        File.Delete(Path.Combine(to, PlayedFileName));   // an earlier move's says nothing about this one
        new InstallMove(Uninstaller.FullRoot(from), null).Write(to);
        File.Copy(Path.Combine(from, PlayerLayout.UpdateFileName), Path.Combine(to, PlayerLayout.UpdateFileName), overwrite: true);
    }

    /// <summary>What the player's own files take, beside the install itself.</summary>
    internal static long PlayerBytes(string from) =>
        PlayerFiles(from).Concat(Files(from, ServerPatches)).Sum(file => new FileInfo(file).Length);

    /// <summary>Copy the player's state, and copy the saved passwords inside the Credential Manager. Runs before the new
    /// folder's current.json, so an install never starts without it.</summary>
    internal static void CopyPlayerState(string from, string to, Action<string> log)
    {
        DateTime started = DateTime.UtcNow;
        int copied = 0;
        foreach (string file in PlayerFiles(from).Concat(Files(from, ServerPatches)))
        {
            string target = Path.Combine(to, Path.GetRelativePath(from, file));
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(file, target, overwrite: true);
            copied++;
        }
        int passwords = LoginCredentials.Copy(from, to);
        new InstallMove(Uninstaller.FullRoot(from), started).Write(to);
        log($"[wizard] move: copied {copied:N0} of the player's files and {passwords} saved password(s) from {from}");
    }

    /// <summary>Remove the copy the install at root was moved from, once the player has played from root. Files of the
    /// player's that changed there after the move, and anything that is not Mattekar's, stay. Returns whether there is
    /// nothing left to do; otherwise the next time the game closes tries again.</summary>
    internal static bool Finish(string root, UninstallEntry entry, StartMenuShortcut shortcut, Action<string> log)
    {
        if (Read(root) is not InstallMove move)
        {
            return true;
        }
        if (move.CopiedUtc is not DateTime copied || PlayerLayout.CurrentVersion(root) is null
            || Uninstaller.SamePath(move.From, root))
        {
            log("the move is not complete; the earlier copy stays");
            return false;
        }
        if (Uninstaller.IsInstall(move.From))
        {
            // The move could not write the shortcut, and the uninstall would take the one there is.
            if (PlayerLayout.CurrentChannel(root) is string channel && shortcut.ForChannel(channel).Starts(move.From)
                && !InstallFolder.IsRehearsal(root)
                && !shortcut.Refresh(root, channel, PlayerLayout.CurrentVersion(root)!, move.From, log))
            {
                log($"the earlier copy in {move.From} stays for now: the Start menu still starts it");
                return false;
            }
            UninstallResult result = Uninstaller.Remove(move.From, removeSettings: false, entry, shortcut, null, log);
            if (result.Refusal is not null)
            {
                log($"the earlier copy in {move.From} stays for now: {result.Refusal}");
                return false;
            }
            if (Uninstaller.IsInstall(move.From))
            {
                log($"part of the earlier copy in {move.From} could not be removed yet");
                return false;
            }
        }
        RemoveCopiedState(move.From, copied, log);
        LoginCredentials.RemoveCopied(move.From, root);
        File.Delete(Path.Combine(root, PlayedFileName));
        File.Delete(Path.Combine(root, FileName));
        log($"the copy in {move.From} is removed");
        return true;
    }

    internal static readonly TimeSpan FinishLockLimit = TimeSpan.FromMinutes(2);

    private static readonly TimeSpan LockPoll = TimeSpan.FromMilliseconds(250);

    /// <summary>The --finish-move command: no window, its own log at the root. Never fails a launch.</summary>
    /// <remarks>The background updater waits for the same close and takes the lock first, usually for less than a
    /// second (#10453), so a held lock is waited for. While it prepares a release or server changes it holds the lock
    /// for longer: then the next close tries again.</remarks>
    internal static int RunFinish(string root, TimeSpan lockLimit)
    {
        if (Read(root) is null)
        {
            return 0;
        }
        try
        {
            using StreamWriter writer = new(Path.Combine(root, LogFileName), append: true) { AutoFlush = true };
            void Log(string line) => writer.WriteLine($"{DateTime.Now:yyyy-MM-dd HH:mm:ss} {line}");
            try
            {
                long started = Environment.TickCount64;
                FileStream? taken;
                while ((taken = PlayerLayout.TryLock(root)) is null
                    && Environment.TickCount64 - started < lockLimit.TotalMilliseconds)
                {
                    Thread.Sleep(LockPoll);
                }
                using FileStream? held = taken;
                if (held is null)
                {
                    Log("another setup is working on this install; the earlier copy stays for now");
                    return 1;
                }
                return Finish(root, UninstallEntry.ForThisUser(), StartMenuShortcut.ForThisUser(), Log) ? 0 : 1;
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                Log($"the earlier copy stays for now: {exception.Message}");
                return 1;
            }
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return 1;   // no log either: the next time the game closes tries again
        }
    }

    private static void RemoveCopiedState(string from, DateTime copied, Action<string> log)
    {
        if (!Directory.Exists(from))
        {
            return;
        }
        // An uninstall that keeps settings can keep the legacy root's update.json for a later install.
        string[] files = [.. PlayerFiles(from), Path.Combine(from, PlayerLayout.UpdateFileName)];
        foreach (string file in files.Where(File.Exists))
        {
            FileInfo info = new(file);
            if (info.LastWriteTimeUtc > copied || info.CreationTimeUtc > copied)
            {
                log($"kept {file}: it changed after the move");
                continue;
            }
            try
            {
                info.IsReadOnly = false;
                info.Delete();
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                log($"could not remove {file}: {exception.Message}");
            }
        }
        foreach (string item in PlayerItems)
        {
            RemoveEmptyFolders(Path.Combine(from, item));
        }
        RemoveIfEmpty(from);
    }

    private static void RemoveEmptyFolders(string folder)
    {
        if (!Directory.Exists(folder) || new DirectoryInfo(folder).Attributes.HasFlag(FileAttributes.ReparsePoint))
        {
            return;
        }
        foreach (string child in Directory.EnumerateDirectories(folder).ToArray())
        {
            RemoveEmptyFolders(child);
        }
        RemoveIfEmpty(folder);
    }

    private static void RemoveIfEmpty(string folder)
    {
        try
        {
            Directory.Delete(folder, recursive: false);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            // Not empty: what is left is the player's.
        }
    }

    private static IEnumerable<string> PlayerFiles(string root) => PlayerItems.SelectMany(item => Files(root, item));

    /// <summary>The files of a folder at the root (or the file itself), never through a link.</summary>
    private static IEnumerable<string> Files(string root, string item)
    {
        string path = Path.Combine(root, item);
        if (File.Exists(path))
        {
            return [path];
        }
        return !Directory.Exists(path) || new DirectoryInfo(path).Attributes.HasFlag(FileAttributes.ReparsePoint) ? []
            : Directory.EnumerateFiles(path, "*", new EnumerationOptions
            {
                RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = false,
            });
    }
}
