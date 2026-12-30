using System.Diagnostics;
using System.IO;

namespace ACSetupWizard;

/// <summary>
/// The launch-time update's hand-off (ADR 0047, #3771): the installed setup does not apply an
/// update with its own, possibly much older, code. It fetches the offered release's setup\ files
/// (the updater document the signed pointer names, whole objects only), stages them under
/// &lt;root&gt;\updater\&lt;version&gt;\ -- hardlinking what the installed version already has --
/// and runs that release's setup with <see cref="ApplyUpdateOption"/>, which applies the update.
/// So a change to the release format, the world map or the update steps never needs a new setup
/// download. What every setup must keep reading is frozen: the channel pointer's "updater" field,
/// <see cref="PlayerRelease.UpdaterSchema"/>, whole objects, and
/// `&lt;entry&gt; --apply-update &lt;version&gt; --root &lt;root&gt;` with exit codes 0 / 10.
/// </summary>
public static class UpdateHandoff
{
    /// <summary>`--apply-update &lt;version&gt;`: apply the launch-time update to exactly that
    /// version, if the player's channel still offers it; the setup that ran the check asked.</summary>
    public const string ApplyUpdateOption = "--apply-update";
    /// <summary>`--background-apply &lt;version&gt;`: download and prepare that version in the
    /// background after the installed setup staged the offered release's setup (#9913).</summary>
    public const string BackgroundApplyOption = "--background-apply";
    public const string UpdaterFileName = "updater.json";
    internal const string StagingFolderName = "updater";

    /// <summary>&lt;root&gt;\updater\: where offered setups are staged; removed after each hand-off.</summary>
    public static string StagingRoot(string root) => Path.Combine(root, StagingFolderName);

    public static string StagingDirectory(string root, string version) =>
        PlayerRelease.IsVersion(version) ? Path.Combine(StagingRoot(root), version)
            : throw new InvalidDataException($"not a release version: {version}");

    /// <summary>Fetch the updater document the pointer names and put its files, verified, in the
    /// staging folder (an intact earlier staging is kept; the seed version's files are
    /// hardlinked). Returns the path of the setup to run and what the staging cost.</summary>
    public static async Task<(string Entry, DownloadSummary Summary)> StageAsync(
        ChannelInstaller installer, Uri baseUri, ChannelPointer pointer, string root, InstallSeed? seed,
        CancellationToken ct, BandwidthThrottle? throttle = null, int? workers = null)
    {
        byte[] bytes = await installer.GetReleaseFileAsync(baseUri, pointer.Version, UpdaterFileName, ct);
        UpdaterManifest updater = PlayerRelease.ParseUpdater(bytes, pointer);
        string directory = StagingDirectory(root, pointer.Version);
        RemoveStaged(root, keep: pointer.Version);
        CacheAccess.CleanUpSetAsideDirectories(directory);
        PlayerReleaseManifest files = new(pointer.Version, "", pointer.Rehearsal,
                                          updater.Files.Sum(file => file.Size), updater.Files);
        ReleasePlan plan = new(baseUri, pointer, files, bytes);
        int workerCount = workers ?? ChannelInstaller.DefaultWorkers;
        DownloadSummary summary;
        try
        {
            summary = await installer.DownloadAsync(plan, directory, workerCount, ct, seed, throttle);
        }
        catch (Exception exception) when (CacheAccess.IsAccessDenied(exception))
        {
            if (!CacheAccess.SetAsideDirectory(directory))
            {
                directory = Path.Combine(StagingRoot(root), $"{pointer.Version}-{Guid.NewGuid():N}");
            }
            summary = await installer.DownloadAsync(plan, directory, workerCount, ct, seed, throttle);
        }
        return (ChannelInstaller.TargetPath(directory, updater.Entry), summary);
    }

    /// <summary>The staged setup, told to apply `version` to `root`; headless when this run is.</summary>
    public static ProcessStartInfo StartInfo(string entry, string root, string version, bool auto)
    {
        ProcessStartInfo start = new(entry)
        {
            UseShellExecute = false,
            WorkingDirectory = Path.GetDirectoryName(entry)!,
        };
        start.ArgumentList.Add(ApplyUpdateOption);
        start.ArgumentList.Add(version);
        start.ArgumentList.Add("--root");
        start.ArgumentList.Add(root);
        if (auto)
        {
            start.ArgumentList.Add("--auto");
        }
        return start;
    }

    /// <summary>The staged setup, told to download and prepare `version` in the background.</summary>
    public static ProcessStartInfo BackgroundStartInfo(string entry, string root, string version,
                                                       int? watchPid, long? rateBytesPerSecond, bool auto)
    {
        ProcessStartInfo start = new(entry)
        {
            UseShellExecute = false,
            WorkingDirectory = Path.GetDirectoryName(entry)!,
            CreateNoWindow = true,
        };
        start.ArgumentList.Add(BackgroundApplyOption);
        start.ArgumentList.Add(version);
        start.ArgumentList.Add("--root");
        start.ArgumentList.Add(root);
        if (watchPid is int pid && pid > 0)
        {
            start.ArgumentList.Add("--watch-pid");
            start.ArgumentList.Add(pid.ToString(System.Globalization.CultureInfo.InvariantCulture));
        }
        if (rateBytesPerSecond is long rate && rate > 0)
        {
            start.ArgumentList.Add("--rate-bps");
            start.ArgumentList.Add(rate.ToString(System.Globalization.CultureInfo.InvariantCulture));
        }
        if (auto)
        {
            start.ArgumentList.Add("--auto");
        }
        return start;
    }

    /// <summary>Remove staged setups (all but keep's); one still running or held stays for the next
    /// hand-off, which tries again.</summary>
    public static void RemoveStaged(string root, string? keep = null)
    {
        string staging = StagingRoot(root);
        if (!Directory.Exists(staging) || new DirectoryInfo(staging).Attributes.HasFlag(FileAttributes.ReparsePoint))
        {
            return;
        }
        IEnumerable<string> folders;
        try
        {
            folders = Directory.EnumerateDirectories(staging).ToArray();
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return;
        }
        foreach (string folder in folders)
        {
            if (keep is not null && Path.GetFileName(folder).Equals(keep, StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }
            try
            {
                Directory.Delete(folder, recursive: true);
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                // Still in use; the next hand-off removes it.
            }
        }
        if (keep is null)
        {
            try
            {
                Directory.Delete(staging, recursive: false);
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
            }
        }
    }
}
