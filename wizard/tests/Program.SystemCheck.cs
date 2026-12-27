using ACSetupWizard;

internal static partial class Program
{
    private const ulong NvidiaDriver59186 = (32UL << 48) | (0UL << 32) | (15UL << 16) | 9186UL;

    private static GpuCaps CapableCard() => new()
    {
        Description = "Fake capable card",
        VendorId = 0x10DE,
        DriverVersion = NvidiaDriver59186,
        DedicatedMemory = 11UL << 30,
        DeviceCreated = true,
        FeatureLevel = 0xC100,
        ShaderModel = 0x67,
        ShaderModelQueryCeiling = 0x69,
        WaveOps = true,
        TypedAtomic64 = true,
        TypedAtomic64Queried = true,
        ResourceBindingTier = 3,
    };

    private static SystemFacts Facts(params GpuCaps[] adapters) =>
        new(adapters, null, 16UL << 30, 200L << 30, "drive C", 26100, true);

    /// <summary>A GTX 1080 Ti on a 2021 driver: Shader Model 6.5 and a driver below the floor.</summary>
    internal static SystemCheckReport OldPascalDriverReport() => SystemCheck.Evaluate(Facts(CapableCard() with
    {
        Description = "NVIDIA GeForce GTX 1080 Ti",
        DriverVersion = (27UL << 48) | (21UL << 32) | (14UL << 16) | 6314UL,
        ShaderModel = 0x65,
    }));

    private static Task SystemCheckEvaluatesFakeCaps()
    {
        True(SystemCheck.Evaluate(Facts(CapableCard())).Passed, "a capable computer passes");

        SystemCheckReport pascal = OldPascalDriverReport();
        Equal(2, pascal.Problems.Count, "the shader model and the driver fall short");
        Equal("Shader Model: found 6.5, needs 6.6 or newer",
              $"{pascal.Problems[0].Requirement}: found {pascal.Problems[0].Found}, needs {pascal.Problems[0].Needed}",
              "found vs needed");
        Equal("NVIDIA 463.14", pascal.Problems[1].Found, "NVIDIA's own driver number");
        Contains("Update your graphics driver (nvidia.com/drivers)", pascal.Action!, "a driver problem says update");
        Contains("found 6.5, needs 6.6", SystemCheckPrompt.Describe(pascal), "the prompt names the shortfall");

        SystemCheckReport kepler = SystemCheck.Evaluate(Facts(CapableCard() with { FeatureLevel = 0xB000, ResourceBindingTier = 1 }));
        Equal(2, kepler.Problems.Count, "feature level and binding tier fall short");
        Contains("This graphics card cannot run Mattekar", kepler.Action!, "hardware the driver cannot fix");

        True(SystemCheck.Evaluate(Facts(CapableCard() with { WaveOps = false })).Problems.Count == 1, "wave ops are required");
        True(SystemCheck.Evaluate(Facts(CapableCard() with { TypedAtomic64 = false })).Problems.Count == 1,
             "64-bit atomics are required");
        SystemCheckReport notAsked = SystemCheck.Evaluate(Facts(CapableCard() with { TypedAtomic64 = false, TypedAtomic64Queried = false }));
        True(notAsked.Passed && notAsked.Unchecked.Count == 1, "a runtime that cannot be asked about atomics is not a failure");
        SystemCheckReport intel = SystemCheck.Evaluate(Facts(CapableCard() with
        {
            VendorId = 0x8086, TypedAtomic64 = false, DriverVersion = (32UL << 48) | (101UL << 16) | 8509UL,
        }));
        True(intel.Passed && intel.Unchecked.Count == 1, "Intel's emulated atomics are left to the game");
        SystemCheckReport oldWindows = SystemCheck.Evaluate(Facts(CapableCard() with { ShaderModel = 0x65, ShaderModelQueryCeiling = 0x65 }));
        True(oldWindows.Passed && oldWindows.Unchecked.Count == 1, "a runtime that cannot ask about 6.6 is not a failure");
        True(!SystemCheck.Evaluate(Facts(CapableCard() with { DeviceCreated = false })).Passed, "no DirectX 12 device fails");
        True(!SystemCheck.Evaluate(Facts()).Passed, "no graphics card fails");
        // A laptop: the integrated card fails, the discrete one meets, and the game runs on the discrete one.
        True(SystemCheck.Evaluate(Facts(CapableCard() with { FeatureLevel = 0xB100 }, CapableCard())).Passed,
             "one capable adapter is enough");

        // Hybrid Optimus laptop: integrated GPU appears first in enumeration, discrete GPU second.
        GpuCaps intelIntegrated = CapableCard() with
        {
            Description = "Intel(R) Graphics",
            VendorId = 0x8086,
            DriverVersion = (32UL << 48) | (101UL << 16) | 8860UL,
            DedicatedMemory = 128UL << 20,
        };
        GpuCaps nvidiaDiscrete = CapableCard() with
        {
            Description = "NVIDIA GeForce RTX 5050 Laptop GPU",
            VendorId = 0x10DE,
            DriverVersion = NvidiaDriver59186,
            DedicatedMemory = 8UL << 30,
        };
        SystemCheckReport hybridBothPass = SystemCheck.Evaluate(Facts(intelIntegrated, nvidiaDiscrete));
        True(hybridBothPass.Passed, "hybrid laptop passes");
        Contains("NVIDIA GeForce RTX 5050 Laptop GPU", hybridBothPass.Found[0],
                 "discrete GPU with higher VRAM is preferred over integrated GPU");

        // Integrated GPU meets D3D12 caps but has an outdated driver; discrete GPU passes both.
        GpuCaps intelOldDriver = intelIntegrated with
        {
            DriverVersion = (31UL << 48) | (101UL << 16) | 4000UL,
        };
        SystemCheckReport hybridOldIntelDriver = SystemCheck.Evaluate(Facts(intelOldDriver, nvidiaDiscrete));
        True(hybridOldIntelDriver.Passed, "driver shortfall on integrated GPU does not fail when discrete passes");
        Contains("NVIDIA GeForce RTX 5050 Laptop GPU", hybridOldIntelDriver.Found[0],
                 "passing discrete GPU beats integrated GPU with driver shortfall");

        // Both adapters unconfirmed (e.g. older Windows runtime ceiling): higher VRAM wins.
        SystemCheckReport hybridBothUnconfirmed = SystemCheck.Evaluate(Facts(
            intelIntegrated with { ShaderModel = 0x65, ShaderModelQueryCeiling = 0x65 },
            nvidiaDiscrete with { ShaderModel = 0x65, ShaderModelQueryCeiling = 0x65 }));
        True(hybridBothUnconfirmed.Passed, "unconfirmed hybrid laptop does not block");
        Contains("NVIDIA GeForce RTX 5050 Laptop GPU", hybridBothUnconfirmed.Found[0],
                 "higher VRAM breaks ties among unconfirmed adapters");

        // Equal dedicated memory preserves enumeration order (IDXGIFactory6 high-performance preference).
        GpuCaps firstDiscrete = nvidiaDiscrete with { Description = "Preferred Discrete GPU" };
        GpuCaps secondDiscrete = nvidiaDiscrete with { Description = "Secondary Discrete GPU" };
        SystemCheckReport equalVram = SystemCheck.Evaluate(Facts(firstDiscrete, secondDiscrete));
        Contains("Preferred Discrete GPU", equalVram.Found[0], "equal VRAM preserves enumeration order");

        // Both fail: driver-fixable discrete GPU beats hardware-incapable or no-device integrated GPU.
        GpuCaps intelHardwareFail = intelIntegrated with { ResourceBindingTier = 1 };
        GpuCaps nvidiaDriverFail = nvidiaDiscrete with
        {
            ShaderModel = 0x65,
            DriverVersion = (27UL << 48) | (21UL << 32) | (14UL << 16) | 6314UL,
        };
        SystemCheckReport hybridBothFail = SystemCheck.Evaluate(Facts(intelHardwareFail, nvidiaDriverFail));
        False(hybridBothFail.Passed, "both failing still fails");
        Contains("NVIDIA GeForce RTX 5050 Laptop GPU", hybridBothFail.Found[0],
                 "driver-fixable discrete GPU is reported over hardware-incapable integrated GPU");
        Contains("Update your graphics driver", hybridBothFail.Action!,
                 "action tells the player to update the discrete GPU driver");

        SystemCheckReport noDeviceVsDriverFail = SystemCheck.Evaluate(Facts(
            intelIntegrated with { DeviceCreated = false }, nvidiaDriverFail));
        Contains("NVIDIA GeForce RTX 5050 Laptop GPU", noDeviceVsDriverFail.Found[0],
                 "adapter that created a D3D12 device is preferred over one that could not");

        // No-device discrete GPU with an outdated driver beats a device-created hardware-failing integrated GPU.
        GpuCaps nvidiaNoDeviceOldDriver = nvidiaDiscrete with
        {
            DeviceCreated = false,
            DriverVersion = (27UL << 48) | (21UL << 32) | (14UL << 16) | 6314UL,
        };
        SystemCheckReport noDeviceDiscreteVsHardwareFail = SystemCheck.Evaluate(Facts(
            intelHardwareFail, nvidiaNoDeviceOldDriver));
        False(noDeviceDiscreteVsHardwareFail.Passed, "no-device discrete vs hardware-failing integrated still fails");
        Contains("NVIDIA GeForce RTX 5050 Laptop GPU", noDeviceDiscreteVsHardwareFail.Found[0],
                 "driver-fixable no-device discrete GPU beats hardware-failing integrated GPU");
        Contains("Update your graphics driver (nvidia.com/drivers)", noDeviceDiscreteVsHardwareFail.Action!,
                 "action directs the player to update the discrete GPU driver");

        SystemCheckReport notChecked = SystemCheck.Evaluate(new SystemFacts(null, "the check took too long", 16UL << 30, null, "drive C", 26100, true));
        True(notChecked.Passed, "a check that could not run does not stop setup");
        True(SystemCheck.LogLines(notChecked).Any(line => line.StartsWith("couldn't check the graphics card", StringComparison.Ordinal)),
             "it says what it could not check");

        SystemCheckReport small = SystemCheck.Evaluate(new SystemFacts([CapableCard()], null, 4UL << 30, 5L << 30, "drive D", 17763, true));
        Equal(3, small.Problems.Count, "memory, disk and Windows fall short");
        True(SystemCheck.Evaluate(new SystemFacts([CapableCard()], null, (ulong)(7.8 * (1L << 30)), 30L << 30, "drive C", 19045, true)).Passed,
             "8 GB as Windows reports it passes");

        const long enough = (long)DiskSpace.InstallGigabytes << 30;
        True(SystemCheck.Evaluate(new SystemFacts([CapableCard()], null, 16UL << 30, enough, "drive C", 26100, true)).Passed,
             "exactly the disk space asked for passes");
        SystemCheckReport full = SystemCheck.Evaluate(
            new SystemFacts([CapableCard()], null, 16UL << 30, enough - 1, "drive C", 26100, true));
        Equal("Free disk space on drive C", full.Problems.Single().Requirement, "one byte less is a shortfall");

        Equal(null, DiskSpace.Problem("drive C", 5L << 30, 5L << 30), "an install that just fits goes on");
        Contains("on drive C. Mattekar needs about 5 GB free, and it has 4 GB",
                 DiskSpace.Problem("drive C", (5L << 30) - 1, 5L << 30)!, "a refusal names the drive and the space");
        Contains("needs about 6 GB free", DiskSpace.Problem("drive C", 5L << 30, (5L << 30) + 1)!,
                 "the space needed is rounded up");
        True(DiskSpace.AllowanceBytes(update: true, 2) >= 3 * DiskSpace.AllowanceBytes(update: true, 0),
             "an update leaves room for every source's generated files");
        return Task.CompletedTask;
    }

    /// <summary>The real check on this machine, through the child process setup uses. It must finish
    /// and report; whether this machine passes depends on its graphics card.</summary>
    private static async Task SystemCheckRunsOnThisMachine()
    {
        using TestDirectory root = new();
        SystemCheckReport report = await SystemCheck.RunAsync(root.Path, CancellationToken.None);
        foreach (string line in SystemCheck.LogLines(report))
        {
            Console.WriteLine($"  system check: {line}");
        }
        True(report.Found.Any(line => line.StartsWith("Memory:", StringComparison.Ordinal)), "memory is reported");
        False(report.Unchecked.Any(item => item.StartsWith("the graphics card", StringComparison.Ordinal)),
              "the graphics probe answered");

        False(SystemCheck.IsSettled(root.Path), "nothing is recorded before an install");
        Equal(null, SystemCheck.TryRecord(root.Path, "passed"), "the result is recorded");
        True(SystemCheck.IsSettled(root.Path), "a recorded check is not asked again");
        File.WriteAllText(Path.Combine(root.Path, SystemCheck.CacheFileName), "{\"revision\":0,\"outcome\":\"passed\"}");
        False(SystemCheck.IsSettled(root.Path), "a requirement change asks again");
    }
}
