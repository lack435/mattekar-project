using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Security;
using System.Net.Sockets;
using System.Reflection;
using System.Security.Authentication;
using System.Text.Json;

namespace ACSetupWizard;

/// <summary>A channel's release, verified: the signed pointer and its release.json (the parsed
/// manifest and its exact bytes, kept beside the version folder once installed).</summary>
public sealed record ReleasePlan(Uri BaseUri, ChannelPointer Pointer, PlayerReleaseManifest Release,
                                 byte[] ReleaseBytes);

/// <summary>An installed version whose files a newer one can hardlink instead of downloading
/// (ADR 0047: installed files are immutable). Only a hint: every linked file is still hashed
/// against the new release before it counts.</summary>
public sealed record InstallSeed(string Version, string VersionDirectory, string MapManifest,
                                 IReadOnlyDictionary<string, string> PathBySha256,
                                 IReadOnlyDictionary<string, SeedPiece>? PieceBySha256 = null);

/// <summary>Where an installed version holds a piece (release format v2): a byte range of one of
/// its pieced files. Only a hint, like the seed itself: its bytes are hashed before they count.</summary>
public sealed record SeedPiece(string Path, long Offset, long Size);

/// <summary>What a download pass did: objects kept in place, linked and fetched (pieces fetched
/// included), pieces copied from the seed version, the stored bytes received over the network
/// (retries included) and how long the pass took.</summary>
public sealed record DownloadSummary(int Kept, int Linked, int Fetched, long FetchedBytes,
                                     long ReceivedBytes, TimeSpan Elapsed, int PiecesReused = 0)
{
    /// <summary>The pass's average network rate, for the run log.</summary>
    public string Rate => ChannelInstaller.DescribeRate(ReceivedBytes, Elapsed);
}

/// <summary>
/// Installs an ADR 0047 player release from a channel: fetch and verify the signed pointer,
/// then release.json, then download every object into versions\&lt;version&gt;\ with its size
/// and SHA-256 checked before the file takes its final name. Files already in place with the
/// right hash are kept, so a second run resumes where an interrupted one stopped.
/// </summary>
public sealed partial class ChannelInstaller
{
    /// <summary>The assembly metadata key of the channel the setup players download installs from,
    /// built in by `player_release.py setup-package` (-p:SetupChannelUrl; hosting is data, not
    /// code). A release's own setup copy has none.</summary>
    public const string PackagedChannelKey = "SetupChannel";
    /// <summary>A stalled transfer (no bytes for this long) is retried, then fails.</summary>
    public static readonly TimeSpan StallTimeout = TimeSpan.FromSeconds(60);
    /// <summary>Objects in flight at once. Most of a release is thousands of small objects whose
    /// cost is the round trip, not the bytes, so it takes this many requests at once to keep a
    /// fast link busy through them (#1940).</summary>
    public const int DefaultWorkers = 64;
    /// <summary>Of those, how many may be large objects (see <see cref="LargeObjectBytes"/>): a few
    /// large transfers fill the link on their own, and each holds a full-size buffer.</summary>
    public const int LargeObjectWorkers = 8;
    /// <summary>A stored size from which an object counts as large.</summary>
    public const long LargeObjectBytes = 1 << 20;
    /// <summary>A stored size from which a failed transfer resumes where it stopped (an HTTP Range
    /// request) instead of starting again (#1985). Such an object's stored bytes are kept on disk
    /// across attempts, then decompressed and verified, so resuming costs one more local pass over
    /// it; above this size that pass is small beside the transfer, and the few objects above it
    /// (the pak, the game exe, the large DLLs) are most of a release's bytes.</summary>
    public const long ResumableObjectBytes = 16 << 20;
    /// <summary>How often a download pass notes its progress and throughput for the run log.</summary>
    public static readonly TimeSpan ThroughputInterval = TimeSpan.FromSeconds(10);
    private const int Attempts = 3;
    private const int TransferBufferBytes = 1 << 20;
    private const int MaximumDocumentBytes = 64 << 20;

    private readonly HttpClient _http;
    private readonly object _progressLock = new();

    /// <summary>How far a pass is, reported as it goes.</summary>
    public event Action<DownloadProgress>? Progress;

    /// <summary>A line for the run log: the download's objects, bytes and rate every
    /// <see cref="ThroughputInterval"/> while a pass runs, and each transfer that is retried.</summary>
    public event Action<string>? Note;

    public ChannelInstaller(HttpClient http)
    {
        _http = http;
    }

    /// <summary>Whether the machine's long-path opt-in is on; when it is off, a release whose paths
    /// would not fit under the install root is refused before download (#1907).</summary>
    public bool LongPathsEnabled { get; init; } = InstallPathLimit.LongPathsEnabled();

    /// <summary>Paces every download of this installer that names no pace of its own; null: as fast as the line allows.</summary>
    internal BandwidthThrottle? Throttle { get; init; }

    /// <summary>An HttpClient for installs: pooled keep-alive connections (tens of thousands
    /// of objects over fresh connections exhaust the ephemeral ports), one per object in flight,
    /// no transparent decompression (objects are verified as stored) and no redirects (a release
    /// is served from the channel's own origin; the loopback trust rules depend on it).
    /// HTTP/1.1 over TLS 1.2, as measured against the live host (#1940): with dozens of transfers
    /// at once, TLS 1.3 connections failed mid-object ("the decryption operation failed") in most
    /// full downloads, the 700 MB pak twice in one run, one attempt short of failing the install;
    /// TLS 1.2 had none. HTTP/2 was no faster and one failed connection took every stream on it.
    /// Integrity never rests on the transport: the pointer is signed and every object hashed.</summary>
    public static HttpClient CreateHttpClient(int workers = DefaultWorkers, int? receiveBufferBytes = null)
    {
        SocketsHttpHandler handler = new()
        {
            AllowAutoRedirect = false,
            AutomaticDecompression = DecompressionMethods.None,
            MaxConnectionsPerServer = workers,
            SslOptions = new SslClientAuthenticationOptions { EnabledSslProtocols = SslProtocols.Tls12 },
            PooledConnectionIdleTimeout = TimeSpan.FromSeconds(30),
            ConnectTimeout = TimeSpan.FromSeconds(30),
        };
        if (receiveBufferBytes is int rcvBuf && rcvBuf > 0)
        {
            // Bound SO_RCVBUF before connect so Windows TCP receive-window auto-tuning cannot
            // expand to 256+ KiB on a background download and keep a slow router buffer full.
            handler.ConnectCallback = async (context, ct) =>
            {
                Socket socket = new(SocketType.Stream, ProtocolType.Tcp)
                {
                    NoDelay = true,
                    ReceiveBufferSize = rcvBuf,
                };
                try
                {
                    await socket.ConnectAsync(context.DnsEndPoint, ct).ConfigureAwait(false);
                    return new NetworkStream(socket, ownsSocket: true);
                }
                catch
                {
                    socket.Dispose();
                    throw;
                }
            };
        }
        return new HttpClient(handler)
        {
            Timeout = Timeout.InfiniteTimeSpan,
        };
    }

    /// <summary>The channel URL built into this setup, or null (see <see cref="PackagedChannelKey"/>).</summary>
    public static string? PackagedChannelUrl() =>
        typeof(ChannelInstaller).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>()
            .FirstOrDefault(attribute => attribute.Key == PackagedChannelKey)?.Value;

    /// <summary>The assembly metadata key of the first-install download in GB, measured by
    /// `player_release.py setup-package` from the release its channel named (-p:SetupDownloadGB).</summary>
    public const string PackagedDownloadKey = "SetupDownloadGB";

    /// <summary>The first-install download built into this setup in GB, or null when it has none.</summary>
    public static int? PackagedDownloadGigabytes()
    {
        string? value = typeof(ChannelInstaller).Assembly.GetCustomAttributes<AssemblyMetadataAttribute>()
            .FirstOrDefault(attribute => attribute.Key == PackagedDownloadKey)?.Value;
        return int.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out int gigabytes) && gigabytes > 0
            ? gigabytes : null;
    }

    /// <summary>The channel URL to install from (ADR 0047 P2). A --channel URL is used as given.
    /// Otherwise the channel name is the player's choice (--channel stable|beta|test, or the Custom
    /// page), else update.json's (the channel they are on), else the packaged channel's; and the
    /// release host is the packaged channel's (<see cref="PackagedChannelUrl"/>), else
    /// update.json's (a version's own setup copy has none built in).</summary>
    public static string ResolveChannelUrl(string? option, string? packagedChannelUrl, string? root = null,
                                           string? choice = null)
    {
        string? name = choice;
        if (!string.IsNullOrWhiteSpace(option))
        {
            option = option.Trim();
            if (!PlayerRelease.Channels.Contains(option))
            {
                return option;
            }
            name = option;
        }
        PlayerLayout.UpdateSettings? settings = root is null ? null : PlayerLayout.ReadUpdateSettings(root);
        (string Channel, Uri BaseUri)? packaged = string.IsNullOrWhiteSpace(packagedChannelUrl)
            ? null : ParseChannelUrl(packagedChannelUrl.Trim());
        Uri baseUri = ReleaseHost(packagedChannelUrl, root)
            ?? throw new InvalidDataException(
                "this copy of setup has no release channel built in; download setup again, or pass "
                + "--channel <url>");
        return ChannelUrl(baseUri, name ?? settings?.Channel ?? packaged?.Channel ?? "stable");
    }

    /// <summary>The release host a channel name is looked up on: the packaged channel's, else
    /// update.json's; null when there is neither.</summary>
    public static Uri? ReleaseHost(string? packagedChannelUrl, string? root)
    {
        if (!string.IsNullOrWhiteSpace(packagedChannelUrl))
        {
            return ParseChannelUrl(packagedChannelUrl.Trim()).BaseUri;
        }
        PlayerLayout.UpdateSettings? settings = root is null ? null : PlayerLayout.ReadUpdateSettings(root);
        return settings is null ? null : new Uri(settings.BaseUrl, UriKind.Absolute);
    }

    /// <summary>The Custom page's starting choice: the channel the player is on (update.json), else
    /// the one this setup was built for, else stable. A test setup starts on test, so a fresh install
    /// through the Custom page stays on it.</summary>
    public static string StartingChannel(string? root, string? packagedChannelUrl)
    {
        string? current = root is null ? null : PlayerLayout.RecordedChannel(root) ?? PlayerLayout.DefaultRootChannel(root);
        if (current is not null)
        {
            return current;
        }
        try
        {
            return string.IsNullOrWhiteSpace(packagedChannelUrl) ? "stable"
                : ParseChannelUrl(packagedChannelUrl.Trim()).Channel;
        }
        catch (InvalidDataException)
        {
            return "stable";
        }
    }

    /// <summary>Whether the Custom page offers the unlisted test channel: to a test install, or to
    /// a test setup (also over an existing beta or stable install, so a tester can move it).</summary>
    public static bool OffersTestChannel(string? root, string? packagedChannelUrl) =>
        StartingChannel(root, packagedChannelUrl) == PlayerRelease.TestChannel
        || StartingChannel(null, packagedChannelUrl) == PlayerRelease.TestChannel;

    /// <summary>The channel name and the release base URL from a channel URL of the form
    /// &lt;base&gt;/channels/&lt;channel&gt;.json. HTTPS, or HTTP on loopback only.</summary>
    public static (string Channel, Uri BaseUri) ParseChannelUrl(string channelUrl)
    {
        if (!Uri.TryCreate(channelUrl, UriKind.Absolute, out Uri? uri))
        {
            throw new InvalidDataException($"the channel URL is not valid: {channelUrl}");
        }
        RequireTrustworthy(uri);
        string path = uri.AbsolutePath;
        foreach (string channel in PlayerRelease.Channels)
        {
            string suffix = $"/channels/{channel}.json";
            if (path.EndsWith(suffix, StringComparison.Ordinal) && string.IsNullOrEmpty(uri.Query))
            {
                string basePath = path[..^suffix.Length] + "/";
                return (channel, new UriBuilder(uri) { Path = basePath, Query = "", Fragment = "" }.Uri);
            }
        }
        throw new InvalidDataException(
            $"the channel URL must end in /channels/<{string.Join("|", PlayerRelease.Channels)}>.json: {channelUrl}");
    }

    public static bool IsLoopback(Uri uri) =>
        uri.IsLoopback || (IPAddress.TryParse(uri.Host.Trim('[', ']'), out IPAddress? address)
                           && IPAddress.IsLoopback(address));

    /// <summary>The key setup trusts: the compiled-in production key, or -- for a loopback
    /// channel only (the release rehearsal) -- a key given on the command line.</summary>
    public static byte[] TrustedKey(Uri channelBase, byte[]? overrideKey)
    {
        if (overrideKey is not null)
        {
            if (!IsLoopback(channelBase))
            {
                throw new InvalidDataException("--trust-key is accepted only for a loopback channel");
            }
            return overrideKey;
        }
        if (string.IsNullOrEmpty(PlayerRelease.ProductionPublicKey))
        {
            throw new InvalidDataException(
                "this build of setup has no release signing key compiled in, so it cannot trust "
                + "a hosted release");
        }
        return Convert.FromBase64String(PlayerRelease.ProductionPublicKey);
    }

    /// <summary>Fetch and verify the channel pointer (against publicKey, see TrustedKey), then
    /// the release it names.</summary>
    public async Task<ReleasePlan> FetchAsync(string channelUrl, byte[] publicKey, CancellationToken ct)
    {
        (Uri baseUri, ChannelPointer pointer) = await FetchPointerAsync(channelUrl, publicKey, ct);
        return await FetchReleaseAsync(baseUri, pointer, ct);
    }

    /// <summary>Only the signed pointer: what the launch-time check needs to decide (a few
    /// hundred bytes, within its short budget).</summary>
    public async Task<(Uri BaseUri, ChannelPointer Pointer)> FetchPointerAsync(
        string channelUrl, byte[] publicKey, CancellationToken ct)
    {
        (string channel, Uri baseUri) = ParseChannelUrl(channelUrl);
        byte[] document;
        try
        {
            document = await GetDocumentAsync(new Uri(channelUrl), ct);
        }
        catch (DocumentNotFoundException)
        {
            throw new ChannelNotPublishedException(channel);
        }
        ChannelPointer pointer = PlayerRelease.VerifyChannel(document, publicKey, channel);
        if (pointer.Rehearsal && !IsLoopback(baseUri))
        {
            throw new InvalidDataException(
                $"release {pointer.Version} is a rehearsal release; setup installs one only from loopback");
        }
        return (baseUri, pointer);
    }

    /// <summary>Of channels, those the host has no pointer for (HTTP 404), so the Custom page does not
    /// offer a channel nothing is published on (#7494). Only a 404 counts: a channel whose pointer
    /// cannot be fetched for any other reason (offline, slow, refused) is not reported, and the
    /// install says what went wrong if the player picks it.</summary>
    public async Task<IReadOnlySet<string>> UnpublishedChannelsAsync(Uri baseUri, IEnumerable<string> channels,
                                                                    CancellationToken ct)
    {
        RequireTrustworthy(baseUri);
        async Task<string?> Probe(string channel)
        {
            try
            {
                await GetDocumentAsync(new Uri(ChannelUrl(baseUri, channel)), ct);
                return null;
            }
            catch (DocumentNotFoundException)
            {
                return channel;
            }
            catch (Exception exception) when (exception is IOException or InvalidDataException
                                                         or OperationCanceledException)
            {
                return null;
            }
        }
        string?[] missing = await Task.WhenAll(channels.Select(Probe));
        return missing.OfType<string>().ToHashSet(StringComparer.Ordinal);
    }

    /// <summary>The release.json a verified pointer names, checked against it.</summary>
    public async Task<ReleasePlan> FetchReleaseAsync(Uri baseUri, ChannelPointer pointer, CancellationToken ct)
    {
        byte[] release = await GetDocumentAsync(
            new Uri(baseUri, $"releases/{pointer.Version}/release.json"), ct);
        return new ReleasePlan(baseUri, pointer, PlayerRelease.ParseRelease(release, pointer), release);
    }

    /// <summary>A document beside a release's release.json (releases/&lt;version&gt;/&lt;name&gt;),
    /// unverified: the caller checks it against the signed pointer.</summary>
    public Task<byte[]> GetReleaseFileAsync(Uri baseUri, string version, string name, CancellationToken ct) =>
        GetDocumentAsync(new Uri(baseUri, $"releases/{version}/{name}"), ct);

    /// <summary>&lt;base&gt;/channels/&lt;channel&gt;.json.</summary>
    public static string ChannelUrl(Uri baseUri, string channel) =>
        new Uri(baseUri, $"channels/{channel}.json").AbsoluteUri;

    /// <summary>Bytes still to download, measured without hashing: a file of the right size
    /// counts as present, in the version folder or in the seed it would be hardlinked from (the
    /// same rule for both; the download pass still hashes every file and fetches a bad one).</summary>
    public static long MissingBytes(PlayerReleaseManifest release, string versionDirectory,
                                    InstallSeed? seed = null)
    {
        long missing = 0;
        foreach (ReleaseFile file in release.Files)
        {
            if (!HasSize(TargetPath(versionDirectory, file.Path), file.Size)
                && (seed is null || !seed.PathBySha256.TryGetValue(file.Sha256, out string? seeded)
                    || !HasSize(seeded, file.Size)))
            {
                missing += file.Size;
            }
        }
        return missing;
    }

    private static bool HasSize(string path, long size)
    {
        try
        {
            FileInfo info = new(path);
            return info.Exists && info.Length == size;
        }
        catch (Exception exception) when (CacheAccess.IsAccessDenied(exception))
        {
            return false;
        }
    }

    /// <summary>The installed version to hardlink from: its release.json, kept beside its folder
    /// at install. Null when there is none, or it is unreadable (then everything downloads).</summary>
    public static InstallSeed? LoadSeed(string root, string version)
    {
        try
        {
            byte[] bytes = File.ReadAllBytes(PlayerLayout.ReleaseManifestPath(root, version));
            bool rehearsal;
            using (JsonDocument document = JsonDocument.Parse(bytes))
            {
                rehearsal = document.RootElement.GetProperty("rehearsal").GetBoolean();
            }
            PlayerReleaseManifest release = PlayerRelease.ParseRelease(
                bytes, new ChannelPointer("stable", version, PlayerRelease.Sha256Hex(bytes), "", rehearsal));
            string directory = PlayerLayout.VersionDirectory(root, version);
            Dictionary<string, string> bySha = new(StringComparer.Ordinal);
            Dictionary<string, SeedPiece> pieces = new(StringComparer.Ordinal);
            foreach (ReleaseFile file in release.Files)
            {
                string path = TargetPath(directory, file.Path);
                bySha.TryAdd(file.Sha256, path);
                long offset = 0;
                foreach (ReleasePiece piece in file.Pieces ?? [])
                {
                    pieces.TryAdd(piece.Sha256, new SeedPiece(path, offset, piece.Size));
                    offset += piece.Size;
                }
            }
            return new InstallSeed(version, directory, release.MapManifest, bySha, pieces);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or InvalidDataException or JsonException
                                                     or KeyNotFoundException or InvalidOperationException)
        {
            return null;
        }
    }

    private async Task<byte[]> GetDocumentAsync(Uri uri, CancellationToken ct)
    {
        using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeout.CancelAfter(StallTimeout);
        try
        {
            using HttpResponseMessage response = await _http.GetAsync(
                uri, HttpCompletionOption.ResponseHeadersRead, timeout.Token);
            RequireSameOrigin(uri, response);
            if (response.StatusCode == HttpStatusCode.NotFound)
            {
                throw new DocumentNotFoundException(uri);
            }
            if (response.StatusCode != HttpStatusCode.OK)
            {
                throw new IOException($"cannot fetch {uri}: HTTP {(int)response.StatusCode}");
            }
            await using Stream body = await response.Content.ReadAsStreamAsync(timeout.Token);
            using MemoryStream copy = new();
            byte[] buffer = new byte[1 << 16];
            int read;
            while ((read = await body.ReadAsync(buffer, timeout.Token)) > 0)
            {
                if (copy.Length + read > MaximumDocumentBytes)
                {
                    throw new InvalidDataException($"{uri} is larger than a release document can be");
                }
                copy.Write(buffer, 0, read);
            }
            return copy.ToArray();
        }
        // Unreachable or slow is a failed step (exit 1), not untrusted input (exit 2).
        catch (OperationCanceledException) when (!ct.IsCancellationRequested)
        {
            throw new IOException($"cannot fetch {uri}: timed out");
        }
        catch (HttpRequestException exception)
        {
            throw new IOException($"cannot fetch {uri}: {exception.Message}", exception);
        }
    }

    /// <summary>The host answered 404: a channel pointer that means nothing is published there.</summary>
    private sealed class DocumentNotFoundException(Uri uri) : IOException($"cannot fetch {uri}: HTTP 404") { }

    /// <summary>The response came from where it was asked for: whatever client setup is given,
    /// a redirect never changes the source the trust rules were checked against.</summary>
    private static void RequireSameOrigin(Uri requested, HttpResponseMessage response)
    {
        Uri? final = response.RequestMessage?.RequestUri;
        if (final is null || Uri.Compare(requested, final, UriComponents.SchemeAndServer,
                                         UriFormat.Unescaped, StringComparison.OrdinalIgnoreCase) != 0)
        {
            throw new InvalidDataException($"{requested} was redirected to another origin ({final})");
        }
        if ((int)response.StatusCode is >= 300 and < 400)
        {
            throw new InvalidDataException($"{requested} redirects; releases are served without redirects");
        }
    }

    private static void RequireTrustworthy(Uri uri)
    {
        if (uri.Scheme == Uri.UriSchemeHttps || (uri.Scheme == Uri.UriSchemeHttp && IsLoopback(uri)))
        {
            return;
        }
        throw new InvalidDataException($"releases are fetched over HTTPS (or HTTP on loopback): {uri}");
    }
}
