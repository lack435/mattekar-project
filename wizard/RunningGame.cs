using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace ACSetupWizard;

/// <summary>What holds the install.lock that content activation needs.</summary>
internal enum InstallLockState
{
    Free,
    /// <summary>Held by a process with no window: a closed game still exiting, or one just starting.</summary>
    Closing,
    /// <summary>Held by a game whose window is on the desktop.</summary>
    Open,
}

/// <summary>Every running game holds its content's install.lock open until its process ends, which can
/// be some 35 s after its window closes on a new install (#9473). Setup waits for that game, and never
/// for one the player still has open.</summary>
internal static class RunningGame
{
    internal const string CloseFirst = "Close Mattekar first, then try again.";
    internal const string StillOpen = "Mattekar is open, so Setup cannot change its content. " + CloseFirst;
    internal const string StillClosing =
        "Mattekar has not finished closing, so Setup cannot change its content yet. " + CloseFirst;
    internal const string CouldNotClose =
        "Mattekar could not be closed. Restart your computer, then run Setup again.";

    private const string GameProcessName = "Mattekar-Win64-Shipping";
    private const int SharingViolation = unchecked((int)0x80070020);
    private const int LockViolation = unchecked((int)0x80070021);
    private static readonly TimeSpan PollInterval = TimeSpan.FromMilliseconds(500);
    private static readonly TimeSpan EndLimit = TimeSpan.FromSeconds(10);

    /// <summary>Wait up to limit for the lock. Returns Free once nothing holds it, Open as soon as a game
    /// with a window does, and Closing when the limit passed.</summary>
    internal static async Task<InstallLockState> WaitAsync(string lockPath, TimeSpan limit, CancellationToken ct)
    {
        long started = Environment.TickCount64;
        while (true)
        {
            InstallLockState state = Check(lockPath);
            if (state != InstallLockState.Closing || Environment.TickCount64 - started >= limit.TotalMilliseconds)
            {
                return state;
            }
            await Task.Delay(PollInterval, ct);
        }
    }

    /// <summary>The game program of the version whose processor tools these are.</summary>
    internal static string ProgramFor(string tools) => Path.GetFullPath(Path.Combine(tools, "..", "game", "Mattekar",
        "Binaries", "Win64", GameProcessName + ".exe"));

    /// <summary>End the leftover games that hold the lock: only processes that run gameProgram itself, hold
    /// the lock and show no window. Returns Free once nothing holds it, Open (ending nothing more) when one has
    /// a window, and Closing when it could not be freed.</summary>
    internal static async Task<InstallLockState> ForceCloseAsync(string lockPath, string gameProgram,
        Action<string> log, CancellationToken ct)
    {
        HashSet<uint> holders = ProcessesUsing(lockPath);
        if (HasVisibleWindow(holders))
        {
            return InstallLockState.Open;
        }
        bool ended = false;
        foreach (uint id in holders)
        {
            try
            {
                using Process game = Process.GetProcessById((int)id);
                SafeProcessHandle handle = game.SafeHandle;   // while it is open Windows does not give the id to another
                if (!Runs(handle, gameProgram) || !ProcessesUsing(lockPath).Contains(id))
                {
                    log($"process {id} is not this install's game; left alone");
                    continue;
                }
                if (HasVisibleWindow([id]))
                {
                    return InstallLockState.Open;
                }
                game.Kill();
                ended = true;
                log($"ended the leftover game, process {id}");
            }
            catch (Exception refused) when (refused is Win32Exception or InvalidOperationException or ArgumentException)
            {
                log($"process {id} could not be ended: {refused.Message}");
            }
        }
        return await WaitAsync(lockPath, ended ? EndLimit : TimeSpan.Zero, ct);
    }

    /// <summary>Whether the process runs this very file, however either path is spelled.</summary>
    private static bool Runs(SafeProcessHandle process, string program)
    {
        char[] image = new char[MaximumPath];
        uint length = MaximumPath;
        return QueryFullProcessImageName(process, 0, image, ref length)
            && FinalPath(new string(image, 0, (int)length)) is string running
            && running.Equals(FinalPath(program), StringComparison.OrdinalIgnoreCase);
    }

    private static string? FinalPath(string path)
    {
        try
        {
            using SafeFileHandle file = File.OpenHandle(path, FileMode.Open, FileAccess.Read,
                FileShare.ReadWrite | FileShare.Delete);
            char[] final = new char[MaximumPath];
            uint length = GetFinalPathNameByHandle(file, final, MaximumPath, 0);
            return length is 0 or >= MaximumPath ? null : new string(final, 0, (int)length);
        }
        catch (Exception unreadable) when (unreadable is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    internal static InstallLockState Check(string lockPath)
    {
        try
        {
            // The processor's own test: a game's handle refuses an open that shares nothing.
            using FileStream stream = new(lockPath, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
            return InstallLockState.Free;
        }
        catch (IOException held) when (held.HResult is SharingViolation or LockViolation)
        {
            HashSet<uint> holders = ProcessesUsing(lockPath);
            if (holders.Count == 0)
            {
                holders = RunningGames();
            }
            return HasVisibleWindow(holders) ? InstallLockState.Open : InstallLockState.Closing;
        }
        catch (Exception other) when (other is IOException or UnauthorizedAccessException)
        {
            return InstallLockState.Free;   // missing or denied: waiting would not help, and the processor says why
        }
    }

    /// <summary>The processes with the file open, from Windows' Restart Manager; empty when it cannot say
    /// (Wine) or the holder has just gone.</summary>
    private static HashSet<uint> ProcessesUsing(string path)
    {
        HashSet<uint> found = [];
        if (RmStartSession(out uint session, 0, new char[SessionKeyLength + 1]) != 0)
        {
            return found;
        }
        try
        {
            if (RmRegisterResources(session, 1, [path], 0, IntPtr.Zero, 0, null) != 0)
            {
                return found;
            }
            RmProcessInfo[] processes = [];
            for (int attempt = 0; attempt < 4; attempt++)
            {
                uint count = (uint)processes.Length;
                int result = RmGetList(session, out uint needed, ref count, processes, out _);
                if (result == 0)
                {
                    found.UnionWith(processes.Take((int)count).Select(process => process.ProcessId));
                    break;
                }
                if (result != MoreData)
                {
                    break;
                }
                processes = new RmProcessInfo[needed + 2];   // another game may start in between
            }
        }
        finally
        {
            _ = RmEndSession(session);
        }
        return found;
    }

    /// <summary>Every running game of any install, for when the lock's own holder has no name.</summary>
    private static HashSet<uint> RunningGames()
    {
        HashSet<uint> found = [];
        foreach (Process game in Process.GetProcessesByName(GameProcessName))
        {
            using (game)
            {
                found.Add((uint)game.Id);
            }
        }
        return found;
    }

    private static bool HasVisibleWindow(HashSet<uint> processes)
    {
        bool visible = false;
        EnumWindows((window, parameter) =>
        {
            _ = GetWindowThreadProcessId(window, out uint process);
            visible = processes.Contains(process) && IsWindowVisible(window);
            return !visible;
        }, IntPtr.Zero);
        return visible;
    }

    private const int MaximumPath = 32768;
    private const int MoreData = 234;
    private const int SessionKeyLength = 32;

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct RmProcessInfo
    {
        public uint ProcessId;
        public System.Runtime.InteropServices.ComTypes.FILETIME StartTime;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)] public string ApplicationName;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string ServiceName;
        public int ApplicationType;
        public uint ApplicationStatus;
        public uint TerminalServicesSession;
        [MarshalAs(UnmanagedType.Bool)] public bool Restartable;
    }

    private delegate bool WindowVisitor(IntPtr window, IntPtr parameter);

    [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
    private static extern int RmStartSession(out uint session, int flags, [Out] char[] sessionKey);

    [DllImport("rstrtmgr.dll", CharSet = CharSet.Unicode)]
    private static extern int RmRegisterResources(uint session, uint fileCount, string[] files, uint processCount,
                                                  IntPtr processes, uint serviceCount, string[]? services);

    [DllImport("rstrtmgr.dll")]
    private static extern int RmGetList(uint session, out uint needed, ref uint count,
                                        [In, Out] RmProcessInfo[] processes, out uint rebootReasons);

    [DllImport("rstrtmgr.dll")]
    private static extern int RmEndSession(uint session);

    [DllImport("kernel32.dll", EntryPoint = "QueryFullProcessImageNameW", CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool QueryFullProcessImageName(SafeProcessHandle process, uint flags, [Out] char[] name,
                                                         ref uint length);

    [DllImport("kernel32.dll", EntryPoint = "GetFinalPathNameByHandleW", CharSet = CharSet.Unicode)]
    private static extern uint GetFinalPathNameByHandle(SafeFileHandle file, [Out] char[] path, uint length, uint flags);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool EnumWindows(WindowVisitor visitor, IntPtr parameter);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool IsWindowVisible(IntPtr window);
}
