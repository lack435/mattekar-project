using System.IO;
using System.Runtime.ExceptionServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace ACSetupWizard;

public interface IBaseUpdateActivation
{
    /// <summary>Map format required by the installed base before this transaction.</summary>
    int CurrentMapFormat { get; }
    /// <summary>Map format required by the pending target base.</summary>
    int RequiredMapFormat { get; }
    bool HasPendingUpdate { get; }
    Task ValidateReadyAsync(CancellationToken cancellationToken);
    Task ActivateAsync(string transactionId, CancellationToken cancellationToken);
    Task<bool> IsCommittedAsync(string transactionId, CancellationToken cancellationToken);
    /// <summary>Idempotently restore the base for CurrentMapFormat.</summary>
    Task RollbackAsync(string transactionId, CancellationToken cancellationToken);
}

/// <summary>The already-installed runtime participates without changing base files.</summary>
public sealed class InstalledRuntimeActivation : IBaseUpdateActivation
{
    public static InstalledRuntimeActivation Instance { get; } = new();
    public int CurrentMapFormat => MapArtifactDownloader.MaximumCompiledMapFormat;
    public int RequiredMapFormat => MapArtifactDownloader.MaximumCompiledMapFormat;
    public bool HasPendingUpdate => false;

    private InstalledRuntimeActivation()
    {
    }

    public Task ValidateReadyAsync(CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        return Task.CompletedTask;
    }

    public Task ActivateAsync(string transactionId, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        return Task.CompletedTask;
    }

    public Task<bool> IsCommittedAsync(
        string transactionId, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        return Task.FromResult(true);
    }

    public Task RollbackAsync(string transactionId, CancellationToken cancellationToken) =>
        Task.CompletedTask;
}

public sealed record MapActivationResult(
    bool Changed,
    bool RecoveredInterruptedTransaction,
    bool RecoveryCleanupPending,
    string ActivePackPath,
    string ActiveIdentityPath);

internal enum MapActivationCheckpoint
{
    AfterPreviousMoved,
    AfterNextMoved,
    BeforeBaseActivation,
    AfterPreviousPromoted,
    AfterPreviousRestored,
}

[JsonUnmappedMemberHandling(JsonUnmappedMemberHandling.Disallow)]
internal sealed class MapActivationJournal
{
    [JsonPropertyName("schema")] public required string Schema { get; set; }
    [JsonPropertyName("transactionId")] public required string TransactionId { get; set; }
    [JsonPropertyName("state")] public required string State { get; set; }
    [JsonPropertyName("hadActive")] public required bool HadActive { get; set; }
    [JsonPropertyName("packBytes")] public required long PackBytes { get; set; }
    [JsonPropertyName("packSha256")] public required string PackSha256 { get; set; }
    [JsonPropertyName("identityBytes")] public required long IdentityBytes { get; set; }
    [JsonPropertyName("identitySha256")] public required string IdentitySha256 { get; set; }
    [JsonPropertyName("sourceIdentitySha256")]
    public required string SourceIdentitySha256 { get; set; }
    [JsonPropertyName("minimumMapFormat")] public required int MinimumMapFormat { get; set; }
    [JsonPropertyName("maximumMapFormat")] public required int MaximumMapFormat { get; set; }
    [JsonPropertyName("previousMapFormat")] public required int PreviousMapFormat { get; set; }
    [JsonPropertyName("previousPackBytes")] public required long PreviousPackBytes { get; set; }
    [JsonPropertyName("previousPackSha256")]
    public required string PreviousPackSha256 { get; set; }
    [JsonPropertyName("previousIdentityBytes")]
    public required long PreviousIdentityBytes { get; set; }
    [JsonPropertyName("previousIdentitySha256")]
    public required string PreviousIdentitySha256 { get; set; }
}

internal sealed record MapRollbackPair(
    int MapFormat,
    long PackBytes,
    string PackSha256,
    long IdentityBytes,
    string IdentitySha256);

/// <summary>
/// Activates a verified staged map pair as one directory transaction. A bounded
/// journal restores the prior pair or completes a committed activation after an
/// interrupted run. The base participant supplies durable commit authority for
/// any future base update; the activator never infers base state.
/// </summary>
public sealed class MapArtifactActivator
{
    internal const string ActivationDirectoryName = "activation";
    internal const string LastKnownGoodDirectoryName = "last-known-good";
    internal const string JournalFileName = "transaction.json";
    internal const string JournalSchema = "mattekar.map-activation-transaction.v1";
    private const string PreparedState = "prepared";
    private const string MapActiveState = "map-active";
    private const string CommittedState = "committed";
    private const int MaximumJournalBytes = 4096;
    private const int CopyBufferBytes = 1 << 20;

    private readonly IMapPairValidator _validator;
    private readonly IBaseUpdateActivation _baseActivation;
    private readonly Func<string, long> _availableFreeSpace;
    private readonly Action<MapActivationCheckpoint>? _checkpoint;

    public MapArtifactActivator(
        IMapPairValidator validator, IBaseUpdateActivation baseActivation)
        : this(validator, baseActivation, AvailableFreeSpace, null)
    {
    }

    internal MapArtifactActivator(
        IMapPairValidator validator,
        IBaseUpdateActivation baseActivation,
        Func<string, long> availableFreeSpace,
        Action<MapActivationCheckpoint>? checkpoint)
    {
        _validator = validator;
        _baseActivation = baseActivation;
        _availableFreeSpace = availableFreeSpace;
        _checkpoint = checkpoint;
    }

    /// <summary>
    /// Recovers a published transaction without requiring a newly selected
    /// manifest. Call this before current source observation or catalog loading.
    /// </summary>
    public async Task<bool> RecoverInterruptedAsync(
        string installRoot, CancellationToken cancellationToken)
    {
        string root = Path.GetFullPath(installRoot);
        string mapRoot = Path.Combine(root, MapArtifactDownloader.MapRootDirectoryName);
        string activationRoot = Path.Combine(mapRoot, ActivationDirectoryName);
        if (!Directory.Exists(activationRoot))
        {
            return false;
        }
        string activeRoot = Path.Combine(mapRoot, MapArtifactDownloader.ActiveDirectoryName);
        string journalPath = Path.Combine(activationRoot, JournalFileName);
        MapArtifactDownloader.EnsureNoReparsePoints(root, activationRoot);
        MapArtifactDownloader.EnsureNoReparsePoints(root, activeRoot);
        MapArtifactDownloader.RejectReparsePoint(journalPath, "map activation journal");
        if (!File.Exists(journalPath))
        {
            return false;
        }
        await using FileStream activationLock = AcquireLock(activationRoot);
        return await RecoverAsync(
            root, mapRoot, activationRoot, activeRoot, journalPath, cancellationToken);
    }

    public async Task<MapActivationResult> ActivateAsync(
        MapArtifactReady ready, string installRoot, CancellationToken cancellationToken)
    {
        MapArtifactDownloader.ValidateManifest(ready.Manifest);
        RequireExpectedStage(ready, installRoot);
        RequireCompatibleTarget(ready.Manifest);

        string root = Path.GetFullPath(installRoot);
        string mapRoot = Path.Combine(root, MapArtifactDownloader.MapRootDirectoryName);
        string activationRoot = Path.Combine(mapRoot, ActivationDirectoryName);
        string activeRoot = Path.Combine(mapRoot, MapArtifactDownloader.ActiveDirectoryName);
        string journalPath = Path.Combine(activationRoot, JournalFileName);
        MapArtifactDownloader.EnsureNoReparsePoints(root, activationRoot);
        Directory.CreateDirectory(activationRoot);
        MapArtifactDownloader.EnsureNoReparsePoints(root, activationRoot);
        MapArtifactDownloader.EnsureNoReparsePoints(root, activeRoot);
        MapArtifactDownloader.RejectReparsePoint(journalPath, "map activation journal");
        await using FileStream activationLock = AcquireLock(activationRoot);

        bool recovered = await RecoverAsync(
            root, mapRoot, activationRoot, activeRoot, journalPath, cancellationToken);
        await VerifyPairAsync(
            ready.Manifest, ready.Stage.PackPath, ready.Stage.IdentityPath,
            cancellationToken);
        if (!ready.IsValidatedBy(_validator))
        {
            await _validator.ValidateAsync(ready.Stage.PackPath, ready.Stage.IdentityPath, cancellationToken);
        }

        // From here, the exact manifest pair has passed structural validation.
        // Hash both files at each step before using an existing, copied or moved pair.
        string activePack = Path.Combine(activeRoot, MapArtifactDownloader.PackFileName);
        string activeIdentity = Path.Combine(activeRoot, MapArtifactDownloader.IdentityFileName);
        if (!_baseActivation.HasPendingUpdate)
        {
            try
            {
                await VerifyPairAsync(
                    ready.Manifest, activePack, activeIdentity, cancellationToken);
                return new MapActivationResult(
                    false, recovered, false, activePack, activeIdentity);
            }
            catch (InvalidDataException)
            {
                // A missing, mismatched, invalid, or reparse-backed active pair is
                // repaired from the already-verified ready staging generation.
            }
        }

        await _baseActivation.ValidateReadyAsync(cancellationToken);
        MapRollbackPair? rollbackPair = await CaptureRollbackPairAsync(
            activeRoot, _baseActivation.CurrentMapFormat, cancellationToken);
        long requiredBytes = checked(
            ready.Manifest.Pack.Bytes + ready.Manifest.Identity.Bytes);
        if (_availableFreeSpace(activationRoot) < requiredBytes)
        {
            throw new IOException(
                $"insufficient disk space to activate the world map; need {requiredBytes} bytes");
        }

        string transactionId = Guid.NewGuid().ToString("N");
        string transactionRoot = Path.Combine(activationRoot, transactionId);
        string nextRoot = Path.Combine(transactionRoot, "next");
        string previousRoot = Path.Combine(transactionRoot, "previous");
        MapActivationJournal journal = new()
        {
            Schema = JournalSchema,
            TransactionId = transactionId,
            State = PreparedState,
            HadActive = rollbackPair is not null,
            PackBytes = ready.Manifest.Pack.Bytes,
            PackSha256 = ready.Manifest.Pack.Sha256,
            IdentityBytes = ready.Manifest.Identity.Bytes,
            IdentitySha256 = ready.Manifest.Identity.Sha256,
            SourceIdentitySha256 = ready.Manifest.SourceIdentitySha256,
            MinimumMapFormat = ready.Manifest.MinimumMapFormat,
            MaximumMapFormat = ready.Manifest.MaximumMapFormat,
            PreviousMapFormat = rollbackPair?.MapFormat ?? _baseActivation.CurrentMapFormat,
            PreviousPackBytes = rollbackPair?.PackBytes ?? 0,
            PreviousPackSha256 = rollbackPair?.PackSha256 ?? "",
            PreviousIdentityBytes = rollbackPair?.IdentityBytes ?? 0,
            PreviousIdentitySha256 = rollbackPair?.IdentitySha256 ?? "",
        };
        bool journalPublished = false;
        bool committed = false;
        try
        {
            // Publish recovery authority before creating or copying the full next pair.
            // A process death after this point therefore cannot strand an unjournaled
            // transaction directory that future runs do not know how to reclaim.
            WriteJournal(journalPath, journal);
            journalPublished = true;
            Directory.CreateDirectory(nextRoot);
            MapArtifactDownloader.EnsureNoReparsePoints(root, nextRoot);
            string nextPack = Path.Combine(nextRoot, MapArtifactDownloader.PackFileName);
            string nextIdentity = Path.Combine(nextRoot, MapArtifactDownloader.IdentityFileName);
            await CopyDurablyAsync(ready.Stage.PackPath, nextPack, cancellationToken);
            await CopyDurablyAsync(ready.Stage.IdentityPath, nextIdentity, cancellationToken);
            await VerifyPairAsync(
                ready.Manifest, nextPack, nextIdentity, cancellationToken);

            if (journal.HadActive)
            {
                MapArtifactDownloader.EnsureNoReparsePoints(root, activeRoot);
                Directory.Move(activeRoot, previousRoot);
            }
            else
            {
                DeleteDirectoryIfPresent(activeRoot);
            }
            _checkpoint?.Invoke(MapActivationCheckpoint.AfterPreviousMoved);
            Directory.Move(nextRoot, activeRoot);
            _checkpoint?.Invoke(MapActivationCheckpoint.AfterNextMoved);
            await VerifyPairAsync(
                ready.Manifest, activePack, activeIdentity, cancellationToken);

            journal.State = MapActiveState;
            WriteJournal(journalPath, journal);
            _checkpoint?.Invoke(MapActivationCheckpoint.BeforeBaseActivation);
            await _baseActivation.ActivateAsync(transactionId, cancellationToken);
            if (!await _baseActivation.IsCommittedAsync(
                    transactionId, cancellationToken))
            {
                throw new IOException("base update did not report a durable activation commit");
            }
            journal.State = CommittedState;
            WriteJournal(journalPath, journal);
            committed = true;
        }
        catch (Exception activationException) when (!committed)
        {
            try
            {
                await _baseActivation.RollbackAsync(
                    transactionId, CancellationToken.None);
            }
            catch (Exception rollbackException)
            {
                throw new AggregateException(
                    "map/base activation failed and base rollback was incomplete; "
                    + "the recovery journal and both map generations were retained",
                    activationException, rollbackException);
            }
            try
            {
                if (journalPublished)
                {
                    await RollbackMapAsync(
                        root, activeRoot, transactionRoot, previousRoot, journal,
                        CancellationToken.None);
                }
                else
                {
                    DeleteDirectoryIfPresent(transactionRoot);
                }
                DeleteFileIfPresent(journalPath);
            }
            catch (Exception rollbackException)
            {
                throw new AggregateException(
                    "map/base activation failed and map rollback was incomplete; "
                    + "the recovery journal was retained",
                    activationException, rollbackException);
            }
            ExceptionDispatchInfo.Capture(activationException).Throw();
            throw;
        }

        bool cleanupPending = false;
        try
        {
            await FinalizeCommittedAsync(
                mapRoot, activationRoot, transactionRoot, previousRoot,
                journalPath, cancellationToken);
        }
        catch (IOException)
        {
            cleanupPending = true;
        }
        catch (UnauthorizedAccessException)
        {
            cleanupPending = true;
        }
        return new MapActivationResult(
            true, recovered, cleanupPending, activePack, activeIdentity);
    }

    private async Task<bool> RecoverAsync(
        string installRoot,
        string mapRoot,
        string activationRoot,
        string activeRoot,
        string journalPath,
        CancellationToken cancellationToken)
    {
        MapActivationJournal? journal = LoadJournal(journalPath);
        if (journal is null)
        {
            return false;
        }
        ValidateJournal(journal);
        string transactionRoot = Path.Combine(activationRoot, journal.TransactionId);
        string previousRoot = Path.Combine(transactionRoot, "previous");
        MapArtifactDownloader.EnsureNoReparsePoints(installRoot, transactionRoot);

        bool committed = journal.State == CommittedState;
        if (journal.State == MapActiveState)
        {
            committed = await _baseActivation.IsCommittedAsync(
                journal.TransactionId, cancellationToken);
        }
        if (committed)
        {
            string pack = Path.Combine(activeRoot, MapArtifactDownloader.PackFileName);
            string identity = Path.Combine(activeRoot, MapArtifactDownloader.IdentityFileName);
            MapArtifactManifest expected = ManifestFromJournal(journal);
            try
            {
                RequireCompatibleTarget(expected);
                await VerifyPairAsync(expected, pack, identity, cancellationToken);
                await _validator.ValidateAsync(pack, identity, cancellationToken);
            }
            catch (InvalidDataException)
            {
                await _baseActivation.RollbackAsync(
                    journal.TransactionId, CancellationToken.None);
                await RollbackMapAsync(
                    installRoot, activeRoot, transactionRoot, previousRoot, journal,
                    CancellationToken.None);
                DeleteFileIfPresent(journalPath);
                return true;
            }
            journal.State = CommittedState;
            WriteJournal(journalPath, journal);
            await FinalizeCommittedAsync(
                mapRoot, activationRoot, transactionRoot, previousRoot,
                journalPath, cancellationToken);
            return true;
        }

        await _baseActivation.RollbackAsync(
            journal.TransactionId, CancellationToken.None);
        await RollbackMapAsync(
            installRoot, activeRoot, transactionRoot, previousRoot, journal,
            CancellationToken.None);
        DeleteFileIfPresent(journalPath);
        return true;
    }

    private async Task FinalizeCommittedAsync(
        string mapRoot,
        string activationRoot,
        string transactionRoot,
        string previousRoot,
        string journalPath,
        CancellationToken cancellationToken)
    {
        string installRoot = Path.GetDirectoryName(mapRoot)
            ?? throw new IOException("map root has no install parent");
        string lastKnownGood = Path.Combine(mapRoot, LastKnownGoodDirectoryName);
        string older = Path.Combine(transactionRoot, "older-last-known-good");
        MapArtifactDownloader.EnsureNoReparsePoints(installRoot, lastKnownGood);
        MapArtifactDownloader.EnsureNoReparsePoints(installRoot, previousRoot);
        MapArtifactDownloader.EnsureNoReparsePoints(installRoot, older);
        if (Directory.Exists(lastKnownGood)
            && !await IsCompatibleRetainedPairAsync(
                lastKnownGood, _baseActivation.RequiredMapFormat, cancellationToken))
        {
            DeleteDirectoryIfPresent(lastKnownGood);
        }
        if (Directory.Exists(previousRoot))
        {
            bool valid = await IsCompatibleRetainedPairAsync(
                previousRoot, _baseActivation.RequiredMapFormat, cancellationToken);
            if (!valid)
            {
                DeleteDirectoryIfPresent(previousRoot);
            }
            else
            {
                if (Directory.Exists(lastKnownGood) && !Directory.Exists(older))
                {
                    Directory.Move(lastKnownGood, older);
                }
                if (!Directory.Exists(lastKnownGood))
                {
                    Directory.Move(previousRoot, lastKnownGood);
                    _checkpoint?.Invoke(MapActivationCheckpoint.AfterPreviousPromoted);
                }
            }
        }
        DeleteDirectoryIfPresent(older);
        DeleteDirectoryIfPresent(transactionRoot);
        DeleteFileIfPresent(journalPath);
        RemoveDirectoryIfEmpty(activationRoot);
    }

    private async Task<bool> IsCompatibleRetainedPairAsync(
        string pairRoot, int requiredMapFormat, CancellationToken cancellationToken)
    {
        string pack = Path.Combine(pairRoot, MapArtifactDownloader.PackFileName);
        string identity = Path.Combine(pairRoot, MapArtifactDownloader.IdentityFileName);
        try
        {
            MapArtifactDownloader.RejectReparsePoint(pack, "retained map pack");
            MapArtifactDownloader.RejectReparsePoint(identity, "retained map identity");
            if (!File.Exists(pack) || !File.Exists(identity))
            {
                return false;
            }
            await _validator.ValidateAsync(pack, identity, cancellationToken);
            return await IdentitySupportsFormatAsync(
                identity, requiredMapFormat, cancellationToken);
        }
        catch (InvalidDataException)
        {
            return false;
        }
    }

    private static async Task<bool> IdentitySupportsFormatAsync(
        string identityPath, int requiredMapFormat, CancellationToken cancellationToken)
    {
        FileInfo info = new(identityPath);
        if (info.Length <= 0 || info.Length > MapArtifactDownloader.MaximumIdentityBytes)
        {
            return false;
        }
        try
        {
            byte[] bytes = await File.ReadAllBytesAsync(identityPath, cancellationToken);
            using JsonDocument document = JsonDocument.Parse(
                bytes,
                new JsonDocumentOptions
                {
                    AllowTrailingCommas = false,
                    CommentHandling = JsonCommentHandling.Disallow,
                    MaxDepth = 64,
                });
            JsonElement runtime = document.RootElement.GetProperty("runtime");
            int minimum = runtime.GetProperty("minimum_map_format").GetInt32();
            int maximum = runtime.GetProperty("maximum_map_format").GetInt32();
            return minimum <= requiredMapFormat && maximum >= requiredMapFormat;
        }
        catch (JsonException)
        {
            return false;
        }
        catch (InvalidOperationException)
        {
            return false;
        }
        catch (KeyNotFoundException)
        {
            return false;
        }
        catch (FormatException)
        {
            return false;
        }
    }

    private static async Task VerifyPairAsync(
        MapArtifactManifest manifest,
        string packPath,
        string identityPath,
        CancellationToken cancellationToken)
    {
        MapArtifactDownloader.RejectReparsePoint(packPath, "map pack");
        MapArtifactDownloader.RejectReparsePoint(identityPath, "map identity");
        if (!await PairMatchesAsync(
                manifest, packPath, identityPath, cancellationToken))
        {
            throw new InvalidDataException(
                "map activation pair failed its manifest length or SHA-256 check");
        }
        await MapArtifactDownloader.ValidateIdentityBindingAsync(
            manifest, identityPath, cancellationToken);
    }

    private static async Task<bool> PairMatchesAsync(
        MapArtifactManifest manifest,
        string packPath,
        string identityPath,
        CancellationToken cancellationToken) =>
        await MapArtifactDownloader.FileMatchesAsync(
            packPath, manifest.Pack.Bytes, manifest.Pack.Sha256, cancellationToken)
        && await MapArtifactDownloader.FileMatchesAsync(
            identityPath, manifest.Identity.Bytes, manifest.Identity.Sha256,
            cancellationToken);

    private static void RequireExpectedStage(MapArtifactReady ready, string installRoot)
    {
        string readyRoot = Path.Combine(
            Path.GetFullPath(installRoot),
            MapArtifactDownloader.MapRootDirectoryName,
            MapArtifactDownloader.StagingDirectoryName,
            ready.Manifest.Pack.Sha256,
            "ready");
        string expectedPack = Path.Combine(readyRoot, MapArtifactDownloader.PackFileName);
        string expectedIdentity = Path.Combine(readyRoot, MapArtifactDownloader.IdentityFileName);
        if (!Path.GetFullPath(ready.Stage.PackPath).Equals(
                expectedPack, StringComparison.OrdinalIgnoreCase)
            || !Path.GetFullPath(ready.Stage.IdentityPath).Equals(
                expectedIdentity, StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidDataException(
                "map activation accepts only the compiled content-addressed ready path");
        }
        MapArtifactDownloader.EnsureNoReparsePoints(installRoot, readyRoot);
    }

    private void RequireCompatibleTarget(MapArtifactManifest manifest)
    {
        if (_baseActivation.RequiredMapFormat < manifest.MinimumMapFormat
            || _baseActivation.RequiredMapFormat > manifest.MaximumMapFormat)
        {
            throw new InvalidDataException(
                $"target runtime requires map format {_baseActivation.RequiredMapFormat}, "
                + $"but the staged artifact supports {manifest.MinimumMapFormat}.."
                + manifest.MaximumMapFormat);
        }
    }

    private static async Task CopyDurablyAsync(
        string sourcePath, string destinationPath, CancellationToken cancellationToken)
    {
        await using FileStream source = new(
            sourcePath, FileMode.Open, FileAccess.Read, FileShare.Read, CopyBufferBytes,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        await using FileStream destination = new(
            destinationPath, FileMode.CreateNew, FileAccess.Write, FileShare.None,
            CopyBufferBytes, FileOptions.Asynchronous | FileOptions.SequentialScan);
        await source.CopyToAsync(destination, CopyBufferBytes, cancellationToken);
        await destination.FlushAsync(cancellationToken);
        destination.Flush(flushToDisk: true);
    }

    private static FileStream AcquireLock(string activationRoot)
    {
        string path = Path.Combine(activationRoot, ".map-activation.lock");
        MapArtifactDownloader.RejectReparsePoint(path, "map activation lock");
        return new FileStream(
            path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None,
            bufferSize: 1, FileOptions.None);
    }

    private static MapActivationJournal? LoadJournal(string path)
    {
        if (!File.Exists(path))
        {
            return null;
        }
        FileInfo info = new(path);
        if (info.Length <= 0 || info.Length > MaximumJournalBytes)
        {
            throw new InvalidDataException("map activation journal exceeds its compiled bound");
        }
        try
        {
            return JsonSerializer.Deserialize<MapActivationJournal>(
                File.ReadAllBytes(path),
                new JsonSerializerOptions
                {
                    MaxDepth = 8,
                    UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
                }) ?? throw new InvalidDataException("map activation journal is null");
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException("map activation journal is invalid", exception);
        }
    }

    private static void ValidateJournal(MapActivationJournal journal)
    {
        if (journal.Schema != JournalSchema
            || !IsLowerHex(journal.TransactionId, 32)
            || journal.State is not (PreparedState or MapActiveState or CommittedState)
            || journal.PackBytes <= 0
            || journal.PackBytes > MapArtifactDownloader.MaximumPackBytes
            || !IsLowerHex(journal.PackSha256, 64)
            || journal.IdentityBytes <= 0
            || journal.IdentityBytes > MapArtifactDownloader.MaximumIdentityBytes
            || !IsLowerHex(journal.IdentitySha256, 64)
            || !IsLowerHex(journal.SourceIdentitySha256, 64)
            || journal.MinimumMapFormat < MapArtifactDownloader.MinimumCompiledMapFormat
            || journal.MaximumMapFormat > MapArtifactDownloader.MaximumCompiledMapFormat
            || journal.MinimumMapFormat > journal.MaximumMapFormat
            || journal.PreviousMapFormat < MapArtifactDownloader.MinimumCompiledMapFormat
            || journal.PreviousMapFormat > MapArtifactDownloader.MaximumCompiledMapFormat
            || (journal.HadActive && (
                journal.PreviousPackBytes <= 0
                || journal.PreviousPackBytes > MapArtifactDownloader.MaximumPackBytes
                || !IsLowerHex(journal.PreviousPackSha256, 64)
                || journal.PreviousIdentityBytes <= 0
                || journal.PreviousIdentityBytes > MapArtifactDownloader.MaximumIdentityBytes
                || !IsLowerHex(journal.PreviousIdentitySha256, 64)))
            || (!journal.HadActive && (
                journal.PreviousPackBytes != 0
                || journal.PreviousPackSha256 is not ""
                || journal.PreviousIdentityBytes != 0
                || journal.PreviousIdentitySha256 is not "")))
        {
            throw new InvalidDataException("map activation journal has invalid fields");
        }
    }

    private static bool IsLowerHex(string? value, int length) =>
        value is not null
        && value.Length == length
        && value.All(character =>
            character is >= '0' and <= '9' or >= 'a' and <= 'f');

    private static MapArtifactManifest ManifestFromJournal(MapActivationJournal journal) =>
        new()
        {
            Schema = MapArtifactDownloader.ManifestSchema,
            AssetId = MapArtifactDownloader.AssetId,
            SourceIdentitySha256 = journal.SourceIdentitySha256,
            MinimumMapFormat = journal.MinimumMapFormat,
            MaximumMapFormat = journal.MaximumMapFormat,
            Pack = new MapArtifactFile
            {
                Bytes = journal.PackBytes,
                Sha256 = journal.PackSha256,
            },
            Identity = new MapArtifactFile
            {
                Bytes = journal.IdentityBytes,
                Sha256 = journal.IdentitySha256,
            },
        };

    private static void WriteJournal(string path, MapActivationJournal journal)
    {
        byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(journal);
        if (bytes.Length > MaximumJournalBytes)
        {
            throw new InvalidDataException("map activation journal exceeds its compiled bound");
        }
        string temporary = path + $".tmp-{Guid.NewGuid():N}";
        try
        {
            using (FileStream stream = new(
                       temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                stream.Write(bytes);
                stream.Flush(flushToDisk: true);
            }
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            DeleteFileIfPresent(temporary);
        }
    }

    private async Task RollbackMapAsync(
        string installRoot,
        string activeRoot,
        string transactionRoot,
        string previousRoot,
        MapActivationJournal journal,
        CancellationToken cancellationToken)
    {
        MapArtifactDownloader.EnsureNoReparsePoints(installRoot, activeRoot);
        MapArtifactDownloader.EnsureNoReparsePoints(installRoot, transactionRoot);
        MapArtifactDownloader.EnsureNoReparsePoints(installRoot, previousRoot);
        if (Directory.Exists(previousRoot))
        {
            if (journal.HadActive
                && await PairMatchesPreviousJournalAsync(
                    previousRoot, journal, cancellationToken))
            {
                DeleteDirectoryIfPresent(activeRoot);
                Directory.Move(previousRoot, activeRoot);
                _checkpoint?.Invoke(MapActivationCheckpoint.AfterPreviousRestored);
            }
            else
            {
                // Never restore an incomplete, incompatible, or reparse-backed
                // previous generation merely because its directory exists.
                DeleteDirectoryIfPresent(activeRoot);
                DeleteDirectoryIfPresent(previousRoot);
            }
        }
        else if (journal.HadActive
            && await PairMatchesPreviousJournalAsync(
                activeRoot, journal, cancellationToken))
        {
            // A prior rollback may have restored the journal-bound previous pair
            // and then died before it could remove the journal.
        }
        else
        {
            DeleteDirectoryIfPresent(activeRoot);
        }
        DeleteDirectoryIfPresent(transactionRoot);
    }

    private async Task<MapRollbackPair?> CaptureRollbackPairAsync(
        string activeRoot, int currentMapFormat, CancellationToken cancellationToken)
    {
        if (!Directory.Exists(activeRoot)
            || !await IsCompatibleRetainedPairAsync(
                activeRoot, currentMapFormat, cancellationToken))
        {
            return null;
        }
        string pack = Path.Combine(activeRoot, MapArtifactDownloader.PackFileName);
        string identity = Path.Combine(activeRoot, MapArtifactDownloader.IdentityFileName);
        FileInfo packInfo = new(pack);
        FileInfo identityInfo = new(identity);
        return new MapRollbackPair(
            currentMapFormat,
            packInfo.Length,
            await HashFileAsync(pack, cancellationToken),
            identityInfo.Length,
            await HashFileAsync(identity, cancellationToken));
    }

    private static async Task<bool> PairMatchesPreviousJournalAsync(
        string pairRoot,
        MapActivationJournal journal,
        CancellationToken cancellationToken)
    {
        string pack = Path.Combine(pairRoot, MapArtifactDownloader.PackFileName);
        string identity = Path.Combine(pairRoot, MapArtifactDownloader.IdentityFileName);
        try
        {
            MapArtifactDownloader.RejectReparsePoint(pack, "previous map pack");
            MapArtifactDownloader.RejectReparsePoint(identity, "previous map identity");
            return await MapArtifactDownloader.FileMatchesAsync(
                    pack, journal.PreviousPackBytes, journal.PreviousPackSha256,
                    cancellationToken)
                && await MapArtifactDownloader.FileMatchesAsync(
                    identity, journal.PreviousIdentityBytes,
                    journal.PreviousIdentitySha256, cancellationToken);
        }
        catch (InvalidDataException)
        {
            return false;
        }
    }

    private static async Task<string> HashFileAsync(
        string path, CancellationToken cancellationToken)
    {
        await using FileStream stream = new(
            path, FileMode.Open, FileAccess.Read, FileShare.Read, CopyBufferBytes,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        return Convert.ToHexString(
            await SHA256.HashDataAsync(stream, cancellationToken)).ToLowerInvariant();
    }

    private static long AvailableFreeSpace(string path)
    {
        string fullPath = Path.GetFullPath(path);
        string root = Path.GetPathRoot(fullPath)
            ?? throw new IOException("map activation path has no volume root");
        return new DriveInfo(root).AvailableFreeSpace;
    }

    private static void DeleteFileIfPresent(string path)
    {
        if (File.Exists(path))
        {
            File.Delete(path);
        }
    }

    private static void DeleteDirectoryIfPresent(string path)
    {
        if (!Directory.Exists(path))
        {
            return;
        }
        DirectoryInfo directory = new(path);
        if ((directory.Attributes & FileAttributes.ReparsePoint) != 0)
        {
            directory.Delete();
            return;
        }
        foreach (FileSystemInfo entry in directory.EnumerateFileSystemInfos())
        {
            if ((entry.Attributes & FileAttributes.ReparsePoint) != 0)
            {
                entry.Delete();
            }
            else if (entry is DirectoryInfo child)
            {
                DeleteDirectoryIfPresent(child.FullName);
            }
            else
            {
                entry.Delete();
            }
        }
        directory.Delete();
    }

    private static void RemoveDirectoryIfEmpty(string path)
    {
        if (Directory.Exists(path)
            && !Directory.EnumerateFileSystemEntries(path).Any())
        {
            Directory.Delete(path);
        }
    }
}
