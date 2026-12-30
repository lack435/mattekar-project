using System.IO;
using System.Text;
using ACSetupWizard;

// #10425: running out of memory is not the fault of the player's DAT files.
internal static partial class Program
{
    private static async Task AMemoryShortageHasItsOwnTitleAsync()
    {
        using TestDirectory scratch = new();
        using TestRegistry registry = new();
        string? previousRegistry = Environment.GetEnvironmentVariable(UninstallEntry.ParentVariable);
        try
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, registry.Parent);
            string marks = Directory.CreateDirectory(Path.Combine(scratch.Path, "marks")).FullName;
            string processor = $"""
                import sys
                from pathlib import Path
                if (Path({System.Text.Json.JsonSerializer.Serialize(marks)}) / "memory").exists():
                    print("[ACPACK] out_of_memory", flush=True)
                print("[ACPACK] dat_error The reason.", flush=True)
                sys.exit(1)
                """;
            SyntheticRelease release = new(new Dictionary<string, byte[]>
            {
                ["setup/Mattekar.exe"] = PatternBytes(256, 81),
                ["game/MattekarHost.exe"] = PatternBytes(256, 82),
                ["tools/rendition/cookless_content_pack_v1.py"] = Encoding.UTF8.GetBytes(processor),
                ["tools/rendition/dat_source_v1.py"] = Encoding.ASCII.GetBytes("# keyed\n"),
            }, "2026.12.24.1");
            string keyPath = Path.Combine(scratch.Path, "key.b64");
            File.WriteAllText(keyPath, Convert.ToBase64String(release.PublicKey));
            string dat = GameFolder(scratch.Path, "dats");
            await using HostedReleaseLoopbackServer server = new(release.Hosted);
            await OnUiThreadAsync(async () =>
            {
                MainWindow window = new(new StartOptions
                {
                    Root = Path.Combine(scratch.Path, "install"), DatDir = dat,
                    ChannelUrl = server.BaseUrl + "channels/stable.json", TrustKeyPath = keyPath,
                });
                string memory = Path.Combine(marks, "memory");
                File.WriteAllText(memory, "");
                window.FinishRun(await window.InstallAsync(CancellationToken.None));
                Equal("Your PC ran out of memory", window.DoneTitle.Text, "a memory shortage is named");
                Equal("The reason.", window.DoneText.Text, "with the processor's words");

                File.Delete(memory);
                window.FinishRun(await window.InstallAsync(CancellationToken.None));
                Equal("Setup cannot use your Asheron's Call files", window.DoneTitle.Text, "a later DAT problem is not taken for one");
                return 0;
            });
        }
        finally
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, previousRegistry);
        }
    }
}
