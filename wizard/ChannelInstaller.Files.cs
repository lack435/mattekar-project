using System.Buffers;
using System.Collections.Concurrent;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;

namespace ACSetupWizard;

public sealed partial class ChannelInstaller
{
    /// <summary>target becomes the same bytes as source: a hardlink (installed files are never
    /// written, so versions and duplicate paths can share one), or a copy where the volume
    /// cannot link. An existing target is replaced by rename.</summary>
    public static void LinkOrCopy(string source, string target)
    {
        // Creating a hardlink at an unoccupied name is already atomic. The
        // temporary name is only needed to copy or replace an existing target.
        if (CreateHardLinkW(target, source, IntPtr.Zero))
        {
            return;
        }
        string partial = TemporaryPath(target);
        try
        {
            if (!CreateHardLinkW(partial, source, IntPtr.Zero))
            {
                File.Copy(source, partial, overwrite: true);
            }
            ReplaceName(partial, target);
        }
        finally
        {
            File.Delete(partial);
        }
    }

    /// <summary>Rename source over target, also when target is read-only: Windows refuses that,
    /// and under Proton every name of a Local-set file reports read-only once activation seals it
    /// (Wine keeps the seal as Unix mode bits, #7802). The attribute belongs to the file, so
    /// clearing it lifts it from the file's other names too; nothing rewrites those in place.</summary>
    internal static void ReplaceName(string source, string target)
    {
        try
        {
            File.Move(source, target, overwrite: true);
        }
        catch (UnauthorizedAccessException) when (ClearReadOnly(target))
        {
            File.Move(source, target, overwrite: true);
        }
    }

    private static bool ClearReadOnly(string path)
    {
        FileInfo info = new(path);
        if (!info.Exists || info.Attributes.HasFlag(FileAttributes.ReparsePoint)
            || !info.Attributes.HasFlag(FileAttributes.ReadOnly))
        {
            return false;
        }
        info.Attributes &= ~FileAttributes.ReadOnly;
        return true;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CreateHardLinkW(string newFile, string existingFile, IntPtr securityAttributes);

    /// <summary>A transfer's temporary name, beside its target: a random GUID no release can
    /// name in advance. Beside, not in a separate folder: renaming a new file into another
    /// folder costs a synchronous antivirus scan (measured: about 5 ms a file, 7x slower over a
    /// release's 19,000 small files).</summary>
    private static string TemporaryPath(string path) => $"{path}.{Guid.NewGuid():N}{TemporarySuffix}";

    private const string TemporarySuffix = ".partial";

    /// <summary>Temporary files an interrupted run left behind (the release's own files are
    /// never touched, whatever their names).</summary>
    private static void RemoveTemporaryFiles(string versionDirectory, IReadOnlyList<ReleaseFile> files)
    {
        HashSet<string> listed = new(files.Select(file => TargetPath(versionDirectory, file.Path)),
                                     StringComparer.OrdinalIgnoreCase);
        // Never through a junction: AllDirectories alone would follow one out of the folder.
        EnumerationOptions walk = new()
        {
            RecurseSubdirectories = true,
            AttributesToSkip = FileAttributes.ReparsePoint,
        };
        foreach (string path in Directory.EnumerateFiles(versionDirectory, "*" + TemporarySuffix, walk))
        {
            string name = Path.GetFileName(path)[..^TemporarySuffix.Length];
            int dot = name.LastIndexOf('.');
            if (dot >= 0 && name.Length - dot - 1 == 32 && Guid.TryParseExact(name[(dot + 1)..], "N", out _)
                && !listed.Contains(path))
            {
                File.Delete(path);
            }
        }
    }

    /// <summary>Create the target's folders under the version folder, refusing to go through
    /// a junction or symlink: lexical containment alone would let one redirect the write. Each
    /// folder is checked once per run.</summary>
    private static void CreateParents(string versionDirectory, string path,
                                      ConcurrentDictionary<string, bool> checkedFolders)
    {
        string root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(versionDirectory));
        List<string> chain = new();
        for (string? directory = Path.GetDirectoryName(path);
             directory is not null && directory.Length > root.Length;
             directory = Path.GetDirectoryName(directory))
        {
            chain.Add(directory);
        }
        chain.Reverse();
        foreach (string directory in chain)
        {
            if (checkedFolders.ContainsKey(directory))
            {
                continue;
            }
            Directory.CreateDirectory(directory);
            RequireNoReparsePoint(directory);
            checkedFolders[directory] = true;
        }
        if (File.Exists(path) && File.GetAttributes(path).HasFlag(FileAttributes.ReparsePoint))
        {
            File.Delete(path);   // a link where a release file belongs: replace it, never follow it
        }
    }

    private static void RequireNoReparsePoint(string directory)
    {
        if (new DirectoryInfo(directory).Attributes.HasFlag(FileAttributes.ReparsePoint))
        {
            throw new InvalidDataException(
                $"{directory} is a junction or link; setup does not install through one");
        }
    }

    /// <summary>The file's full path under the version folder; never outside it.</summary>
    public static string TargetPath(string versionDirectory, string releasePath)
    {
        PlayerRelease.CheckReleasePath(releasePath);
        string root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(versionDirectory))
            + Path.DirectorySeparatorChar;
        string full = Path.GetFullPath(Path.Combine(root, releasePath.Replace('/', Path.DirectorySeparatorChar)));
        if (!full.StartsWith(root, StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidDataException($"unsafe release path: {releasePath}");
        }
        return full;
    }

    private static FileStream? OpenContentOfExpectedSize(string path, ReleaseFile file, bool asynchronous)
    {
        FileInfo info = new(path);
        if (!info.Exists || info.Length != file.Size
            || info.Attributes.HasFlag(FileAttributes.ReparsePoint))
        {
            return null;
        }
        return new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read,
            asynchronous ? TransferBufferBytes : 1,
            FileOptions.SequentialScan | (asynchronous ? FileOptions.Asynchronous : FileOptions.None));
    }

    private static async Task<bool> HasContentAsync(string path, ReleaseFile file, CancellationToken ct)
    {
        await using FileStream? stream = OpenContentOfExpectedSize(path, file, asynchronous: true);
        return stream is not null && Convert.ToHexStringLower(await SHA256.HashDataAsync(stream, ct)) == file.Sha256;
    }

    // Install workers already run off the UI thread. Keep an entire local hash
    // on its worker and avoid scheduling a continuation for each disk read.
    private static bool HasInstalledContent(string path, ReleaseFile file, CancellationToken ct)
    {
        using FileStream? stream = OpenContentOfExpectedSize(path, file, asynchronous: false);
        if (stream is null)
        {
            return false;
        }
        byte[] buffer = ArrayPool<byte>.Shared.Rent(TransferBufferBytes);
        try
        {
            using IncrementalHash digest = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            while (true)
            {
                ct.ThrowIfCancellationRequested();
                int read = stream.Read(buffer);
                if (read == 0)
                {
                    return Convert.ToHexStringLower(digest.GetHashAndReset()) == file.Sha256;
                }
                digest.AppendData(buffer.AsSpan(0, read));
            }
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
    }
}
