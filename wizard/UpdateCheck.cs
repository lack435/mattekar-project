using System.IO;
using System.Net.Http;

namespace ACSetupWizard;

/// <summary>What the launch-time prompt offers: a newer release on the player's channel, or --
/// after they chose another channel whose release is older than theirs (typically leaving beta)
/// -- a switch to it (ADR 0047: the one case that moves a player backwards, and only if asked).</summary>
public enum OfferKind
{
    Update,
    Switch,
}

/// <summary>A release the player can be offered at launch.</summary>
public sealed record UpdateOffer(string Current, Uri BaseUri, ChannelPointer Pointer, byte[] PublicKey,
                                 PlayerLayout.UpdateSettings Settings, OfferKind Kind = OfferKind.Update,
                                 string? CurrentChannel = null);

/// <summary>The outcome of a launch-time check: an offer, or why the player plays what they have.</summary>
public sealed record UpdateCheckResult(UpdateOffer? Offer, string Reason)
{
    internal WorldComponentOffer? ComponentOffer { get; init; }
}

internal sealed record WorldComponentOffer(string Version, Uri BaseUri, string DatDirectory,
                                          string SourceIdentity, IReadOnlyList<WorldComponentEntry> Entries);

/// <summary>
/// ADR 0047 launch-time check (`MattekarSetup --check-update`, run by the front door): decide,
/// within a short budget, whether a newer release is on the player's channel. Every failure --
/// no settings, checks off, offline, DNS, TLS, timeout, a bad signature, malformed data -- is a
/// reason to play the installed version, never an error the player sees.
/// </summary>
public static class UpdateCheck
{
    /// <summary>How long the check may take before the player just plays (ADR 0047).</summary>
    public static readonly TimeSpan Budget = TimeSpan.FromSeconds(3);

    /// <summary>Exit codes the front door sees. It re-reads current.json either way; the code is
    /// only logged.</summary>
    public const int PlayCurrentExitCode = 0;
    public const int UpdatedExitCode = 10;

    public static Task<UpdateCheckResult> CheckAsync(string root, HttpClient http, TimeSpan budget,
                                                    CancellationToken ct, bool checkWorldComponents = true) =>
        CheckAsync(root, http, budget, ct, checkWorldComponents ? ObserveWorldSourceAsync : null);

    internal static async Task<UpdateCheckResult> CheckAsync(string root, HttpClient http, TimeSpan budget,
        CancellationToken ct, Func<string, string, string?, CancellationToken, Task<string>>? observeWorldSource)
    {
        PlayerLayout.UpdateSettings? settings = PlayerLayout.ReadUpdateSettings(root);
        if (settings is null)
        {
            return new(null, "no update settings (update.json)");
        }
        if (!settings.Checks)
        {
            return new(null, "update checks are off");
        }
        string? current = PlayerLayout.CurrentVersion(root);
        if (current is null)
        {
            return new(null, "no installed version (current.json)");
        }
        using CancellationTokenSource limit = CancellationTokenSource.CreateLinkedTokenSource(ct);
        limit.CancelAfter(budget);
        try
        {
            Uri baseUri = new(settings.BaseUrl, UriKind.Absolute);
            byte[]? recordedKey = settings.TrustKey is null ? null : Convert.FromBase64String(settings.TrustKey);
            byte[] publicKey = ChannelInstaller.TrustedKey(baseUri, recordedKey);
            ChannelInstaller installer = new(http);
            (Uri resolvedBase, ChannelPointer pointer) = await installer.FetchPointerAsync(
                ChannelInstaller.ChannelUrl(baseUri, settings.Channel), publicKey, limit.Token);
            int order = PlayerRelease.CompareVersions(pointer.Version, current);
            string? currentChannel = PlayerLayout.CurrentChannel(root);
            // Older is offered only as a switch: the player chose a channel other than the one the
            // installed build came from. On the same channel, older never happens (pointers only
            // move forward) and is never offered.
            bool switching = order < 0 && currentChannel is not null && currentChannel != settings.Channel;
            if (order == 0 && observeWorldSource is not null && settings.DatDirectory is string datDirectory)
            {
                WorldComponentOffer? offer = await CheckWorldComponentsAsync(installer, resolvedBase, settings.Channel,
                    publicKey, root, current, datDirectory, observeWorldSource, limit.Token).WaitAsync(limit.Token);
                if (offer is not null)
                {
                    return new(null, $"world components are available for DAT iterations {offer.SourceIdentity}")
                        { ComponentOffer = offer };
                }
            }
            if (order == 0 || (order < 0 && !switching))
            {
                return new(null, $"{current} is up to date ({settings.Channel} is at {pointer.Version})");
            }
            if (pointer.Version == settings.SkippedVersion)
            {
                return new(null, switching ? $"keeping {current}: {settings.Channel} {pointer.Version} was declined"
                                           : $"{pointer.Version} was skipped");
            }
            return switching
                ? new(new UpdateOffer(current, resolvedBase, pointer, publicKey, settings, OfferKind.Switch,
                                      currentChannel), $"{settings.Channel} {pointer.Version} is offered as a switch "
                                                       + $"({current} is from {currentChannel})")
                : new(new UpdateOffer(current, resolvedBase, pointer, publicKey, settings, OfferKind.Update,
                                      currentChannel), $"{pointer.Version} is available");
        }
        catch (ChannelNotPublishedException exception)
        {
            return new(null, $"nothing is published on the {exception.Channel} channel yet; playing {current}");
        }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested)
        {
            return new(null, $"the update server did not answer within {budget.TotalSeconds:N0} s");
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception)
            || exception is HttpRequestException or System.ComponentModel.Win32Exception)
        {
            return new(null, $"cannot check for updates: {exception.Message}");
        }
    }

    private static async Task<WorldComponentOffer?> CheckWorldComponentsAsync(ChannelInstaller installer,
        Uri baseUri, string channel, byte[] publicKey, string root, string current, string datDirectory,
        Func<string, string, string?, CancellationToken, Task<string>> observeWorldSource, CancellationToken ct)
    {
        IReadOnlyList<WorldComponentEntry> catalog = await installer.FetchWorldComponentsAsync(
            baseUri, channel, publicKey, ct);
        if (catalog.Count == 0)
        {
            return null;
        }
        string versionDirectory = PlayerLayout.VersionDirectory(root, current);
        string? overlay = MapSourceIdentityProcess.LastServerOverlay(PlayerLayout.CacheDirectory(root));
        string source = await observeWorldSource(Path.Combine(versionDirectory, "tools"), datDirectory, overlay, ct);
        ct.ThrowIfCancellationRequested();
        string gameDirectory = Path.Combine(versionDirectory, "game");
        WorldComponentEntry[] changed = catalog.Where(entry => entry.SourceIdentity == source
            && ChannelInstaller.ReadActiveWorldComponentDigest(gameDirectory, entry) != entry.ManifestSha256).ToArray();
        return changed.Length == 0 ? null : new(current, baseUri, datDirectory, source, changed);
    }

    private static Task<string> ObserveWorldSourceAsync(string tools, string datDirectory, string? overlay,
        CancellationToken ct) => MapSourceIdentityProcess.ForToolsDirectory(tools)
            .ComputeWorldSourceAsync(datDirectory, overlay, ct);
}
