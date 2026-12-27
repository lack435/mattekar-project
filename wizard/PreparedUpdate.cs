using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace ACSetupWizard;

/// <summary>
/// Atomic receipt (<c>&lt;root&gt;\prepared-update.json</c>) for a release that was downloaded
/// while playing and fully prepared (all configured DAT folders, world sets, and world maps)
/// after quitting (#9913).
///
/// Safety contract &amp; trust boundary: a receipt must never outlive what it describes. Every release
/// file was SHA-256 verified by <see cref="ChannelInstaller"/> during Phase 1, and every Local
/// artifact was SHA-256 verified and sealed by the pack activation pass during Phase 2. Before
/// switching over at the next launch, <see cref="VerifyReadyForSwitchOver"/> re-verifies:
/// - the live signed channel pointer, release manifest SHA-256, and configured DAT folder stamps;
/// - full SHA-256 of every file &lt;= 1 MiB (scripts, JSONs, manifests, small assets) and all four
///   launch binaries (<c>Mattekar.exe</c>, <c>MattekarHost.exe</c>, <c>MattekarSetup.exe</c>,
///   <c>MattekarSetup.dll</c>);
/// - existence, non-reparse-point, exact manifest/record byte length, and exact Phase 2
///   <c>LastWriteTimeUtc</c> stamp of larger (&gt; 1 MiB) <c>.ucas</c>/<c>.pak</c>/Local artifacts,
///   falling back to full SHA-256 verification whenever a stamp is absent or its timestamp moved.
///
/// What this shortcut trusts (so next-launch switch-over stays sub-second rather than re-hashing
/// ~16 GB on every launch): that nothing silently corrupts a &gt; 1 MiB file while preserving both
/// its exact byte length and its exact 100 ns <c>LastWriteTimeUtc</c> (silent storage bit-rot or
/// deliberate timestamp-preserving overwrite). Setup's Repair always performs a full hash re-check.
/// Any detected mismatch or missing file discards the receipt and falls back cleanly to normal update.
/// </summary>
public static class PreparedUpdate
{
    public const string FileName = "prepared-update.json";
    public const string Schema = "mattekar.prepared-update.v1";

    /// <summary>Files at or below this size are always SHA-256 verified at switch-over; larger
    /// files verify size + Phase 2 <c>LastWriteTimeUtc</c> and fall back to SHA-256 if moved.</summary>
    public const long AlwaysHashMaxBytes = 1L << 20;

    /// <summary>Extra disk headroom reserved above a normal update so background staging never
    /// leaves the player's drive tight.</summary>
    public const long ExtraDiskHeadroomBytes = 2L << 30;

    public sealed record Receipt(
        string Version,
        string Channel,
        string BaseUrl,
        string ReleaseSha256,
        string FromVersion,
        string DatFoldersFingerprint,
        string PreparedUtc,
        IReadOnlyDictionary<string, long>? FileStamps = null);

    public static string ReceiptPath(string root) => Path.Combine(root, FileName);

    /// <summary>Read the prepared-update receipt, or null when absent or damaged.</summary>
    public static Receipt? Read(string root)
    {
        try
        {
            string path = ReceiptPath(root);
            if (!File.Exists(path))
            {
                return null;
            }
            using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(path));
            JsonElement obj = document.RootElement;
            if (obj.ValueKind != JsonValueKind.Object)
            {
                return null;
            }
            string? Text(string name) => obj.TryGetProperty(name, out JsonElement value)
                && value.ValueKind == JsonValueKind.String ? value.GetString() : null;
            if (Text("schema") != Schema)
            {
                return null;
            }
            string? version = Text("version");
            string? channel = Text("channel");
            string? baseUrl = Text("base_url");
            string? releaseSha = Text("release_sha256");
            string? fromVersion = Text("from_version");
            string? datFp = Text("dat_folders_fingerprint");
            string? preparedUtc = Text("prepared_utc");
            if (version is null || !PlayerRelease.IsVersion(version)
                || channel is null || !PlayerRelease.Channels.Contains(channel)
                || string.IsNullOrEmpty(baseUrl)
                || releaseSha is null || !IsHex64(releaseSha)
                || fromVersion is null || !PlayerRelease.IsVersion(fromVersion)
                || datFp is null || !IsHex64(datFp)
                || string.IsNullOrEmpty(preparedUtc))
            {
                return null;
            }
            Dictionary<string, long>? fileStamps = null;
            if (obj.TryGetProperty("file_stamps", out JsonElement stampsEl) && stampsEl.ValueKind == JsonValueKind.Object)
            {
                fileStamps = new Dictionary<string, long>(StringComparer.Ordinal);
                foreach (JsonProperty prop in stampsEl.EnumerateObject())
                {
                    if (prop.Value.ValueKind == JsonValueKind.Number && prop.Value.TryGetInt64(out long ticks))
                    {
                        fileStamps[prop.Name] = ticks;
                    }
                }
            }
            return new Receipt(version, channel, baseUrl, releaseSha, fromVersion, datFp, preparedUtc, fileStamps);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or JsonException or InvalidOperationException)
        {
            return null;
        }
    }

    /// <summary>Atomically write <c>prepared-update.json</c> after every DAT folder and component
    /// for the new version has finished preparing.</summary>
    public static void Write(string root, Receipt receipt)
    {
        using MemoryStream buffer = new();
        using (Utf8JsonWriter writer = new(buffer, new JsonWriterOptions { Indented = true }))
        {
            writer.WriteStartObject();
            writer.WriteString("base_url", receipt.BaseUrl);
            writer.WriteString("channel", receipt.Channel);
            writer.WriteString("dat_folders_fingerprint", receipt.DatFoldersFingerprint);
            if (receipt.FileStamps is { Count: > 0 })
            {
                writer.WriteStartObject("file_stamps");
                foreach ((string key, long ticks) in receipt.FileStamps.OrderBy(kv => kv.Key, StringComparer.Ordinal))
                {
                    writer.WriteNumber(key, ticks);
                }
                writer.WriteEndObject();
            }
            writer.WriteString("from_version", receipt.FromVersion);
            writer.WriteString("prepared_utc", receipt.PreparedUtc);
            writer.WriteString("release_sha256", receipt.ReleaseSha256);
            writer.WriteString("schema", Schema);
            writer.WriteString("version", receipt.Version);
            writer.WriteEndObject();
        }
        string text = Encoding.UTF8.GetString(buffer.ToArray()).Replace("\r\n", "\n") + "\n";
        PlayerLayout.WriteAtomically(ReceiptPath(root), Encoding.ASCII.GetBytes(text));
    }

    /// <summary>Remove <c>prepared-update.json</c> if present (ignoring transient file errors).</summary>
    public static void Clear(string root)
    {
        try
        {
            string path = ReceiptPath(root);
            if (File.Exists(path))
            {
                File.Delete(path);
            }
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
        }
    }

    /// <summary>Deterministic SHA-256 over the channel, base URL, configured DAT folders (in order),
    /// each folder's <c>.dat</c> file sizes and UTC timestamps, and any active server overlay.
    /// Any edit to channel, DAT folders, or DAT files changes this fingerprint immediately.</summary>
    public static string ComputeDatFoldersFingerprint(string root, PlayerLayout.UpdateSettings settings)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        void Feed(string part)
        {
            byte[] bytes = Encoding.UTF8.GetBytes(part);
            hash.AppendData(BitConverter.GetBytes(bytes.Length));
            hash.AppendData(bytes);
        }

        Feed("MattekarPreparedDatFoldersV1");
        Feed(settings.Channel);
        Feed(settings.BaseUrl);
        Feed(settings.DatDirectory ?? "");

        IReadOnlyList<PlayerDatFolder> folders = settings.DatFolders
            ?? (settings.DatDirectory is string legacy
                ? [new PlayerDatFolder(PlayerDatFolders.LegacyId, "Existing DAT folder", legacy)]
                : []);
        foreach (PlayerDatFolder folder in folders.OrderBy(item => item.Id, StringComparer.Ordinal))
        {
            Feed($"folder:{folder.Id}");
            string fullPath = SafeFullPath(folder.Path);
            Feed(fullPath.ToUpperInvariant());
            FeedDatStamps(Feed, fullPath);
        }

        string cacheDirectory = PlayerLayout.CacheDirectory(root);
        string? overlay = MapSourceIdentityProcess.LastServerOverlay(cacheDirectory);
        Feed($"overlay:{overlay ?? ""}");
        if (overlay is not null && Directory.Exists(overlay))
        {
            FeedDatStamps(Feed, overlay);
        }

        return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }

    private static void FeedDatStamps(Action<string> feed, string directory)
    {
        if (!Directory.Exists(directory))
        {
            feed("missing");
            return;
        }
        try
        {
            foreach (string file in Directory.EnumerateFiles(directory, "*.dat")
                         .OrderBy(path => Path.GetFileName(path), StringComparer.OrdinalIgnoreCase))
            {
                FileInfo info = new(file);
                feed($"{info.Name.ToLowerInvariant()}:{info.Length}:{info.LastWriteTimeUtc.Ticks}");
            }
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            feed("unreadable");
        }
    }

    /// <summary>Record <c>LastWriteTimeUtc.Ticks</c> for every large (&gt; <see cref="AlwaysHashMaxBytes"/>)
    /// release file and prepared Local artifact right after Phase 2 completes (when every file has just
    /// been SHA-256 verified by the installer and pack activation).</summary>
    public static Dictionary<string, long> CaptureFileStamps(string root, string version, PlayerReleaseManifest release)
    {
        Dictionary<string, long> stamps = new(StringComparer.Ordinal);
        string versionDir = PlayerLayout.VersionDirectory(root, version);
        foreach (ReleaseFile file in release.Files)
        {
            if (file.Size <= AlwaysHashMaxBytes)
            {
                continue;
            }
            string target = ChannelInstaller.TargetPath(versionDir, file.Path);
            FileInfo info = new(target);
            if (info.Exists && !info.Attributes.HasFlag(FileAttributes.ReparsePoint) && info.Length == file.Size)
            {
                stamps["rel:" + file.Path] = info.LastWriteTimeUtc.Ticks;
            }
        }
        CaptureLocalFileStamps(versionDir, stamps);
        return stamps;
    }

    private static void CaptureLocalFileStamps(string versionDir, Dictionary<string, long> stamps)
    {
        string localRoot = Path.Combine(versionDir, "game", "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        if (!Directory.Exists(localRoot))
        {
            return;
        }
        string sourcesPath = Path.Combine(localRoot, "sources.json");
        if (File.Exists(sourcesPath))
        {
            try
            {
                using JsonDocument doc = JsonDocument.Parse(File.ReadAllBytes(sourcesPath));
                if (doc.RootElement.TryGetProperty("slots", out JsonElement slots) && slots.ValueKind == JsonValueKind.Array)
                {
                    foreach (JsonElement slot in slots.EnumerateArray())
                    {
                        string? key = slot.TryGetProperty("key", out JsonElement keyEl) && keyEl.ValueKind == JsonValueKind.String
                            ? keyEl.GetString() : null;
                        if (!string.IsNullOrEmpty(key))
                        {
                            CaptureSlotFileStamps(Path.Combine(localRoot, key), key, stamps);
                        }
                    }
                }
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException)
            {
            }
            return;
        }
        CaptureSlotFileStamps(localRoot, "legacy", stamps);
    }

    private static void CaptureSlotFileStamps(string slotDir, string slotPrefix, Dictionary<string, long> stamps)
    {
        string activePath = Path.Combine(slotDir, "active.json");
        if (!File.Exists(activePath))
        {
            return;
        }
        try
        {
            using JsonDocument activeDoc = JsonDocument.Parse(File.ReadAllBytes(activePath));
            JsonElement active = activeDoc.RootElement;
            string? setRel = active.TryGetProperty("set_relative_path", out JsonElement setEl)
                && setEl.ValueKind == JsonValueKind.String ? setEl.GetString() : null;
            string? recordRel = active.TryGetProperty("install_record_path", out JsonElement recEl)
                && recEl.ValueKind == JsonValueKind.String ? recEl.GetString() : null;
            if (string.IsNullOrEmpty(setRel) || string.IsNullOrEmpty(recordRel))
            {
                return;
            }
            string setDir = Path.Combine(slotDir, setRel.Replace('/', Path.DirectorySeparatorChar));
            string recordPath = Path.Combine(slotDir, recordRel.Replace('/', Path.DirectorySeparatorChar));
            if (!Directory.Exists(setDir) || !File.Exists(recordPath))
            {
                return;
            }
            using JsonDocument recDoc = JsonDocument.Parse(File.ReadAllBytes(recordPath));
            JsonElement rec = recDoc.RootElement;
            void StampEntry(JsonElement entry)
            {
                string? rel = entry.TryGetProperty("name", out JsonElement nameEl)
                    && nameEl.ValueKind == JsonValueKind.String ? nameEl.GetString() : null;
                long expectedBytes = entry.TryGetProperty("bytes", out JsonElement bytesEl)
                    && bytesEl.TryGetInt64(out long parsed) ? parsed : -1;
                if (string.IsNullOrEmpty(rel) || expectedBytes <= AlwaysHashMaxBytes)
                {
                    return;
                }
                string artifactPath = Path.Combine(setDir, rel.Replace('/', Path.DirectorySeparatorChar));
                FileInfo info = new(artifactPath);
                if (info.Exists && !info.Attributes.HasFlag(FileAttributes.ReparsePoint) && info.Length == expectedBytes)
                {
                    stamps[$"local:{slotPrefix}/{rel}"] = info.LastWriteTimeUtc.Ticks;
                }
            }
            foreach (string singleKind in new[] { "envelope", "catalog" })
            {
                if (rec.TryGetProperty(singleKind, out JsonElement single) && single.ValueKind == JsonValueKind.Object)
                {
                    StampEntry(single);
                }
            }
            foreach (string arrayKind in new[] { "containers", "loose" })
            {
                if (rec.TryGetProperty(arrayKind, out JsonElement items) && items.ValueKind == JsonValueKind.Array)
                {
                    foreach (JsonElement item in items.EnumerateArray())
                    {
                        StampEntry(item);
                    }
                }
            }
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or JsonException)
        {
        }
    }

    /// <summary>Verify that a prepared version on disk is still complete, matches the live signed
    /// channel offer, and matches every configured DAT folder and Local slot.</summary>
    public static bool VerifyReadyForSwitchOver(string root, UpdateOffer offer, out string reason)
    {
        Receipt? receipt = Read(root);
        if (receipt is null)
        {
            reason = "no valid prepared-update receipt";
            return false;
        }
        if (receipt.Version != offer.Pointer.Version)
        {
            reason = $"prepared {receipt.Version} was superseded by {offer.Pointer.Version}";
            return false;
        }
        if (receipt.Channel != offer.Pointer.Channel
            || !string.Equals(receipt.BaseUrl, offer.BaseUri.AbsoluteUri, StringComparison.Ordinal))
        {
            reason = "prepared release belongs to another channel or host";
            return false;
        }
        if (!string.Equals(receipt.ReleaseSha256, offer.Pointer.ReleaseSha256, StringComparison.OrdinalIgnoreCase))
        {
            reason = "prepared release manifest digest does not match channel pointer";
            return false;
        }
        if (receipt.FromVersion != offer.Current)
        {
            reason = $"installed version changed from {receipt.FromVersion} to {offer.Current}";
            return false;
        }
        string currentDatFp = ComputeDatFoldersFingerprint(root, offer.Settings);
        if (!string.Equals(receipt.DatFoldersFingerprint, currentDatFp, StringComparison.Ordinal))
        {
            reason = "configured DAT folders or DAT files changed since preparation";
            return false;
        }

        string versionDir = PlayerLayout.VersionDirectory(root, receipt.Version);
        if (!Directory.Exists(versionDir) || new DirectoryInfo(versionDir).Attributes.HasFlag(FileAttributes.ReparsePoint))
        {
            reason = $"prepared folder versions\\{receipt.Version} is missing";
            return false;
        }

        string manifestPath = PlayerLayout.ReleaseManifestPath(root, receipt.Version);
        if (!File.Exists(manifestPath))
        {
            reason = $"prepared release manifest versions\\{receipt.Version}.release.json is missing";
            return false;
        }
        PlayerReleaseManifest release;
        try
        {
            byte[] manifestBytes = File.ReadAllBytes(manifestPath);
            string actualSha = Convert.ToHexString(SHA256.HashData(manifestBytes)).ToLowerInvariant();
            if (!string.Equals(actualSha, offer.Pointer.ReleaseSha256, StringComparison.OrdinalIgnoreCase))
            {
                reason = "cached release manifest hash mismatch";
                return false;
            }
            release = PlayerRelease.ParseRelease(manifestBytes, offer.Pointer);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            reason = $"cached release manifest unreadable ({exception.Message})";
            return false;
        }

        // Verify every release file exists with the exact manifest byte size. Files up to 1 MiB and
        // all critical launch binaries are always SHA-256 verified; larger files (> 1 MiB) verify
        // their Phase 2 LastWriteTimeUtc stamp and fall back to SHA-256 whenever a stamp is missing
        // or moved, catching same-size writes that change the timestamp without re-hashing ~16 GB
        // of .ucas/.bin at launch (unchanged-timestamp corruption is covered by Setup's Repair).
        HashSet<string> hashVerifyPaths = new(StringComparer.OrdinalIgnoreCase)
        {
            "setup/" + PlayerLayout.FrontDoorName,
            "game/" + PlayerLayout.HostName,
            "setup/MattekarSetup.exe",
            "setup/MattekarSetup.dll",
        };
        foreach (ReleaseFile file in release.Files)
        {
            string target = ChannelInstaller.TargetPath(versionDir, file.Path);
            FileInfo info = new(target);
            if (!info.Exists || info.Attributes.HasFlag(FileAttributes.ReparsePoint) || info.Length != file.Size)
            {
                reason = $"prepared release file missing or changed: {file.Path}";
                return false;
            }
            bool mustHash = file.Size <= AlwaysHashMaxBytes
                || hashVerifyPaths.Contains(file.Path)
                || receipt.FileStamps is null
                || !receipt.FileStamps.TryGetValue("rel:" + file.Path, out long recordedTicks)
                || info.LastWriteTimeUtc.Ticks != recordedTicks;
            if (mustHash && !FileMatchesSha256(target, file.Sha256))
            {
                reason = $"prepared release file digest mismatch: {file.Path}";
                return false;
            }
        }

        if (PlayerLayout.HostPath(versionDir) is null)
        {
            reason = $"prepared release is missing game\\{PlayerLayout.HostName}";
            return false;
        }

        // Verify committed Local sets for every configured DAT folder.
        if (!VerifyPreparedLocalSets(versionDir, offer.Settings, receipt.FileStamps, out reason))
        {
            return false;
        }

        reason = "verified";
        return true;
    }

    private static bool VerifyPreparedLocalSets(string versionDir, PlayerLayout.UpdateSettings settings,
                                                IReadOnlyDictionary<string, long>? fileStamps, out string reason)
    {
        string localRoot = Path.Combine(versionDir, "game", "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        if (!Directory.Exists(localRoot))
        {
            reason = "prepared Local content directory is missing";
            return false;
        }
        string sourcesPath = Path.Combine(localRoot, "sources.json");
        if (File.Exists(sourcesPath))
        {
            return VerifyKeyedLocalSlots(localRoot, sourcesPath, settings, fileStamps, out reason);
        }
        // Legacy (unkeyed) layout: require top-level active.json + install record + loose files.
        return VerifySingleLocalDirectory(localRoot, "legacy", fileStamps, out reason);
    }

    private static bool VerifyKeyedLocalSlots(string localRoot, string sourcesPath,
                                              PlayerLayout.UpdateSettings settings,
                                              IReadOnlyDictionary<string, long>? fileStamps, out string reason)
    {
        try
        {
            using JsonDocument doc = JsonDocument.Parse(File.ReadAllBytes(sourcesPath));
            if (!doc.RootElement.TryGetProperty("slots", out JsonElement slots) || slots.ValueKind != JsonValueKind.Array)
            {
                reason = "prepared Local sources.json has no slot list";
                return false;
            }
            Dictionary<string, string> slotKeysByDat = new(StringComparer.OrdinalIgnoreCase);
            foreach (JsonElement slot in slots.EnumerateArray())
            {
                string? dat = slot.TryGetProperty("dat", out JsonElement datEl) && datEl.ValueKind == JsonValueKind.String
                    ? datEl.GetString() : null;
                string? key = slot.TryGetProperty("key", out JsonElement keyEl) && keyEl.ValueKind == JsonValueKind.String
                    ? keyEl.GetString() : null;
                string? overlay = slot.TryGetProperty("overlay", out JsonElement ovEl) && ovEl.ValueKind == JsonValueKind.String
                    ? ovEl.GetString() : null;
                if (string.IsNullOrEmpty(dat) || string.IsNullOrEmpty(key))
                {
                    reason = "prepared Local sources.json has an incomplete slot entry";
                    return false;
                }
                if (overlay is null)
                {
                    slotKeysByDat[SafeFullPath(dat)] = key;
                }
                string slotDir = Path.Combine(localRoot, key);
                if (!VerifySingleLocalDirectory(slotDir, key, fileStamps, out reason))
                {
                    return false;
                }
            }
            // Confirm EVERY configured DAT folder has a verified slot (never partial!).
            IReadOnlyList<PlayerDatFolder> folders = settings.DatFolders
                ?? (settings.DatDirectory is string legacy
                    ? [new PlayerDatFolder(PlayerDatFolders.LegacyId, "Existing DAT folder", legacy)]
                    : []);
            foreach (PlayerDatFolder folder in folders)
            {
                string full = SafeFullPath(folder.Path);
                if (!slotKeysByDat.ContainsKey(full))
                {
                    reason = $"configured DAT folder is missing from prepared Local slots: {folder.Name}";
                    return false;
                }
            }
            if (slotKeysByDat.Count == 0)
            {
                reason = "prepared Local sources.json has no base slots";
                return false;
            }
            reason = "verified";
            return true;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or JsonException or InvalidOperationException)
        {
            reason = $"prepared Local sources.json unreadable ({exception.Message})";
            return false;
        }
    }

    private static bool VerifySingleLocalDirectory(string slotDir, string slotPrefix,
                                                   IReadOnlyDictionary<string, long>? fileStamps, out string reason)
    {
        string activePath = Path.Combine(slotDir, "active.json");
        if (!File.Exists(activePath))
        {
            reason = $"prepared Local active.json missing in {Path.GetFileName(slotDir)}";
            return false;
        }
        try
        {
            using JsonDocument activeDoc = JsonDocument.Parse(File.ReadAllBytes(activePath));
            JsonElement active = activeDoc.RootElement;
            string? setRel = active.TryGetProperty("set_relative_path", out JsonElement setEl)
                && setEl.ValueKind == JsonValueKind.String ? setEl.GetString() : null;
            string? recordRel = active.TryGetProperty("install_record_path", out JsonElement recEl)
                && recEl.ValueKind == JsonValueKind.String ? recEl.GetString() : null;
            string? recordSha = active.TryGetProperty("install_record_sha256", out JsonElement recShaEl)
                && recShaEl.ValueKind == JsonValueKind.String ? recShaEl.GetString() : null;
            if (string.IsNullOrEmpty(setRel) || string.IsNullOrEmpty(recordRel))
            {
                reason = "prepared Local active.json is missing required paths";
                return false;
            }
            string setDir = Path.Combine(slotDir, setRel.Replace('/', Path.DirectorySeparatorChar));
            string recordPath = Path.Combine(slotDir, recordRel.Replace('/', Path.DirectorySeparatorChar));
            if (!Directory.Exists(setDir) || !File.Exists(recordPath))
            {
                reason = "prepared Local set or install record is missing";
                return false;
            }
            byte[] recordBytes = File.ReadAllBytes(recordPath);
            if (!string.IsNullOrEmpty(recordSha)
                && !string.Equals(Convert.ToHexString(SHA256.HashData(recordBytes)).ToLowerInvariant(),
                                  recordSha, StringComparison.OrdinalIgnoreCase))
            {
                reason = "prepared Local install record digest mismatch";
                return false;
            }
            using JsonDocument recDoc = JsonDocument.Parse(recordBytes);
            JsonElement rec = recDoc.RootElement;
            bool VerifyArtifactSlot(JsonElement entry, string kind, out string failReason)
            {
                string? rel = entry.TryGetProperty("name", out JsonElement nameEl)
                    && nameEl.ValueKind == JsonValueKind.String ? nameEl.GetString() : null;
                long expectedBytes = entry.TryGetProperty("bytes", out JsonElement bytesEl)
                    && bytesEl.TryGetInt64(out long parsed) ? parsed : -1;
                string? expectedSha = entry.TryGetProperty("sha256", out JsonElement shaEl)
                    && shaEl.ValueKind == JsonValueKind.String ? shaEl.GetString() : null;
                if (string.IsNullOrEmpty(rel) || expectedBytes < 0)
                {
                    failReason = $"prepared Local install record has invalid {kind} entry";
                    return false;
                }
                string artifactPath = Path.Combine(setDir, rel.Replace('/', Path.DirectorySeparatorChar));
                FileInfo info = new(artifactPath);
                if (!info.Exists || info.Attributes.HasFlag(FileAttributes.ReparsePoint) || info.Length != expectedBytes)
                {
                    failReason = $"prepared Local {kind} artifact missing or changed: {rel}";
                    return false;
                }
                bool mustHash = expectedBytes <= AlwaysHashMaxBytes
                    || fileStamps is null
                    || !fileStamps.TryGetValue($"local:{slotPrefix}/{rel}", out long recordedTicks)
                    || info.LastWriteTimeUtc.Ticks != recordedTicks;
                if (mustHash)
                {
                    if (string.IsNullOrEmpty(expectedSha) || !FileMatchesSha256(artifactPath, expectedSha))
                    {
                        failReason = $"prepared Local {kind} artifact digest mismatch: {rel}";
                        return false;
                    }
                }
                failReason = "";
                return true;
            }
            foreach (string singleKind in new[] { "envelope", "catalog" })
            {
                if (rec.TryGetProperty(singleKind, out JsonElement single) && single.ValueKind == JsonValueKind.Object)
                {
                    if (!VerifyArtifactSlot(single, singleKind, out reason))
                    {
                        return false;
                    }
                }
            }
            foreach (string arrayKind in new[] { "containers", "loose" })
            {
                if (rec.TryGetProperty(arrayKind, out JsonElement items) && items.ValueKind == JsonValueKind.Array)
                {
                    foreach (JsonElement item in items.EnumerateArray())
                    {
                        if (!VerifyArtifactSlot(item, arrayKind, out reason))
                        {
                            return false;
                        }
                    }
                }
            }
            reason = "verified";
            return true;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or JsonException or InvalidOperationException)
        {
            reason = $"prepared Local metadata unreadable ({exception.Message})";
            return false;
        }
    }

    /// <summary>Commit a verified prepared update immediately at launch (front door + current.json +
    /// Apps &amp; Features + shortcuts + retire old versions). Caller holds <c>setup.lock</c>.</summary>
    public static bool TrySwitchOver(string root, UpdateOffer offer, Action<string> log, out string? failure)
    {
        failure = null;
        if (!VerifyReadyForSwitchOver(root, offer, out string reason))
        {
            log($"prepared update not ready ({reason}); falling back to normal update");
            Clear(root);
            failure = reason;
            return false;
        }
        string version = offer.Pointer.Version;
        string versionDir = PlayerLayout.VersionDirectory(root, version);
        string manifestPath = PlayerLayout.ReleaseManifestPath(root, version);
        long releaseSizeBytes;
        try
        {
            PlayerReleaseManifest release = PlayerRelease.ParseRelease(File.ReadAllBytes(manifestPath), offer.Pointer);
            releaseSizeBytes = release.SizeBytes;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            Clear(root);
            failure = exception.Message;
            log($"prepared release manifest failed before switch-over: {exception.Message}");
            return false;
        }

        string? earlierFrontDoor = null;
        try
        {
            earlierFrontDoor = PlayerLayout.PlaceFrontDoor(root, versionDir, log);
            PlayerLayout.WriteCurrent(root, offer.Pointer.Channel, version, offer.Current);
            log($"switched over to prepared Mattekar {version} (from {offer.Current})");
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            try
            {
                PlayerLayout.RestoreFrontDoor(root, earlierFrontDoor);
            }
            catch (Exception restoreError) when (restoreError is IOException or UnauthorizedAccessException)
            {
                log($"could not restore earlier front door from {earlierFrontDoor}: {restoreError.Message}");
            }
            Clear(root);
            failure = exception.Message;
            log($"switch-over to prepared {version} failed ({exception.Message}); falling back to normal update");
            return false;
        }

        // Post-commit housekeeping never fails an already-committed switch-over.
        Clear(root);
        try
        {
            UninstallEntry entry = UninstallEntry.ForThisUser();
            if (entry.TryRegister(root, version, releaseSizeBytes) is string unregistered)
            {
                log($"Apps & Features entry not updated: {unregistered}");
            }
            if (PlayerLayout.IsLegacyRoot(root) || PlayerLayout.DefaultRootChannel(root) is not null)
            {
                StartMenuShortcut shortcut = StartMenuShortcut.ForThisUser(offer.Pointer.Channel);
                shortcut.TryWrite(root);
                StartMenuShortcut setupShortcut = PlayerLayout.IsLegacyRoot(root)
                    ? StartMenuShortcut.ForThisUser() : shortcut;
                setupShortcut.TryWriteSetup(root);
                shortcut.TryWriteSupport(root, version);
                if (PlayerLayout.IsLegacyRoot(root))
                {
                    StartMenuShortcut.ForThisUser().TryWriteSupport(root, version, onlyIfOwned: true);
                }
            }
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            log($"post-switch registration warning: {exception.Message}");
        }
        try
        {
            PlayerLayout.CommitFrontDoor(root);
            IReadOnlyList<string> retired = PlayerLayout.RetireVersions(root, [version], log);
            if (retired.Count > 0)
            {
                log($"retired {string.Join(", ", retired)}");
            }
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            log($"post-switch retirement warning: {exception.Message}");
        }
        return true;
    }

    private static bool FileMatchesSha256(string path, string expectedHex)
    {
        try
        {
            using FileStream stream = File.OpenRead(path);
            string actual = Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();
            return string.Equals(actual, expectedHex, StringComparison.OrdinalIgnoreCase);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static bool IsHex64(string value) =>
        value.Length == 64 && value.All(ch => (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'));

    private static string SafeFullPath(string path)
    {
        try
        {
            return Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
        }
        catch (Exception)
        {
            return path;
        }
    }
}
