using System.Diagnostics;
using System.IO;
using System.Net.Http;

namespace ACSetupWizard;

/// <summary>A release the player can be offered at launch.</summary>
public sealed record UpdateOffer(string Current, Uri BaseUri, ChannelPointer Pointer, byte[] PublicKey,
                                 PlayerLayout.UpdateSettings Settings);

/// <summary>The outcome of a launch-time check: an offer, or why the player plays what they have.</summary>
public sealed record UpdateCheckResult(UpdateOffer? Offer, string Reason)
{
    internal WorldComponentOffer? ComponentOffer { get; init; }

    /// <summary>The channel answered and offers nothing newer than the installed version.</summary>
    public bool UpToDate { get; init; }
}

/// <summary>Pending components for one DAT input. Owner names its game files for the player
/// (WorldComponentSummary.Owner).</summary>
internal sealed record WorldComponentCandidate(DatWorldInput Input, string SourceIdentity,
    IReadOnlyList<WorldComponentEntry> Entries, string Owner);

internal sealed record WorldComponentOffer(string Version, Uri BaseUri,
    IReadOnlyList<WorldComponentCandidate> Candidates)
{
    /// <summary>The DAT source of every installed input, or null when they are not all known.</summary>
    public IReadOnlySet<string>? SourcesInUse { get; init; }
}

/// <summary>
/// ADR 0047 launch-time check (`MattekarSetup --check-update`, run by the front door): decide,
/// within a short budget, whether a newer release is on the player's channel. Every failure --
/// no settings, checks off, offline, DNS, TLS, timeout, a bad signature, malformed data -- is a
/// reason to play the installed version, never an error the player sees.
/// </summary>
public static class UpdateCheck
{
    /// <summary>Launch check budget, including time for a cold connection under Proton (ADR 0047).</summary>
    public static readonly TimeSpan Budget = TimeSpan.FromSeconds(5);

    /// <summary>Exit codes the front door sees. It re-reads current.json either way; the code is
    /// only logged.</summary>
    public const int PlayCurrentExitCode = 0;
    public const int UpdatedExitCode = 10;

    /// <param name="requested">The player asked for this check (the lobby's Check for updates, or the
    /// update they accepted): a skipped version is offered and checks being off do not stop it.</param>
    public static Task<UpdateCheckResult> CheckAsync(string root, HttpClient http, TimeSpan budget,
                                                    CancellationToken ct, bool checkWorldComponents = true,
                                                    bool requested = false) =>
        CheckAsync(root, http, budget, ct, checkWorldComponents ? ObserveWorldSourceAsync : null, requested);

    /// <summary>The lobby's Check for updates (#8201): forget a version the player chose to skip, so this
    /// check and every later launch offers the latest release again. Call it under the install lock.</summary>
    public static void ForgetSkippedVersion(string root)
    {
        if (PlayerLayout.ReadUpdateSettings(root) is { SkippedVersion: not null } settings)
        {
            PlayerLayout.WriteUpdateSettings(root, settings with { SkippedVersion = null });
        }
    }

    internal static async Task<UpdateCheckResult> CheckAsync(string root, HttpClient http, TimeSpan budget,
        CancellationToken ct, Func<string, string, string?, CancellationToken, Task<string>>? observeWorldSource,
        bool requested = false)
    {
        PlayerLayout.UpdateSettings? settings = PlayerLayout.ReadUpdateSettings(root);
        if (settings is null)
        {
            return new(null, "no update settings (update.json)");
        }
        if (!settings.Checks && !requested)
        {
            return new(null, "update checks are off");
        }
        string? current = PlayerLayout.CurrentVersion(root);
        if (current is null)
        {
            return new(null, "no installed version (current.json)");
        }
        // Older setups could record a channel switch in update.json while keeping the installed
        // release. Keep that release on its own channel. Its next update records the channel again.
        string channel = PlayerLayout.CurrentChannel(root) ?? PlayerLayout.DefaultRootChannel(root) ?? settings.Channel;
        if (channel != settings.Channel)
        {
            settings = settings with { Channel = channel, SkippedVersion = null };
        }
        using CancellationTokenSource limit = CancellationTokenSource.CreateLinkedTokenSource(ct);
        limit.CancelAfter(budget);
        try
        {
            Uri baseUri = new(settings.BaseUrl, UriKind.Absolute);
            byte[]? recordedKey = settings.TrustKey is null ? null : Convert.FromBase64String(settings.TrustKey);
            byte[] publicKey = ChannelInstaller.TrustedKey(baseUri, recordedKey);
            ChannelInstaller installer = new(http);
            long started = Stopwatch.GetTimestamp();
            (Uri resolvedBase, ChannelPointer pointer) = await installer.FetchPointerAsync(
                ChannelInstaller.ChannelUrl(baseUri, settings.Channel), publicKey, limit.Token).WaitAsync(limit.Token);
            double responseSeconds = Stopwatch.GetElapsedTime(started).TotalSeconds;
            string reply = $" (channel answered on the first attempt in {responseSeconds:F1} s)";
            int order = PlayerRelease.CompareVersions(pointer.Version, current);
            if (order == 0 && observeWorldSource is not null && settings.DatDirectory is not null)
            {
                WorldComponentOffer? offer = await CheckWorldComponentsAsync(installer, resolvedBase, settings.Channel,
                    publicKey, root, current, settings, observeWorldSource, limit.Token).WaitAsync(limit.Token);
                if (offer is not null)
                {
                    return new(null, $"world components are available for {offer.Candidates.Count} DAT source(s){reply}")
                        { ComponentOffer = offer };
                }
            }
            if (order <= 0)
            {
                return new(null, $"{current} is up to date ({settings.Channel} is at {pointer.Version}){reply}")
                    { UpToDate = true };
            }
            if (pointer.Version == settings.SkippedVersion && !requested)
            {
                return new(null, $"{pointer.Version} was skipped{reply}");
            }
            return new(new UpdateOffer(current, resolvedBase, pointer, publicKey, settings),
                       $"{pointer.Version} is available{reply}");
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
        Uri baseUri, string channel, byte[] publicKey, string root, string current, PlayerLayout.UpdateSettings settings,
        Func<string, string, string?, CancellationToken, Task<string>> observeWorldSource, CancellationToken ct)
    {
        IReadOnlyList<WorldComponentEntry> catalog = await installer.FetchWorldComponentsAsync(
            baseUri, channel, publicKey, ct);
        if (catalog.Count == 0)
        {
            return null;
        }
        string versionDirectory = PlayerLayout.VersionDirectory(root, current);
        string tools = Path.Combine(versionDirectory, "tools");
        string gameDirectory = Path.Combine(versionDirectory, "game");
        var defaultFolder = PlayerDatFolders.Default(settings.DatFolders)
            ?? new(PlayerDatFolders.LegacyId, "Existing DAT folder", settings.DatDirectory!);
        IReadOnlyList<PlayerDatFolder> folders = settings.DatFolders ?? [defaultFolder];
        bool prepared = DatFolderSlots.IsPrepared(tools);
        IEnumerable<DatWorldInput> inputs = prepared
            ? DatFolderSlots.WorldInputs(root, tools, folders, defaultFolder.Id)
            : [new(defaultFolder.Path, MapSourceIdentityProcess.LastServerOverlay(PlayerLayout.CacheDirectory(root)))];
        List<WorldComponentCandidate> candidates = [];
        // Before slots are prepared only the last server's patched DATs are checked, not the DATs under them.
        HashSet<string>? sources = prepared ? new(StringComparer.Ordinal) : null;
        foreach (DatWorldInput input in inputs.Distinct())
        {
            try
            {
                string source = input.PreparedSourceIdentity
                    ?? await observeWorldSource(tools, input.DatDirectory, input.Overlay, ct);
                ct.ThrowIfCancellationRequested();
                sources?.Add(source);
                WorldComponentEntry[] changed = catalog.Where(entry => entry.SourceIdentity == source
                    && ChannelInstaller.ReadActiveWorldComponentDigest(gameDirectory, entry) != entry.ManifestSha256).ToArray();
                if (changed.Length > 0)
                {
                    candidates.Add(new(input, source, changed, WorldComponentSummary.Owner(input, folders)));
                }
            }
            catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
            {
                sources = null;
            }
        }
        return candidates.Count == 0 ? null : new(current, baseUri, candidates) { SourcesInUse = sources };
    }

    private static Task<string> ObserveWorldSourceAsync(string tools, string datDirectory, string? overlay,
        CancellationToken ct) => MapSourceIdentityProcess.ForToolsDirectory(tools)
            .ComputeWorldSourceAsync(datDirectory, overlay, ct);
}
