using System.IO;
using System.Net.Http;

namespace ACSetupWizard;

public sealed record MapArtifactReady(
    MapArtifactManifest Manifest, MapArtifactStage Stage)
{
    // Evidence from this staging attempt. Match the digests again because the
    // manifest is mutable and the staged files can change before activation.
    private (IMapPairValidator Validator, string Pack, string Identity)? ValidatedPair { get; init; }

    internal static MapArtifactReady FromValidatedStage(
        MapArtifactManifest manifest, MapArtifactStage stage, IMapPairValidator validator) =>
        new(manifest, stage)
        {
            ValidatedPair = (validator, manifest.Pack.Sha256, manifest.Identity.Sha256),
        };

    internal bool IsValidatedBy(IMapPairValidator validator) =>
        ValidatedPair is { } pair && ReferenceEquals(pair.Validator, validator)
        && pair.Pack == Manifest.Pack.Sha256 && pair.Identity == Manifest.Identity.Sha256;
}

/// <summary>
/// Coordinates retail source observation, exact artifact selection, and verified
/// P1B staging. It deliberately does not activate the staged pair; P1D owns that.
/// </summary>
public sealed class MapArtifactSetup
{
    private readonly HttpClient _http;
    private readonly IMapSourceIdentityProvider _sourceIdentity;
    private readonly IMapPairValidator _validator;

    public MapArtifactSetup(
        HttpClient http,
        IMapSourceIdentityProvider sourceIdentity,
        IMapPairValidator validator)
    {
        _http = http;
        _sourceIdentity = sourceIdentity;
        _validator = validator;
    }

    public event Action<long, long, string>? Progress;

    public async Task<MapArtifactReady> StageConfiguredAsync(
        StartOptions options,
        string baseDirectory,
        string datDirectory,
        string installRoot,
        Action<string> log,
        CancellationToken cancellationToken)
    {
        string? catalogSource = MapArtifactSelector.ResolveCatalogSource(
            options, baseDirectory);
        string? manifestSource = MapArtifactSelector.ResolveDirectManifestSource(
            options, baseDirectory, catalogSource is not null);
        if (manifestSource is not null && catalogSource is not null)
        {
            throw new InvalidDataException(
                "map setup is ambiguous: configure either a direct manifest or a source catalog");
        }
        if (manifestSource is null && catalogSource is null)
        {
            if (options.MapImportDir is not null)
            {
                throw new InvalidDataException(
                    "--map-import requires --map-manifest or "
                    + "map-artifact-manifest.json inside the import directory");
            }
            throw new InvalidDataException(
                "required world-map artifact is not configured; install a release "
                + "that declares map_manifest, pass --map-manifest/--map-catalog, or "
                + "provide --map-import for an offline install");
        }

        log("[wizard] map: computing retail source identity");
        MapSourceObservation observation = await _sourceIdentity.ComputeAsync(
            datDirectory, cancellationToken);
        log($"[wizard] map: observed source identity {observation.SourceIdentitySha256}");

        if (catalogSource is not null)
        {
            MapArtifactCatalog catalog = await MapArtifactSelector.LoadCatalogAsync(
                catalogSource, _http, cancellationToken);
            manifestSource = MapArtifactSelector.SelectManifestSource(
                catalog, catalogSource, observation.SourceIdentitySha256);
            log($"[wizard] map: selected manifest {manifestSource}");
        }
        if (manifestSource is null)
        {
            throw new InvalidDataException("map artifact manifest selection produced no result");
        }

        MapArtifactManifest manifest = await MapArtifactDownloader.LoadManifestAsync(
            manifestSource, _http, cancellationToken);
        if (manifest.SourceIdentitySha256 != observation.SourceIdentitySha256)
        {
            throw new InvalidDataException(
                $"unsupported map source identity: observed {observation.SourceIdentitySha256}; "
                + $"manifest requires {manifest.SourceIdentitySha256}. Restore supported retail "
                + "DATs or use an offline artifact declared for this exact identity.");
        }

        MapArtifactDownloader downloader = new(_http);
        downloader.Progress += (done, total, label) => Progress?.Invoke(done, total, label);
        log("[wizard] map: staging verified world-map artifact");
        MapArtifactStage stage = options.MapImportDir is string importRoot
            ? await downloader.StageOfflineImportAsync(
                manifest, importRoot, installRoot, _validator, cancellationToken)
            : await downloader.StageDownloadAsync(
                manifest, installRoot, _validator, cancellationToken);
        log($"[wizard] map: structurally validated staging pair at "
            + Path.GetDirectoryName(stage.PackPath));
        return MapArtifactReady.FromValidatedStage(manifest, stage, _validator);
    }
}
