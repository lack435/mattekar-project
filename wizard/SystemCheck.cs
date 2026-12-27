using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace ACSetupWizard;

/// <summary>
/// What Mattekar needs from the player's computer (#8128). The graphics floor is the engine's: the
/// project ships PCD3D_SM6 only, and the engine runs SM6 only on DirectX 12 feature level 12_0 with
/// Shader Model 6.6, wave operations, typed 64-bit atomics and resource binding tier 2. Anything less
/// and the game cannot start.
/// </summary>
internal static class GpuRequirements
{
    // Mirrored in ue/Plugins/AcBridge/Source/MattekarSettingsBootstrap/Private/MattekarGpuPreflight.h
    // (MattekarGpuRequirements); tools/harness/test_gpu_requirements_mirror.py compares the two, so
    // Setup and the game cannot drift.
    public const uint MinFeatureLevel = 0xC000;         // D3D_FEATURE_LEVEL_12_0
    public const uint MinShaderModel = 0x66;            // D3D_SHADER_MODEL_6_6
    public const uint MinResourceBindingTier = 2;       // D3D12_RESOURCE_BINDING_TIER_2

    // Setup's own checks. Driver floors are the engine's D3D12 deny lists (BaseHardware.ini).
    public const uint MinNvidiaDriver = 55244;          // 552.44
    public const uint MinIntelDriverMajor = 101;        // 101.5989 (Arc and 11th gen and later)
    public const uint MinIntelDriverMinor = 5989;
    public const int MinMemoryGigabytes = 8;
    public const int MinWindowsBuild = 18363;           // Windows 10 1909, the Agility SDK's floor for SM 6.6

    /// <summary>Bump when a requirement changes, so a cached result is checked again.</summary>
    public const int Revision = 1;

    public const string MinimumCard = "an NVIDIA GeForce GTX 900 series, AMD Radeon RX 400 series, or newer";
}

/// <summary>One graphics adapter as the probe saw it. Zero or false where a query failed.</summary>
internal sealed record GpuCaps
{
    public string Description { get; init; } = "";
    public uint VendorId { get; init; }
    public ulong DriverVersion { get; init; }
    public ulong DedicatedMemory { get; init; }
    public bool DeviceCreated { get; init; }
    public uint FeatureLevel { get; init; }
    public uint ShaderModel { get; init; }
    public uint ShaderModelQueryCeiling { get; init; }
    public bool WaveOps { get; init; }
    public bool TypedAtomic64 { get; init; }
    /// <summary>OPTIONS9 answered at all: a runtime older than Windows build 20348 cannot.</summary>
    public bool TypedAtomic64Queried { get; init; }
    public uint ResourceBindingTier { get; init; }
}

/// <summary>A requirement the computer falls short of: found vs needed, and whether a driver update may fix it.</summary>
internal sealed record Shortfall(string Requirement, string Found, string Needed, bool DriverMayFix = false);

internal enum GpuVerdict { Meets, Unconfirmed, Fails }

internal sealed record GpuEvaluation(GpuVerdict Verdict, IReadOnlyList<Shortfall> Shortfalls, IReadOnlyList<string> Unconfirmed);

/// <summary>Everything the check looked at. Adapters is null when the graphics probe did not answer.</summary>
internal sealed record SystemFacts(
    IReadOnlyList<GpuCaps>? Adapters,
    string? ProbeError,
    ulong MemoryBytes,
    long? FreeDiskBytes,
    string DiskName,
    int WindowsBuild,
    bool Is64BitWindows);

/// <summary>The result Setup shows: what falls short, what could not be checked, and the lines for the run log.</summary>
internal sealed record SystemCheckReport(
    IReadOnlyList<Shortfall> Problems,
    IReadOnlyList<string> Unchecked,
    IReadOnlyList<string> Found,
    string? Action)
{
    public bool Passed => Problems.Count == 0;
}

internal static class SystemCheck
{
    public const string ProbeOption = "--system-check-probe";
    public const string CacheFileName = "system-check.json";
    private const uint NvidiaVendorId = 0x10DE;
    private const uint AmdVendorId = 0x1002;
    private const uint IntelVendorId = 0x8086;
    private static readonly TimeSpan ProbeBudget = TimeSpan.FromSeconds(30);
    private static readonly JsonSerializerOptions Json = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase };

    // ---- evaluation (pure; the game's MattekarGpuPreflight::Evaluate does the same) ----

    public static string FeatureLevelText(uint level) => $"{(level >> 12) & 0xF}_{(level >> 8) & 0xF}";

    public static string ShaderModelText(uint model) => $"{model >> 4}.{model & 0xF}";

    public static GpuEvaluation Evaluate(GpuCaps caps)
    {
        List<Shortfall> shortfalls = [];
        List<string> unconfirmed = [];
        if (!caps.DeviceCreated)
        {
            shortfalls.Add(new("DirectX 12", "the driver could not start DirectX 12",
                $"DirectX 12 feature level {FeatureLevelText(GpuRequirements.MinFeatureLevel)}", DriverMayFix: true));
            if (DriverShortfall(caps) is Shortfall driverOnNoDevice)
            {
                shortfalls.Add(driverOnNoDevice);
            }
            return new(GpuVerdict.Fails, shortfalls, unconfirmed);
        }
        if (caps.FeatureLevel < GpuRequirements.MinFeatureLevel)
        {
            shortfalls.Add(new("DirectX 12 feature level", FeatureLevelText(caps.FeatureLevel),
                $"{FeatureLevelText(GpuRequirements.MinFeatureLevel)} or newer"));
        }
        if (caps.ShaderModel < GpuRequirements.MinShaderModel)
        {
            if (caps.ShaderModelQueryCeiling < GpuRequirements.MinShaderModel)
            {
                // This Windows' DirectX 12 runtime cannot be asked about 6.6; the game ships a newer one.
                unconfirmed.Add($"Shader Model {ShaderModelText(GpuRequirements.MinShaderModel)} (this version of Windows "
                                + $"reports up to {ShaderModelText(caps.ShaderModelQueryCeiling)})");
            }
            else
            {
                shortfalls.Add(new("Shader Model", ShaderModelText(caps.ShaderModel),
                    $"{ShaderModelText(GpuRequirements.MinShaderModel)} or newer", DriverMayFix: true));
            }
        }
        if (!caps.WaveOps)
        {
            shortfalls.Add(new("Wave operations", "not supported", "supported", DriverMayFix: true));
        }
        if (!caps.TypedAtomic64)
        {
            if (caps.VendorId == IntelVendorId)
            {
                unconfirmed.Add("64-bit atomics (the game checks Intel's emulated ones itself)");
            }
            else if (!caps.TypedAtomic64Queried)
            {
                unconfirmed.Add("64-bit atomics (this version of Windows cannot be asked; the game ships a newer DirectX 12 runtime)");
            }
            else
            {
                shortfalls.Add(new("64-bit atomics on typed resources", "not supported", "supported", DriverMayFix: true));
            }
        }
        if (caps.ResourceBindingTier < GpuRequirements.MinResourceBindingTier)
        {
            shortfalls.Add(new("Resource binding tier", caps.ResourceBindingTier.ToString(),
                $"{GpuRequirements.MinResourceBindingTier} or higher"));
        }
        if (DriverShortfall(caps) is Shortfall driver)
        {
            shortfalls.Add(driver);
        }
        GpuVerdict verdict = shortfalls.Count > 0 ? GpuVerdict.Fails
            : unconfirmed.Count > 0 ? GpuVerdict.Unconfirmed : GpuVerdict.Meets;
        return new(verdict, shortfalls, unconfirmed);
    }

    /// <summary>The adapter to report: best verdict (including driver floor), then closest to meeting,
    /// preferring more dedicated memory and preserving enumeration order on ties.</summary>
    public static int ChooseAdapter(IReadOnlyList<GpuCaps> adapters, IReadOnlyList<GpuEvaluation> evaluations)
    {
        if (adapters.Count != evaluations.Count)
        {
            throw new ArgumentException("Adapter and evaluation counts must match.", nameof(evaluations));
        }
        int best = -1;
        for (int index = 0; index < adapters.Count; index++)
        {
            if (best < 0 || IsBetterAdapter(adapters[index], evaluations[index], adapters[best], evaluations[best]))
            {
                best = index;
            }
        }
        return best;
    }

    private static bool IsBetterAdapter(GpuCaps candidate, GpuEvaluation candidateEval, GpuCaps current, GpuEvaluation currentEval)
    {
        if (candidateEval.Verdict != currentEval.Verdict)
        {
            return candidateEval.Verdict < currentEval.Verdict;
        }
        if (candidateEval.Verdict == GpuVerdict.Fails)
        {
            bool candidateDriverFixable = candidateEval.Shortfalls.All(shortfall => shortfall.DriverMayFix);
            bool currentDriverFixable = currentEval.Shortfalls.All(shortfall => shortfall.DriverMayFix);
            if (candidateDriverFixable != currentDriverFixable)
            {
                return candidateDriverFixable;
            }
            if (candidate.DeviceCreated != current.DeviceCreated)
            {
                return candidate.DeviceCreated;
            }
            if (candidateEval.Shortfalls.Count != currentEval.Shortfalls.Count)
            {
                return candidateEval.Shortfalls.Count < currentEval.Shortfalls.Count;
            }
        }
        return candidate.DedicatedMemory > current.DedicatedMemory;
    }

    public static string DriverText(uint vendorId, ulong version)
    {
        if (version == 0)
        {
            return "unknown";
        }
        (uint a, uint b, uint c, uint d) = DriverParts(version);
        string text = $"{a}.{b}.{c}.{d}";
        return vendorId == NvidiaVendorId ? $"{text} (NVIDIA {NvidiaDriver(version) / 100}.{NvidiaDriver(version) % 100:00})" : text;
    }

    private static (uint, uint, uint, uint) DriverParts(ulong version) =>
        ((uint)(version >> 48) & 0xFFFF, (uint)(version >> 32) & 0xFFFF, (uint)(version >> 16) & 0xFFFF, (uint)version & 0xFFFF);

    /// <summary>NVIDIA's own driver number, the last five digits: 32.0.15.9186 is 59186 (591.86).</summary>
    private static uint NvidiaDriver(ulong version)
    {
        (_, _, uint c, uint d) = DriverParts(version);
        return c % 10 * 10000 + d;
    }

    private static Shortfall? DriverShortfall(GpuCaps caps)
    {
        if (caps.DriverVersion == 0)
        {
            return null;
        }
        if (caps.VendorId == NvidiaVendorId && NvidiaDriver(caps.DriverVersion) < GpuRequirements.MinNvidiaDriver)
        {
            uint have = NvidiaDriver(caps.DriverVersion);
            return new("Graphics driver", $"NVIDIA {have / 100}.{have % 100:00}",
                $"NVIDIA {GpuRequirements.MinNvidiaDriver / 100}.{GpuRequirements.MinNvidiaDriver % 100:00} or newer", DriverMayFix: true);
        }
        (_, _, uint major, uint minor) = DriverParts(caps.DriverVersion);
        if (caps.VendorId == IntelVendorId
            && (major < GpuRequirements.MinIntelDriverMajor
                || (major == GpuRequirements.MinIntelDriverMajor && minor < GpuRequirements.MinIntelDriverMinor)))
        {
            return new("Graphics driver", $"Intel {major}.{minor}",
                $"Intel {GpuRequirements.MinIntelDriverMajor}.{GpuRequirements.MinIntelDriverMinor} or newer", DriverMayFix: true);
        }
        return null;
    }

    private static string DriverSite(uint vendorId) => vendorId switch
    {
        NvidiaVendorId => "nvidia.com/drivers",
        AmdVendorId => "amd.com/support",
        IntelVendorId => "intel.com/support",
        _ => "your graphics card maker's website",
    };

    private static string Gigabytes(double bytes) => $"{bytes / (1L << 30):0.#} GB";

    /// <summary>Everything Setup checks, in the order it reports it.</summary>
    public static SystemCheckReport Evaluate(SystemFacts facts)
    {
        List<Shortfall> problems = [];
        List<string> notChecked = [];
        List<string> found = [];
        string? action = null;

        if (facts.Adapters is null)
        {
            notChecked.Add($"the graphics card ({facts.ProbeError ?? "no answer"})");
        }
        else
        {
            List<GpuEvaluation> evaluations = facts.Adapters.Select(Evaluate).ToList();
            int chosen = ChooseAdapter(facts.Adapters, evaluations);
            if (chosen < 0)
            {
                problems.Add(new("Graphics card", "none that runs DirectX 12", "a DirectX 12 graphics card", DriverMayFix: true));
                action = $"Install your graphics card's driver. Mattekar needs {GpuRequirements.MinimumCard}.";
            }
            else
            {
                GpuCaps card = facts.Adapters[chosen];
                GpuEvaluation evaluation = evaluations[chosen];
                found.Add($"Graphics card: {card.Description} ({Gigabytes(card.DedicatedMemory)} video memory)");
                found.Add($"Driver: {DriverText(card.VendorId, card.DriverVersion)}");
                found.Add($"DirectX 12: feature level {FeatureLevelText(card.FeatureLevel)}, Shader Model "
                          + $"{ShaderModelText(card.ShaderModel)}, wave operations {(card.WaveOps ? "yes" : "no")}, "
                          + $"64-bit atomics {(card.TypedAtomic64 ? "yes" : "no")}, binding tier {card.ResourceBindingTier}");
                problems.AddRange(evaluation.Shortfalls);
                notChecked.AddRange(evaluation.Unconfirmed);
                if (problems.Count > 0)
                {
                    action = problems.All(problem => problem.DriverMayFix)
                        ? $"Update your graphics driver ({DriverSite(card.VendorId)}). If Setup still says this after "
                          + "updating, this graphics card cannot run Mattekar."
                        : $"This graphics card cannot run Mattekar. It needs {GpuRequirements.MinimumCard}.";
                }
            }
        }

        double memoryGigabytes = facts.MemoryBytes / (double)(1L << 30);
        found.Add($"Memory: {Gigabytes(facts.MemoryBytes)}");
        // Windows reports a little less than the installed memory, so 8 GB installed must pass.
        if (facts.MemoryBytes > 0 && memoryGigabytes < GpuRequirements.MinMemoryGigabytes * 0.9)
        {
            problems.Add(new("Memory", Gigabytes(facts.MemoryBytes), $"{GpuRequirements.MinMemoryGigabytes} GB"));
        }
        if (facts.FreeDiskBytes is long free)
        {
            found.Add($"Free disk space on {facts.DiskName}: {Gigabytes(free)}");
            if (free < (long)DiskSpace.InstallGigabytes << 30)
            {
                problems.Add(new($"Free disk space on {facts.DiskName}", Gigabytes(free), $"about {DiskSpace.InstallGigabytes} GB"));
            }
        }
        else
        {
            notChecked.Add($"the free disk space on {facts.DiskName}");
        }
        found.Add($"Windows: build {facts.WindowsBuild}{(facts.Is64BitWindows ? "" : " (32-bit)")}");
        if (facts.WindowsBuild < GpuRequirements.MinWindowsBuild || !facts.Is64BitWindows)
        {
            problems.Add(new("Windows", $"build {facts.WindowsBuild}{(facts.Is64BitWindows ? "" : ", 32-bit")}",
                "64-bit Windows 10 version 1909 or newer"));
        }
        return new(problems, notChecked, found, action);
    }

    // ---- gathering (never throws: what it cannot read is reported as not checked) ----

    /// <summary>The whole check for an install at root. The graphics probe runs in a child process, so a
    /// driver that crashes or hangs while DirectX starts cannot take Setup with it.</summary>
    public static async Task<SystemCheckReport> RunAsync(string root, CancellationToken ct)
    {
        (IReadOnlyList<GpuCaps>? adapters, string? probeError) = await ProbeInChildAsync(ct);
        string diskName = "the install drive";
        long? free = null;
        try
        {
            DriveInfo drive = new(Path.GetPathRoot(Path.GetFullPath(root))!);
            diskName = DiskSpace.DriveLabel(drive);
            free = drive.AvailableFreeSpace;
        }
        catch (Exception exception) when (exception is IOException or ArgumentException or UnauthorizedAccessException)
        {
        }
        return Evaluate(new SystemFacts(adapters, probeError, TotalMemoryBytes(), free, diskName,
                                        Environment.OSVersion.Version.Build, Environment.Is64BitOperatingSystem));
    }

    private static async Task<(IReadOnlyList<GpuCaps>?, string?)> ProbeInChildAsync(CancellationToken ct)
    {
        try
        {
            string executable = Environment.ProcessPath ?? throw new IOException("setup's own path is unknown");
            ProcessStartInfo start = new(executable);
            start.ArgumentList.Add(ProbeOption);
            BoundedProcessResult result = await BoundedProcessRunner.RunAsync(
                start, 1 << 16, 1 << 12, ProbeBudget, "graphics check", ct);
            if (result.ExitCode != 0)
            {
                return (null, $"the check stopped with code {result.ExitCode}");
            }
            List<GpuCaps>? adapters = JsonSerializer.Deserialize<List<GpuCaps>>(result.StandardOutput.Trim(), Json);
            return adapters is null ? (null, "the check gave no answer") : (adapters, null);
        }
        catch (Exception exception) when (exception is not OperationCanceledException || !ct.IsCancellationRequested)
        {
            return (null, exception is OperationCanceledException ? "the check took too long" : exception.Message);
        }
    }

    /// <summary>The child's side of <see cref="ProbeInChildAsync"/>: every hardware adapter's caps, as JSON on stdout.</summary>
    public static int RunProbe(TextWriter output)
    {
        output.Write(JsonSerializer.Serialize(D3D12Probe.Adapters(), Json));
        output.Flush();
        return 0;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryStatus
    {
        public uint Length;
        public uint MemoryLoad;
        public ulong TotalPhys;
        public ulong AvailPhys;
        public ulong TotalPageFile;
        public ulong AvailPageFile;
        public ulong TotalVirtual;
        public ulong AvailVirtual;
        public ulong AvailExtendedVirtual;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GlobalMemoryStatusEx(ref MemoryStatus status);

    private static ulong TotalMemoryBytes()
    {
        MemoryStatus status = new() { Length = (uint)Marshal.SizeOf<MemoryStatus>() };
        return GlobalMemoryStatusEx(ref status) ? status.TotalPhys : 0;
    }

    // ---- the per-install cache: once a root's check passed or the player went ahead, it is not asked again ----

    private sealed record CacheRecord(int Revision, string Outcome);

    public static bool IsSettled(string root)
    {
        string path = Path.Combine(root, CacheFileName);
        try
        {
            if (!File.Exists(path))
            {
                return false;
            }
            CacheRecord? record = JsonSerializer.Deserialize<CacheRecord>(File.ReadAllText(path), Json);
            return record?.Revision == GpuRequirements.Revision;
        }
        catch (Exception exception) when (CacheAccess.IsAccessDenied(exception))
        {
            CacheAccess.SetAsideFile(path);
            return false;
        }
        catch (Exception exception) when (exception is IOException or JsonException)
        {
            return false;
        }
    }

    /// <summary>Records a settled check ("passed" or "accepted"); a failure to write only means it is asked again.</summary>
    public static string? TryRecord(string root, string outcome)
    {
        byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(new CacheRecord(GpuRequirements.Revision, outcome), Json);
        return CacheAccess.TryWriteFile(Path.Combine(root, CacheFileName), bytes, out string? error) ? null : error;
    }

    /// <summary>The report as run-log lines.</summary>
    public static IEnumerable<string> LogLines(SystemCheckReport report)
    {
        foreach (string line in report.Found)
        {
            yield return line;
        }
        foreach (Shortfall problem in report.Problems)
        {
            yield return $"below the requirement: {problem.Requirement}: found {problem.Found}, needs {problem.Needed}";
        }
        foreach (string item in report.Unchecked)
        {
            yield return $"couldn't check {item}; continuing";
        }
        yield return report.Passed ? "meets Mattekar's requirements" : $"does not meet Mattekar's requirements. {report.Action}";
    }
}

/// <summary>Asks DirectX 12 what each hardware adapter supports, through the COM vtables (no DirectX
/// wrapper ships with setup). The layouts are d3d12.h and dxgi.h's.</summary>
internal static unsafe class D3D12Probe
{
    private static readonly Guid FactoryId = new("770aae78-f26f-4dba-a829-253c83d1b387");    // IDXGIFactory1
    private static readonly Guid Factory6Id = new("c1b6694f-ff09-44a9-b03c-77900a0a1d17");   // IDXGIFactory6
    private static readonly Guid Adapter1Id = new("29038f61-3839-4626-91fd-086879011a05");   // IDXGIAdapter1
    private static readonly Guid DeviceId = new("189819f1-1db6-4b57-be54-1821339b85f7");     // ID3D12Device
    private static readonly Guid DxgiDeviceId = new("54ec77fa-1377-44e6-8c32-88fd5f44c84c"); // IDXGIDevice

    private const int SlotQueryInterface = 0;
    private const int SlotRelease = 2;
    private const int SlotEnumAdapters1 = 12;              // IDXGIFactory1
    private const int SlotEnumAdapterByGpuPreference = 29; // IDXGIFactory6
    private const int SlotCheckInterfaceSupport = 9;       // IDXGIAdapter
    private const int SlotGetDesc1 = 10;                   // IDXGIAdapter1
    private const int SlotCheckFeatureSupport = 13;        // ID3D12Device

    private const uint GpuPreferenceHighPerformance = 2;   // DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE
    private const int DxgiErrorNotFound = unchecked((int)0x887A0002);

    private const int FeatureOptions = 0;
    private const int FeatureFeatureLevels = 2;
    private const int FeatureShaderModel = 7;
    private const int FeatureOptions1 = 8;
    private const int FeatureOptions9 = 37;
    private const uint AdapterFlagSoftware = 2;

    [DllImport("dxgi.dll")]
    private static extern int CreateDXGIFactory1(in Guid riid, out IntPtr factory);

    [DllImport("d3d12.dll")]
    private static extern int D3D12CreateDevice(IntPtr adapter, int minimumFeatureLevel, in Guid riid, out IntPtr device);

    [StructLayout(LayoutKind.Sequential)]
    private struct FeatureLevels
    {
        public uint Count;
        public int* Requested;
        public int MaxSupported;
    }

    private static IntPtr Slot(IntPtr instance, int slot) => (*(IntPtr**)instance)[slot];

    private static void Release(IntPtr instance)
    {
        if (instance != IntPtr.Zero)
        {
            ((delegate* unmanaged[Stdcall]<IntPtr, uint>)Slot(instance, SlotRelease))(instance);
        }
    }

    private static bool Check(IntPtr device, int feature, void* data, int size) =>
        ((delegate* unmanaged[Stdcall]<IntPtr, int, void*, uint, int>)Slot(device, SlotCheckFeatureSupport))(
            device, feature, data, (uint)size) >= 0;

    public static List<GpuCaps> Adapters()
    {
        List<GpuCaps> adapters = [];
        if (CreateDXGIFactory1(FactoryId, out IntPtr factory) < 0)
        {
            throw new IOException("DirectX could not list the graphics adapters");
        }
        try
        {
            if (!TryEnumerateByPreference(factory, adapters))
            {
                EnumerateAdapters1(factory, adapters);
            }
        }
        finally
        {
            Release(factory);
        }
        return adapters;
    }

    private static bool TryEnumerateByPreference(IntPtr factory, List<GpuCaps> adapters)
    {
        Guid factory6Id = Factory6Id;
        IntPtr factory6 = IntPtr.Zero;
        if (((delegate* unmanaged[Stdcall]<IntPtr, Guid*, IntPtr*, int>)Slot(factory, SlotQueryInterface))(
            factory, &factory6Id, &factory6) < 0 || factory6 == IntPtr.Zero)
        {
            return false;
        }
        try
        {
            var enumByPreference = (delegate* unmanaged[Stdcall]<IntPtr, uint, uint, Guid*, IntPtr*, int>)
                Slot(factory6, SlotEnumAdapterByGpuPreference);
            Guid adapter1Id = Adapter1Id;
            for (uint index = 0; ; index++)
            {
                IntPtr adapter = IntPtr.Zero;
                int hr = enumByPreference(factory6, index, GpuPreferenceHighPerformance, &adapter1Id, &adapter);
                if (hr < 0)
                {
                    if (index == 0 && hr != DxgiErrorNotFound)
                    {
                        return false;
                    }
                    break;
                }
                try
                {
                    if (Describe(adapter) is GpuCaps caps)
                    {
                        adapters.Add(caps);
                    }
                }
                finally
                {
                    Release(adapter);
                }
            }
            return true;
        }
        finally
        {
            Release(factory6);
        }
    }

    private static void EnumerateAdapters1(IntPtr factory, List<GpuCaps> adapters)
    {
        var enumAdapters = (delegate* unmanaged[Stdcall]<IntPtr, uint, IntPtr*, int>)Slot(factory, SlotEnumAdapters1);
        for (uint index = 0; ; index++)
        {
            IntPtr adapter = IntPtr.Zero;
            if (enumAdapters(factory, index, &adapter) < 0)
            {
                break;
            }
            try
            {
                if (Describe(adapter) is GpuCaps caps)
                {
                    adapters.Add(caps);
                }
            }
            finally
            {
                Release(adapter);
            }
        }
    }

    private static GpuCaps? Describe(IntPtr adapter)
    {
        // DXGI_ADAPTER_DESC1: Description[128], VendorId, DeviceId, SubSysId, Revision, three SIZE_Ts, LUID, Flags.
        byte* desc = stackalloc byte[512];
        new Span<byte>(desc, 512).Clear();
        if (((delegate* unmanaged[Stdcall]<IntPtr, byte*, int>)Slot(adapter, SlotGetDesc1))(adapter, desc) < 0)
        {
            return null;
        }
        uint vendor = *(uint*)(desc + 256);
        uint device = *(uint*)(desc + 260);
        ulong dedicated = (ulong)*(nuint*)(desc + 272);
        uint flags = *(uint*)(desc + 272 + 3 * sizeof(nuint) + 8);
        if ((flags & AdapterFlagSoftware) != 0 || (vendor == 0x1414 && device == 0x8C))
        {
            return null;   // WARP and the Microsoft Basic Render Driver are not graphics cards
        }
        long driver = 0;
        Guid dxgiDevice = DxgiDeviceId;
        bool haveDriver = ((delegate* unmanaged[Stdcall]<IntPtr, Guid*, long*, int>)Slot(adapter, SlotCheckInterfaceSupport))(
            adapter, &dxgiDevice, &driver) >= 0;
        GpuCaps caps = new()
        {
            Description = new string((char*)desc).Trim(),
            VendorId = vendor,
            DriverVersion = haveDriver ? (ulong)driver : 0,
            DedicatedMemory = dedicated,
        };
        if (D3D12CreateDevice(adapter, 0xB000, DeviceId, out IntPtr d3d) < 0)
        {
            return caps;
        }
        try
        {
            return Query(d3d, caps with { DeviceCreated = true });
        }
        finally
        {
            Release(d3d);
        }
    }

    private static GpuCaps Query(IntPtr device, GpuCaps caps)
    {
        int* requested = stackalloc int[] { 0xC200, 0xC100, 0xC000, 0xB100, 0xB000 };
        FeatureLevels levels = new() { Count = 5, Requested = requested };
        uint featureLevel = Check(device, FeatureFeatureLevels, &levels, sizeof(FeatureLevels)) ? (uint)levels.MaxSupported : 0xB000;

        // As the engine does: an older runtime rejects a shader model it does not know, so ask from the top.
        uint shaderModel = 0x51, ceiling = 0x51;
        for (int candidate = 0x69; candidate >= 0x60; candidate--)
        {
            int model = candidate;
            if (Check(device, FeatureShaderModel, &model, sizeof(int)))
            {
                shaderModel = (uint)model;
                ceiling = (uint)candidate;
                break;
            }
        }

        // D3D12_FEATURE_DATA_D3D12_OPTIONS: ResourceBindingTier is its fifth field, of fifteen.
        int* options = stackalloc int[15];
        uint bindingTier = Check(device, FeatureOptions, options, 15 * sizeof(int)) ? (uint)options[4] : 0;
        // OPTIONS1: WaveOps first, of six. OPTIONS9: AtomicInt64OnTypedResourceSupported third, of six.
        int* options1 = stackalloc int[6];
        bool waveOps = Check(device, FeatureOptions1, options1, 6 * sizeof(int)) && options1[0] != 0;
        int* options9 = stackalloc int[6];
        bool atomicsQueried = Check(device, FeatureOptions9, options9, 6 * sizeof(int));
        bool atomics = atomicsQueried && options9[2] != 0;
        return caps with
        {
            FeatureLevel = featureLevel,
            ShaderModel = shaderModel,
            ShaderModelQueryCeiling = ceiling,
            ResourceBindingTier = bindingTier,
            WaveOps = waveOps,
            TypedAtomic64 = atomics,
            TypedAtomic64Queried = atomicsQueried,
        };
    }
}
