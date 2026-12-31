using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace ACSetupWizard;

/// <summary>
/// Setup's dialog in the Codex look, in place of the stock message box: the emblem on the vellum
/// page, an IM Fell heading over a gilt rule, the message, and the actions on a fur band. The
/// launch-time update prompt (UpdatePrompt) is one, so install and update read as one app.
/// </summary>
public class CodexDialog : Window
{
    private readonly StackPanel _content;
    private readonly StackPanel _buttons;

    /// <summary>The id of the button that closed the dialog; null when it was closed another way.</summary>
    public string? Choice { get; private set; }

    public CodexDialog(string title, string heading, string? message, double width = 480)
    {
        Title = title;
        Style = (Style)Application.Current.FindResource("Codex.Window");
        Width = width;
        SizeToContent = SizeToContent.Height;
        ResizeMode = ResizeMode.NoResize;
        WindowStartupLocation = WindowStartupLocation.CenterScreen;

        _buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        Border actions = new()
        {
            Background = CodexTheme.Brush("fur"),
            BorderBrush = CodexTheme.Brush("horn"),
            BorderThickness = new Thickness(0, 1, 0, 0),
            Padding = new Thickness(24, 12, 24, 12),
            Child = _buttons,
        };
        DockPanel.SetDock(actions, Dock.Bottom);

        _content = new StackPanel();
        _content.Children.Add(new TextBlock
        {
            Text = heading,
            Style = (Style)Application.Current.FindResource("Codex.DialogHeading"),
        });
        _content.Children.Add(new Border { Style = (Style)Application.Current.FindResource("Codex.Rule") });
        if (message is not null)
        {
            _content.Children.Add(new TextBlock
            {
                Text = message,
                Style = (Style)Application.Current.FindResource("Codex.Body"),
            });
        }

        Image emblem = new()
        {
            Source = new BitmapImage(new Uri("pack://application:,,,/MattekarSetup;component/Assets/emblem.png")),
            Height = 54,
            VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(0, 4, 20, 0),
        };
        RenderOptions.SetBitmapScalingMode(emblem, BitmapScalingMode.HighQuality);
        DockPanel page = new() { Margin = new Thickness(24, 22, 28, 20) };
        DockPanel.SetDock(emblem, Dock.Left);
        page.Children.Add(emblem);
        page.Children.Add(_content);

        DockPanel root = new();
        root.Children.Add(actions);
        root.Children.Add(page);
        Content = root;
    }

    /// <summary>Adds an element under the message (a checkbox, a text field).</summary>
    protected void AddContent(FrameworkElement element)
    {
        element.Margin = new Thickness(0, 14, 0, 0);
        _content.Children.Add(element);
    }

    /// <summary>Adds an action; clicking it closes the dialog with <see cref="Choice"/> = id. Buttons
    /// appear left to right in the order added.</summary>
    protected Button AddButton(string text, string id, bool primary = false, bool isDefault = false,
                               bool isCancel = false)
    {
        Button button = new()
        {
            Content = text,
            IsDefault = isDefault,
            IsCancel = isCancel,
            Margin = new Thickness(_buttons.Children.Count == 0 ? 0 : 10, 0, 0, 0),
        };
        if (primary)
        {
            button.Style = (Style)Application.Current.FindResource("Codex.PrimaryButton");
        }
        button.Click += (_, _) =>
        {
            Choice = id;
            Close();
        };
        _buttons.Children.Add(button);
        return button;
    }

    /// <summary>A yes/no question (<see cref="Choice"/> "yes" or "no"); Enter and Escape answer no.</summary>
    internal static CodexDialog Question(string title, string heading, string message, string yes, string no)
    {
        CodexDialog dialog = new(title, heading, message);
        dialog.AddButton(yes, "yes", primary: true);
        dialog.AddButton(no, "no", isDefault: true, isCancel: true);
        return dialog;
    }

    /// <summary>A message with one button.</summary>
    internal static CodexDialog Message(string title, string heading, string message)
    {
        CodexDialog dialog = new(title, heading, message);
        dialog.AddButton("OK", "ok", primary: true, isDefault: true, isCancel: true);
        return dialog;
    }

    /// <summary>The player terms (TERMS.md, which setup asks the player to agree to), then the
    /// licences of what setup carries: Mattekar's own, the faces it shows and the .NET runtime the
    /// setup players download is built with.</summary>
    internal static CodexDialog TermsAndLicences()
    {
        CodexDialog dialog = new("Terms and licences", "Terms and licences", null, width: 700);
        dialog.AddContent(new TextBox
        {
            Text = WithoutMarkdown(Embedded("TERMS.md")).TrimEnd() + "\n\n" + new string('=', 60) + "\n\n" + LicenceText(),
            IsReadOnly = true,
            Height = 340,
            // Most texts are wrapped at 80 to 88 columns already, which fit; the .NET notices have
            // paragraph-long lines.
            TextWrapping = TextWrapping.Wrap,
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            FontFamily = new FontFamily("Consolas"),
            FontSize = 10.5,
        });
        dialog.AddButton("Close", "close", primary: true, isDefault: true, isCancel: true);
        return dialog;
    }

    /// <summary>The terms' Markdown as plain text: headings, bold and code lose their marks; bullets keep theirs.</summary>
    internal static string WithoutMarkdown(string text) =>
        Regex.Replace(text, @"^#+ +|\*\*|`", "", RegexOptions.Multiline);

    internal static string LicenceText()
    {
        StringBuilder text = new();
        text.AppendLine("Mattekar Setup").AppendLine().AppendLine(Embedded("LICENSE").TrimEnd()).AppendLine();
        text.AppendLine(new string('-', 60)).AppendLine();
        text.AppendLine("IM FELL English and IM FELL English SC (the headings)").AppendLine();
        text.AppendLine(Embedded("IMFellEnglish-OFL.txt").TrimEnd()).AppendLine();
        text.AppendLine(new string('-', 60)).AppendLine();
        text.AppendLine("Fira Sans (the text)").AppendLine();
        text.AppendLine(Embedded("FiraSans-OFL.txt").TrimEnd()).AppendLine();
        text.AppendLine(new string('-', 60)).AppendLine();
        string[] runtime = typeof(CodexDialog).Assembly.GetManifestResourceNames()
            .Where(name => name.StartsWith(RuntimeNoticePrefix, StringComparison.Ordinal))
            .Order(StringComparer.Ordinal).ToArray();
        if (runtime.Length == 0)
        {
            text.AppendLine("This build of setup runs on the .NET installed on this computer.");
            return text.ToString();
        }
        text.AppendLine("The .NET runtime")
            .AppendLine()
            .AppendLine("This setup carries the .NET runtime it was built with. Most of it is under the")
            .AppendLine("MIT License, below with its third-party notices. These parts are under other")
            .AppendLine("Microsoft licences:")
            .AppendLine("- coreclr.dll and the runtime of a single-file app, PresentationNative_cor3.dll,")
            .AppendLine("  vcruntime140_cor3.dll and wpfgfx_cor3.dll: the .NET Library License,")
            .AppendLine("  https://dotnet.microsoft.com/dotnet_library_license.htm")
            .AppendLine("- D3DCompiler_47_cor3.dll: the Windows SDK License,")
            .AppendLine("  https://learn.microsoft.com/legal/windows-sdk/license");
        foreach (string name in runtime)
        {
            text.AppendLine().AppendLine(new string('-', 60)).AppendLine();
            text.AppendLine(name[RuntimeNoticePrefix.Length..]).AppendLine();
            text.AppendLine(Embedded(name).TrimEnd());
        }
        return text.ToString();
    }

    /// <summary>Where ACSetupWizard.csproj embeds the published runtime packs' LICENSE and
    /// THIRD-PARTY-NOTICES (runtime/&lt;pack&gt;/&lt;file&gt;).</summary>
    private const string RuntimeNoticePrefix = "runtime/";

    private static string Embedded(string name)
    {
        using Stream stream = typeof(CodexDialog).Assembly.GetManifestResourceStream(name)
            ?? throw new InvalidDataException($"setup was built without {name}");
        using StreamReader reader = new(stream, Encoding.UTF8);
        return reader.ReadToEnd().Replace("\r\n", "\n");
    }

    /// <summary>Shows the dialog modally, centred on <paramref name="owner"/> when there is one.</summary>
    public string? ShowOver(Window? owner)
    {
        if (owner is not null && owner.IsVisible)
        {
            Owner = owner;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            ShowInTaskbar = false;
        }
        ShowDialog();
        return Choice;
    }
}
