namespace ACSetupWizard;

/// <summary>How far one folder's preparation is. Finished steps count in full; within a step the bar moves
/// by the step's usual time and stops short of its end. It never goes back.</summary>
internal sealed class FolderProgress(DateTime started)
{
    // The usual seconds of a folder exported from nothing, and what the player reads. The world set and the
    // maps follow the processor's last step.
    private static readonly (string Name, double Seconds, string Text)[] Steps =
    [
        ("validate", 4, "Checking game files"),
        ("base", 1, "Checking game files"),
        ("export", 60, "Building models and textures"),
        ("place", 9, "Installing content"),
        ("world", 6, "Adding the world and its maps"),
    ];

    private readonly object _gate = new();
    private int _step;
    private DateTime _stepStarted = started;
    private int _shown;

    internal void OnMark(PackMark mark, DateTime now)
    {
        int index = Array.FindIndex(Steps, step => step.Name == mark.Step);
        lock (_gate)
        {
            if (index < 0 || mark.Status == "fail")
            {
                return;
            }
            int next = mark.Status == "ok" ? index + 1 : index;
            if (next > _step)
            {
                _step = next;
                _stepStarted = now;
            }
        }
    }

    internal (int Percent, string Step) At(DateTime now)
    {
        lock (_gate)
        {
            double done = Steps.Take(_step).Sum(step => step.Seconds);
            double elapsed = Math.Max((now - _stepStarted).TotalSeconds, 0);
            // Approaches the step's end but does not reach it, however long a slow PC needs.
            double within = Steps[_step].Seconds * (1 - Math.Exp(-1.5 * elapsed / Steps[_step].Seconds));
            _shown = Math.Max(_shown, (int)(100 * (done + within) / Steps.Sum(step => step.Seconds)));
            return (Math.Min(_shown, 99), Steps[_step].Text);
        }
    }
}
