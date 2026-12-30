using System.IO;

namespace ACSetupWizard;

/// <summary>
/// The disk space Mattekar needs (#9275), in the GB Windows shows (1 GB = 2^30 bytes). The release is
/// 10.8 (2026.12.22.1), of which nearly every release rewrites the two large containers (9.3). What
/// Setup makes beside it was measured on 30 December 2026, after #8044 and #10417, and needs the
/// larger of two moments, which never overlap:
/// - the export: up to 7.0 at once, the files written so far plus the temporary files of the steps
///   running (<c>RuntimeContentSpool</c>, in the export's own folder, so on this drive). That is with
///   eight steps at once; two at once, as on an 8-thread PC, need 5.0. More steps ending together
///   would need a little more;
/// - its end: 6.3, the generated files (4.2), the world set (2.0) and the world map (0.1).
/// A first install therefore needs 17.8 and ends at 17.1. An update needs 16.3 to 17.8 beside the
/// installed version, which stays until the new one is complete. Files shared by hardlink are
/// counted once: the default roots are on the Windows profile's drive, which is NTFS.
/// </summary>
internal static class DiskSpace
{
    /// <summary>What a first install asks for: the welcome page and the system check's warning. It
    /// stays above what the install itself refuses below, the release plus <see cref="InstallAllowanceBytes"/>.</summary>
    public const int InstallGigabytes = 21;

    /// <summary>What the welcome page says an update needs free while it installs: a release whose files
    /// all changed plus <see cref="UpdateAllowanceBytes"/>.</summary>
    public const int UpdateGigabytes = 19;

    /// <summary>Room beyond the release itself: the most the export has on disk at once (7.0), plus headroom.</summary>
    public const long InstallAllowanceBytes = 8L << 30;

    /// <summary>Room beyond an update's changed release files. The installed version keeps its own
    /// generated files and world set until it is removed, so the update needs as much as a first install.</summary>
    public const long UpdateAllowanceBytes = 8L << 30;

    /// <summary>Room beyond the release files for the whole run. Each extra source
    /// (<see cref="DatFolderSlots.ExtraInputs"/>) gets a full set of generated files that shares nothing
    /// with the others.</summary>
    public static long AllowanceBytes(bool update, int extraSources) =>
        (update ? UpdateAllowanceBytes : InstallAllowanceBytes) + extraSources * UpdateAllowanceBytes;

    /// <summary>A drive as the player knows it: "drive C".</summary>
    public static string DriveLabel(DriveInfo drive) => $"drive {drive.Name.TrimEnd('\\').TrimEnd(':')}";

    /// <summary>What the player reads when the drive is too full, or null when it has room.</summary>
    public static string? Problem(string driveLabel, long available, long needed) => available >= needed ? null
        : $"There is not enough free disk space on {driveLabel}. Mattekar needs about "
          + $"{(needed + (1L << 30) - 1) >> 30} GB free, and it has {available >> 30} GB.";

    /// <summary>Refuse, before anything is written, when the root's drive has less than needed free.</summary>
    /// <param name="stated">What the player reads that it needs, when that is not exactly needed.</param>
    public static void Require(string root, long needed, long? stated = null)
    {
        DriveInfo drive = new(Path.GetPathRoot(Path.GetFullPath(root))!);
        long available = drive.AvailableFreeSpace;
        if (available < needed)
        {
            long told = Math.Max(needed, stated ?? needed);
            throw new NotEnoughSpaceException(Problem(DriveLabel(drive), available, told)!, DriveLabel(drive), available, told);
        }
    }
}
