using UnrealBuildTool;

public class MattekarContentBootstrap : ModuleRules
{
	public MattekarContentBootstrap(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bWarningsAsErrors = true;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "Json" });
		PrivateDependencyModuleNames.AddRange(new string[] { "PakFile", "Projects" });
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "..", "MattekarRendition", "Public"));
		PrivateDefinitions.Add("MATTEKARRENDITION_API=");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
