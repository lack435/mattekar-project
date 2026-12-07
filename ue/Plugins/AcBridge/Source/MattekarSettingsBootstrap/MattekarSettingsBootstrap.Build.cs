using UnrealBuildTool;

public class MattekarSettingsBootstrap : ModuleRules
{
	public MattekarSettingsBootstrap(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bWarningsAsErrors = true;
		CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Off;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "Json" });
		// IDXGISwapchainProvider (RHI/Public/Windows) for the swapchain-provider arbiter (ADR 0042 stage 4).
		PrivateDependencyModuleNames.Add("RHI");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
