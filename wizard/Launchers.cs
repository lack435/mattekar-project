using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;

namespace ACSetupWizard;

/// <summary>The programs that started this Setup: for a launch-time update, the earlier version's Setup and the
/// Mattekar.exe that waits for it.</summary>
internal static class Launchers
{
    internal sealed record Ancestor(int Id, string? Image, DateTime Started);

    /// <summary>The process's parents, nearest first. A parent that ended, or whose id a newer process has, ends the list.</summary>
    internal static IReadOnlyList<Ancestor> AncestorsOf(int processId)
    {
        List<Ancestor> found = [];
        try
        {
            using Process self = Process.GetProcessById(processId);
            DateTime childStarted = self.StartTime;
            int child = processId;
            while (found.Count < 8 && ParentOf(child) is int parent && parent > 4 && found.All(entry => entry.Id != parent))
            {
                using Process process = Process.GetProcessById(parent);
                if (process.StartTime > childStarted)
                {
                    break;
                }
                found.Add(new Ancestor(parent, Uninstaller.ImagePath(parent), process.StartTime));
                childStarted = process.StartTime;
                child = parent;
            }
        }
        catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception)
        {
        }
        return found;
    }

    /// <summary>End the launcher that waits for this Setup, when it is exactly this program. It has started no game yet
    /// and holds nothing.</summary>
    internal static bool EndWaiting(string launcher, Action<string> log)
    {
        if (AncestorsOf(Environment.ProcessId).FirstOrDefault(entry => entry.Image is not null
                && Uninstaller.SamePath(entry.Image, launcher)) is not Ancestor waiting)
        {
            return false;
        }
        try
        {
            using Process process = Process.GetProcessById(waiting.Id);
            _ = process.SafeHandle;   // while this handle is open Windows gives the id to no other process
            if (!IsSame(process, waiting))
            {
                return false;   // it ended by itself, and something else has its id
            }
            process.Kill();
            log($"Mattekar moved; ended the launcher that waited for this update (process {waiting.Id})");
            return true;
        }
        catch (Exception exception) when (exception is ArgumentException or InvalidOperationException or Win32Exception)
        {
            log($"the launcher that waited for this update could not be ended: {exception.Message}");
            return false;
        }
    }

    /// <summary>Whether the process, held open by the caller, is still the one that was found.</summary>
    internal static bool IsSame(Process process, Ancestor found) => process.StartTime == found.Started
        && found.Image is not null && Uninstaller.ImagePath(process.Id) is string image && Uninstaller.SamePath(image, found.Image);

    private static int? ParentOf(int processId)
    {
        IntPtr process = OpenProcess(0x1000, false, processId);   // PROCESS_QUERY_LIMITED_INFORMATION
        if (process == IntPtr.Zero)
        {
            return null;
        }
        try
        {
            return NtQueryInformationProcess(process, 0, out BasicInformation information, Marshal.SizeOf<BasicInformation>(), out _) == 0
                ? (int)information.ParentId : null;
        }
        finally
        {
            CloseHandle(process);
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct BasicInformation
    {
        public IntPtr ExitStatus;
        public IntPtr Peb;
        public IntPtr Affinity;
        public IntPtr BasePriority;
        public IntPtr Id;
        public IntPtr ParentId;
    }

    [DllImport("ntdll.dll")]
    private static extern int NtQueryInformationProcess(IntPtr process, int kind, out BasicInformation information, int size, out int read);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr OpenProcess(uint access, [MarshalAs(UnmanagedType.Bool)] bool inherit, int processId);

    [DllImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CloseHandle(IntPtr handle);
}
