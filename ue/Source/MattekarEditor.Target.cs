using UnrealBuildTool;

public class MattekarEditorTarget : TargetRules
{
	public MattekarEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		// Match the source engine's defaults (shared editor build products require
		// the same warning-level settings as UnrealEditor).
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		// Keep unity-blob assembly deterministic (no working-set exclusions).
		// Note: the hang-prone `git status` working-set probes are suppressed
		// separately via SourceFileWorkingSet Provider=None in the checked-in
		// ue/Saved/UnrealBuildTool/BuildConfiguration.xml -- UBT spawns them
		// before target rules are read, so this flag alone does not stop them.
		bUseAdaptiveUnityBuild = false;
		ExtraModuleNames.Add("Mattekar");
		// The sample UI mod (ue/Mods) is EnabledByDefault=false so the packaged game never
		// lists it: a plugin the game lists is one it decides about at build time, and the
		// sample must install into Mods/ like any third-party mod (docs/ui-mods.md). The
		// editor still authors, cooks and tests it.
		EnablePlugins.Add("AcSampleUiMod");
	}
}
