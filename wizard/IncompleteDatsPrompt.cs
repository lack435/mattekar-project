using System.Diagnostics;
using System.Windows.Controls;
using System.Windows.Documents;

namespace ACSetupWizard;

internal sealed class IncompleteDatsPrompt : CodexDialog
{
    private const string InstallGuide = "https://emulator.ac/how-to-play/";

    internal IncompleteDatsPrompt(int missing)
        : base("Incomplete Asheron's Call files", "Your Asheron's Call files look incomplete",
               "Mattekar can still install, but you may see gaps in the ground where "
               + (missing == 1 ? "one part of the world is missing." : $"{missing:N0} parts of the world are missing.")
               + " For the best result, reinstall Asheron's Call and run Setup again.")
    {
        Hyperlink guide = new(new Run("Asheron's Call installation guide")) { NavigateUri = new Uri(InstallGuide) };
        guide.RequestNavigate += (_, _) =>
        {
            try
            {
                Process.Start(new ProcessStartInfo(InstallGuide) { UseShellExecute = true })?.Dispose();
            }
            catch (System.ComponentModel.Win32Exception)
            {
                Message("Installation guide", "Open this address in your browser", InstallGuide).ShowOver(this);
            }
        };
        AddContent(new TextBlock(guide));
        AddButton("Continue", "continue", primary: true);
        AddButton("Cancel", "cancel", isDefault: true, isCancel: true);
    }
}
