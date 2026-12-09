using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace ACSetupWizard;

/// <summary>A channel's signed pointer (ADR 0047): which release the channel names, and the
/// SHA-256 of its updater document (#3771; null for a release published before it).</summary>
public sealed record ChannelPointer(
    string Channel, string Version, string ReleaseSha256, string Published, bool Rehearsal,
    string? Updater = null);

/// <summary>A verified updater document (#3771): the offered release's setup\ files, each a whole
/// object, with paths relative to setup\, and the one among them that applies the update.</summary>
public sealed record UpdaterManifest(string Version, string Entry, IReadOnlyList<ReleaseFile> Files);

/// <summary>The offered release is described in a form this setup does not know, so only a newer
/// setup can install it. Its message is what the player reads.</summary>
public sealed class NewerSetupNeededException(string message) : IOException(message) { }

/// <summary>One object of a release: a whole file's content, or one piece of a pieced file.</summary>
public sealed record ReleasePiece(string Sha256, long Size, bool Gzip, long StoredSize);

/// <summary>One installed file of a release: its path under versions\&lt;v&gt;\ and its object,
/// or (release format v2) its content-defined pieces joined in order, each an object; then Gzip
/// and StoredSize are unused.</summary>
public sealed record ReleaseFile(string Path, long Size, string Sha256, bool Gzip, long StoredSize,
                                 IReadOnlyList<ReleasePiece>? Pieces = null)
{
    public bool Pieced => Pieces is not null;
}

/// <summary>A verified release.json.</summary>
public sealed record PlayerReleaseManifest(
    string Version, string MapManifest, bool Rehearsal, long SizeBytes,
    IReadOnlyList<ReleaseFile> Files);

/// <summary>
/// The ADR 0047 release format as setup reads it. tools/player_release.py is the reference
/// writer and verifier; every check here mirrors one there (verify_channel, check_release_path,
/// verify_hosted), and a fixture it signed is verified by the wizard tests.
/// </summary>
public static class PlayerRelease
{
    /// <summary>v2 (#3510) lists a large file as content-defined pieces; both are read.</summary>
    public const string ReleaseSchemaV1 = "mattekar.player-release.v1";
    public const string ReleaseSchema = "mattekar.player-release.v2";
    public const string ChannelSchema = "mattekar.player-channel.v1";
    /// <summary>Frozen (#3771): every setup ever shipped reads this document to hand an update to
    /// the offered release's own setup, so its shape never changes.</summary>
    public const string UpdaterSchema = "mattekar.player-updater.v1";
    /// <summary>`test` (#7479) is unlisted: the maintainer and testers install it with a setup built
    /// for it, and promote moves beta to a release it has served. A setup from before it refuses it,
    /// which is harmless: only a test setup or a newer release's setup ever records it.</summary>
    public static readonly IReadOnlyList<string> Channels = ["stable", "beta", "test"];
    public const string TestChannel = "test";

    public static string ChannelTitle(string channel) => char.ToUpperInvariant(channel[0]) + channel[1..];

    /// <summary>The release signing key's SubjectPublicKeyInfo (base64), as
    /// `py tools\player_release.py keygen` printed it on 2026-09-27 (key id 9f2abe7fab860cea...). The
    /// private half is in the maintainer's Credential Manager (Mattekar/release-signing).
    /// player_release.PRODUCTION_PUBLIC_KEY is the same key; test_player_release checks they match.</summary>
    public const string ProductionPublicKey =
        "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEmn7eVOixDEg05rvugClIt4nqVm7qyjVog9achxjCQAODB/2/diJJFO/l5l4LayIM7UA6m09ut32zGH++VKiDXw==";

    // \z, not $: .NET's $ also matches before a final newline, which Python's fullmatch rejects.
    private static readonly Regex VersionRx = new(
        @"^(\d{4})\.(\d{2})\.(\d{2})\.([1-9]\d{0,5})\z", RegexOptions.CultureInvariant);
    private static readonly Regex ShaRx = new(@"^[0-9a-f]{64}\z", RegexOptions.CultureInvariant);
    private static readonly HashSet<string> Reserved = BuildReserved();

    public static bool IsVersion(string? version) =>
        version is not null && VersionRx.IsMatch(version);

    /// <summary>Orders two versions numerically (2026.09.26.10 is after 2026.09.26.9).</summary>
    public static int CompareVersions(string left, string right)
    {
        if (!IsVersion(left) || !IsVersion(right))
        {
            throw new InvalidDataException($"cannot order {left} and {right}: not release versions");
        }
        int[] a = left.Split('.').Select(int.Parse).ToArray();
        int[] b = right.Split('.').Select(int.Parse).ToArray();
        for (int index = 0; index < a.Length; index++)
        {
            int order = a[index].CompareTo(b[index]);
            if (order != 0)
            {
                return order;
            }
        }
        return 0;
    }

    public static bool IsSha256(string? value) => value is not null && ShaRx.IsMatch(value);

    public static string KeyId(byte[] publicKeyDer) =>
        Convert.ToHexString(ReleaseSignature.Hash(publicKeyDer)).ToLowerInvariant();

    public static string Sha256Hex(byte[] bytes) =>
        Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();

    /// <summary>A public key file: SubjectPublicKeyInfo DER, or that DER in base64.</summary>
    public static byte[] ReadPublicKey(byte[] raw)
    {
        if (raw.Length > 0 && raw[0] == 0x30)
        {
            return raw;
        }
        try
        {
            return Convert.FromBase64String(Encoding.ASCII.GetString(raw).Trim());
        }
        catch (FormatException exception)
        {
            throw new InvalidDataException("the public key is neither DER nor base64", exception);
        }
    }

    /// <summary>The pointer inside a channel document, after its signature and shape check out.</summary>
    public static ChannelPointer VerifyChannel(byte[] document, byte[] publicKeyDer, string channel) =>
        VerifyChannel(document, publicKeyDer, channel, ReleaseSignature.VerifyWithPlatform);

    internal static ChannelPointer VerifyChannel(byte[] document, byte[] publicKeyDer, string channel,
        Func<ECParameters, byte[], byte[], bool> verifyWithPlatform)
    {
        string pointerText = VerifySignedPointer(document, publicKeyDer, ChannelSchema, verifyWithPlatform);
        try
        {
            using JsonDocument parsed = JsonDocument.Parse(pointerText);
            JsonElement pointer = parsed.RootElement;
            if (pointer.ValueKind != JsonValueKind.Object
                || StringProperty(pointer, "channel") != channel
                || !IsSha256(StringProperty(pointer, "release_sha256"))
                || !pointer.TryGetProperty("rehearsal", out JsonElement rehearsal)
                || rehearsal.ValueKind is not (JsonValueKind.True or JsonValueKind.False)
                || !IsVersion(StringProperty(pointer, "version"))
                || (pointer.TryGetProperty("updater", out _) && !IsSha256(StringProperty(pointer, "updater"))))
            {
                throw new InvalidDataException($"the signed pointer is not a valid {channel} pointer");
            }
            return new ChannelPointer(
                channel, StringProperty(pointer, "version")!, StringProperty(pointer, "release_sha256")!,
                StringProperty(pointer, "published") ?? "", rehearsal.GetBoolean(),
                StringProperty(pointer, "updater"));
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException($"the signed pointer is not a valid {channel} pointer", exception);
        }
    }

    internal static string VerifySignedPointer(byte[] document, byte[] publicKeyDer, string schema,
        Func<ECParameters, byte[], byte[], bool>? verifyWithPlatform = null)
    {
        ECParameters key;
        string pointerText;
        byte[] signature;
        try
        {
            using JsonDocument parsed = JsonDocument.Parse(document);
            JsonElement root = parsed.RootElement;
            if (root.ValueKind != JsonValueKind.Object
                || StringProperty(root, "schema") != schema
                || StringProperty(root, "pointer") is not string text
                || StringProperty(root, "signature") is not string encoded)
            {
                throw new InvalidDataException("the channel document is malformed");
            }
            key = ReleaseSignature.ReadPublicKey(publicKeyDer);
            if (StringProperty(root, "key_id") != KeyId(publicKeyDer))
            {
                throw new InvalidDataException("the channel is signed with a different key");
            }
            pointerText = text;
            // Strict base64, as the reference verifier (b64decode(validate=True)): .NET would
            // otherwise skip whitespace.
            if (!encoded.All(character => char.IsAsciiLetterOrDigit(character) || character is '+' or '/' or '='))
            {
                throw new FormatException("the signature is not strict base64");
            }
            signature = Convert.FromBase64String(encoded);
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException("the channel document is malformed", exception);
        }
        catch (FormatException exception)
        {
            throw new InvalidDataException("the channel signature does not verify", exception);
        }
        if (pointerText.Any(character => character > 0x7f))
        {
            throw new InvalidDataException("the channel signature does not verify");
        }

        ReleaseSignature.RequireValid(key, Encoding.ASCII.GetBytes(pointerText), signature,
            verifyWithPlatform ?? ReleaseSignature.VerifyWithPlatform);
        return pointerText;
    }

    /// <summary>release.json, checked against the signed pointer: its SHA-256, schema and
    /// version, every entry's shape, and the Windows path rule.</summary>
    public static PlayerReleaseManifest ParseRelease(byte[] bytes, ChannelPointer pointer)
    {
        if (Sha256Hex(bytes) != pointer.ReleaseSha256)
        {
            throw new InvalidDataException("release.json does not match the signed pointer");
        }
        try
        {
            using JsonDocument parsed = JsonDocument.Parse(bytes);
            JsonElement root = parsed.RootElement;
            string? schema = root.ValueKind == JsonValueKind.Object ? StringProperty(root, "schema") : null;
            if (root.ValueKind != JsonValueKind.Object
                || schema is not (ReleaseSchemaV1 or ReleaseSchema)
                || StringProperty(root, "version") != pointer.Version)
            {
                throw new InvalidDataException("release.json is not the release the pointer names");
            }
            if (!root.TryGetProperty("rehearsal", out JsonElement rehearsal)
                || rehearsal.ValueKind is not (JsonValueKind.True or JsonValueKind.False)
                || rehearsal.GetBoolean() != pointer.Rehearsal
                || StringProperty(root, "map_manifest") is not string mapManifest
                || string.IsNullOrWhiteSpace(mapManifest)
                || !root.TryGetProperty("files", out JsonElement files)
                || files.ValueKind != JsonValueKind.Array
                || !TryLong(root, "file_count", out long fileCount)
                || !TryLong(root, "size_bytes", out long sizeBytes))
            {
                throw new InvalidDataException("release.json is malformed");
            }
            List<ReleaseFile> entries = new(files.GetArrayLength());
            Dictionary<string, ReleasePiece> objects = new(StringComparer.Ordinal);
            void Shape(ReleasePiece item)
            {
                if (objects.TryGetValue(item.Sha256, out ReleasePiece? same) && same != item)
                {
                    throw new InvalidDataException(
                        $"release.json lists object {item.Sha256} with two different shapes");
                }
                objects[item.Sha256] = item;
            }
            foreach (JsonElement file in files.EnumerateArray())
            {
                ReleaseFile entry = ParseEntry(file, schema == ReleaseSchema);
                foreach (ReleasePiece item in entry.Pieces
                         ?? [new ReleasePiece(entry.Sha256, entry.Size, entry.Gzip, entry.StoredSize)])
                {
                    Shape(item);
                }
                entries.Add(entry);
            }
            if (entries.Count == 0 || entries.Count != fileCount
                || entries.Sum(entry => entry.Size) != sizeBytes)
            {
                throw new InvalidDataException("release.json's totals do not match its files");
            }
            CheckReleasePaths(entries.Select(entry => entry.Path));
            return new PlayerReleaseManifest(pointer.Version, mapManifest, pointer.Rehearsal,
                                             sizeBytes, entries);
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException("release.json is malformed", exception);
        }
    }

    /// <summary>updater.json, checked against the signed pointer (#3771): its SHA-256, schema and
    /// version, whole-object entries, the path rule, and an entry that is one of its files. A
    /// document whose hash is signed but whose schema this setup does not know was written for a
    /// newer setup: <see cref="NewerSetupNeededException"/>.</summary>
    public static UpdaterManifest ParseUpdater(byte[] bytes, ChannelPointer pointer)
    {
        if (pointer.Updater is null || Sha256Hex(bytes) != pointer.Updater)
        {
            throw new InvalidDataException("updater.json does not match the signed pointer");
        }
        try
        {
            using JsonDocument parsed = JsonDocument.Parse(bytes);
            JsonElement root = parsed.RootElement;
            string? schema = root.ValueKind == JsonValueKind.Object ? StringProperty(root, "schema") : null;
            if (schema is not null && schema != UpdaterSchema)
            {
                throw new NewerSetupNeededException(NewerSetupNeeded(pointer.Version));
            }
            if (schema is null || StringProperty(root, "version") != pointer.Version
                || StringProperty(root, "entry") is not string entry
                || !root.TryGetProperty("files", out JsonElement files)
                || files.ValueKind != JsonValueKind.Array || files.GetArrayLength() == 0)
            {
                throw new InvalidDataException("updater.json is malformed");
            }
            List<ReleaseFile> entries = new(files.GetArrayLength());
            Dictionary<string, ReleasePiece> objects = new(StringComparer.Ordinal);
            foreach (JsonElement file in files.EnumerateArray())
            {
                if (file.ValueKind != JsonValueKind.Object || StringProperty(file, "path") is not string path
                    || file.TryGetProperty("pieces", out _))
                {
                    throw new InvalidDataException("updater.json has a malformed file entry");
                }
                ReleasePiece whole = ParseObject(file, "file entry", "updater.json");
                if (objects.TryGetValue(whole.Sha256, out ReleasePiece? same) && same != whole)
                {
                    throw new InvalidDataException($"updater.json lists object {whole.Sha256} with two different shapes");
                }
                objects[whole.Sha256] = whole;
                entries.Add(new ReleaseFile(path, whole.Size, whole.Sha256, whole.Gzip, whole.StoredSize));
            }
            CheckReleasePaths(entries.Select(file => file.Path));
            if (!entries.Any(file => file.Path == entry))
            {
                throw new InvalidDataException("updater.json's entry is not one of its files");
            }
            return new UpdaterManifest(pointer.Version, entry, entries);
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException("updater.json is malformed", exception);
        }
    }

    /// <summary>What the player reads when only a newer setup can install `version`.</summary>
    public static string NewerSetupNeeded(string version) =>
        $"Mattekar {version} needs a newer Mattekar setup than this one. Download Mattekar setup from the "
        + "Mattekar website and run it: it updates this install and keeps your settings and characters.";

    /// <summary>A release path is safe to create under versions\&lt;v&gt;\ on Windows: relative,
    /// '/'-separated, printable ASCII, no backslash or ':' (drives, streams), no empty / '.' /
    /// '..' component, no component ending in '.' or ' ' (Windows strips them) and no device
    /// name with or without an extension. The same rule as player_release.check_release_path.</summary>
    public static void CheckReleasePath(string path)
    {
        if (string.IsNullOrEmpty(path) || path.Any(character => character is < ' ' or > '~')
            || path.Contains('\\') || path.Contains(':'))
        {
            throw new InvalidDataException($"unsafe release path: {path}");
        }
        foreach (string part in path.Split('/'))
        {
            if (part is "" or "." or ".." || part[^1] is '.' or ' '
                || Reserved.Contains(part.Split('.', 2)[0].ToLowerInvariant()))
            {
                throw new InvalidDataException($"unsafe release path: {path}");
            }
        }
    }

    /// <summary>Every path safe, and no two that one Windows folder would treat as the same file.</summary>
    public static void CheckReleasePaths(IEnumerable<string> paths)
    {
        Dictionary<string, string> seen = new(StringComparer.Ordinal);
        foreach (string path in paths)
        {
            CheckReleasePath(path);
            string folded = path.ToLowerInvariant();
            if (seen.TryGetValue(folded, out string? other))
            {
                throw new InvalidDataException($"release paths collide on Windows: {other} and {path}");
            }
            seen[folded] = path;
        }
    }

    private static ReleaseFile ParseEntry(JsonElement file, bool piecesAllowed)
    {
        if (file.ValueKind != JsonValueKind.Object || StringProperty(file, "path") is not string path)
        {
            throw new InvalidDataException("release.json has a malformed file entry");
        }
        if (!file.TryGetProperty("pieces", out JsonElement pieces))
        {
            ReleasePiece whole = ParseObject(file, "file entry");
            return new ReleaseFile(path, whole.Size, whole.Sha256, whole.Gzip, whole.StoredSize);
        }
        // v2: the file is its pieces joined in order; it is never an object itself.
        if (!piecesAllowed || file.TryGetProperty("stored", out _) || file.TryGetProperty("stored_size", out _)
            || pieces.ValueKind != JsonValueKind.Array || pieces.GetArrayLength() == 0
            || !TryLong(file, "size", out long size)
            || StringProperty(file, "sha256") is not string sha || !IsSha256(sha))
        {
            throw new InvalidDataException("release.json has a malformed file entry");
        }
        List<ReleasePiece> parsed = new(pieces.GetArrayLength());
        foreach (JsonElement piece in pieces.EnumerateArray())
        {
            ReleasePiece item = ParseObject(piece, "piece");
            if (item.Size == 0)
            {
                throw new InvalidDataException("release.json has a malformed piece");
            }
            parsed.Add(item);
        }
        if (parsed.Sum(piece => piece.Size) != size)
        {
            throw new InvalidDataException($"release.json's pieces of {path} do not add up to its size");
        }
        return new ReleaseFile(path, size, sha, false, 0, parsed);
    }

    private static ReleasePiece ParseObject(JsonElement item, string what, string document = "release.json")
    {
        if (item.ValueKind != JsonValueKind.Object
            || !TryLong(item, "size", out long size)
            || StringProperty(item, "sha256") is not string sha
            || !IsSha256(sha)
            || StringProperty(item, "stored") is not ("raw" or "gzip")
            || !TryLong(item, "stored_size", out long storedSize))
        {
            throw new InvalidDataException($"{document} has a malformed {what}");
        }
        bool gzip = StringProperty(item, "stored") == "gzip";
        // gzip only when strictly smaller, so the stored size says the form.
        if (gzip ? storedSize >= size : storedSize != size)
        {
            throw new InvalidDataException($"{document} lists object {sha} with an impossible stored size");
        }
        return new ReleasePiece(sha, size, gzip, storedSize);
    }

    private static string? StringProperty(JsonElement element, string name) =>
        element.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.String
            ? value.GetString()
            : null;

    private static bool TryLong(JsonElement element, string name, out long value)
    {
        value = 0;
        return element.TryGetProperty(name, out JsonElement property)
            && property.ValueKind == JsonValueKind.Number
            && property.TryGetInt64(out value)
            && value >= 0;
    }

    private static HashSet<string> BuildReserved()
    {
        HashSet<string> names = new(StringComparer.Ordinal) { "con", "prn", "aux", "nul", "conin$", "conout$" };
        for (int digit = 0; digit < 10; digit++)
        {
            names.Add($"com{digit}");
            names.Add($"lpt{digit}");
        }
        return names;
    }
}
