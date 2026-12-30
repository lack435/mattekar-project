using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace ACSetupWizard;

[JsonUnmappedMemberHandling(JsonUnmappedMemberHandling.Disallow)]
public sealed class MapSourceObservation
{
    [JsonPropertyName("schema")] public string Schema { get; set; } = "";
    [JsonPropertyName("sourceIdentitySha256")] public string SourceIdentitySha256 { get; set; } = "";
    [JsonPropertyName("basis")] public JsonElement Basis { get; set; }
    [JsonPropertyName("world")] public JsonElement World { get; set; }
}

/// <summary>Produces one validated normalized identity observation for a retail DAT directory.</summary>
public interface IMapSourceIdentityProvider
{
    Task<MapSourceObservation> ComputeAsync(
        string datDirectory, CancellationToken cancellationToken);
}

/// <summary>Arm's-length wizard adapter for datpipe's direct retail identity command.</summary>
public sealed class MapSourceIdentityProcess : IMapSourceIdentityProvider
{
    public const string ObservationSchema = "mattekar.map-source-observation.v1";
    public static readonly TimeSpan MaximumDuration = TimeSpan.FromMinutes(30);
    private const int MaximumObservationCharacters = 1 << 20;
    private const int MaximumDiagnosticCharacters = 64 << 10;
    private readonly string _executable;
    private readonly IReadOnlyList<string> _prefixArguments;
    private readonly string _workingDirectory;

    public MapSourceIdentityProcess(
        string executable, IReadOnlyList<string> prefixArguments, string workingDirectory)
    {
        _executable = executable;
        _prefixArguments = prefixArguments;
        _workingDirectory = Path.GetFullPath(workingDirectory);
    }

    public static MapSourceIdentityProcess ForToolsDirectory(string toolsDirectory)
    {
        string root = Path.GetDirectoryName(Path.GetFullPath(toolsDirectory))
            ?? throw new InvalidDataException("tools directory has no parent");
        string published = Path.Combine(root, "datpipe", "datpipe.exe");
        if (File.Exists(published))
        {
            return new MapSourceIdentityProcess(published, Array.Empty<string>(), root);
        }
        string development = Path.Combine(
            root, "datpipe", "bin", "Release", "net10.0-windows", "datpipe.exe");
        if (File.Exists(development))
        {
            return new MapSourceIdentityProcess(development, Array.Empty<string>(), root);
        }
        string project = Path.Combine(root, "datpipe", "datpipe.csproj");
        if (!File.Exists(project))
        {
            throw new FileNotFoundException(
                "map source identity tool was not found", published);
        }
        return new MapSourceIdentityProcess(
            "dotnet",
            new[] { "run", "--project", project, "-c", "Release", "--no-build", "--" },
            root);
    }

    public static IMapSourceIdentityProvider DeferredForToolsDirectory(
        string toolsDirectory, string? overlayDirectory = null) => new DeferredToolsProvider(toolsDirectory, overlayDirectory);

    public async Task<MapSourceObservation> ComputeAsync(
        string datDirectory, CancellationToken cancellationToken) =>
        await ComputeAsync(datDirectory, null, cancellationToken);

    private async Task<MapSourceObservation> ComputeAsync(
        string datDirectory, string? overlayDirectory, CancellationToken cancellationToken)
    {
        string observationJson = await ObserveAsync(datDirectory, "map-source-identity",
            MaximumDuration, cancellationToken, overlayDirectory);
        MapSourceObservation observation;
        try
        {
            observation = JsonSerializer.Deserialize<MapSourceObservation>(
                observationJson,
                new JsonSerializerOptions
                {
                    MaxDepth = 32,
                    UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
                }) ?? throw new InvalidDataException("map source identity returned null JSON");
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException(
                "map source identity returned malformed JSON", exception);
        }
        if (!IsObservation(observation))
        {
            throw new InvalidDataException("map source identity returned an invalid observation");
        }
        return observation;
    }

    internal static bool IsObservation(MapSourceObservation observation) =>
        observation.Schema == ObservationSchema
        && IsSha256(observation.SourceIdentitySha256)
        && observation.Basis.ValueKind == JsonValueKind.Object
        && observation.World.ValueKind == JsonValueKind.Object;

    internal async Task<string> ComputeWorldSourceAsync(string datDirectory, string? overlayDirectory,
        CancellationToken cancellationToken, TimeSpan? maximumDuration = null)
    {
        string identity = (await ObserveAsync(datDirectory, "world-source-identity",
            maximumDuration ?? MaximumDuration, cancellationToken, overlayDirectory)).Trim();
        if (!WorldSetManifest.IsSourceIdentity(identity))
        {
            throw new InvalidDataException("world source identity returned invalid DAT iterations");
        }
        return identity;
    }

    internal async Task<(string Terrain, string Control)> ComputeMapTerrainAsync(
        string datDirectory, string? overlayDirectory, CancellationToken cancellationToken)
    {
        string identity = await ObserveAsync(datDirectory, "map-terrain-identity",
            MaximumDuration, cancellationToken, overlayDirectory);
        string[] parts = identity.Trim().Split('-');
        if (parts.Length != 2 || !parts.All(IsSha256))
        {
            throw new InvalidDataException("map terrain identity returned invalid digests");
        }
        return (parts[0], parts[1]);
    }

    private async Task<string> ObserveAsync(string datDirectory, string command,
        TimeSpan timeout, CancellationToken cancellationToken, string? overlayDirectory = null)
    {
        if (Path.IsPathFullyQualified(_executable) && !File.Exists(_executable))
        {
            throw new FileNotFoundException("DAT source identity executable was not found", _executable);
        }
        ProcessStartInfo start = new()
        {
            FileName = _executable,
            WorkingDirectory = _workingDirectory,
        };
        foreach (string argument in _prefixArguments)
        {
            start.ArgumentList.Add(argument);
        }
        start.ArgumentList.Add("--dat");
        start.ArgumentList.Add(Path.GetFullPath(datDirectory));
        if (overlayDirectory is not null)
        {
            start.ArgumentList.Add("--dat-overlay");
            start.ArgumentList.Add(overlayDirectory);
        }
        start.ArgumentList.Add(command);

        BoundedProcessResult result;
        try
        {
            result = await BoundedProcessRunner.RunAsync(start, MaximumObservationCharacters,
                MaximumDiagnosticCharacters, timeout, command, cancellationToken);
        }
        catch (TimeoutException exception)
        {
            throw new TimeoutException("Your Asheron's Call files could not be read in time. Check that their "
                + "drive is connected and not busy, then try again.", exception);
        }
        if (result.ExitCode != 0)
        {
            string diagnostic = string.IsNullOrWhiteSpace(result.StandardError)
                ? result.StandardOutput.Trim()
                : result.StandardError.Trim();
            throw new IOException($"{command} failed" + (diagnostic.Length == 0 ? "" : $": {diagnostic}"));
        }
        return result.StandardOutput;
    }

    internal static string? LastServerOverlay(string cacheDirectory)
    {
        string overlayRoot = Path.Combine(cacheDirectory, "dat-overlay");
        try
        {
            string marker = Path.Combine(overlayRoot, "last-server");
            using FileStream input = File.OpenRead(marker);
            if (input.Length > 512)
            {
                return null;
            }
            // Native writes an ASCII server key. Match the processor's ASCII marker
            // lookup so a map observation can share its exact DAT fingerprint.
            Span<byte> bytes = stackalloc byte[(int)input.Length];
            input.ReadExactly(bytes);
            if (bytes.ContainsAnyInRange((byte)128, byte.MaxValue))
            {
                return null;
            }
            string server = Encoding.ASCII.GetString(bytes).Trim();
            if (server.Length == 0 || server.All(character => character == '.')
                || server.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
            {
                return null;
            }
            string directory = Path.Combine(overlayRoot, server);
            return Directory.Exists(directory) ? directory : null;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    internal static bool IsSha256(string? value) =>
        value is { Length: 64 } && value.All(character =>
            character is >= '0' and <= '9' or >= 'a' and <= 'f');

    private sealed class DeferredToolsProvider : IMapSourceIdentityProvider
    {
        private readonly string _toolsDirectory;
        private readonly string? _overlayDirectory;
        private MapSourceIdentityProcess? _process;

        public DeferredToolsProvider(string toolsDirectory, string? overlayDirectory)
        {
            _toolsDirectory = Path.GetFullPath(toolsDirectory);
            _overlayDirectory = overlayDirectory;
        }

        public Task<MapSourceObservation> ComputeAsync(
            string datDirectory, CancellationToken cancellationToken)
        {
            _process ??= ForToolsDirectory(_toolsDirectory);
            return _process.ComputeAsync(datDirectory, _overlayDirectory, cancellationToken);
        }
    }
}
