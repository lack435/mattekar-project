using System.Diagnostics;
using System.IO;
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
        string toolsDirectory) => new DeferredToolsProvider(toolsDirectory);

    public async Task<MapSourceObservation> ComputeAsync(
        string datDirectory, CancellationToken cancellationToken)
    {
        if (Path.IsPathFullyQualified(_executable) && !File.Exists(_executable))
        {
            throw new FileNotFoundException(
                "map source identity executable was not found", _executable);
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
        start.ArgumentList.Add("map-source-identity");

        BoundedProcessResult result = await BoundedProcessRunner.RunAsync(
            start, MaximumObservationCharacters, MaximumDiagnosticCharacters,
            MaximumDuration, "map source identity", cancellationToken);
        if (result.ExitCode != 0)
        {
            string diagnostic = string.IsNullOrWhiteSpace(result.StandardError)
                ? result.StandardOutput.Trim()
                : result.StandardError.Trim();
            throw new IOException("map source identity failed"
                + (diagnostic.Length == 0 ? "" : $": {diagnostic}"));
        }

        MapSourceObservation observation;
        try
        {
            observation = JsonSerializer.Deserialize<MapSourceObservation>(
                result.StandardOutput,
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
        if (observation.Schema != ObservationSchema
            || !IsSha256(observation.SourceIdentitySha256)
            || observation.Basis.ValueKind != JsonValueKind.Object
            || observation.World.ValueKind != JsonValueKind.Object)
        {
            throw new InvalidDataException("map source identity returned an invalid observation");
        }
        return observation;
    }

    internal static bool IsSha256(string value) =>
        value.Length == 64 && value.All(character =>
            character is >= '0' and <= '9' or >= 'a' and <= 'f');

    private sealed class DeferredToolsProvider : IMapSourceIdentityProvider
    {
        private readonly string _toolsDirectory;
        private MapSourceIdentityProcess? _process;

        public DeferredToolsProvider(string toolsDirectory)
        {
            _toolsDirectory = Path.GetFullPath(toolsDirectory);
        }

        public Task<MapSourceObservation> ComputeAsync(
            string datDirectory, CancellationToken cancellationToken)
        {
            _process ??= ForToolsDirectory(_toolsDirectory);
            return _process.ComputeAsync(datDirectory, cancellationToken);
        }
    }
}
