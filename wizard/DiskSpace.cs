using System.IO;

namespace ACSetupWizard;

/// <summary>
/// The disk space Mattekar needs (#9275), in the GB Windows shows (1 GB = 2^30 bytes). The release is
/// 10.8 (2026.12.22.1), of which nearly every release rewrites the two large containers (9.3). What
/// Setup makes beside it was measured on 30 December 2026, with the archives packed (#10448), and needs
/// the larger of two moments, which never overlap:
/// - the export: up to 3.2 at once, the files written so far plus the temporary files of the steps
///   running (<c>RuntimeContentSpool</c>, in the export's own folder, so on this drive). That is with
///   eight steps at once; two at once, as on an 8-thread PC, need 2.5;
/// - its end: 4.4, the generated files (2.3), the world set (2.0) and the world map (0.1).
/// A first install therefore needs 15.2 and ends there. An update needs 13.7 to 15.2 beside the
/// installed version, which stays until the new one is complete. Files shared by hardlink are
/// counted once: the default roots are on the Windows profile's drive, which is NTFS.
/// </summary>
internal static class DiskSpace
{
    /// <summary>What a first install asks for: the welcome page and the system check's warning. It
    /// stays above what the install itself refuses below, the release plus <see cref="InstallAllowanceBytes"/>.</summary>
    public const int InstallGigabytes = 19;

    /// <summary>What the welcome page says an update needs free while it installs: a release whose files
    /// all changed plus <see cref="UpdateAllowanceBytes"/>.</summary>
    public const int UpdateGigabytes = 17;

    /// <summary>Room beyond the release itself: what Setup has made at its end (4.4), plus headroom.</summary>
    public const long InstallAllowanceBytes = 6L << 30;

    /// <summary>Room beyond an update's changed release files. The installed version keeps its own
    /// generated files and world set until it is removed, so the update needs as much as a first install.</summary>
    public const long UpdateAllowanceBytes = 6L << 30;

    /// <summary>Room beyond the release files for the whole run. Each extra source
    /// (<see cref="DatFolderSlots.ExtraInputs"/>) gets a full set of generated files at first.
    /// Once it is complete, most of it is shared with the default folder's and freed (1.5 GB of 2.4,
    /// #10448), but the export needs the room, and a drive without hard links never shares.</summary>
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
