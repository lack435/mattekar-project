using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    // #10448: a folder whose archives share the default folder's records counts as prepared only with that archive.
    private static Task SharedArchivesNeedTheirBase()
    {
        using TestDirectory scratch = new();
        string dat = GameFolder(scratch.Path, "custom");
        string tools = Path.Combine(scratch.Path, "version", "tools");
        string local = Path.Combine(scratch.Path, "version", "game", "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        string key = "10086-10009-10002-" + new string('a', 64);
        Directory.CreateDirectory(Path.Combine(tools, "rendition"));
        File.WriteAllText(Path.Combine(tools, "rendition", "dat_source_v1.py"), "");
        string assets = Path.Combine(local, key, "Sets", "one", "AcAssets");
        Directory.CreateDirectory(Path.Combine(assets, "shared"));
        File.WriteAllText(Path.Combine(local, key, "active.json"), """{"set_relative_path":"Sets/one"}""");
        File.WriteAllText(Path.Combine(local, "sources.json"), JsonSerializer.Serialize(new
        {
            @default = key,
            slots = new[]
            {
                new
                {
                    dat, overlay = (string?)null, key, overlay_files = new Dictionary<string, object>(),
                    dat_files = Directory.GetFiles(dat, "*.dat").ToDictionary(file => Path.GetFileName(file)!, file => new
                    {
                        bytes = new FileInfo(file).Length,
                        mtime_ns = ((File.GetLastWriteTimeUtc(file) - DateTime.UnixEpoch).Ticks * 100).ToString(),
                    }),
                },
            },
        }));

        byte[] shared = new byte[300];
        BinaryPrimitives.WriteUInt16LittleEndian(shared.AsSpan(10), 1);
        BinaryPrimitives.WriteInt64LittleEndian(shared.AsSpan(24), shared.Length);
        SHA256.HashData(shared.AsSpan(0, 200)).CopyTo(shared, 200);
        byte[] archive = new byte[256];
        BinaryPrimitives.WriteUInt16LittleEndian(archive.AsSpan(10), 2);
        shared.AsSpan(200, 24).CopyTo(archive.AsSpan(232));
        File.WriteAllBytes(Path.Combine(assets, "runtime-a.accontent"), archive);
        string name = Path.Combine(assets, "shared", Convert.ToHexStringLower(shared.AsSpan(200, 8)) + ".accontent");

        Equal(null, DatFolderSlots.PreparedSlotKey(tools, dat, null), "not prepared without the shared archive");
        File.WriteAllBytes(name, shared);
        Equal(key, DatFolderSlots.PreparedSlotKey(tools, dat, null), "prepared with it");
        File.WriteAllBytes(name, shared[..^1]);
        Equal(null, DatFolderSlots.PreparedSlotKey(tools, dat, null), "nor with one cut off");
        shared[90] ^= 1;
        File.WriteAllBytes(name, shared);
        Equal(null, DatFolderSlots.PreparedSlotKey(tools, dat, null), "nor with another one");
        return Task.CompletedTask;
    }
}
