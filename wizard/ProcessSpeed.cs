using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;

namespace ACSetupWizard;

/// <summary>
/// Keeps setup's windowless children off Windows' background throttling (#7304). Windows 11
/// treats a windowless process as low-importance work (EcoQoS) and, on a hybrid Intel CPU, runs
/// it on the efficiency cores at low clocks: datpipe's map source identity took 33 s that way on
/// an i7-12700K and 18 s opted out. The opt-out is per process, never inherited. Best effort:
/// a Windows that refuses it keeps the default.
/// </summary>
internal static class ProcessSpeed
{
    private const int ProcessPowerThrottling = 4;
    private const uint PowerThrottlingCurrentVersion = 1;
    private const uint PowerThrottlingExecutionSpeed = 0x1;

    [StructLayout(LayoutKind.Sequential)]
    private struct PowerThrottlingState
    {
        public uint Version;
        public uint ControlMask;
        public uint StateMask;
    }

    /// <summary>Opt `process` out of execution-speed throttling; false when Windows refused.</summary>
    public static bool RunAtFullSpeed(Process process)
    {
        // Control execution speed, with its state off: the process is never speed-throttled.
        PowerThrottlingState state = new()
        {
            Version = PowerThrottlingCurrentVersion,
            ControlMask = PowerThrottlingExecutionSpeed,
            StateMask = 0,
        };
        try
        {
            return SetProcessInformation(process.Handle, ProcessPowerThrottling, ref state,
                (uint)Marshal.SizeOf<PowerThrottlingState>());
        }
        catch (Exception exception) when (exception is InvalidOperationException
            or Win32Exception or EntryPointNotFoundException)
        {
            return false;
        }
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool SetProcessInformation(IntPtr process, int informationClass,
        ref PowerThrottlingState information, uint size);
}
