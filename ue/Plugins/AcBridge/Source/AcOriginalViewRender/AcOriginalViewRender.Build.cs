using UnrealBuildTool;

public class AcOriginalViewRender : ModuleRules
{
	public AcOriginalViewRender(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(new[] { "Core", "RHI" });
		PrivateDependencyModuleNames.AddRange(new[] { "RenderCore", "Projects" });
	}
}
