using System.Collections.Concurrent;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using ACSetupWizard;

internal static partial class Program
{
    private static async Task MapActivationLifecycleAsync()
    {
        using TestDirectory install = new();
        byte[] firstPack = PatternBytes(8192, 211);
        byte[] firstIdentity = IdentityBytes(firstPack);
        MapArtifactManifest firstManifest = Manifest(
            "https://example.invalid/first/", firstPack, firstIdentity);
        MapArtifactReady firstReady = await WriteReadyAsync(
            install.Path, firstManifest, firstPack, firstIdentity);
        RecordingValidator validator = new();
        MapArtifactActivator activator = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);

        MapActivationResult first = await activator.ActivateAsync(
            firstReady, install.Path, CancellationToken.None);
        True(first.Changed, "clean activation must change active pair");
        SequenceEqual(firstPack, await File.ReadAllBytesAsync(first.ActivePackPath),
            "first active pack");

        MapActivationResult unchanged = await activator.ActivateAsync(
            firstReady, install.Path, CancellationToken.None);
        False(unchanged.Changed, "same pair activation must be a no-op");

        TestBaseActivation pendingBase = new() { HasPendingUpdate = true };
        MapArtifactActivator pairedBase = new(
            validator, pendingBase, _ => long.MaxValue, null);
        MapActivationResult baseOnly = await pairedBase.ActivateAsync(
            firstReady, install.Path, CancellationToken.None);
        True(baseOnly.Changed && pendingBase.ActivateCalls == 1,
            "pending base update must activate even when the map bytes are unchanged");

        byte[] secondPack = PatternBytes(9216, 223);
        byte[] secondIdentity = IdentityBytes(secondPack);
        MapArtifactManifest secondManifest = Manifest(
            "https://example.invalid/second/", secondPack, secondIdentity);
        MapArtifactReady secondReady = await WriteReadyAsync(
            install.Path, secondManifest, secondPack, secondIdentity);
        MapArtifactActivator noSpace = new(
            validator, InstalledRuntimeActivation.Instance, _ => 0, null);
        await ThrowsAsync<IOException>(() => noSpace.ActivateAsync(
            secondReady, install.Path, CancellationToken.None));
        SequenceEqual(firstPack, await File.ReadAllBytesAsync(first.ActivePackPath),
            "pre-activation disk failure preserves active pack");

        MapActivationResult second = await activator.ActivateAsync(
            secondReady, install.Path, CancellationToken.None);
        SequenceEqual(secondPack, await File.ReadAllBytesAsync(second.ActivePackPath),
            "updated active pack");
        string lastKnownGoodPack = System.IO.Path.Combine(
            install.Path,
            MapArtifactDownloader.MapRootDirectoryName,
            MapArtifactActivator.LastKnownGoodDirectoryName,
            MapArtifactDownloader.PackFileName);
        SequenceEqual(firstPack, await File.ReadAllBytesAsync(lastKnownGoodPack),
            "previous pair retained as last known good");

        Directory.Delete(System.IO.Path.GetDirectoryName(second.ActivePackPath)!, recursive: true);
        MapActivationResult repaired = await activator.ActivateAsync(
            secondReady, install.Path, CancellationToken.None);
        True(repaired.Changed, "manual deletion must be repairable from ready staging");
        SequenceEqual(secondPack, await File.ReadAllBytesAsync(repaired.ActivePackPath),
            "repaired active pack");
    }

    private static async Task MapActivationMoveFailureRollsBackAsync()
    {
        using TestDirectory install = new();
        byte[] oldPack = PatternBytes(4096, 227);
        byte[] oldIdentity = IdentityBytes(oldPack);
        MapArtifactManifest oldManifest = Manifest(
            "https://example.invalid/old/", oldPack, oldIdentity);
        MapArtifactReady oldReady = await WriteReadyAsync(
            install.Path, oldManifest, oldPack, oldIdentity);
        RecordingValidator validator = new();
        MapArtifactActivator normal = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await normal.ActivateAsync(oldReady, install.Path, CancellationToken.None);

        byte[] nextPack = PatternBytes(5120, 229);
        byte[] nextIdentity = IdentityBytes(nextPack);
        MapArtifactManifest nextManifest = Manifest(
            "https://example.invalid/next/", nextPack, nextIdentity);
        MapArtifactReady nextReady = await WriteReadyAsync(
            install.Path, nextManifest, nextPack, nextIdentity);
        MapArtifactActivator failing = new(
            validator,
            InstalledRuntimeActivation.Instance,
            _ => long.MaxValue,
            checkpoint =>
            {
                if (checkpoint == MapActivationCheckpoint.AfterPreviousMoved)
                {
                    throw new IOException("synthetic failure between pair directory moves");
                }
            });
        await ThrowsAsync<IOException>(() => failing.ActivateAsync(
            nextReady, install.Path, CancellationToken.None));
        SequenceEqual(oldPack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "move failure restored old active pack");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "successful rollback removes activation journal");

        foreach (MapActivationCheckpoint checkpoint in new[]
                 {
                     MapActivationCheckpoint.AfterNextMoved,
                     MapActivationCheckpoint.BeforeBaseActivation,
                 })
        {
            MapArtifactActivator publishedFailing = new(
                validator,
                InstalledRuntimeActivation.Instance,
                _ => long.MaxValue,
                observed =>
                {
                    if (observed == checkpoint)
                    {
                        throw new IOException($"synthetic failure at {checkpoint}");
                    }
                });
            await ThrowsAsync<IOException>(() => publishedFailing.ActivateAsync(
                nextReady, install.Path, CancellationToken.None));
            SequenceEqual(oldPack, await File.ReadAllBytesAsync(
                    MapArtifactDownloader.ActivePackPath(install.Path)),
                $"{checkpoint} failure restored old active pack");
            False(File.Exists(ActivationJournalPath(install.Path)),
                $"{checkpoint} rollback removes activation journal");
        }
    }

    private static async Task CommittedCleanupInterruptionRecoversAsync()
    {
        using TestDirectory install = new();
        byte[] oldPack = PatternBytes(4096, 313);
        byte[] oldIdentity = IdentityBytes(oldPack);
        MapArtifactManifest oldManifest = Manifest(
            "https://example.invalid/old/", oldPack, oldIdentity);
        RecordingValidator validator = new();
        MapArtifactActivator normal = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await normal.ActivateAsync(
            await WriteReadyAsync(install.Path, oldManifest, oldPack, oldIdentity),
            install.Path, CancellationToken.None);

        byte[] nextPack = PatternBytes(5120, 317);
        byte[] nextIdentity = IdentityBytes(nextPack);
        MapArtifactManifest nextManifest = Manifest(
            "https://example.invalid/next/", nextPack, nextIdentity);
        MapArtifactReady nextReady = await WriteReadyAsync(
            install.Path, nextManifest, nextPack, nextIdentity);
        MapArtifactActivator interrupted = new(
            validator,
            InstalledRuntimeActivation.Instance,
            _ => long.MaxValue,
            checkpoint =>
            {
                if (checkpoint == MapActivationCheckpoint.AfterPreviousPromoted)
                {
                    throw new OperationCanceledException(
                        "synthetic cancellation during committed cleanup");
                }
            });
        await ThrowsAsync<OperationCanceledException>(() => interrupted.ActivateAsync(
            nextReady, install.Path, CancellationToken.None));
        True(File.Exists(ActivationJournalPath(install.Path)),
            "committed cleanup interruption must retain its journal");

        MapActivationResult recovered = await normal.ActivateAsync(
            nextReady, install.Path, CancellationToken.None);
        True(recovered.RecoveredInterruptedTransaction,
            "next run must finish interrupted committed cleanup");
        False(recovered.Changed,
            "committed cleanup recovery must not reactivate an exact active pair");
        SequenceEqual(nextPack, await File.ReadAllBytesAsync(recovered.ActivePackPath),
            "committed cleanup recovery retains the new active pair");
        SequenceEqual(oldPack, await File.ReadAllBytesAsync(System.IO.Path.Combine(
                install.Path,
                MapArtifactDownloader.MapRootDirectoryName,
                MapArtifactActivator.LastKnownGoodDirectoryName,
                MapArtifactDownloader.PackFileName)),
            "committed cleanup recovery retains the promoted previous pair");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "committed cleanup recovery clears its journal");
    }

    private static async Task InterruptedRollbackRecoversAsync()
    {
        using TestDirectory install = new();
        byte[] oldPack = PatternBytes(4096, 337);
        byte[] oldIdentity = IdentityBytes(oldPack);
        MapArtifactManifest oldManifest = Manifest(
            "https://example.invalid/old/", oldPack, oldIdentity);
        RecordingValidator validator = new();
        MapArtifactActivator normal = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await normal.ActivateAsync(
            await WriteReadyAsync(install.Path, oldManifest, oldPack, oldIdentity),
            install.Path, CancellationToken.None);

        byte[] nextPack = PatternBytes(5120, 347);
        byte[] nextIdentity = IdentityBytes(nextPack);
        MapArtifactManifest nextManifest = Manifest(
            "https://example.invalid/next/", nextPack, nextIdentity);
        MapArtifactReady nextReady = await WriteReadyAsync(
            install.Path, nextManifest, nextPack, nextIdentity);
        MapArtifactActivator interrupted = new(
            validator,
            InstalledRuntimeActivation.Instance,
            _ => long.MaxValue,
            checkpoint =>
            {
                if (checkpoint == MapActivationCheckpoint.BeforeBaseActivation)
                {
                    throw new IOException("synthetic activation failure after map publication");
                }
                if (checkpoint == MapActivationCheckpoint.AfterPreviousRestored)
                {
                    throw new IOException("synthetic process loss after map rollback");
                }
            });
        await ThrowsAsync<AggregateException>(() => interrupted.ActivateAsync(
            nextReady, install.Path, CancellationToken.None));
        True(File.Exists(ActivationJournalPath(install.Path)),
            "interrupted rollback must retain the journal");
        SequenceEqual(oldPack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "interrupted rollback restored the previous pair before process loss");

        bool recovered = await normal.RecoverInterruptedAsync(
            install.Path, CancellationToken.None);
        True(recovered, "next run must finish interrupted rollback");
        SequenceEqual(oldPack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "recovery must retain the journal-bound restored previous pair");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "interrupted rollback recovery must clear the journal");
    }

    private static async Task BaseActivationFailureRollsBackAsync()
    {
        using TestDirectory install = new();
        byte[] oldPack = PatternBytes(4096, 233);
        byte[] oldIdentity = IdentityBytes(oldPack);
        MapArtifactManifest oldManifest = Manifest(
            "https://example.invalid/old/", oldPack, oldIdentity);
        RecordingValidator validator = new();
        MapArtifactActivator normal = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await normal.ActivateAsync(
            await WriteReadyAsync(install.Path, oldManifest, oldPack, oldIdentity),
            install.Path, CancellationToken.None);

        byte[] nextPack = PatternBytes(6144, 239);
        byte[] nextIdentity = IdentityBytes(nextPack);
        MapArtifactManifest nextManifest = Manifest(
            "https://example.invalid/next/", nextPack, nextIdentity);
        TestBaseActivation baseActivation = new() { ThrowOnActivate = true };
        MapArtifactActivator failing = new(
            validator, baseActivation, _ => long.MaxValue, null);
        MapArtifactReady nextReady = await WriteReadyAsync(
            install.Path, nextManifest, nextPack, nextIdentity);
        await ThrowsAsync<IOException>(() => failing.ActivateAsync(
            nextReady, install.Path, CancellationToken.None));
        True(baseActivation.RollbackCalls == 1,
            "base participant rollback must run after activation failure");
        SequenceEqual(oldPack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "base failure restored old map pair");
    }

    private static async Task CommittedActivationRecoversAsync()
    {
        using TestDirectory install = new();
        byte[] oldPack = PatternBytes(4096, 241);
        byte[] oldIdentity = IdentityBytes(oldPack);
        MapArtifactManifest oldManifest = Manifest(
            "https://example.invalid/old/", oldPack, oldIdentity);
        RecordingValidator validator = new();
        MapArtifactActivator normal = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await normal.ActivateAsync(
            await WriteReadyAsync(install.Path, oldManifest, oldPack, oldIdentity),
            install.Path, CancellationToken.None);

        byte[] nextPack = PatternBytes(7168, 251);
        byte[] nextIdentity = IdentityBytes(nextPack);
        MapArtifactManifest nextManifest = Manifest(
            "https://example.invalid/next/", nextPack, nextIdentity);
        MapArtifactReady nextReady = await WriteReadyAsync(
            install.Path, nextManifest, nextPack, nextIdentity);
        const string transactionId = "0123456789abcdef0123456789abcdef";
        string activationRoot = System.IO.Path.Combine(
            install.Path,
            MapArtifactDownloader.MapRootDirectoryName,
            MapArtifactActivator.ActivationDirectoryName);
        string transactionRoot = System.IO.Path.Combine(activationRoot, transactionId);
        string previousRoot = System.IO.Path.Combine(transactionRoot, "previous");
        Directory.CreateDirectory(transactionRoot);
        Directory.Move(
            System.IO.Path.GetDirectoryName(MapArtifactDownloader.ActivePackPath(install.Path))!,
            previousRoot);
        string activeRoot = System.IO.Path.GetDirectoryName(
            MapArtifactDownloader.ActivePackPath(install.Path))!;
        Directory.CreateDirectory(activeRoot);
        await File.WriteAllBytesAsync(
            MapArtifactDownloader.ActivePackPath(install.Path), nextPack);
        await File.WriteAllBytesAsync(
            MapArtifactDownloader.ActiveIdentityPath(install.Path), nextIdentity);
        MapActivationJournal journal = ActivationJournal(
            nextManifest, transactionId, "map-active", hadActive: true,
            previousManifest: oldManifest);
        await File.WriteAllBytesAsync(
            ActivationJournalPath(install.Path),
            JsonSerializer.SerializeToUtf8Bytes(journal));

        TestBaseActivation committedBase = new()
        {
            InitiallyCommitted = true,
            HasPendingUpdate = false,
        };
        MapArtifactActivator recovering = new(
            validator, committedBase, _ => long.MaxValue, null);
        MapActivationResult result = await recovering.ActivateAsync(
            nextReady, install.Path, CancellationToken.None);
        True(result.RecoveredInterruptedTransaction,
            "interrupted transaction must be reported as recovered");
        False(result.Changed,
            "durably committed map/base transaction keeps the new active pair");
        SequenceEqual(nextPack, await File.ReadAllBytesAsync(result.ActivePackPath),
            "recovery retained committed active pack");
        SequenceEqual(oldPack, await File.ReadAllBytesAsync(System.IO.Path.Combine(
                install.Path,
                MapArtifactDownloader.MapRootDirectoryName,
                MapArtifactActivator.LastKnownGoodDirectoryName,
                MapArtifactDownloader.PackFileName)),
            "recovery finalized previous pair as last known good");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "recovery clears committed journal");
    }

    private static async Task BaseRollbackFailureRetainsTransactionAsync()
    {
        using TestDirectory install = new();
        byte[] oldPack = PatternBytes(4096, 253);
        byte[] oldIdentity = IdentityBytes(oldPack);
        MapArtifactManifest oldManifest = Manifest(
            "https://example.invalid/old/", oldPack, oldIdentity);
        RecordingValidator validator = new();
        MapArtifactActivator normal = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await normal.ActivateAsync(
            await WriteReadyAsync(install.Path, oldManifest, oldPack, oldIdentity),
            install.Path, CancellationToken.None);

        byte[] nextPack = PatternBytes(8192, 257);
        byte[] nextIdentity = IdentityBytes(nextPack);
        MapArtifactManifest nextManifest = Manifest(
            "https://example.invalid/next/", nextPack, nextIdentity);
        MapArtifactReady nextReady = await WriteReadyAsync(
            install.Path, nextManifest, nextPack, nextIdentity);
        TestBaseActivation failingBase = new()
        {
            ThrowOnActivate = true,
            ThrowOnRollback = true,
        };
        MapArtifactActivator failing = new(
            validator, failingBase, _ => long.MaxValue, null);
        await ThrowsAsync<AggregateException>(() => failing.ActivateAsync(
            nextReady, install.Path, CancellationToken.None));
        True(File.Exists(ActivationJournalPath(install.Path)),
            "failed base rollback must retain recovery journal");
        SequenceEqual(nextPack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "failed base rollback retains the new map paired with uncertain base state");
        string activationRoot = System.IO.Path.GetDirectoryName(
            ActivationJournalPath(install.Path))!;
        string retainedPrevious = Directory.EnumerateDirectories(activationRoot)
            .Select(path => System.IO.Path.Combine(path, "previous",
                MapArtifactDownloader.PackFileName))
            .Single(File.Exists);
        SequenceEqual(oldPack, await File.ReadAllBytesAsync(retainedPrevious),
            "failed base rollback retains previous map generation");

        TestBaseActivation recoverableBase = new();
        MapArtifactActivator recovering = new(
            validator, recoverableBase, _ => long.MaxValue, null);
        MapActivationResult recovered = await recovering.ActivateAsync(
            nextReady, install.Path, CancellationToken.None);
        True(recovered.RecoveredInterruptedTransaction,
            "next run must recover transaction after rollback authority returns");
        SequenceEqual(nextPack, await File.ReadAllBytesAsync(recovered.ActivePackPath),
            "recovered retry activates requested new pair");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "successful recovery retry clears journal");
    }

    private static async Task PreparedActivationRecoversAsync()
    {
        using TestDirectory install = new();
        byte[] pack = PatternBytes(4096, 259);
        byte[] identity = IdentityBytes(pack);
        MapArtifactManifest manifest = Manifest(
            "https://example.invalid/map/", pack, identity);
        MapArtifactReady ready = await WriteReadyAsync(
            install.Path, manifest, pack, identity);
        RecordingValidator validator = new();
        MapArtifactActivator activator = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await activator.ActivateAsync(ready, install.Path, CancellationToken.None);

        const string transactionId = "fedcba9876543210fedcba9876543210";
        string activationRoot = System.IO.Path.GetDirectoryName(
            ActivationJournalPath(install.Path))!;
        string transactionRoot = System.IO.Path.Combine(activationRoot, transactionId);
        string nextRoot = System.IO.Path.Combine(transactionRoot, "next");
        Directory.CreateDirectory(nextRoot);
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(nextRoot, MapArtifactDownloader.PackFileName),
            pack.AsMemory(0, pack.Length / 2).ToArray());
        MapActivationJournal journal = ActivationJournal(
            manifest, transactionId, "prepared", hadActive: true);
        await File.WriteAllBytesAsync(
            ActivationJournalPath(install.Path),
            JsonSerializer.SerializeToUtf8Bytes(journal));

        MapActivationResult recovered = await activator.ActivateAsync(
            ready, install.Path, CancellationToken.None);
        True(recovered.RecoveredInterruptedTransaction,
            "prepared transaction must be reported as recovered");
        False(recovered.Changed,
            "prepared transaction recovery must retain the existing active pair");
        False(Directory.Exists(transactionRoot),
            "prepared transaction recovery must remove the incomplete next pair");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "prepared transaction recovery must clear the journal");
        SequenceEqual(pack, await File.ReadAllBytesAsync(recovered.ActivePackPath),
            "prepared transaction recovery retained the active pack");
    }

    private static async Task RecoveryWithoutSelectionAsync()
    {
        using TestDirectory install = new();
        byte[] pack = PatternBytes(4096, 331);
        byte[] identity = IdentityBytes(pack);
        MapArtifactManifest manifest = Manifest(
            "https://example.invalid/map/", pack, identity);
        MapArtifactReady ready = await WriteReadyAsync(
            install.Path, manifest, pack, identity);
        RecordingValidator validator = new();
        MapArtifactActivator activator = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await activator.ActivateAsync(ready, install.Path, CancellationToken.None);

        const string transactionId = "1234567890abcdef1234567890abcdef";
        string activationRoot = System.IO.Path.GetDirectoryName(
            ActivationJournalPath(install.Path))!;
        string transactionRoot = System.IO.Path.Combine(activationRoot, transactionId);
        Directory.CreateDirectory(System.IO.Path.Combine(transactionRoot, "next"));
        await File.WriteAllBytesAsync(
            ActivationJournalPath(install.Path),
            JsonSerializer.SerializeToUtf8Bytes(ActivationJournal(
                manifest, transactionId, "prepared", hadActive: true,
                previousManifest: manifest)));

        bool recovered = await activator.RecoverInterruptedAsync(
            install.Path, CancellationToken.None);
        True(recovered, "recovery-only entry point must find the prepared journal");
        False(Directory.Exists(transactionRoot),
            "recovery-only entry point must remove the incomplete transaction");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "recovery-only entry point must clear the journal");
        SequenceEqual(pack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "recovery-only entry point must retain the active map");
    }

    private static async Task SwappedCommittedGenerationRollsBackAsync()
    {
        using TestDirectory install = new();
        byte[] oldPack = PatternBytes(4096, 269);
        byte[] oldIdentity = IdentityBytes(oldPack);
        MapArtifactManifest oldManifest = Manifest(
            "https://example.invalid/old/", oldPack, oldIdentity);
        RecordingValidator validator = new();
        MapArtifactActivator normal = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        await normal.ActivateAsync(
            await WriteReadyAsync(install.Path, oldManifest, oldPack, oldIdentity),
            install.Path, CancellationToken.None);

        byte[] expectedPack = PatternBytes(5120, 271);
        byte[] expectedIdentity = IdentityBytes(expectedPack);
        MapArtifactManifest expectedManifest = Manifest(
            "https://example.invalid/expected/", expectedPack, expectedIdentity);
        MapArtifactReady expectedReady = await WriteReadyAsync(
            install.Path, expectedManifest, expectedPack, expectedIdentity);
        byte[] swappedPack = PatternBytes(6144, 277);
        byte[] swappedIdentity = IdentityBytes(swappedPack);

        const string transactionId = "00112233445566778899aabbccddeeff";
        string activationRoot = System.IO.Path.GetDirectoryName(
            ActivationJournalPath(install.Path))!;
        string transactionRoot = System.IO.Path.Combine(activationRoot, transactionId);
        string previousRoot = System.IO.Path.Combine(transactionRoot, "previous");
        Directory.CreateDirectory(transactionRoot);
        string activeRoot = System.IO.Path.GetDirectoryName(
            MapArtifactDownloader.ActivePackPath(install.Path))!;
        Directory.Move(activeRoot, previousRoot);
        Directory.CreateDirectory(activeRoot);
        await File.WriteAllBytesAsync(
            MapArtifactDownloader.ActivePackPath(install.Path), swappedPack);
        await File.WriteAllBytesAsync(
            MapArtifactDownloader.ActiveIdentityPath(install.Path), swappedIdentity);
        await File.WriteAllBytesAsync(
            ActivationJournalPath(install.Path),
              JsonSerializer.SerializeToUtf8Bytes(ActivationJournal(
                  expectedManifest, transactionId, "committed", hadActive: true,
                  previousManifest: oldManifest)));

        TestBaseActivation committedBase = new() { InitiallyCommitted = true };
        MapArtifactActivator recovering = new(
            validator, committedBase, _ => 0, null);
        await ThrowsAsync<IOException>(() => recovering.ActivateAsync(
            expectedReady, install.Path, CancellationToken.None));
        Equal(1, committedBase.RollbackCalls,
            "swapped committed generation must roll back the base participant");
        SequenceEqual(oldPack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "swapped committed generation must restore the prior active map");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "swapped committed generation rollback must clear the journal");
        False(Directory.Exists(transactionRoot),
            "swapped committed generation rollback must clear transaction files");
    }

    private static async Task LastKnownGoodReparseIsRejectedAsync()
    {
        using TestDirectory install = new();
        RecordingValidator validator = new();
        MapArtifactActivator activator = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        byte[] firstPack = PatternBytes(4096, 281);
        byte[] firstIdentity = IdentityBytes(firstPack);
        MapArtifactManifest firstManifest = Manifest(
            "https://example.invalid/first/", firstPack, firstIdentity);
        await activator.ActivateAsync(
            await WriteReadyAsync(install.Path, firstManifest, firstPack, firstIdentity),
            install.Path, CancellationToken.None);

        byte[] secondPack = PatternBytes(5120, 283);
        byte[] secondIdentity = IdentityBytes(secondPack);
        MapArtifactManifest secondManifest = Manifest(
            "https://example.invalid/second/", secondPack, secondIdentity);
        await activator.ActivateAsync(
            await WriteReadyAsync(install.Path, secondManifest, secondPack, secondIdentity),
            install.Path, CancellationToken.None);

        string lastKnownGoodRoot = System.IO.Path.Combine(
            install.Path,
            MapArtifactDownloader.MapRootDirectoryName,
            MapArtifactActivator.LastKnownGoodDirectoryName);
        string linkedPack = System.IO.Path.Combine(
            lastKnownGoodRoot, MapArtifactDownloader.PackFileName);
        using TestDirectory outside = new();
        string outsidePack = System.IO.Path.Combine(outside.Path, "outside-pack");
        await File.WriteAllBytesAsync(outsidePack, firstPack);
        File.Delete(linkedPack);
        try
        {
            Directory.CreateSymbolicLink(linkedPack, outside.Path);
        }
        catch (IOException)
        {
            ProcessStartInfo start = new()
            {
                FileName = "cmd.exe",
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true,
            };
            start.ArgumentList.Add("/d");
            start.ArgumentList.Add("/c");
            start.ArgumentList.Add("mklink");
            start.ArgumentList.Add("/J");
            start.ArgumentList.Add(linkedPack);
            start.ArgumentList.Add(outside.Path);
            using Process process = Process.Start(start)
                ?? throw new InvalidOperationException("could not launch mklink test helper");
            await process.WaitForExitAsync();
            if (process.ExitCode != 0)
            {
                throw new InvalidOperationException(
                    $"could not create test junction: {await process.StandardError.ReadToEndAsync()}");
            }
        }

        byte[] thirdPack = PatternBytes(6144, 293);
        byte[] thirdIdentity = IdentityBytes(thirdPack);
        MapArtifactManifest thirdManifest = Manifest(
            "https://example.invalid/third/", thirdPack, thirdIdentity);
        await activator.ActivateAsync(
            await WriteReadyAsync(install.Path, thirdManifest, thirdPack, thirdIdentity),
            install.Path, CancellationToken.None);

        True(Directory.Exists(lastKnownGoodRoot),
            "a valid previous generation must replace the rejected last-known-good");
        True(File.Exists(System.IO.Path.Combine(
                lastKnownGoodRoot, MapArtifactDownloader.PackFileName)),
            "replacement last-known-good pack must exist");
        SequenceEqual(secondPack, await File.ReadAllBytesAsync(System.IO.Path.Combine(
                lastKnownGoodRoot, MapArtifactDownloader.PackFileName)),
            "reparse last-known-good must be discarded before previous promotion");
        SequenceEqual(firstPack, await File.ReadAllBytesAsync(outsidePack),
            "discarding a reparse last-known-good must not mutate its target");
    }

    private static async Task MissingPreviousGenerationFailsClosedAsync()
    {
        using TestDirectory install = new();
        byte[] expectedPack = PatternBytes(4096, 307);
        byte[] expectedIdentity = IdentityBytes(expectedPack);
        MapArtifactManifest expectedManifest = Manifest(
            "https://example.invalid/expected/", expectedPack, expectedIdentity);
        MapArtifactReady expectedReady = await WriteReadyAsync(
            install.Path, expectedManifest, expectedPack, expectedIdentity);
        byte[] swappedPack = PatternBytes(5120, 311);
        byte[] swappedIdentity = IdentityBytes(swappedPack);
        string activeRoot = System.IO.Path.GetDirectoryName(
            MapArtifactDownloader.ActivePackPath(install.Path))!;
        Directory.CreateDirectory(activeRoot);
        await File.WriteAllBytesAsync(
            MapArtifactDownloader.ActivePackPath(install.Path), swappedPack);
        await File.WriteAllBytesAsync(
            MapArtifactDownloader.ActiveIdentityPath(install.Path), swappedIdentity);

        const string transactionId = "11223344556677889900aabbccddeeff";
        string activationRoot = System.IO.Path.GetDirectoryName(
            ActivationJournalPath(install.Path))!;
        Directory.CreateDirectory(System.IO.Path.Combine(activationRoot, transactionId));
        await File.WriteAllBytesAsync(
            ActivationJournalPath(install.Path),
            JsonSerializer.SerializeToUtf8Bytes(ActivationJournal(
                expectedManifest, transactionId, "committed", hadActive: true)));

        TestBaseActivation committedBase = new() { InitiallyCommitted = true };
        MapArtifactActivator recovering = new(
            new RecordingValidator(), committedBase, _ => 0, null);
        await ThrowsAsync<IOException>(() => recovering.ActivateAsync(
            expectedReady, install.Path, CancellationToken.None));
        Equal(1, committedBase.RollbackCalls,
            "missing previous generation must roll back the base participant");
        False(Directory.Exists(activeRoot),
            "missing previous generation must not leave an unbound active map");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "completed fail-closed rollback must clear the journal");

        byte[] previousPack = PatternBytes(3072, 349);
        byte[] previousIdentity = IdentityBytes(previousPack);
        MapArtifactManifest previousManifest = Manifest(
            "https://example.invalid/previous/", previousPack, previousIdentity);
        Directory.CreateDirectory(activeRoot);
        await File.WriteAllBytesAsync(
            MapArtifactDownloader.ActivePackPath(install.Path), expectedPack);
        await File.WriteAllBytesAsync(
            MapArtifactDownloader.ActiveIdentityPath(install.Path), expectedIdentity);
        const string preparedTransactionId = "ffeeddccbbaa00998877665544332211";
        Directory.CreateDirectory(System.IO.Path.Combine(
            activationRoot, preparedTransactionId));
        await File.WriteAllBytesAsync(
            ActivationJournalPath(install.Path),
            JsonSerializer.SerializeToUtf8Bytes(ActivationJournal(
                expectedManifest, preparedTransactionId, "prepared", hadActive: true,
                previousManifest: previousManifest)));

        True(await recovering.RecoverInterruptedAsync(
                install.Path, CancellationToken.None),
            "prepared missing-previous transaction must be recovered");
        False(Directory.Exists(activeRoot),
            "prepared missing-previous recovery must delete the unbound new active map");
        False(File.Exists(ActivationJournalPath(install.Path)),
            "prepared missing-previous recovery must clear the journal");
    }

    private static async Task ActivationJournalFailsClosedAsync()
    {
        using TestDirectory install = new();
        byte[] pack = PatternBytes(4096, 263);
        byte[] identity = IdentityBytes(pack);
        MapArtifactManifest manifest = Manifest(
            "https://example.invalid/map/", pack, identity);
        MapArtifactReady ready = await WriteReadyAsync(
            install.Path, manifest, pack, identity);
        MapArtifactActivator activator = new(
            new RecordingValidator(), InstalledRuntimeActivation.Instance,
            _ => long.MaxValue, null);
        await activator.ActivateAsync(ready, install.Path, CancellationToken.None);
        string journalPath = ActivationJournalPath(install.Path);
        Directory.CreateDirectory(System.IO.Path.GetDirectoryName(journalPath)!);
        await File.WriteAllTextAsync(journalPath, "{}", Encoding.ASCII);
        await ThrowsAsync<InvalidDataException>(() => activator.ActivateAsync(
            ready, install.Path, CancellationToken.None));
        SequenceEqual(pack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "invalid journal must fail before active mutation");

        await File.WriteAllBytesAsync(journalPath, new byte[4097]);
        await ThrowsAsync<InvalidDataException>(() => activator.ActivateAsync(
            ready, install.Path, CancellationToken.None));
        SequenceEqual(pack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "oversized journal must fail before active mutation");

        const string transactionId = "abcdef0123456789abcdef0123456789";
        JsonObject missingHadActive = JsonSerializer.SerializeToNode(
            ActivationJournal(manifest, transactionId, "prepared", hadActive: true))!
            .AsObject();
        missingHadActive.Remove("hadActive");
        await File.WriteAllTextAsync(
            journalPath, missingHadActive.ToJsonString(), Encoding.ASCII);
        await ThrowsAsync<InvalidDataException>(() => activator.ActivateAsync(
            ready, install.Path, CancellationToken.None));
        SequenceEqual(pack, await File.ReadAllBytesAsync(
                MapArtifactDownloader.ActivePackPath(install.Path)),
            "missing journal fields must not infer rollback authority");
    }

}
