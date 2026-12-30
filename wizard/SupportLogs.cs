using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Xml;
using System.Xml.Linq;

namespace ACSetupWizard;

internal static class SupportLogs
{
    internal const string ActionText = "Save logs for support";
    internal const string Command = "--save-logs";

    // The game and launcher support both native and legacy logins. As with in-game feedback,
    // drop command lines and credential-bearing lines, plus the arbitrary output of Decal mods.
    private static readonly Regex PrivateLine = new(
        @"command[\s_-]*line|password|passwd|credential|token|authorization|\bsecret\b|api[\s_-]*key|"
        + @"(?:^|\s)-v(?:[=\s]|$)|LogAcDecalHost:|LogAcNativeCreation:|LogAcNativeCharacterErrors:|\bCmd:|ac\.Native\.Say",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex Url = new(@"https?://[^\s""'<>]+", RegexOptions.IgnoreCase);

    private static readonly HashSet<string> CrashFields = new(StringComparer.Ordinal)
    {
        "CrashGUID", "CrashType", "ErrorMessage", "CallStack", "PortableCallStack", "EngineVersion",
        "BuildVersion", "SecondsSinceStart", "IsAssert", "IsEnsure", "IsGPUCrash",
    };

    internal static async Task<bool> SaveAndShowAsync(string root, string? channel, Window? owner)
    {
        string zip;
        try
        {
            string desktop = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
            if (desktop.Length == 0)
            {
                throw new DirectoryNotFoundException("Windows could not find your Desktop.");
            }
            zip = await Task.Run(() => Save(root, desktop, DateTime.Now, channel));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
        {
            CodexDialog.Message("Mattekar Support", "Could not save the logs", error.Message).ShowOver(owner);
            return false;
        }

        try
        {
            Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{zip}\""))?.Dispose();
        }
        catch (System.ComponentModel.Win32Exception)
        {
            // The zip is ready to send even if Explorer cannot start.
        }
        CodexDialog.Message("Mattekar Support", "Send this file to us",
            $"Saved on your Desktop as {Path.GetFileName(zip)}. Attach this zip when you contact Mattekar support.")
            .ShowOver(owner);
        return true;
    }

    internal static string Save(string root, string destination, DateTime savedAt, string? channel = null)
    {
        string? version = PlayerLayout.CurrentVersion(root);
        channel ??= PlayerLayout.CurrentChannel(root) ?? PlayerLayout.ReadUpdateSettings(root)?.Channel;
        string fileName = "Mattekar-support-" + savedAt.ToString("yyyy-MM-dd-HHmm", CultureInfo.InvariantCulture);
        string stagingPath = Path.Combine(destination, $".Mattekar-support-{Guid.NewGuid():N}.tmp");
        try
        {
            using (FileStream file = new(stagingPath, FileMode.CreateNew))
            using (ZipArchive archive = new(file, ZipArchiveMode.Create))
            {
                List<string> skipped = [];
                void Add(string relativePath, bool crashContext = false)
                {
                    string source = Path.Combine(root, relativePath);
                    if (!File.Exists(source) || !CanReadPath(root, relativePath))
                    {
                        return;
                    }
                    try
                    {
                        using FileStream log = new(source, FileMode.Open, FileAccess.Read,
                                                   FileShare.ReadWrite | FileShare.Delete);
                        XElement? crash = crashContext ? ReadCrashContext(log) : null;
                        ZipArchiveEntry entry = archive.CreateEntry(relativePath.Replace('\\', '/'));
                        using StreamWriter writer = new(entry.Open());
                        if (crash is not null)
                        {
                            writer.Write(crash);
                        }
                        else
                        {
                            using StreamReader reader = new(log);
                            CopyLog(reader, writer);
                        }
                    }
                    catch (Exception error) when (error is IOException or UnauthorizedAccessException or XmlException)
                    {
                        skipped.Add(relativePath);
                    }
                }

                foreach (string log in new[]
                         {
                             PlayerLayout.LogFileName, PlayerLayout.PreviousLogFileName,
                             PlayerLayout.FoldersLogFileName, PlayerLayout.PreviousFoldersLogFileName,
                             "update-check.log", "frontdoor.log", InstallMove.LogFileName,
                         })
                {
                    Add(log);
                }
                if (version is not null)
                {
                    string game = Path.Combine("versions", version, "game");
                    foreach (FileInfo log in Files(root, game, "MattekarHost*.log"))
                    {
                        Add(Path.Combine(game, log.Name));
                    }
                }

                string logs = Path.Combine("Saved", "Logs");
                Add(Path.Combine(logs, "Mattekar.log"));
                foreach (FileInfo log in Files(root, logs, "Mattekar*.log")
                         .Where(log => !log.Name.Equals("Mattekar.log", StringComparison.OrdinalIgnoreCase))
                         .OrderByDescending(log => log.LastWriteTimeUtc).Take(3))
                {
                    Add(Path.Combine(logs, log.Name));
                }

                // A crash folder can contain arbitrary process memory and config copies. Keep only
                // the crash log and selected diagnostic fields from Unreal's crash context.
                string crashes = Path.Combine("Saved", "Crashes");
                if (CanReadPath(root, crashes))
                {
                    foreach (DirectoryInfo crash in new DirectoryInfo(Path.Combine(root, crashes))
                             .EnumerateDirectories("UECC-*", SafeEnumeration)
                             .OrderByDescending(crash => crash.LastWriteTimeUtc).Take(3))
                    {
                        string folder = Path.Combine(crashes, crash.Name);
                        foreach (FileInfo log in Files(root, folder, "Mattekar*.log"))
                        {
                            Add(Path.Combine(folder, log.Name));
                        }
                        Add(Path.Combine(folder, "CrashContext.runtime-xml"), crashContext: true);
                    }
                }

                using StreamWriter summary = new(archive.CreateEntry("system-summary.txt").Open());
                summary.WriteLine($"Mattekar version: {version ?? "Not installed"}");
                summary.WriteLine($"Channel: {(PlayerRelease.Channels.Contains(channel ?? "") ? channel : "Unknown")}");
                summary.WriteLine($"Windows: {RuntimeInformation.OSDescription}");
                summary.WriteLine($"Installed RAM: {InstalledMemory()}");
                summary.WriteLine($"Free space on the install drive: {FreeSpace(root)}");
                summary.WriteLine($"GPU: {GraphicsAdapters()}");
                if (skipped.Count != 0)
                {
                    summary.WriteLine($"Could not capture completely: {string.Join(", ", skipped)}");
                }
            }
            // Moving without overwrite also handles two saves racing for the same name.
            for (int copy = 1; ; copy++)
            {
                string suffix = copy == 1 ? "" : "-" + copy.ToString(CultureInfo.InvariantCulture);
                string zipPath = Path.Combine(destination, fileName + suffix + ".zip");
                try
                {
                    File.Move(stagingPath, zipPath);
                    return zipPath;
                }
                catch (IOException) when (File.Exists(zipPath) || Directory.Exists(zipPath))
                {
                }
            }
        }
        finally
        {
            File.Delete(stagingPath);
        }
    }

    private static readonly EnumerationOptions SafeEnumeration = new()
    {
        AttributesToSkip = FileAttributes.ReparsePoint,
        IgnoreInaccessible = true,
    };

    private static IEnumerable<FileInfo> Files(string root, string folder, string pattern) =>
        CanReadPath(root, folder)
            ? new DirectoryInfo(Path.Combine(root, folder)).EnumerateFiles(pattern, SafeEnumeration)
            : [];

    private static bool CanReadPath(string root, string relativePath)
    {
        // Never walk links from a diagnostic location to other folders or files.
        try
        {
            string path = root;
            foreach (string part in relativePath.Split(Path.DirectorySeparatorChar))
            {
                path = Path.Combine(path, part);
                if (File.GetAttributes(path).HasFlag(FileAttributes.ReparsePoint))
                {
                    return false;
                }
            }
            return true;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static void CopyLog(TextReader reader, TextWriter writer)
    {
        while (reader.ReadLine() is string line)
        {
            if (!PrivateLine.IsMatch(line))
            {
                writer.WriteLine(Url.Replace(line, match =>
                {
                    if (!Uri.TryCreate(match.Value, UriKind.Absolute, out Uri? uri))
                    {
                        return "[URL omitted]";
                    }
                    return new UriBuilder(uri) { UserName = "", Password = "", Query = "", Fragment = "" }
                        .Uri.GetLeftPart(UriPartial.Path);
                }));
            }
        }
    }

    private static XElement ReadCrashContext(Stream log)
    {
        using XmlReader reader = XmlReader.Create(log, new XmlReaderSettings { MaxCharactersInDocument = 4 << 20 });
        XElement original = XElement.Load(reader);
        XElement properties = new("RuntimeProperties");
        foreach (XElement field in original.Element("RuntimeProperties")?.Elements() ?? [])
        {
            if (CrashFields.Contains(field.Name.LocalName))
            {
                using StringReader lines = new(field.Value);
                using StringWriter clean = new();
                CopyLog(lines, clean);
                properties.Add(new XElement(field.Name.LocalName, clean.ToString().TrimEnd()));
            }
        }
        return new XElement("FGenericCrashContext", properties);
    }

    private static string FreeSpace(string root)
    {
        try
        {
            DriveInfo drive = new(Path.GetPathRoot(Path.GetFullPath(root))!);
            return $"{drive.AvailableFreeSpace / (double)(1L << 30):F1} GiB";
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return "Unavailable";
        }
    }

    private static string InstalledMemory() =>
        GetPhysicallyInstalledSystemMemory(out ulong memoryKilobytes)
            ? $"{memoryKilobytes / (double)(1L << 20):F1} GiB"
            : "Unavailable";

    private static string GraphicsAdapters()
    {
        HashSet<string> names = new(StringComparer.Ordinal);
        for (uint index = 0; ; index++)
        {
            DisplayDevice device = new() { Size = Marshal.SizeOf<DisplayDevice>() };
            if (!EnumDisplayDevices(null, index, ref device, 0))
            {
                break;
            }
            if (!string.IsNullOrWhiteSpace(device.Description))
            {
                names.Add(device.Description);
            }
        }
        return names.Count == 0 ? "Unavailable" : string.Join(", ", names);
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct DisplayDevice
    {
        public int Size;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Name;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Description;
        public int StateFlags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceId;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string DeviceKey;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool EnumDisplayDevices(string? device, uint index, ref DisplayDevice display, uint flags);

    [DllImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetPhysicallyInstalledSystemMemory(out ulong memoryKilobytes);
}
