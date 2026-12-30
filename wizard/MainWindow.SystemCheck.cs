using System.Windows;
using System.Windows.Input;

namespace ACSetupWizard;

/// <summary>
/// The check of the player's computer before anything downloads (#8128): graphics card and driver,
/// memory, free disk and Windows. A shortfall is a warning the player may install past; a check that
/// cannot run says so in the run log and Setup goes on. Once a root's check passed, or the player
/// installed anyway, it is not asked again until the requirements change.
/// </summary>
public partial class MainWindow
{
    private SystemCheckReport? _systemCheck;   // this run's check, logged once the run has its root
    private bool _systemCheckAccepted;         // the player chose Install anyway

    /// <summary>The root the next run installs into, for the per-install cache.</summary>
    private string RootForChoice => RootOf(_channelChoice ?? _startingChannel);

    /// <summary>The welcome page's needs, from the same figures the check uses.</summary>
    private void ShowRequirementsNeeds()
    {
        NeedsList.Items.Add($"A DirectX 12 graphics card with a current driver: {GpuRequirements.MinimumCard}");
        NeedsList.Items.Add($"{GpuRequirements.MinMemoryGigabytes} GB of memory and 64-bit Windows 10 or 11");
    }

    /// <summary>Checks the computer; false when the player chose not to install after a warning.</summary>
    private async Task<bool> PassSystemCheckAsync(string root)
    {
        _systemCheck = null;
        _systemCheckAccepted = false;
        if (SystemCheck.IsSettled(root))
        {
            return true;
        }
        IsEnabled = false;
        Cursor = Cursors.Wait;
        try
        {
            _systemCheck = await SystemCheck.RunAsync(root, CancellationToken.None);
        }
        catch (Exception exception)
        {
            // RunAsync reports what it cannot read; this is the last guard, so the check never stops setup.
            _systemCheck = new SystemCheckReport([], [$"this computer ({exception.Message})"], [], null);
        }
        finally
        {
            Cursor = null;
            IsEnabled = true;
        }
        if (_systemCheck.Passed)
        {
            return true;
        }
        _systemCheckAccepted = new SystemCheckPrompt(_systemCheck).ShowOver(this) == "continue";
        return _systemCheckAccepted;
    }

    /// <summary>Writes this run's check to the run log and, when it is settled, records it for the root.</summary>
    private void RecordSystemCheck(string root)
    {
        if (_systemCheck is not SystemCheckReport report)
        {
            return;
        }
        foreach (string line in SystemCheck.LogLines(report))
        {
            Log($"[wizard] system check: {line}");
        }
        string? outcome = report.Passed && report.Unchecked.Count == 0 ? "passed"
            : !report.Passed && _systemCheckAccepted ? "accepted" : null;
        if (outcome is not null && SystemCheck.TryRecord(root, outcome) is string unrecorded)
        {
            Log($"[wizard] system check: not recorded ({unrecorded}); it runs again next time");
        }
        _systemCheck = null;
    }
}

/// <summary>The warning a shortfall shows: found vs needed, what to do, and Install anyway.</summary>
internal sealed class SystemCheckPrompt : CodexDialog
{
    internal SystemCheckPrompt(SystemCheckReport report)
        : base("Mattekar Setup", "This computer may not run Mattekar", Describe(report), width: 560)
    {
        AddButton("Install anyway", "continue");
        AddButton("Cancel", "cancel", primary: true, isDefault: true, isCancel: true);
    }

    internal static string Describe(SystemCheckReport report)
    {
        List<string> lines = report.Found
            .Where(line => line.StartsWith("Graphics card:", StringComparison.Ordinal)
                           || line.StartsWith("Driver:", StringComparison.Ordinal))
            .ToList();
        if (lines.Count > 0)
        {
            lines.Add("");
        }
        lines.AddRange(report.Problems.Select(problem => $"- {problem.Requirement}: found {problem.Found}, needs {problem.Needed}"));
        lines.Add("");
        lines.Add(report.Action ?? "Mattekar may not start, or may run poorly.");
        lines.Add("");
        lines.Add("You can install anyway.");
        return string.Join("\n", lines);
    }
}
