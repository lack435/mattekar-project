using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;

namespace ACSetupWizard;

/// <summary>
/// The player's Start-menu shortcuts (ADR 0054). Play and Setup use the stable front door.
/// Each committed install refreshes the links and uninstall only removes its own targets.
/// </summary>
public sealed class StartMenuShortcut
{
    public const string FileName = "Mattekar.lnk";
    internal const string SetupCommand = "--setup";

    private readonly string _folder;
    private readonly string _fileName;

    /// <param name="programsFolder">The Start menu's Programs folder (tests pass a scratch one).</param>
    public StartMenuShortcut(string programsFolder, string? channel = null)
    {
        _folder = programsFolder;
        _fileName = channel is null ? FileName : $"Mattekar ({PlayerRelease.ChannelTitle(channel)}).lnk";
    }

    /// <summary>This user's Start menu.</summary>
    public static StartMenuShortcut ForThisUser(string? channel = null) =>
        new(Environment.GetFolderPath(Environment.SpecialFolder.Programs), channel);

    internal StartMenuShortcut ForChannel(string channel) => new(_folder, channel);

    public string LinkPath => Path.Combine(_folder, _fileName);
    internal string SetupLinkPath =>
        Path.Combine(_folder, $"{Path.GetFileNameWithoutExtension(_fileName)} - Setup.lnk");
    internal string SupportLinkPath =>
        Path.Combine(_folder, $"{Path.GetFileNameWithoutExtension(_fileName)} - {SupportLogs.ActionText}.lnk");

    private static string FrontDoor(string root) => Path.Combine(Uninstaller.FullRoot(root), PlayerLayout.FrontDoorName);

    /// <summary>Write (or refresh) the shortcut to root's front door: no arguments, root as the
    /// working directory, the front door's own icon.</summary>
    public void Write(string root) =>
        WriteLink(root, LinkPath, FrontDoor(root), "", "Play " + Path.GetFileNameWithoutExtension(_fileName));

    private void WriteLink(string root, string path, string target, string arguments, string description)
    {
        if (string.IsNullOrEmpty(_folder))
        {
            throw new IOException("this user has no Start menu folder");
        }
        IShellLinkW link = (IShellLinkW)new ShellLink();
        try
        {
            link.SetPath(target);
            link.SetArguments(arguments);
            link.SetWorkingDirectory(Uninstaller.FullRoot(root));
            link.SetIconLocation(FrontDoor(root), 0);
            link.SetDescription(description);
            Directory.CreateDirectory(_folder);
            ((IPersistFile)link).Save(path, true);
        }
        finally
        {
            Marshal.FinalReleaseComObject(link);
        }
    }

    /// <summary>Write (or refresh) all of a committed install's shortcuts, in whatever folder it is (#10392). Another
    /// install of the channel that the shortcut already starts keeps it, unless this one was moved from there. A
    /// rehearsal's or scratch install never takes a player's shortcuts. Returns whether the Start menu starts this install now.</summary>
    internal static bool WriteFor(string root, string channel, string version, string? movedFrom, Action<string> log) =>
        !UninstallEntry.IsScratch && ForThisUser().Refresh(root, channel, version, movedFrom, log);

    internal bool Refresh(string root, string channel, string version, string? movedFrom, Action<string> log)
    {
        if (InstallFolder.IsRehearsal(root))
        {
            return false;
        }
        StartMenuShortcut shortcut = ForChannel(channel);
        if (shortcut.StartsAnotherInstall(root, channel) && (movedFrom is null || !shortcut.Starts(movedFrom)))
        {
            log($"[wizard] the Start menu keeps starting {shortcut.Target()}");
            return false;
        }
        bool legacy = PlayerLayout.IsLegacyRoot(root);
        bool written = shortcut.WriteAll(root, version, legacy ? this : shortcut, log);
        // Keep any existing support shortcut to this root working when its old setup retires.
        if (legacy && TryWriteSupport(root, version, onlyIfOwned: true) is string stale)
        {
            log($"[wizard] the legacy support shortcut was not refreshed: {stale}");
        }
        return written;
    }

    /// <summary>Whether the shortcut that plays was written; the others are extras.</summary>
    private bool WriteAll(string root, string version, StartMenuShortcut setupShortcut, Action<string> log)
    {
        string? unwritten = TryWrite(root);
        log(unwritten is not null
            ? $"[wizard] the Start-menu shortcut was not written: {unwritten} (the next install retries)"
            : $"[wizard] the Start menu starts Mattekar ({LinkPath})");
        log(setupShortcut.TryWriteSetup(root) is string setupUnwritten
            ? $"[wizard] the Setup shortcut was not written: {setupUnwritten} (the next install retries)"
            : $"[wizard] the Start menu opens Setup ({setupShortcut.SetupLinkPath})");
        log(TryWriteSupport(root, version) is string supportUnwritten
            ? $"[wizard] the support shortcut was not written: {supportUnwritten} (the next install retries)"
            : $"[wizard] the Start menu can save logs for support ({SupportLinkPath})");
        return unwritten is null;
    }

    /// <summary>Whether the shortcut starts the install at root.</summary>
    internal bool Starts(string root) => StartsFrontDoor(Target(), root);

    /// <summary>Whether the shortcut starts an install of the channel in another folder that is still there.</summary>
    internal bool StartsAnotherInstall(string root, string channel) =>
        Target() is string target && !StartsFrontDoor(target, root)
        && Path.GetDirectoryName(target) is string other && InstallFolder.IsInstallOf(other, channel);

    /// <summary>Write the shortcut; never fails the install (the next commit writes it again).
    /// Returns what went wrong, or null.</summary>
    public string? TryWrite(string root) => TryWriteLink(() => Write(root));

    internal string? TryWriteSetup(string root) => TryWriteLink(() =>
        WriteLink(root, SetupLinkPath, FrontDoor(root), SetupCommand, "Open Mattekar Setup"));

    internal string? TryWriteSupport(string root, string version, bool onlyIfOwned = false) => TryWriteLink(() =>
    {
        if (!onlyIfOwned || SupportStartsInstall(root))
        {
            string setup = Path.Combine(PlayerLayout.VersionDirectory(Uninstaller.FullRoot(root), version),
                                        "setup", "MattekarSetup.exe");
            WriteLink(root, SupportLinkPath, setup, SupportLogs.Command, SupportLogs.ActionText);
        }
    });

    private static string? TryWriteLink(Action write)
    {
        try
        {
            write();
            return null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or COMException or ArgumentException)
        {
            return exception.Message;
        }
    }

    /// <summary>The program the shortcut starts, or null when there is no shortcut or it cannot be read.</summary>
    public string? Target() => ReadLink(LinkPath)?.Target;

    internal (string Target, string Arguments)? SetupLink() => ReadLink(SetupLinkPath);

    private static (string Target, string Arguments)? ReadLink(string path)
    {
        if (!File.Exists(path))
        {
            return null;
        }
        IShellLinkW link = (IShellLinkW)new ShellLink();
        try
        {
            ((IPersistFile)link).Load(path, 0);   // STGM_READ
            StringBuilder target = new(32768);
            link.GetPath(target, target.Capacity, IntPtr.Zero, 0);
            StringBuilder arguments = new(32768);
            link.GetArguments(arguments, arguments.Capacity);
            return target.Length == 0 ? null : (target.ToString(), arguments.ToString());
        }
        catch (Exception exception) when (exception is COMException or UnauthorizedAccessException)
        {
            return null;   // E_ACCESSDENIED from Load arrives as UnauthorizedAccessException
        }
        finally
        {
            Marshal.FinalReleaseComObject(link);
        }
    }

    /// <summary>Remove the shortcut if it starts root's front door; one that starts anything else
    /// (or cannot be read) stays. Returns whether it was removed.</summary>
    public bool RemoveFor(string root)
    {
        if (!StartsFrontDoor(Target(), root))
        {
            return false;
        }
        File.Delete(LinkPath);
        return true;
    }

    internal bool RemoveSetupFor(string root)
    {
        if (SetupLink() is not { } shortcut || shortcut.Arguments != SetupCommand
            || !StartsFrontDoor(shortcut.Target, root))
        {
            return false;
        }
        File.Delete(SetupLinkPath);
        return true;
    }

    private static bool StartsFrontDoor(string? target, string root) => target is not null
        && string.Equals(Uninstaller.FullRoot(target), FrontDoor(root), StringComparison.OrdinalIgnoreCase);

    internal bool RemoveSupportFor(string root)
    {
        if (!SupportStartsInstall(root))
        {
            return false;
        }
        File.Delete(SupportLinkPath);
        return true;
    }

    private bool SupportStartsInstall(string root) =>
        ReadLink(SupportLinkPath) is { } shortcut
        && shortcut.Arguments == SupportLogs.Command
        && Path.GetFileName(shortcut.Target).Equals("MattekarSetup.exe", StringComparison.OrdinalIgnoreCase)
        && string.Equals(PlayerLayout.RootOfVersionSetup(Path.GetDirectoryName(shortcut.Target)!),
                         Uninstaller.FullRoot(root), StringComparison.OrdinalIgnoreCase);

    [ComImport]
    [Guid("00021401-0000-0000-C000-000000000046")]
    private class ShellLink
    {
    }

    /// <summary>IShellLinkW, in vtable order (only the methods used here are called).</summary>
    [ComImport]
    [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    [Guid("000214F9-0000-0000-C000-000000000046")]
    private interface IShellLinkW
    {
        void GetPath([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder file, int capacity, IntPtr findData, uint flags);
        void GetIDList(out IntPtr idList);
        void SetIDList(IntPtr idList);
        void GetDescription([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder name, int capacity);
        void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string name);
        void GetWorkingDirectory([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder directory, int capacity);
        void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string directory);
        void GetArguments([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder arguments, int capacity);
        void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string arguments);
        void GetHotkey(out short hotkey);
        void SetHotkey(short hotkey);
        void GetShowCmd(out int showCommand);
        void SetShowCmd(int showCommand);
        void GetIconLocation([Out, MarshalAs(UnmanagedType.LPWStr)] StringBuilder iconPath, int capacity, out int iconIndex);
        void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)] string iconPath, int iconIndex);
        void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)] string relativePath, int reserved);
        void Resolve(IntPtr window, uint flags);
        void SetPath([MarshalAs(UnmanagedType.LPWStr)] string file);
    }
}
