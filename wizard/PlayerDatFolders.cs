using System.Buffers;
using System.IO;
using System.Text;
using System.Text.Json;

namespace ACSetupWizard;

public sealed record PlayerDatFolder(string Id, string Name, string Path);

internal static class PlayerDatFolders
{
    internal const string RetailId = "retail";
    internal const string LegacyId = "legacy";
    internal const string RetailWorldSource = "2072-982-994";

    internal static PlayerDatFolder? Default(IReadOnlyList<PlayerDatFolder>? folders) =>
        folders?.FirstOrDefault(folder => folder.Id == RetailId)
        ?? folders?.FirstOrDefault(folder => folder.Id == LegacyId);

    internal static IReadOnlyList<PlayerDatFolder>? Read(JsonElement settings)
    {
        if (!settings.TryGetProperty("dat_folders", out JsonElement encoded))
        {
            return null;
        }
        if (encoded.ValueKind != JsonValueKind.String)
        {
            throw new InvalidDataException("DAT folders must be stored as a JSON string");
        }
        using JsonDocument document = JsonDocument.Parse(encoded.GetString()!);
        JsonElement list = document.RootElement;
        if (list.ValueKind != JsonValueKind.Array)
        {
            throw new InvalidDataException("DAT folders must be an array");
        }

        List<PlayerDatFolder> folders = [];
        HashSet<string> ids = new(StringComparer.Ordinal);
        foreach (JsonElement row in list.EnumerateArray())
        {
            string? id = ReadString(row, "id");
            string? name = ReadString(row, "name");
            string? path = ReadString(row, "path");
            if (id is null || !IsId(id) || !ids.Add(id) || string.IsNullOrWhiteSpace(name)
                || string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path))
            {
                throw new InvalidDataException("DAT folder entries need unique IDs, names and absolute paths");
            }
            folders.Add(new(id, name, path));
        }
        return folders;
    }

    internal static void Write(Utf8JsonWriter writer, IReadOnlyList<PlayerDatFolder> folders)
    {
        // Retained hosts only accept primitive values in update.json.
        ArrayBufferWriter<byte> buffer = new();
        using (Utf8JsonWriter list = new(buffer))
        {
            list.WriteStartArray();
            foreach (PlayerDatFolder folder in folders)
            {
                list.WriteStartObject();
                list.WriteString("id", folder.Id);
                list.WriteString("name", folder.Name);
                list.WriteString("path", folder.Path);
                list.WriteEndObject();
            }
            list.WriteEndArray();
        }
        writer.WriteString("dat_folders", Encoding.UTF8.GetString(buffer.WrittenSpan));
    }

    internal static IReadOnlyList<PlayerDatFolder> RecordDefault(IReadOnlyList<PlayerDatFolder>? folders,
        string path, string? unpatchedWorldSource)
    {
        string fullPath = Path.GetFullPath(path);
        if (Default(folders) is PlayerDatFolder current)
        {
            return folders!.Select(folder => folder.Id == current.Id ? folder with { Path = fullPath } : folder).ToArray();
        }

        bool retail = unpatchedWorldSource == RetailWorldSource;
        return [.. folders ?? [], retail ? new(RetailId, "Retail", fullPath)
                                        : new(LegacyId, "Existing DAT folder", fullPath)];
    }

    private static bool IsId(string id) => id.Length is > 0 and <= 64
        && id.All(character => character is >= 'a' and <= 'z' or >= '0' and <= '9' or '-' or '_');

    private static string? ReadString(JsonElement row, string name) =>
        row.ValueKind == JsonValueKind.Object && row.TryGetProperty(name, out JsonElement value)
        && value.ValueKind == JsonValueKind.String ? value.GetString() : null;
}
