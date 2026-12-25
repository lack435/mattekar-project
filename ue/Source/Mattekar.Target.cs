using UnrealBuildTool;

public class MattekarTarget : TargetRules
{
	public MattekarTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		// Match the source engine's defaults (its editor build products are shared
		// with our editor target, so warning-level settings must agree).
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		// Keep unity-blob assembly deterministic (no working-set exclusions).
		// Note: the hang-prone `git status` working-set probes are suppressed
		// separately via SourceFileWorkingSet Provider=None in the checked-in
		// ue/Saved/UnrealBuildTool/BuildConfiguration.xml -- UBT spawns them
		// before target rules are read, so this flag alone does not stop them.
		bUseAdaptiveUnityBuild = false;
		// Keep logging in Shipping builds (off by default in UE). Deliberate for this
		// project: the distribution audience is enthusiasts running a locally-generated
		// content pak (ADR 0004) -- a silent exe is undiagnosable for them and for us,
		// and validation (manifest-load counts, pak mounts) needs the log. Changes
		// engine compile flags, so Shipping needs its own build environment. Test takes the
		// same switch: tools/motion_perf.py reads its markers from the game log, and Test has
		// check() off as Shipping does while keeping the CSV profiler.
		if (Target.Configuration == UnrealTargetConfiguration.Shipping ||
			Target.Configuration == UnrealTargetConfiguration.Test)
		{
			bUseLoggingInShipping = true;
			BuildEnvironment = TargetBuildEnvironment.Unique;
		}
		ExtraModuleNames.Add("Mattekar");
	}
}
