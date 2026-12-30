using System.IO;

namespace ACSetupWizard;

/// <summary>Setup will not install here for a reason the player can fix. Its message is what the
/// player reads: the failure page, or the launch-time update's dialog. Setup exits 2, and nothing
/// is downloaded or written first.</summary>
public class SetupRefusalException(string message) : IOException(message) { }

/// <summary>The install root's drive has too little room; the player can make some or use another drive (#10392).</summary>
public sealed class NotEnoughSpaceException(string message, string drive, long available, long needed) : SetupRefusalException(message)
{
    public string Drive => drive;
    public long Available => available;
    public long Needed => needed;
}

/// <summary>A running game holds the content Setup has to change (#9473). Nothing was changed; closing
/// the game is the fix, and its message says so.</summary>
public sealed class GameRunningException(string message) : SetupRefusalException(message) { }

/// <summary>The release host has no pointer for the channel (HTTP 404): nothing has been published
/// or promoted to it yet (#7494). Choosing another channel is the fix.</summary>
public sealed class ChannelNotPublishedException(string channel)
    : SetupRefusalException($"Nothing is published on the {channel} channel yet; choose another channel.")
{
    public string Channel { get; } = channel;
}
