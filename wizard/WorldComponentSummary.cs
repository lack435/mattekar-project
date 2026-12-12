using System.Globalization;
using System.IO;
using System.Text;

namespace ACSetupWizard;

/// <summary>One pending world component as the launch prompt names it (#7830).</summary>
internal sealed record WorldComponentLine(string Kind, string Owner, long? DownloadBytes);

/// <summary>
/// The launch-time world update prompt's text: which game files each pending component belongs
/// to, what it is and how much would download. Sizes come from the component manifests, less the
/// files the installed generation of the same DAT source already holds.
/// </summary>
internal static class WorldComponentSummary
{
    internal const int MaximumLines = 4;
    internal static readonly TimeSpan SizeBudget = TimeSpan.FromSeconds(8);
    private const char Bullet = (char)0x2022;
    private const char NoBreakSpace = (char)0x00A0;

    /// <summary>Names the game files an input belongs to: its DAT folder, and the server whose
    /// patches it carries when it is a server overlay.</summary>
    internal static string Owner(DatWorldInput input, IReadOnlyList<PlayerDatFolder> folders)
    {
        string folder = folders.FirstOrDefault(entry => DatFolderSlots.SamePath(entry.Path, input.DatDirectory))?.Name
            ?? Path.GetFileName(Path.TrimEndingDirectorySeparator(input.DatDirectory));
        string owner = $"your \"{folder}\" game files";
        return input.Overlay is string overlay && ServerName(overlay) is string server
            ? $"{owner} as patched by {server}"
            : owner;
    }

    /// <summary>The server an overlay belongs to, from its endpoint folder under dat-overlay
    /// (`host_port`, or `host_port/dat-sources/key` for a prepared slot).</summary>
    internal static string? ServerName(string overlay)
    {
        for (DirectoryInfo? directory = new(Path.TrimEndingDirectorySeparator(overlay));
             directory?.Parent is DirectoryInfo parent; directory = parent)
        {
            if (!parent.Name.Equals("dat-overlay", StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }
            string endpoint = directory.Name;
            int separator = endpoint.LastIndexOf('_');
            return separator > 0 && separator < endpoint.Length - 1 && endpoint[(separator + 1)..].All(char.IsAsciiDigit)
                ? $"{endpoint[..separator]}:{endpoint[(separator + 1)..]}"
                : endpoint;
        }
        return null;
    }

    /// <summary>One line per pending component. Inputs that share DAT iterations share a
    /// component, so their owners are joined on its line.</summary>
    internal static IReadOnlyList<WorldComponentLine> Lines(WorldComponentOffer offer,
        IReadOnlyDictionary<string, long>? sizes = null)
    {
        var lines = new List<(WorldComponentEntry Entry, List<string> Owners)>();
        foreach (WorldComponentCandidate candidate in offer.Candidates)
        {
            foreach (WorldComponentEntry entry in candidate.Entries.OrderBy(entry => entry.Kind == "world-set" ? 0 : 1))
            {
                var existing = lines.FirstOrDefault(line => line.Entry == entry);
                if (existing.Owners is null)
                {
                    lines.Add((entry, [candidate.Owner]));
                }
                else if (!existing.Owners.Contains(candidate.Owner))
                {
                    existing.Owners.Add(candidate.Owner);
                }
            }
        }
        return lines.Select(line => new WorldComponentLine(line.Entry.Kind, string.Join(" and ", line.Owners),
            sizes is not null && sizes.TryGetValue(line.Entry.ManifestSha256, out long size) ? size : null)).ToArray();
    }

    /// <summary>What each pending component would download, by manifest digest. A component whose
    /// manifest cannot be read in time is left out, and its line shows no size.</summary>
    internal static async Task<IReadOnlyDictionary<string, long>> DownloadSizesAsync(ChannelInstaller installer,
        WorldComponentOffer offer, string gameDirectory, CancellationToken ct)
    {
        var sizes = new Dictionary<string, long>(StringComparer.Ordinal);
        foreach (WorldComponentEntry entry in offer.Candidates.SelectMany(candidate => candidate.Entries).Distinct())
        {
            try
            {
                sizes[entry.ManifestSha256] = await installer.PendingWorldComponentBytesAsync(
                    offer.BaseUri, entry, gameDirectory, ct);
            }
            catch (Exception error) when (ChannelInstaller.IsWorldComponentFailure(error)
                || error is System.Net.Http.HttpRequestException or OperationCanceledException)
            {
                if (ct.IsCancellationRequested)
                {
                    break;
                }
            }
        }
        return sizes;
    }

    internal static string Describe(IReadOnlyList<WorldComponentLine> lines)
    {
        var text = new StringBuilder("Mattekar found new world content for your game files:\n");
        foreach (WorldComponentLine line in lines.Take(MaximumLines))
        {
            text.Append('\n').Append(Bullet).Append(' ').Append(Describe(line));
        }
        if (lines.Count > MaximumLines)
        {
            text.Append('\n').Append(Bullet).Append($" and {lines.Count - MaximumLines} more");
        }
        if (lines.Count > 1 && lines.All(line => line.DownloadBytes is not null))
        {
            text.Append($"\n\nTotal download: {Size(lines.Sum(line => line.DownloadBytes!.Value))}");
        }
        text.Append("\n\nUpdate and play downloads it before the game starts. "
            + "Play now keeps your current world, and Mattekar offers this again next time.");
        return text.ToString();
    }

    /// <summary>The prompt text on one ASCII line for the update-check log.</summary>
    internal static string LogText(string message) =>
        string.Join(' ', message.Replace(Bullet, '-').Replace(NoBreakSpace, ' ')
            .Split('\n', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries));

    private static string Describe(WorldComponentLine line)
    {
        string what = line.Kind == "world-set"
            ? "Landscape detail (grass, trees and ground cover)"
            : "World map";
        // A no-break space keeps "(40 MB)" whole when the line wraps.
        string size = line.DownloadBytes is long bytes
            ? $"{NoBreakSpace}({Size(bytes).Replace(' ', NoBreakSpace)})"
            : "";
        return $"{what} for {line.Owner}{size}";
    }

    internal static string Size(long bytes)
    {
        const double MegaByte = 1 << 20;
        const double GigaByte = 1 << 30;
        if (bytes < MegaByte)
        {
            return "under 1 MB";
        }
        return bytes < GigaByte
            ? $"{Math.Round(bytes / MegaByte).ToString("N0", CultureInfo.InvariantCulture)} MB"
            : $"{(bytes / GigaByte).ToString("0.0", CultureInfo.InvariantCulture)} GB";
    }
}
