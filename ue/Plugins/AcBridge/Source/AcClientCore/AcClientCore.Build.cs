using UnrealBuildTool;

// ADR 0059: the native client core. Everything under Public/AcCore and Private/AcCore is plain C++
// that includes no engine header, so the same sources also build outside the engine for x86 and x64
// (CMakeLists.txt beside this file, and Source/AcClientCoreTests/run_core_tests.py). Only the module
// boilerplate in Private/AcClientCoreModule.cpp touches Unreal.
public class AcClientCore : ModuleRules
{
	public AcClientCore(ReadOnlyTargetRules Target) : base(Target)
	{
		// No shared PCH: it would pull engine headers into sources that must compile without them.
		PCHUsage = PCHUsageMode.NoPCHs;
		// One translation unit per source, as in the other two builds (#5053). Each message family
		// keeps its own file-local `static` helpers, and a unity file would merge two families'
		// same-named helpers into one unit, a collision no build outside UBT can see.
		bUseUnity = false;
		bWarningsAsErrors = true;
		if (Target.LinkType == TargetLinkType.Modular)
		{
			PublicDefinitions.Add("AC_CORE_SHARED=1");
			PrivateDefinitions.Add("AC_CORE_BUILD_DLL=1");
		}
		PrivateDependencyModuleNames.Add("Core");
	}
}
