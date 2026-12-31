using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace ACSetupWizard;

/// <summary>How the folder worker may work now, as the running games say (#10296).</summary>
internal enum FolderPace
{
    /// <summary>No game is past its server list, or a login waits for a folder.</summary>
    Full,
    /// <summary>Someone plays.</summary>
    Quiet,
    /// <summary>Someone plays, and their game can spare nothing now.</summary>
    Held,
}

/// <summary>
/// The worker process and everything it starts, as one Windows job (#10296). Quiet: idle priority, efficiency
/// mode, the lowest disk and memory priority. It can be held still as a whole, and ends as a whole, so a worker
/// that crashes leaves nothing behind, held or running.
/// </summary>
internal sealed class QuietWork
{
    private const uint LimitKillOnJobClose = 0x2000;
    private const uint IdlePriorityClass = 0x40;
    private const uint NormalPriorityClass = 0x20;
    private const uint ProcessAccess = 0x0800 | 0x0200 | 0x1000;   // suspend and resume, set information, query limited
    private const int JobBasicProcessIdList = 3;
    private const int JobExtendedLimitInformation = 9;
    private const int ProcessMemoryPriority = 0;
    private const int ProcessPowerThrottling = 4;
    private const int ProcessIoPriority = 33;
    private const int MaximumProcesses = 256;
    private const uint Synchronize = 0x00100000;
    private const int AccessDenied = 5;
    private const int MoreData = 234;

    private static QuietWork? s_joined;

    private readonly object _gate = new();
    private readonly SafeFileHandle _job;
    /// <summary>The processes held still, with handles so that a number used again is never mistaken for one.</summary>
    private readonly Dictionary<int, SafeProcessHandle> _held = [];
    private bool _isQuiet;

    private QuietWork(SafeFileHandle job) => _job = job;

    /// <summary>Threads each child may use beside a game.</summary>
    internal static int QuietThreads(int logicalCores) => Math.Clamp(logicalCores / 4, 1, 4);

    /// <summary>What the games of this install say. Each holds a named object open as long as it means it, so a game
    /// that crashes stops meaning it too.</summary>
    internal static FolderPace ReadPace(string root) =>
        Exists(LoginWaitsName(root)) || !Exists(PlayingName(root)) ? FolderPace.Full
        : Exists(HoldName(root)) ? FolderPace.Held : FolderPace.Quiet;

    // The same names as in the game (AcWaitingFolders.cpp).
    internal static string LoginWaitsName(string root) => $"Local\\MattekarBgLoginWaits-{BackgroundEnvironment.RootEventSuffix(root)}";
    internal static string PlayingName(string root) => $"Local\\MattekarBgPlaying-{BackgroundEnvironment.RootEventSuffix(root)}";
    internal static string HoldName(string root) => $"Local\\MattekarBgHold-{BackgroundEnvironment.RootEventSuffix(root)}";

    private static bool Exists(string name)
    {
        using SafeWaitHandle handle = OpenEventW(Synchronize, false, name);
        return !handle.IsInvalid || Marshal.GetLastWin32Error() == AccessDenied;   // an elevated game's
    }

    /// <summary>Put this process in a job of its own, for good. Null when Windows refuses; then nothing may run beside a game.</summary>
    internal static QuietWork? Join()
    {
        SafeFileHandle job = CreateJobObjectW(IntPtr.Zero, null);
        QuietWork work = new(job);
        if (!job.IsInvalid && LimitJob(job) && AssignProcessToJobObject(job, GetCurrentProcess()))
        {
            // The last handle ends every process of the job, this one too: it stays open until the process exits.
            return s_joined = work;
        }
        job.Dispose();
        return null;
    }

    /// <summary>Go on at this pace. What this process starts later is brought in line by <see cref="Keep"/>.</summary>
    internal void Begin(bool isQuiet)
    {
        lock (_gate)
        {
            _isQuiet = isQuiet;
            Release();
            using Process self = Process.GetCurrentProcess();
            Apply(self.SafeHandle, isQuiet);
        }
    }

    /// <summary>Bring every process of the job in line. Called several times a second: the exporter's processes come
    /// and go, and set a speed of their own.</summary>
    internal void Keep(bool isHeld)
    {
        lock (_gate)
        {
            if (!_isQuiet)
            {
                return;
            }
            if (!isHeld)
            {
                Release();
            }
            foreach (int id in ProcessIds())
            {
                if (id == Environment.ProcessId || _held.ContainsKey(id))
                {
                    continue;
                }
                SafeProcessHandle process = OpenProcess(ProcessAccess, false, (uint)id);
                if (process.IsInvalid)
                {
                    process.Dispose();
                    continue;
                }
                Apply(process, isQuiet: true);
                if (isHeld && NtSuspendProcess(process) >= 0)
                {
                    _held.Add(id, process);
                }
                else
                {
                    process.Dispose();
                }
            }
        }
    }

    /// <summary>Hold nothing any more and leave this process its normal speed: what is to be ended must end at once,
    /// also beside a game that needs every core.</summary>
    internal void End() => Begin(isQuiet: false);

    private void Release()
    {
        foreach (SafeProcessHandle process in _held.Values)
        {
            NtResumeProcess(process);
            process.Dispose();
        }
        _held.Clear();
    }

    private static bool LimitJob(SafeFileHandle job)
    {
        ExtendedLimits limits = new() { LimitFlags = LimitKillOnJobClose };
        return SetInformationJobObject(job, JobExtendedLimitInformation, ref limits, (uint)Marshal.SizeOf<ExtendedLimits>());
    }

    private static void Apply(SafeProcessHandle process, bool isQuiet)
    {
        SetPriorityClass(process, isQuiet ? IdlePriorityClass : NormalPriorityClass);
        // Efficiency mode on, or back to what Windows decides.
        PowerThrottling speed = new() { Version = 1, ControlMask = isQuiet ? 1u : 0u, StateMask = isQuiet ? 1u : 0u };
        SetProcessInformation(process, ProcessPowerThrottling, ref speed, (uint)Marshal.SizeOf<PowerThrottling>());
        uint memory = isQuiet ? 1u : 5u;   // very low, or normal
        SetProcessInformation(process, ProcessMemoryPriority, ref memory, sizeof(uint));
        uint disk = isQuiet ? 0u : 2u;     // very low, or normal
        NtSetInformationProcess(process, ProcessIoPriority, ref disk, sizeof(uint));
    }

    private int[] ProcessIds()
    {
        // Two counts, then as many numbers of pointer size.
        IntPtr[] list = new IntPtr[1 + MaximumProcesses];
        if (!QueryInformationJobObject(_job, JobBasicProcessIdList, list, (uint)(list.Length * IntPtr.Size), IntPtr.Zero)
            && Marshal.GetLastWin32Error() != MoreData)   // the first ones are there then
        {
            return [];
        }
        int count = Math.Min((int)(list[0].ToInt64() >> 32), MaximumProcesses);
        return list.Skip(1).Take(count).Select(id => (int)id.ToInt64()).ToArray();
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct ExtendedLimits
    {
        public long PerProcessUserTimeLimit;
        public long PerJobUserTimeLimit;
        public uint LimitFlags;
        public UIntPtr MinimumWorkingSetSize;
        public UIntPtr MaximumWorkingSetSize;
        public uint ActiveProcessLimit;
        public UIntPtr Affinity;
        public uint PriorityClass;
        public uint SchedulingClass;
        public ulong ReadOperationCount;
        public ulong WriteOperationCount;
        public ulong OtherOperationCount;
        public ulong ReadTransferCount;
        public ulong WriteTransferCount;
        public ulong OtherTransferCount;
        public UIntPtr ProcessMemoryLimit;
        public UIntPtr JobMemoryLimit;
        public UIntPtr PeakProcessMemoryUsed;
        public UIntPtr PeakJobMemoryUsed;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PowerThrottling
    {
        public uint Version;
        public uint ControlMask;
        public uint StateMask;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeFileHandle CreateJobObjectW(IntPtr attributes, string? name);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetInformationJobObject(SafeFileHandle job, int kind, ref ExtendedLimits limits, uint size);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool QueryInformationJobObject(SafeFileHandle job, int kind, [Out] IntPtr[] list, uint size, IntPtr returned);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool AssignProcessToJobObject(SafeFileHandle job, IntPtr process);

    [DllImport("kernel32.dll")]
    private static extern IntPtr GetCurrentProcess();

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern SafeProcessHandle OpenProcess(uint access, bool inherit, uint id);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeWaitHandle OpenEventW(uint access, bool inherit, string name);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetPriorityClass(SafeProcessHandle process, uint priorityClass);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetProcessInformation(SafeProcessHandle process, int kind, ref PowerThrottling value, uint size);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetProcessInformation(SafeProcessHandle process, int kind, ref uint value, uint size);

    [DllImport("ntdll.dll")]
    private static extern int NtSetInformationProcess(SafeProcessHandle process, int kind, ref uint value, uint size);

    [DllImport("ntdll.dll")]
    private static extern int NtSuspendProcess(SafeProcessHandle process);

    [DllImport("ntdll.dll")]
    private static extern int NtResumeProcess(SafeProcessHandle process);
}
