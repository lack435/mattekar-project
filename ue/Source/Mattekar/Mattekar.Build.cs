using UnrealBuildTool;

public class Mattekar : ModuleRules
{
	public Mattekar(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Zero-warnings gate for our code -- same as the AcBridge plugin modules. This game
		// module is nearly empty today, but Phase 7 UI work could land here; without this it
		// would silently bypass the gate. See AcBridge.Build.cs for the /wd4996 rationale.
		bWarningsAsErrors = true;
		CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Off;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Json", "RHI" });
	}
}
