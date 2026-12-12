using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Text.RegularExpressions;

namespace ACSetupWizard;

/// <summary>One parsed [ACPACK] marker from the processor's stdout.</summary>
public sealed record PackMark(int Phase, int Total, string Step, string Status, double Elapsed);

public sealed record DatSlotRequest(bool MakeDefault, string? OverlayDirectory = null);

/// <summary>
/// Drives the sole cookless content processor and surfaces its [ACPACK] phase markers
/// + raw log lines as events. The wizard is a THIN front-end (ADR 0004):
/// all pipeline logic lives in the processor; this class only launches, parses, and
/// kills. Marker contract:
///   [ACPACK] phase=&lt;i&gt;/&lt;n&gt; step=&lt;s&gt; status=start|ok|fail elapsed=&lt;sec&gt;
/// </summary>
public sealed class PackRunner
{
    private static readonly Regex MarkRx = new(
        @"^\[ACPACK\] phase=(\d+)/(\d+) step=(\S+) status=(start|ok|fail) elapsed=(\d+)",
        RegexOptions.Compiled);
    private static readonly Regex InputFingerprintRx = new(
        @"^\[ACPACK\] input_fingerprint ([0-9a-f]{64}:[0-9a-f]{64})$", RegexOptions.Compiled);
    private static readonly Regex ItemIconProgressRx = new(
        @"^\[ACPACK\] item_icons (\d+)/(\d+)$", RegexOptions.Compiled);
    private static readonly Regex SourceSlotRx = new(
        @"^\[cookless\] Local DAT source: ([0-9]+-[0-9]+-[0-9]+-[0-9a-f]{64})$", RegexOptions.Compiled);
    private const string ExportFailurePrefix = "[cookless] export step failed: ";
    private const string DatWarningPrefix = "[ACPACK] dat_warning ";
    private const string DatErrorPrefix = "[ACPACK] dat_error ";

    /// <summary>Cookless in-place ETA from the 2026-09-26 release rehearsal (a first install:
    /// about four minutes). Completed markers self-correct.</summary>
    public static readonly IReadOnlyDictionary<string, double> CooklessExpectedSeconds =
        new Dictionary<string, double>
    {
        ["validate"] = 5, ["base"] = 15, ["export"] = 210, ["place"] = 25,
    };

    public event Action<PackMark>? Marker;
    public event Action<string>? Line;
    internal event Action<int, int>? ItemIconProgress;

    internal int MissingLandblocks { get; private set; }
    internal string? DatError { get; private set; }
    internal string? InputFingerprint { get; private set; }
    internal string? SourceSlotKey { get; private set; }
    private Process? _proc;

    /// <summary>Resolve the single DAT-to-Local content processor.</summary>
    public static string ProcessorScript(string toolsDir)
    {
        toolsDir = Path.GetFullPath(toolsDir);
        return Path.Combine(toolsDir, "rendition", "cookless_content_pack_v1.py");
    }

    /// <summary>Cancelling stops the stamp check and waits for it to exit before the root lock is released.</summary>
    internal static async Task<bool> RefreshDatStampsAsync(string setupDirectory, string datDirectory,
        CancellationToken cancellationToken = default)
    {
        if (PlayerLayout.RootOfVersionSetup(setupDirectory) is not string root ||
            !Path.IsPathFullyQualified(datDirectory))
        {
            return false;
        }
        string version = Path.GetDirectoryName(Path.TrimEndingDirectorySeparator(setupDirectory))!;
        string tools = Path.Combine(version, "tools");
        try
        {
            using FileStream held = PlayerLayout.Lock(root);
            var start = new ProcessStartInfo
            {
                FileName = Path.Combine(version, "python", "python.exe"),
                WorkingDirectory = version,
                CreateNoWindow = true,
            };
            start.ArgumentList.Add(ProcessorScript(tools));
            start.ArgumentList.Add("--dat");
            start.ArgumentList.Add(datDirectory);
            start.ArgumentList.Add("--refresh-source-stamps");
            BoundedProcessResult result = await BoundedProcessRunner.RunAsync(start, 8192, 8192,
                TimeSpan.FromMinutes(2), "DAT stamp verification", cancellationToken);
            return result.ExitCode == 0;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
            or InvalidOperationException or System.ComponentModel.Win32Exception or TimeoutException)
        {
            return false;
        }
    }

    /// <summary>Run the processor on an ADR 0047 version folder where it stands
    /// (--in-place), with the DAT export and Local work in the shared cache folder. Returns its
    /// exit code (0/1/2, or -1 on cancel). The caller keeps the durable log (Line).</summary>
    public async Task<int> RunInPlaceAsync(string pythonExe, string toolsDir, string datDir,
                                            string cacheDir, CancellationToken ct,
                                            Func<int, bool>? confirmIncompleteDats = null,
                                            DatSlotRequest? slot = null)
    {
        MissingLandblocks = 0;
        DatError = null;
        InputFingerprint = null;
        SourceSlotKey = null;
        // Absolutize before setting WorkingDirectory: a relative tools path would
        // otherwise re-resolve against the new cwd and double the prefix.
        toolsDir = Path.GetFullPath(toolsDir);
        var psi = new ProcessStartInfo
        {
            FileName = pythonExe,
            WorkingDirectory = Path.GetDirectoryName(toolsDir) ?? toolsDir,
            UseShellExecute = false,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
              RedirectStandardInput = confirmIncompleteDats is not null,
            CreateNoWindow = true,
        };
        psi.ArgumentList.Add(ProcessorScript(toolsDir));
        psi.ArgumentList.Add("--dat"); psi.ArgumentList.Add(datDir);
        psi.ArgumentList.Add("--in-place");
        psi.ArgumentList.Add("--cache"); psi.ArgumentList.Add(cacheDir);
        if (slot is not null)
        {
            psi.ArgumentList.Add(slot.MakeDefault ? "--source-slot" : "--additional-dat-source");
            if (slot.OverlayDirectory is string overlay)
            {
                psi.ArgumentList.Add("--server-overlay");
                psi.ArgumentList.Add(overlay);
            }
            else
            {
                // An explicit root suppresses the processor's legacy cache/dat-overlay lookup.
                // The shared cache root has no server marker of its own.
                psi.ArgumentList.Add("--dat-overlay");
                psi.ArgumentList.Add(cacheDir);
            }
        }
        // The embeddable CPython reads no environment settings, but a developer's py launcher
        // would; unbuffered keeps the markers live either way.
        psi.Environment["PYTHONUNBUFFERED"] = "1";
        psi.Environment.Remove("MATTEKAR_SETUP_DAT_PROMPT");
        if (confirmIncompleteDats is not null)
        {
            psi.Environment["MATTEKAR_SETUP_DAT_PROMPT"] = "1";
        }

        List<string> exportFailures = new();
        bool declinedIncompleteDats = false;
        _proc = new Process { StartInfo = psi, EnableRaisingEvents = true };
        _proc.OutputDataReceived += (_, a) =>
        {
            if (a.Data is string line)
            {
                if (line.StartsWith(ExportFailurePrefix, StringComparison.Ordinal))
                {
                    exportFailures.Add(line);
                }
                else
                {
                    OnLine(line);
                    Match fingerprint = InputFingerprintRx.Match(line);
                    if (fingerprint.Success)
                    {
                        InputFingerprint = fingerprint.Groups[1].Value;
                    }
                    Match source = SourceSlotRx.Match(line);
                    if (source.Success)
                    {
                        SourceSlotKey = source.Groups[1].Value;
                    }
                    if (line.StartsWith(DatErrorPrefix, StringComparison.Ordinal))
                    {
                        DatError = line[DatErrorPrefix.Length..];
                    }
                    if (line.StartsWith(DatWarningPrefix, StringComparison.Ordinal)
                        && int.TryParse(line.AsSpan(DatWarningPrefix.Length), NumberStyles.None,
                            CultureInfo.InvariantCulture, out int missing) && missing > 0)
                    {
                        MissingLandblocks = missing;
                        if (confirmIncompleteDats is not null)
                        {
                            declinedIncompleteDats = ct.IsCancellationRequested || !confirmIncompleteDats(missing);
                            try
                            {
                                _proc.StandardInput.WriteLine(declinedIncompleteDats ? "cancel" : "continue");
                            }
                            catch (IOException exception)
                            {
                                Line?.Invoke($"[wizard] could not answer the DAT warning: {exception.Message}");
                            }
                        }
                    }
                }
            }
        };
        _proc.ErrorDataReceived += (_, a) => { if (a.Data is not null) OnLine(a.Data); };

        _proc.Start();
        _proc.BeginOutputReadLine();
        _proc.BeginErrorReadLine();

        using var reg = ct.Register(Kill);
        await _proc.WaitForExitAsync(CancellationToken.None);
        // WaitForExit(): the async reads may still hold the last lines.
        _proc.WaitForExit();
        int rc = ct.IsCancellationRequested || declinedIncompleteDats ? -1 : _proc.ExitCode;
        Line?.Invoke($"[wizard] processor exit: {rc}");
        // Keep the actionable details after the generic exit line in setup's log tail.
        foreach (string failure in exportFailures)
        {
            Line?.Invoke(failure);
        }
        return rc;
    }

    private void OnLine(string line)
    {
        Line?.Invoke(line);
        var m = MarkRx.Match(line);
        if (m.Success)
        {
            Marker?.Invoke(new PackMark(
                int.Parse(m.Groups[1].Value), int.Parse(m.Groups[2].Value),
                m.Groups[3].Value, m.Groups[4].Value, double.Parse(m.Groups[5].Value)));
            return;
        }
        Match icons = ItemIconProgressRx.Match(line);
        if (icons.Success &&
            int.TryParse(icons.Groups[1].Value, out int processed) &&
            int.TryParse(icons.Groups[2].Value, out int total) &&
            total > 0 && processed <= total)
        {
            ItemIconProgress?.Invoke(processed, total);
        }
    }

    /// <summary>Kill the processor and its children (the editor commandlet / UAT tree).
    /// taskkill /T walks the process tree -- Process.Kill(true) misses grandchildren
    /// spawned through cmd/bat shims.</summary>
    public void Kill()
    {
        try
        {
            if (_proc is { HasExited: false })
            {
                Process.Start(new ProcessStartInfo
                {
                    FileName = "taskkill",
                    Arguments = $"/PID {_proc.Id} /T /F",
                    UseShellExecute = false,
                    CreateNoWindow = true,
                })?.WaitForExit(10_000);
            }
        }
        catch (Exception)
        {
            // Best effort; the exit path reports -1 regardless.
        }
    }
}
