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
/// version again"; or, after the player chose another channel whose release is older, Switch to
/// &lt;channel&gt; &lt;version&gt; / Keep &lt;installed&gt; (keeping is remembered for that version, and
/// Enter keeps). Closing the window plays the installed version.
/// </summary>
public sealed class UpdatePrompt : CodexDialog
{
    private readonly CheckBox _dontAsk = new() { Content = "Don't ask about this version again" };

    public UpdatePrompt(string current, string available, string? switchToChannel = null,
                        string? currentChannel = null)
        // Versions stay out of the headings: IM Fell's old-style 1 and 0 read as I and O.
        : base(switchToChannel is null ? "Mattekar update" : "Mattekar channel",
               switchToChannel is null ? "An update is ready" : $"Switch to {switchToChannel}?",
               switchToChannel is null
                   ? $"Mattekar {available} is available; you have {current}. Updating usually takes a minute "
                     + "or two, and your settings and characters are not affected."
                   : $"You chose the {switchToChannel} channel. You have {current}"
                     + (currentChannel is null ? "" : $" from {currentChannel}")
                     + $", which is newer than {switchToChannel}'s {available}. Switching installs {available}; "
                     + $"keeping {current} means you are asked again only when {switchToChannel} has a newer release.")
    {
        Topmost = true;
        if (switchToChannel is null)
        {
            AddContent(_dontAsk);
            Button update = AddButton("Update", "update", primary: true, isDefault: true);
            AddButton($"Play {current}", "play", isCancel: true);
            _dontAsk.Checked += (_, _) => update.IsEnabled = false;
            _dontAsk.Unchecked += (_, _) => update.IsEnabled = true;
        }
        else
        {
            AddButton($"Switch to {switchToChannel} {available}", "update");
            AddButton($"Keep {current}", "play", primary: true, isDefault: true, isCancel: true);
        }
    }

    public UpdateAnswer Answer => Choice switch
    {
        "update" => UpdateAnswer.Update,
        "play" when _dontAsk.IsChecked == true => UpdateAnswer.Skip,
        _ => UpdateAnswer.Play,
    };
}
