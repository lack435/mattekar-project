using System.Buffers.Binary;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using Microsoft.Win32.SafeHandles;

namespace ACSetupWizard;

/// <summary>A further game data folder's archives leave out the records the default folder's hold too, and read
/// them from that archive, hard-linked beside them (tools/rendition/shared_archives_v1.py, #10448).</summary>
internal static class SharedArchives
{
    private const int HeaderBytes = 256;
    private const int SharedMinorVersion = 2;

    /// <summary>False when an archive of the slot's active set shares records with one that is missing or
    /// damaged: the folder must be prepared again. The game has the same check.</summary>
    internal static bool AreComplete(string slotRoot)
    {
        string pointer = Path.Combine(slotRoot, "active.json");
        if (!File.Exists(pointer))
        {
            return true;   // whether a slot is there at all is not decided here
        }
        using JsonDocument active = JsonDocument.Parse(File.ReadAllBytes(pointer));
        string folder = Path.Combine(slotRoot,
            active.RootElement.GetProperty("set_relative_path").GetString()!.Replace('/', Path.DirectorySeparatorChar), "AcAssets");
        return !Directory.Exists(folder) || Directory.EnumerateFiles(folder, "*.accontent").All(HasBase);
    }

    private static bool HasBase(string archive)
    {
        if (ReadHeader(archive, out _) is not byte[] header
            || BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(10)) != SharedMinorVersion)
        {
            return true;
        }
        ReadOnlySpan<byte> id = header.AsSpan(232, 24);
        string name = Path.Combine(Path.GetDirectoryName(archive)!, "shared", Convert.ToHexStringLower(id[..8]) + ".accontent");
        return File.Exists(name) && ReadHeader(name, out long length) is byte[] shared
            && SHA256.HashData(shared.AsSpan(0, 200)).AsSpan(0, id.Length).SequenceEqual(id)
            && BinaryPrimitives.ReadInt64LittleEndian(shared.AsSpan(24)) == length;
    }

    /// <summary>The same for every hard link of one file; null when it cannot be read.</summary>
    internal static (uint Volume, ulong File)? FileIdentity(string path)
    {
        try
        {
            using SafeFileHandle handle = File.OpenHandle(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            return GetFileInformationByHandle(handle, out FileInformation found)
                ? (found.VolumeSerialNumber, ((ulong)found.FileIndexHigh << 32) | found.FileIndexLow) : null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    /// <summary>The space the file takes on the drive: Setup lets Windows compress some (compact_files_v1.py).</summary>
    internal static long BytesOnDisk(FileInfo file)
    {
        uint low = GetCompressedFileSizeW(file.FullName, out uint high);
        return low == uint.MaxValue && Marshal.GetLastPInvokeError() != 0 ? file.Length : ((long)high << 32) | low;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern uint GetCompressedFileSizeW(string path, out uint high);

    // BY_HANDLE_FILE_INFORMATION
    [StructLayout(LayoutKind.Sequential)]
    private struct FileInformation
    {
        public uint FileAttributes;
        public System.Runtime.InteropServices.ComTypes.FILETIME CreationTime, LastAccessTime, LastWriteTime;
        public uint VolumeSerialNumber, FileSizeHigh, FileSizeLow, NumberOfLinks, FileIndexHigh, FileIndexLow;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetFileInformationByHandle(SafeFileHandle file, out FileInformation information);

    private static byte[]? ReadHeader(string path, out long length)
    {
        using FileStream file = new(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, 1);
        length = file.Length;
        byte[] header = new byte[HeaderBytes];
        return file.ReadAtLeast(header, header.Length, throwOnEndOfStream: false) == header.Length ? header : null;
    }
}
