using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;

namespace ACSetupWizard;

// Where Mattekar goes (#10392): the welcome page's install folder, the page that changes it, and moving an install
// that is already there. The rules are InstallFolder's, the move itself InstallMove's.
public partial class MainWindow
{
    private readonly Dictionary<string, string> _foundRoots = new(StringComparer.Ordinal);
    private string? _folderChoice;       // the folder the player chose for this run
    private string? _moveFrom;           // the install this run moves, or null
    private string? _moveSource;         // the folder page chooses where this install moves, or null: a first install's folder
    private int _folderReturn = WelcomeStep;
    private bool _moved;                 // this window moved the install
    private bool _startMenuStartsThis = true;   // the last install has the Start menu, and not another of its channel
    private FileStream? _heldLock;       // a launch-time update's lock on the install it offers to move
    private TaskCompletionSource? _closed;   // set when the window closes, for the launch-time update that opened it

    /// <summary>The root a run on this channel uses.</summary>
    private string RootOf(string channel) => _installRoot ?? _folderChoice ?? _fixedRoot ?? FoundRoot(channel);

    /// <summary>Looked up once: the Start menu and the registry are read for it.</summary>
    private string FoundRoot(string channel) =>
        _foundRoots.TryGetValue(channel, out string? root) ? root : _foundRoots[channel] = InstallFolder.RootFor(channel);

    private string ChannelForChoice => _channelChoice ?? _startingChannel;

    // ---- the welcome page ----

    /// <summary>The welcome page's folder, what it needs and what its drive has.</summary>
    internal void ShowInstallPlace()
    {
        string root = RootForChoice;
        bool installed = PlayerLayout.CurrentVersion(root) is not null;
        PlaceLabel.Text = installed ? $"Mattekar ({PlayerRelease.ChannelTitle(ChannelForChoice)}) is installed in" : "Install folder";
        ChangeFolderLink.Content = installed ? "Move to another folder" : "Change folder";
        // Who has an install has all of that, and the page needs the room for its links.
        NeedsLabel.Visibility = NeedsList.Visibility = installed ? Visibility.Collapsed : Visibility.Visible;
        PlaceText.Text = root;
        PlaceText.ToolTip = root;
        long needed = (long)(installed ? DiskSpace.UpdateGigabytes : DiskSpace.InstallGigabytes) << 30;
        InstallDrive? drive = DriveFor(root);
        RoomText.Text = $"{(installed ? "An update" : "It")} needs about {needed >> 30} GB free."
                      + (drive is null ? "" : $" {Room(drive)}");
        RoomText.Foreground = CodexTheme.Brush(drive is not null && drive.FreeBytes < needed ? "eye" : "hide");
    }

    /// <summary>What a drive is and has (tests pass drives of their own).</summary>
    internal Func<string, InstallDrive?> DriveOf { get; init; } = InstallFolder.DriveOf;

    private InstallDrive? DriveFor(string root)
    {
        try
        {
            return DriveOf(Path.GetPathRoot(Path.GetFullPath(root))!);
        }
        catch (Exception exception) when (exception is ArgumentException or IOException or NotSupportedException)
        {
            return null;
        }
    }

    private static string Room(InstallDrive drive) =>
        $"{char.ToUpperInvariant(drive.Label[0])}{drive.Label[1..]} has {drive.FreeBytes >> 30:N0} GB free.";

    private void OnChangeFolder(object sender, RoutedEventArgs e)
    {
        _folderReturn = _step;
        string root = RootForChoice;
        if (PlayerLayout.CurrentVersion(root) is not null)
        {
            ShowMovePage(root);
        }
        else
        {
            ShowFolderPage(root);
        }
    }

    // ---- the folder page ----

    /// <summary>Choose a first install's folder.</summary>
    internal void ShowFolderPage(string folder)
    {
        _moveSource = null;
        FolderHeading.Text = "Install folder";
        FolderIntro.Text = "Mattekar and everything it builds go in this folder: its content, your settings, and later updates. "
                         + $"Its drive needs about {DiskSpace.InstallGigabytes} GB free.";
        FolderNote.Text = "Your Asheron's Call folder stays where it is.";
        StandardFolderLink.Visibility = Visibility.Visible;
        ShowFolder(folder);
    }

    /// <summary>Choose where the install at source moves.</summary>
    internal void ShowMovePage(string source, string? folder = null)
    {
        _moveSource = source;
        string channel = PlayerLayout.RecordedChannel(source) ?? ChannelForChoice;
        FolderHeading.Text = "Move Mattekar";
        FolderIntro.Text = $"Mattekar is in {source}. Choose where it goes. Setup brings your settings, saved passwords and mods along, "
                         + $"and downloads only what is new. The new folder's drive needs about {DiskSpace.InstallGigabytes} GB free.";
        FolderNote.Text = "Nothing is removed yet: Mattekar still starts from the old folder if you stop. Once you have played from "
                        + "the new folder and closed the game, the old copy is removed.";
        StandardFolderLink.Visibility = Visibility.Collapsed;
        ShowFolder(folder ?? InstallFolder.SuggestElsewhere(source, channel, FolderNeeds) ?? "");
    }

    private void ShowFolder(string folder)
    {
        FolderBox.Text = folder;
        CheckFolder();
        Show(FolderStep);
        if (_closed is not null)
        {
            BackBtn.Visibility = Visibility.Collapsed;   // a launch-time update opened this page: there is none before it
        }
    }

    private static long FolderNeeds => (long)DiskSpace.InstallGigabytes << 30;

    private string FolderChannel => _moveSource is null ? ChannelForChoice
        : PlayerLayout.RecordedChannel(_moveSource) ?? ChannelForChoice;

    /// <summary>Why the folder in the box cannot be used, or null.</summary>
    private string? FolderBoxProblem()
    {
        string folder = FolderBox.Text.Trim();
        if (_moveSource is null && Path.IsPathFullyQualified(folder) && Uninstaller.SamePath(folder, FoundRoot(FolderChannel)))
        {
            // The standard folder is Setup's own choice.
            return InstallFolder.OwnerProblem(folder, FolderChannel) ?? RoomProblem(folder);
        }
        return InstallFolder.Problem(folder, FolderChannel, DriveOf)
               ?? (_moveSource is null ? null : InstallMove.Problem(_moveSource, folder))
               ?? RoomProblem(folder);
    }

    /// <summary>What an interrupted run already put there counts as room.</summary>
    private string? RoomProblem(string folder) =>
        DriveFor(folder) is not InstallDrive drive || PlayerLayout.CurrentVersion(folder) is not null
            || Directory.Exists(Path.Combine(folder, "versions")) ? null
            : DiskSpace.Problem(drive.Label, drive.FreeBytes, FolderNeeds);

    private void OnFolderChanged(object sender, TextChangedEventArgs e) => CheckFolder();

    private void CheckFolder()
    {
        string? problem = FolderBoxProblem();
        FolderStatus.Text = problem ?? (DriveFor(FolderBox.Text.Trim()) is InstallDrive drive ? Room(drive) : "");
        FolderStatus.Foreground = CodexTheme.Brush(problem is null ? "hide" : "eye");
        UpdateInstallEnabled();
    }

    private void OnBrowseFolder(object sender, RoutedEventArgs e)
    {
        Microsoft.Win32.OpenFolderDialog dialog = new() { Title = "Choose a folder or a drive for Mattekar" };
        if (dialog.ShowDialog(this) == true)
        {
            FolderBox.Text = InstallFolder.Suggest(dialog.FolderName, FolderChannel);
        }
    }

    private void OnStandardFolder(object sender, RoutedEventArgs e) => FolderBox.Text = FoundRoot(FolderChannel);

    /// <summary>The folder page's button: a first install goes back to the welcome page with the folder, a move starts.</summary>
    private async Task OnFolderChosen()
    {
        string folder = Uninstaller.FullRoot(FolderBox.Text.Trim());
        if (FolderBoxProblem() is not null)
        {
            CheckFolder();   // the folder changed since the page last looked
            return;
        }
        if (InstallFolder.WriteProblem(folder) is string unwritable)
        {
            FolderStatus.Text = unwritable;
            FolderStatus.Foreground = CodexTheme.Brush("eye");
            return;
        }
        if (_moveSource is null)
        {
            _installRoot = null;
            _folderChoice = folder;
            ShowInstallPlace();
            Show(_folderReturn == DatsStep ? DatsStep : WelcomeStep);
            return;
        }
        PrepareMove(_moveSource, folder);
        ShowMoving();
        await StartRun(_heldLock);
    }

    // ---- moving ----

    /// <summary>Make the next run move the install at from to the folder.</summary>
    internal void PrepareMove(string from, string to)
    {
        PlayerLayout.UpdateSettings? settings = PlayerLayout.ReadUpdateSettings(from);
        if (PlayerLayout.CurrentVersion(from) is null || settings is null)
        {
            throw new SetupRefusalException($"There is no complete Mattekar install in {from} to move.");
        }
        _moveFrom = Uninstaller.FullRoot(from);
        _folderChoice = Uninstaller.FullRoot(to);
        _installRoot = null;
        _channelChoice = PlayerLayout.RecordedChannel(from);
        _trustKey ??= settings.TrustKey is null ? null : Convert.FromBase64String(settings.TrustKey);
        DatBox.Text = _opts.DatDir ?? settings.DatDirectory ?? DatBox.Text;
    }

    internal void ShowMoving()
    {
        Title = "Moving Mattekar";
        RunHeading.Text = "Moving Mattekar";
        RunIntro.Text = $"Setup installs Mattekar in {_folderChoice}, using the files you already have, then builds its content from "
                      + "your game files and brings your settings along. You can leave it running.";
        Show(RunStep);
    }

    /// <summary>Hold the install a move takes from, and see that nothing runs from it: its settings are copied. Null when
    /// this run is no move, or already holds it.</summary>
    private FileStream? LockMoveSource(string root, FileStream? held)
    {
        if (_moveFrom is null)
        {
            return null;
        }
        if (InstallMove.Problem(_moveFrom, root) is string problem)
        {
            throw new SetupRefusalException(problem);
        }
        HashSet<int> own = [.. Launchers.AncestorsOf(Environment.ProcessId).Select(process => process.Id)];
        if (Uninstaller.ProgramsUsing(_moveFrom, own) is { Count: > 0 } running)
        {
            throw new GameRunningException("Mattekar is open, so Setup cannot move it. " + RunningGame.CloseFirst
                                           + $" Still running: {string.Join(", ", running)}.");
        }
        return held is null ? PlayerLayout.Lock(_moveFrom) : null;
    }

    /// <summary>The done page's words for a run with a chosen folder: a move, or a drive with too little room.</summary>
    private void ShowFolderOutcome(int rc)
    {
        OtherFolderBtn.Visibility = _outOfRoom is not null && _updating is null ? Visibility.Visible : Visibility.Collapsed;
        OtherFolderBtn.Content = _moveFrom is null && PlayerLayout.CurrentVersion(Root) is not null
            ? "Move Mattekar to another drive" : "Choose another folder";
        if (_outOfRoom is not null)
        {
            DoneTitle.Text = $"Not enough room on {_outOfRoom.Drive}";
            DoneNote.Text = "Nothing was downloaded. Make some room and run Setup again, or use another drive.";
            if (OtherFolderBtn.Visibility == Visibility.Visible)
            {
                SaveLogsBtn.Visibility = Visibility.Collapsed;   // the way out is the page's button; the logs keep their link
                SupportLogsLink.Visibility = Visibility.Visible;
            }
        }
        if (_moveFrom is not string from)
        {
            return;
        }
        _moved = rc == 0;
        if (rc == 0)
        {
            DoneTitle.Text = "Mattekar has moved";
            DoneText.Text = "Mattekar now starts from the new folder, with your settings, saved passwords and mods. "
                          + (_startMenuStartsThis ? "The Start menu already does. " : "")
                          + "If a launcher such as ThwargLauncher starts Mattekar, set its game client to this program:";
            DoneNote.Text = $"The old copy in {from} is removed once you have played from the new folder and closed the game.";
            return;
        }
        DoneNote.Text = $"Mattekar still works in {from}, as before. {DoneNote.Text}";
        if (rc == -1)
        {
            DoneTitle.Text = "The move stopped";
            DoneText.Text = $"What Setup already did is in {Root}, and moving there again goes on from it. If you change your mind, you "
                          + "can delete that folder.";
        }
    }

    /// <summary>The done page for a drive with too little room.</summary>
    internal void FinishOutOfRoom(NotEnoughSpaceException room)
    {
        _outOfRoom = room;
        FinishRun(2, room.Message);
    }

    private void OnOtherFolder(object sender, RoutedEventArgs e)
    {
        string? from = _moveFrom ?? (PlayerLayout.CurrentVersion(Root) is null ? null : Root);
        string root = Root;
        _folderReturn = WelcomeStep;
        _moveFrom = null;
        _installRoot = null;
        _outOfRoom = null;
        if (from is not null)
        {
            ShowMovePage(from);
        }
        else
        {
            ShowFolderPage(InstallFolder.SuggestElsewhere(root, ChannelForChoice, FolderNeeds) ?? root);
        }
    }

    // ---- the Updates page ----

    private void ShowUpdatesPlace()
    {
        UpdatesPlaceText.Text = $"{Root}{(DriveFor(Root) is InstallDrive drive ? $"\n{Room(drive)}" : "")}";
        MoveLink.IsEnabled = PlayerLayout.CurrentVersion(Root) is not null;
    }

    private void OnMove(object sender, RoutedEventArgs e)
    {
        _folderReturn = UpdatesStep;
        ShowMovePage(Root);
    }

    // ---- a launch-time update with too little room ----

    internal static CodexDialog NoRoomForUpdateDialog(string version, string current, NotEnoughSpaceException room, bool canMove)
    {
        string start = $"Mattekar {version} needs about {(room.Needed + (1L << 30) - 1) >> 30} GB free on {room.Drive} while it installs, "
                     + $"and there is {room.Available >> 30} GB. ";
        string heading = $"Not enough room on {room.Drive}";
        return canMove
            ? CodexDialog.Question("Mattekar update", heading,
                $"{start}You can move Mattekar to another drive now, with your settings, saved passwords and mods. Or close this, make some "
                + $"room, and update next time: Mattekar {current} starts now.",
                "Move to another drive", "Close")
            : CodexDialog.Message("Mattekar update", heading,
                $"{start}Make some room and start Mattekar again to update. Mattekar {current} starts now.");
    }

    /// <summary>Offer to move the install instead of the update its drive has no room for. True when this said all there is
    /// to say: the player closed it, or the install moved, and then the launch that asked ends here.</summary>
    private async Task<bool> OfferMoveAsync(UpdateOffer offer, string root, FileStream held)
    {
        bool canMove = InstallFolder.SuggestElsewhere(root, offer.Pointer.Channel, FolderNeeds) is not null;
        if (NoRoomForUpdateDialog(offer.Pointer.Version, offer.Current, _outOfRoom!, canMove).ShowOver(this) != "yes")
        {
            return true;
        }
        _updating = null;
        _heldLock = held;
        _folderReturn = FolderStep;
        _installRoot = null;
        _closed = new TaskCompletionSource();
        ShowMovePage(root);
        await _closed.Task;
        if (_moved)
        {
            // The launcher that started this check would play the old copy next. Released ones know nothing of a move.
            Launchers.EndWaiting(Path.Combine(root, PlayerLayout.FrontDoorName), NoteCheck);
        }
        return true;
    }
}
