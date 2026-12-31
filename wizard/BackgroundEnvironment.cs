using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace ACSetupWizard;

/// <summary>
/// OS environment guards and per-root coordination for background updates (#9913):
/// - Metered network detection (Windows INetworkCostManager; fail-safe false when unavailable)
/// - Battery saver detection (Win32 GetSystemPowerStatus.SystemStatusFlag)
/// - Low CPU/I/O/memory priority (IDLE_PRIORITY_CLASS + PROCESS_MODE_BACKGROUND_BEGIN)
/// - Per-root Win32 named stop events (isolated across Test/Beta/scratch roots; matched in front_door.h)
/// - Game-process presence detection (watched host PID + RunningGame install.lock)
/// </summary>
public static class BackgroundEnvironment
{
    private const uint IdlePriorityClass = 0x00000040;
    private const uint BelowNormalPriorityClass = 0x00004000;
    private const uint ProcessModeBackgroundBegin = 0x00100000;
    private const uint ProcessModeBackgroundEnd = 0x00200000;
    private const uint EventModifyState = 0x0002;

    // NLM_CONNECTION_COST flags from netlistmgr.h.
    private const uint NlmConnectionCostFixed = 0x00000002;
    private const uint NlmConnectionCostVariable = 0x00000004;
    private const uint NlmConnectionCostOverDataLimit = 0x00010000;
    private const uint NlmConnectionCostCongested = 0x00020000;
    private const uint NlmConnectionCostRoaming = 0x00040000;
    private const uint MeteredCostMask = NlmConnectionCostFixed | NlmConnectionCostVariable
        | NlmConnectionCostOverDataLimit | NlmConnectionCostCongested | NlmConnectionCostRoaming;

    /// <summary>Deterministic 16-hex root identifier (64-bit FNV-1a over ASCII-uppercased UTF-16LE
    /// trimmed full path), identical to <c>front_door::RootEventSuffix</c> in bridge/tools/front_door.h.
    /// Only ASCII a-z is folded so C++ and C# always match regardless of OS/CRT locale.</summary>
    public static string RootEventSuffix(string root)
    {
        string normalized = NormalizeRootForHash(root);
        ulong hash = 0xcbf29ce484222325UL;
        foreach (char ch in normalized)
        {
            char upper = ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch;
            hash ^= (byte)(upper & 0xFF);
            hash *= 0x100000001b3UL;
            hash ^= (byte)((upper >> 8) & 0xFF);
            hash *= 0x100000001b3UL;
        }
        return hash.ToString("x16");
    }

    internal static string NormalizeRootForHash(string root)
    {
        string full = Path.GetFullPath(root).Replace('/', '\\');
        while (full.Length > 3 && full.EndsWith('\\'))
        {
            full = full[..^1];
        }
        return full;
    }

    /// <summary>Hard-stop event for this install root: stops both downloading and preparing
    /// (setting turned off, DAT folder edited, uninstall).</summary>
    public static string HardStopEventName(string root) => $"Local\\MattekarBgStop-{RootEventSuffix(root)}";

    /// <summary>Prepare-stop event for this install root: stops post-quit preparation immediately
    /// when the player starts Mattekar again (leaving playing-time download unaffected).</summary>
    public static string PrepareStopEventName(string root) => $"Local\\MattekarBgPrepareStop-{RootEventSuffix(root)}";

    /// <summary>Signal any running background updater for <paramref name="root"/> to stop immediately.</summary>
    public static void SignalHardStop(string root) => SignalNamedEvent(HardStopEventName(root));

    /// <summary>Signal any post-quit preparer for <paramref name="root"/> to stop immediately so
    /// launching the game is never delayed.</summary>
    public static void SignalPrepareStop(string root) => SignalNamedEvent(PrepareStopEventName(root));

    private static void SignalNamedEvent(string name)
    {
        try
        {
            using SafeWaitHandle handle = OpenEvent(EventModifyState, false, name);
            if (!handle.IsInvalid)
            {
                SetEvent(handle);
            }
        }
        catch (Exception exception) when (exception is Win32Exception or IOException or UnauthorizedAccessException)
        {
        }
    }

    /// <summary>Create (or open) a manual-reset named event in the unsignaled state for the active
    /// background worker to listen on.</summary>
    internal static EventWaitHandle CreateResetEvent(string name)
    {
        EventWaitHandle handle = new(initialState: false, EventResetMode.ManualReset, name);
        handle.Reset();
        return handle;
    }

    /// <summary>Whether Windows currently marks the default network connection as metered
    /// (fixed/variable data plan, over limit, congested, or roaming).</summary>
    public static bool IsNetworkMetered()
    {
        try
        {
            Type? managerType = Type.GetTypeFromCLSID(new Guid("DCB00C01-570F-4A9B-8D69-199FDBA5723B"));
            if (managerType is null)
            {
                return false;
            }
            object? instance = Activator.CreateInstance(managerType);
            if (instance is null)
            {
                return false;
            }
            try
            {
                if (instance is INetworkCostManager costManager)
                {
                    int hr = costManager.GetCost(out uint cost, IntPtr.Zero);
                    return hr == 0 && (cost & MeteredCostMask) != 0;
                }
            }
            finally
            {
                Marshal.FinalReleaseComObject(instance);
            }
        }
        catch (Exception)
        {
            // COM unavailable (e.g. Wine/Proton or restricted service): fail safe to non-metered.
        }
        return false;
    }

    /// <summary>Whether the PC runs on its battery; false where Windows does not know.</summary>
    internal static bool IsOnBattery() => GetSystemPowerStatus(out SystemPowerStatus status) && status.ACLineStatus == 0;

    /// <summary>Whether Windows Battery Saver / Energy Saver is currently active.</summary>
    public static bool IsBatterySaverOn()
    {
        try
        {
            if (GetSystemPowerStatus(out SystemPowerStatus status))
            {
                return (status.SystemStatusFlag & 1) != 0;
            }
        }
        catch (Exception)
        {
        }
        return false;
    }

    /// <summary>Drop this process to idle CPU, low I/O, and low memory priority for quiet
    /// background downloading while the game runs.</summary>
    public static void EnterQuietBackgroundMode()
    {
        IntPtr current = GetCurrentProcess();
        SetPriorityClass(current, IdlePriorityClass);
        SetPriorityClass(current, ProcessModeBackgroundBegin);
    }

    /// <summary>Leave Windows background I/O mode and run at BelowNormal priority for post-quit
    /// preparation so the player's desktop stays responsive while preparation finishes promptly.</summary>
    public static void EnterLowPriorityPrepareMode()
    {
        IntPtr current = GetCurrentProcess();
        SetPriorityClass(current, ProcessModeBackgroundEnd);
        SetPriorityClass(current, BelowNormalPriorityClass);
    }

    /// <summary>Lower a child process (python / datpipe) to BelowNormal priority, ignoring exit races.</summary>
    public static void SetChildLowPriority(Process process)
    {
        try
        {
            process.PriorityClass = ProcessPriorityClass.BelowNormal;
        }
        catch (Exception exception) when (exception is InvalidOperationException or Win32Exception or NotSupportedException)
        {
        }
    }

    /// <summary>Whether any game process is currently holding <c>install.lock</c> under the current
    /// version of <paramref name="root"/> (or <paramref name="watchedPid"/> is still alive).</summary>
    public static bool IsAnyGameRunning(string root, int? watchedPid = null)
    {
        if (watchedPid is int pid && IsProcessAlive(pid))
        {
            return true;
        }
        string? current = PlayerLayout.CurrentVersion(root);
        if (current is null)
        {
            return false;
        }
        string lockPath = Path.Combine(PlayerLayout.VersionDirectory(root, current), "game", "install.lock");
        if (!File.Exists(lockPath))
        {
            return false;
        }
        return RunningGame.Check(lockPath) != InstallLockState.Free;
    }

    /// <summary>Whether the given OS process ID is still running.</summary>
    public static bool IsProcessAlive(int pid)
    {
        if (pid <= 0)
        {
            return false;
        }
        try
        {
            using Process process = Process.GetProcessById(pid);
            return !process.HasExited;
        }
        catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception)
        {
            return false;
        }
    }

    /// <summary>Conservative folder/export budget for post-quit low-priority preparation: at most
    /// a quarter of host cores (never starving desktop use), always serial on seek-penalty storage.</summary>
    internal static FolderParallelBudget BackgroundPrepareBudget(int folderCount, int logicalCpus,
                                                                 ulong availableMemoryBytes, bool noSeekPenalty)
    {
        int cappedCpus = Math.Max(2, logicalCpus / 4);
        FolderParallelBudget raw = ParallelFolderBudget.Compute(folderCount, cappedCpus, availableMemoryBytes, noSeekPenalty);
        return new FolderParallelBudget(Math.Min(raw.MaxParallelFolders, 2), Math.Min(raw.ExportWorkersPerFolder, 4));
    }

    [ComImport]
    [Guid("DCB00008-570F-4A9B-8D69-199FDBA5723B")]
    [InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface INetworkCostManager
    {
        [PreserveSig]
        int GetCost(out uint pCost, IntPtr pDestIPAddr);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct SystemPowerStatus
    {
        public byte ACLineStatus;
        public byte BatteryFlag;
        public byte BatteryLifePercent;
        public byte SystemStatusFlag;
        public uint BatteryLifeTime;
        public uint BatteryFullLifeTime;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetSystemPowerStatus(out SystemPowerStatus lpSystemPowerStatus);

    [DllImport("kernel32.dll")]
    private static extern IntPtr GetCurrentProcess();

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetPriorityClass(IntPtr hProcess, uint dwPriorityClass);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeWaitHandle OpenEvent(uint dwDesiredAccess, bool bInheritHandle, string lpName);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetEvent(SafeWaitHandle hEvent);
}
