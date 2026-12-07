using System.IO;

namespace ACSetupWizard;

/// <summary>Setup will not install here for a reason the player can fix. Its message is what the
/// player reads: the failure page, or the launch-time update's dialog. Setup exits 2, and nothing
/// is downloaded or written first.</summary>
public class SetupRefusalException(string message) : IOException(message) { }
