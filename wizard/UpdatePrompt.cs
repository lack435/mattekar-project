using System.Windows.Controls;

namespace ACSetupWizard;

/// <summary>What the player chose at the launch-time prompt.</summary>
public enum UpdateAnswer
{
    Play,
    Skip,     // play, and do not offer this version again
    Update,
}

/// <summary>
/// The launch-time prompt (ADR 0047): Update / Play &lt;current&gt;, with "don't ask about this
/// version again". Closing the window plays the installed version.
/// </summary>
public sealed class UpdatePrompt : CodexDialog
{
    private readonly CheckBox _dontAsk = new() { Content = "Don't ask about this version again" };

    public UpdatePrompt(string current, string available)
        // Versions stay out of the headings: IM Fell's old-style 1 and 0 read as I and O.
        : base("Mattekar update", "An update is ready",
               $"Mattekar {available} is available; you have {current}. Updating usually takes a minute "
               + "or two, and your settings and characters are kept.")
    {
        Topmost = true;
        AddContent(_dontAsk);
        Button update = AddButton("Update", "update", primary: true, isDefault: true);
        AddButton($"Play {current}", "play", isCancel: true);
        _dontAsk.Checked += (_, _) => update.IsEnabled = false;
        _dontAsk.Unchecked += (_, _) => update.IsEnabled = true;
    }

    public UpdateAnswer Answer => Choice switch
    {
        "update" => UpdateAnswer.Update,
        "play" when _dontAsk.IsChecked == true => UpdateAnswer.Skip,
        _ => UpdateAnswer.Play,
    };
}
