using ACSetupWizard;
using System.Text.Json;

internal static partial class Program
{
    private static Task WorldInputsFollowDatAssignments()
    {
        using TestDirectory temp = new();
        string retail = GameFolder(temp.Path, "retail");
        string custom = GameFolder(temp.Path, "custom");
        string tools = Path.Combine(temp.Path, "version", "tools");
        string local = Path.Combine(temp.Path, "version", "game", "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        Directory.CreateDirectory(local);
        const string iterations = "2072-982-994";
        string retailKey = iterations + "-" + new string('a', 64);
        string customKey = "10000-10001-994-" + new string('b', 64);
        object Slot(string path, string key) => new
        {
            dat = path, key, overlay = (string?)null,
            dat_files = Directory.EnumerateFiles(path, "*.dat").Select(file => new FileInfo(file)).ToDictionary(
                file => file.Name, file => new
                {
                    bytes = file.Length,
                    mtime_ns = (((decimal)file.LastWriteTimeUtc.Ticks - DateTime.UnixEpoch.Ticks) * 100).ToString(),
                }),
        };
        File.WriteAllBytes(Path.Combine(local, "sources.json"),
            JsonSerializer.SerializeToUtf8Bytes(new { slots = new[] { Slot(retail, retailKey), Slot(custom, customKey) } }));
        string login = Path.Combine(temp.Path, "Login");
        Directory.CreateDirectory(login);
        File.WriteAllText(Path.Combine(login, "lobby.json"),
            """{"servers":[{"host":"Example.org","port":9000,"dat_folder":"custom"}]}""");
        string endpoint = Path.Combine(PlayerLayout.CacheDirectory(temp.Path), "dat-overlay", "example.org_9000");
        string old = DatFolderSlots.ScopedOverlay(endpoint, retailKey);
        string assigned = DatFolderSlots.ScopedOverlay(endpoint, customKey);
        foreach (string overlay in new[] { old, assigned })
        {
            Directory.CreateDirectory(overlay);
            File.WriteAllText(Path.Combine(overlay, "client_portal.ovl"), "fixture");
        }
        string unpatched = DatFolderSlots.ScopedOverlay(
            Path.Combine(PlayerLayout.CacheDirectory(temp.Path), "dat-overlay", "unpatched.org_9000"), retailKey);
        Directory.CreateDirectory(unpatched);
        string emptyPatch = Path.Combine(unpatched, "client_portal.ovl");
        File.WriteAllBytes(emptyPatch, "MKDO\x01\0\0\0"u8);
        PlayerDatFolder[] folders = [new("retail", "Retail", retail), new("custom", "Custom", custom)];
        DatWorldInput[] expected = [new(retail, null, iterations), new(custom, null, "10000-10001-994"),
            new(custom, assigned)];
        True(expected.SequenceEqual(DatFolderSlots.WorldInputs(temp.Path, tools, folders, "retail")),
            "stage both bases, and the endpoint's assigned overlay");
        DatWorldInput[] extra = [expected[1], expected[2]];
        True(extra.SequenceEqual(DatFolderSlots.ExtraInputs(temp.Path, tools, folders, retail)),
            "an install refreshes the other folder and the server's patches besides its own");
        File.AppendAllText(emptyPatch, "record");
        True(DatFolderSlots.ExtraInputs(temp.Path, tools, folders, retail).Contains(new(retail, unpatched)),
            "a server is refreshed for its first patch record, not for patch files without one");
        File.Delete(emptyPatch);
        Equal(0, DatFolderSlots.ExtraInputs(Path.Combine(temp.Path, "new"), Path.Combine(temp.Path, "new"), null, retail).Length,
            "a first install has nothing else to refresh");
        File.AppendAllText(Path.Combine(custom, "client_portal.dat"), "changed DAT");
        True(DatFolderSlots.WorldInputs(temp.Path, tools, folders, "retail").All(input => input.Overlay is null),
            "an overlay for the old base is omitted after the DAT changes");
        return Task.CompletedTask;
    }

    private static Task ImportLegacyDatOverlay()
    {
        using TestDirectory temp = new();
        string dat = Path.Combine(temp.Path, "original");
        string replacement = Path.Combine(temp.Path, "replacement");
        string cache = PlayerLayout.CacheDirectory(temp.Path);
        string root = Path.Combine(cache, "dat-overlay");
        string server = Path.Combine(root, "example.org_9000");
        Directory.CreateDirectory(server);
        string patch = Path.Combine(server, "client_portal.ovl");
        File.WriteAllText(patch, "patches for original");
        File.WriteAllText(Path.Combine(root, "last-server"), "example.org_9000\n");

        Equal<string?>(null, DatFolderSlots.LegacyOverlay(cache, replacement, dat),
            "other DATs do not inherit the old patches");
        Equal(server, DatFolderSlots.LegacyOverlay(cache, dat, dat), "old export can be reused");
        DatFolderSlots.ImportLegacyOverlays(cache, dat, dat, "first-source");
        string scopedDirectory = DatFolderSlots.ScopedOverlay(server, "first-source");
        string scoped = Path.Combine(scopedDirectory, "client_portal.ovl");
        Equal("patches for original", File.ReadAllText(scoped), "patches follow the original base");
        Equal<string?>(null, DatFolderSlots.LegacyOverlay(cache, dat, dat), "later versions skip the unscoped import");
        Equal(scopedDirectory, DatFolderSlots.ServerOverlays(temp.Path, "first-source", "retail", "retail").Single(),
            "later versions still prepare the effective slot from the scoped patches");
        Equal(0, DatFolderSlots.ServerOverlays(temp.Path, "second-source", "retail", "retail").Count,
            "a different base does not inherit the migrated overlay");
        File.AppendAllText(patch, " from retained client");
        Equal("patches for original", File.ReadAllText(scoped), "retained version cannot change the scoped copy");
        DatFolderSlots.ImportLegacyOverlays(cache, replacement, replacement, "second-source");
        True(!Directory.Exists(DatFolderSlots.ScopedOverlay(server, "second-source")),
            "the old overlays migrate once");
        return Task.CompletedTask;
    }
}
