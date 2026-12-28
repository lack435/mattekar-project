using System.ComponentModel;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace ACSetupWizard;

/// <summary>
/// Small corner notice shown after the player quits while Mattekar finishes downloading or
/// preparing the next version at low priority (#9913).
///
/// Never steals focus (<see cref="Window.ShowActivated"/> = false, <see cref="Window.Topmost"/> = false),
/// never covers the taskbar (clamped inside <see cref="SystemParameters.WorkArea"/>), sizes to its
/// text so 4K / 200% scaling and Windows large text stay readable, and closes itself when done.
/// </summary>
public sealed class BackgroundUpdateNotice : Window
{
    private const double WorkAreaMargin = 16;
    private const double PreferredWidth = 390;
    private const double MinimumWidth = 320;

    private readonly TextBlock _heading;
    private readonly TextBlock _body;
    private readonly ProgressBar _progress;
    private readonly Button _stopButton;
    private bool _finished;

    /// <summary>The player clicked Stop, and the notice says so until it closes.</summary>
    public bool Stopped { get; private set; }

    /// <summary>Raised when the player clicks Stop or closes the notice.</summary>
    public event Action? StopRequested;

    public BackgroundUpdateNotice(string version)
    {
        Title = "Mattekar update";
        Style = (Style)Application.Current.FindResource("Codex.Window");
        ResizeMode = ResizeMode.NoResize;
        SizeToContent = SizeToContent.Height;
        ShowActivated = false;
        Topmost = false;
        WindowStartupLocation = WindowStartupLocation.Manual;
        Rect work = SystemParameters.WorkArea;
        Width = Math.Clamp(PreferredWidth, MinimumWidth, Math.Max(MinimumWidth, work.Width - WorkAreaMargin * 2));

        Image emblem = new()
        {
            Source = new BitmapImage(new Uri("pack://application:,,,/MattekarSetup;component/Assets/emblem.png")),
            Height = 36,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(0, 2, 14, 0),
        };
        RenderOptions.SetBitmapScalingMode(emblem, BitmapScalingMode.HighQuality);

        _heading = new TextBlock
        {
            Style = (Style)Application.Current.FindResource("Codex.Label"),
            FontSize = 14.5,
            TextWrapping = TextWrapping.Wrap,
            Text = $"Preparing Mattekar {version}",
        };
        _body = new TextBlock
        {
            Style = (Style)Application.Current.FindResource("Codex.Caption"),
            FontSize = 12.5,
            Foreground = CodexTheme.Brush("hoof"),
            TextWrapping = TextWrapping.Wrap,
            Margin = new Thickness(0, 4, 0, 0),
            Text = "Your next start will be quick.",
        };
        _progress = new ProgressBar
        {
            Minimum = 0,
            Maximum = 100,
            Height = 8,
            IsIndeterminate = true,
            Margin = new Thickness(0, 10, 0, 0),
        };

        StackPanel content = new();
        content.Children.Add(_heading);
        content.Children.Add(_body);
        content.Children.Add(_progress);

        DockPanel top = new() { Margin = new Thickness(16, 14, 16, 12) };
        DockPanel.SetDock(emblem, Dock.Left);
        top.Children.Add(emblem);
        top.Children.Add(content);

        _stopButton = new Button
        {
            Content = "Stop",
            HorizontalAlignment = HorizontalAlignment.Right,
            MinWidth = 76,
            Padding = new Thickness(14, 5, 14, 5),
            IsCancel = true,
        };
        _stopButton.Click += (_, _) => RequestStop();

        Border footer = new()
        {
            Background = CodexTheme.Brush("fur"),
            BorderBrush = CodexTheme.Brush("horn"),
            BorderThickness = new Thickness(0, 1, 0, 0),
            Padding = new Thickness(16, 8, 16, 8),
            Child = _stopButton,
        };
        DockPanel.SetDock(footer, Dock.Bottom);

        DockPanel root = new();
        root.Children.Add(footer);
        root.Children.Add(top);
        Content = root;

        Loaded += (_, _) => PositionInWorkArea();
        SizeChanged += (_, _) => PositionInWorkArea();
        SystemParameters.StaticPropertyChanged += OnSystemParametersChanged;
        Closed += (_, _) => SystemParameters.StaticPropertyChanged -= OnSystemParametersChanged;
    }

    internal TextBlock HeadingText => _heading;
    internal TextBlock BodyText => _body;
    internal Button StopButton => _stopButton;
    internal ProgressBar ProgressBarControl => _progress;

    /// <summary>Switch the notice to the post-quit download state.</summary>
    public void ShowDownloading(string version, double? percent = null)
    {
        _heading.Text = $"Downloading Mattekar {version}";
        _body.Text = "Your next start will be quick.";
        ApplyProgress(percent);
    }

    /// <summary>Switch the notice to the post-quit preparation state for folder <paramref name="current"/>
    /// of <paramref name="total"/>.</summary>
    public void ShowPreparing(string version, int current, int total, double? percent = null)
    {
        int clampedTotal = Math.Max(1, total);
        int clampedCurrent = Math.Clamp(current, 1, clampedTotal);
        _heading.Text = $"Preparing Mattekar {version}";
        _body.Text = $"Game files {clampedCurrent} of {clampedTotal}. Your next start will be quick.";
        ApplyProgress(percent);
    }

    /// <summary>Switch the notice to preparing a joined server's changed game data after a play session.</summary>
    public void ShowPreparingServer(string server, int current, int total)
    {
        _heading.Text = $"Preparing {server}";
        _body.Text = (total > 1 ? $"Server {current} of {total}. " : "")
            + "This server changed some of its game data. It will be ready the next time you play.";
        ApplyProgress(null);
    }

    /// <summary>Close the notice automatically once preparation ends (never fires StopRequested).</summary>
    public void CloseWhenDone()
    {
        _finished = true;
        Close();
    }

    /// <summary>Compute the window's bottom-right corner strictly inside <paramref name="workArea"/>
    /// so it never overlaps the Windows taskbar at any DPI or text scale.</summary>
    internal static (double Left, double Top) ComputeCornerPosition(Rect workArea, double width, double height)
    {
        double left = Math.Max(workArea.Left + WorkAreaMargin, workArea.Right - width - WorkAreaMargin);
        double top = Math.Max(workArea.Top + WorkAreaMargin, workArea.Bottom - height - WorkAreaMargin);
        return (left, top);
    }

    private void ApplyProgress(double? percent)
    {
        if (percent is double value && !double.IsNaN(value))
        {
            _progress.IsIndeterminate = false;
            _progress.Value = Math.Clamp(value, 0, 100);
        }
        else
        {
            _progress.IsIndeterminate = true;
        }
    }

    private void PositionInWorkArea()
    {
        Rect work = SystemParameters.WorkArea;
        double width = ActualWidth > 0 ? ActualWidth : Width;
        double height = ActualHeight > 0 ? ActualHeight : 140;
        (double left, double top) = ComputeCornerPosition(work, width, height);
        Left = left;
        Top = top;
    }

    private void OnSystemParametersChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(SystemParameters.WorkArea))
        {
            Dispatcher.InvokeAsync(PositionInWorkArea);
        }
    }

    private void RequestStop()
    {
        if (_finished)
        {
            return;
        }
        Stopped = true;
        _stopButton.IsEnabled = false;
        _heading.Text = "Stopped";
        _body.Text = "You can play as before. Mattekar will try again after you next play.";
        _progress.Visibility = Visibility.Collapsed;
        StopRequested?.Invoke();
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        if (!_finished)
        {
            StopRequested?.Invoke();
        }
        base.OnClosing(e);
    }
}
