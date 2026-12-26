using UnrealBuildTool;

public class MattekarRendition : ModuleRules
{
	public MattekarRendition(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		bWarningsAsErrors = true;
		// Engine-header C4996 diagnostics are attributed to this module's TUs and
		// would otherwise be promoted by /WX. This intentionally disables deprecation
		// diagnostics module-wide; every other project warning remains an error.
		CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Off;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new string[] {
			"SSL", "Chaos", "Json", "MattekarContentBootstrap", "RHI", "RenderCore",
			// ac.RuntimeDistanceFields / ac.RuntimeLumenCards accessors for the ADR 0033 planner.
			"MattekarMeshRepresentation",
			// FFXFrameInterpolation (vendored AMD FSR, always enabled -- ADR 0042) exposes its
			// module impl so the rendition subsystem can quiesce it under the null RHI (issue #1454).
			"FFXFrameInterpolation"
		});
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
