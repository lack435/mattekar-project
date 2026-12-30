using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace ACSetupWizard;

internal readonly record struct FolderParallelBudget(int MaxParallelFolders, int ExportWorkersPerFolder);

/// <summary>
/// Bounds concurrent DAT folder passes and per-folder export workers by logical CPU cores,
/// available memory (physical RAM and Windows commit headroom), and storage seek penalty so
/// updates scale on multi-core SSD hosts without overcommitting small machines or thrashing HDDs.
/// </summary>
internal static class ParallelFolderBudget
{
    private const int MaxFoldersCap = 4;
    private const ulong BytesPerConcurrentFolder = 4UL << 30;
    // Eight steps hold about 5 GB at once; the processor runs fewer while less is free (#8044).
    private const ulong HighWorkerMemoryThreshold = 8UL << 30;
    private const uint FileShareAll = 0x00000001 | 0x00000002 | 0x00000004;
    private const uint OpenExisting = 3;
    private const uint IoctlStorageQueryProperty = 0x002D1400;
    private const uint StorageDeviceSeekPenaltyProperty = 7;
    private const uint PropertyStandardQuery = 0;

    internal static FolderParallelBudget Compute(
        int folderCount, int logicalCores, ulong availableMemoryBytes, bool noSeekPenalty = true)
    {
        int cores = Math.Max(1, logicalCores);
        int totalWorkers = cores >= 16 && availableMemoryBytes >= HighWorkerMemoryThreshold
            ? 8
            : Math.Clamp((cores + 3) / 4, 1, 4);
        if (folderCount <= 1 || !noSeekPenalty)
        {
            return new FolderParallelBudget(1, totalWorkers);
        }
        int memoryCap = (int)Math.Min(MaxFoldersCap, Math.Max(1UL, availableMemoryBytes / BytesPerConcurrentFolder));
        int coreCap = Math.Clamp(cores / 2, 1, MaxFoldersCap);
        int maxParallel = Math.Clamp(Math.Min(folderCount, Math.Min(memoryCap, coreCap)), 1, MaxFoldersCap);
        int workersPerFolder = Math.Max(1, totalWorkers / maxParallel);
        return new FolderParallelBudget(maxParallel, workersPerFolder);
    }

    /// <summary>
    /// Returns true only when Windows confirms the storage volume backing <paramref name="path"/>
    /// has no seek penalty (SSD/NVMe). Fails closed (false -> stay serial) on spinning disks,
    /// network shares, virtual/unknown volumes, or query errors.
    /// </summary>
    internal static bool HasNoSeekPenalty(string path)
    {
        if (string.IsNullOrWhiteSpace(path))
        {
            return false;
        }
        try
        {
            string probe = ExistingAncestorOrRoot(Path.GetFullPath(path));
            char[] volumeRootBuffer = new char[1024];
            if (!GetVolumePathNameW(probe, volumeRootBuffer, (uint)volumeRootBuffer.Length))
            {
                return false;
            }
            string volumeRoot = NullTerminated(volumeRootBuffer);
            if (volumeRoot.Length == 0)
            {
                return false;
            }
            char[] volumeNameBuffer = new char[1024];
            if (!GetVolumeNameForVolumeMountPointW(volumeRoot, volumeNameBuffer, (uint)volumeNameBuffer.Length))
            {
                return false;
            }
            string volumeDevice = NullTerminated(volumeNameBuffer).TrimEnd('\\');
            if (volumeDevice.Length == 0)
            {
                return false;
            }
            using SafeFileHandle handle = CreateFileW(
                volumeDevice, 0, FileShareAll, IntPtr.Zero, OpenExisting, 0, IntPtr.Zero);
            if (handle.IsInvalid)
            {
                return false;
            }
            StoragePropertyQuery query = new()
            {
                PropertyId = StorageDeviceSeekPenaltyProperty,
                QueryType = PropertyStandardQuery,
            };
            DeviceSeekPenaltyDescriptor descriptor = default;
            if (!DeviceIoControl(
                    handle, IoctlStorageQueryProperty,
                    ref query, (uint)Marshal.SizeOf<StoragePropertyQuery>(),
                    out descriptor, (uint)Marshal.SizeOf<DeviceSeekPenaltyDescriptor>(),
                    out uint bytesReturned, IntPtr.Zero))
            {
                return false;
            }
            return bytesReturned >= 9 && descriptor.Size >= 9 && descriptor.IncursSeekPenalty == 0;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return false;
        }
    }

    private static string ExistingAncestorOrRoot(string fullPath)
    {
        string? current = fullPath;
        while (!string.IsNullOrEmpty(current))
        {
            if (Directory.Exists(current) || File.Exists(current))
            {
                return current;
            }
            string? parent = Path.GetDirectoryName(current);
            if (parent is null || string.Equals(parent, current, StringComparison.Ordinal))
            {
                break;
            }
            current = parent;
        }
        return Path.GetPathRoot(fullPath) ?? fullPath;
    }

    private static string NullTerminated(char[] buffer)
    {
        int zero = Array.IndexOf(buffer, '\0');
        return zero >= 0 ? new string(buffer, 0, zero) : new string(buffer);
    }

    /// <summary>Minimum of available physical RAM and remaining Windows commit charge, or 0 if unavailable.</summary>
    internal static ulong AvailableMemoryBytes()
    {
        MemoryStatusEx status = new() { Length = (uint)Marshal.SizeOf<MemoryStatusEx>() };
        if (!GlobalMemoryStatusEx(ref status) || status.TotalPageFile == 0)
        {
            return 0;
        }
        return Math.Min(status.AvailPhys, status.AvailPageFile);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryStatusEx
    {
        public uint Length;
        public uint MemoryLoad;
        public ulong TotalPhys;
        public ulong AvailPhys;
        public ulong TotalPageFile;
        public ulong AvailPageFile;
        public ulong TotalVirtual;
        public ulong AvailVirtual;
        public ulong AvailExtendedVirtual;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct StoragePropertyQuery
    {
        public uint PropertyId;
        public uint QueryType;
        public uint AdditionalParameters;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct DeviceSeekPenaltyDescriptor
    {
        public uint Version;
        public uint Size;
        public byte IncursSeekPenalty;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GlobalMemoryStatusEx(ref MemoryStatusEx buffer);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetVolumePathNameW(
        string fileName, [Out] char[] volumePathName, uint bufferLength);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetVolumeNameForVolumeMountPointW(
        string volumeMountPoint, [Out] char[] volumeName, uint bufferLength);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern SafeFileHandle CreateFileW(
        string fileName, uint desiredAccess, uint shareMode, IntPtr securityAttributes,
        uint creationDisposition, uint flagsAndAttributes, IntPtr templateFile);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool DeviceIoControl(
        SafeFileHandle device, uint ioControlCode,
        ref StoragePropertyQuery inBuffer, uint inBufferSize,
        out DeviceSeekPenaltyDescriptor outBuffer, uint outBufferSize,
        out uint bytesReturned, IntPtr overlapped);
}
