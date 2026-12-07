using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;

namespace ACSetupWizard;

/// <summary>
/// The per-user Start-menu shortcut (ADR 0054): Mattekar.lnk in the user's Programs folder starts the
/// front door with no arguments, which opens Mattekar's own server list. Every committed install of
/// the player's root writes it again; the uninstaller removes it only while it still starts that
/// root's front door, so a shortcut the player repointed is never deleted.
/// </summary>
public sealed class StartMenuShortcut
{
    public const string FileName = "Mattekar.lnk";

    private readonly string _folder;

    /// <param name="programsFolder">The Start menu's Programs folder (tests pass a scratch one).</param>
    public StartMenuShortcut(string programsFolder)
    {
        _folder = programsFolder;
    }

    /// <summary>This user's Start menu.</summary>
    public static StartMenuShortcut ForThisUser() =>
        new(Environment.GetFolderPath(Environment.SpecialFolder.Programs));

    public string LinkPath => Path.Combine(_folder, FileName);

    private static string FrontDoor(string root) => Path.Combine(Uninstaller.FullRoot(root), PlayerLayout.FrontDoorName);

    /// <summary>Write (or refresh) the shortcut to root's front door: no arguments, root as the
    /// working directory, the front door's own icon.</summary>
    public void Write(string root)
    {
        if (string.IsNullOrEmpty(_folder))
        {
            throw new IOException("this user has no Start menu folder");
        }
        string frontDoor = FrontDoor(root);
        IShellLinkW link = (IShellLinkW)new ShellLink();
        try
        {
            link.SetPath(frontDoor);
            link.SetArguments("");
            link.SetWorkingDirectory(Uninstaller.FullRoot(root));
            link.SetIconLocation(frontDoor, 0);
            link.SetDescription("Play Mattekar");
            Directory.CreateDirectory(_folder);
            ((IPersistFile)link).Save(LinkPath, true);
        }
        finally
        {
            Marshal.FinalReleaseComObject(link);
        }
    }

    /// <summary>Write the shortcut; never fails the install (the next commit writes it again).
    /// Returns what went wrong, or null.</summary>
    public string? TryWrite(string root)
    {
        try
        {
            Write(root);
            return null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or COMException or ArgumentException)
        {
            return exception.Message;
        }
    }

    /// <summary>The program the shortcut starts, or null when there is no shortcut or it cannot be read.</summary>
    public string? Target()
    {
        if (!File.Exists(LinkPath))
        {
            return null;
        }
        IShellLinkW link = (IShellLinkW)new ShellLink();
        try
        {
            ((IPersistFile)link).Load(LinkPath, 0);   // STGM_READ
            StringBuilder target = new(32768);
            link.GetPath(target, target.Capacity, IntPtr.Zero, 0);
            return target.Length == 0 ? null : target.ToString();
        }
        catch (COMException)
        {
            return null;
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
        string? target = Target();
        if (target is null
            || !string.Equals(Uninstaller.FullRoot(target), FrontDoor(root), StringComparison.OrdinalIgnoreCase))
        {
            return false;
        }
        File.Delete(LinkPath);
        return true;
    }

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
