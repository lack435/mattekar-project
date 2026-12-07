using UnrealBuildTool;

// Runtime, cooker-less mesh-representation generation (issue #1009).
//
// Purpose: generate mesh distance fields and Lumen mesh cards at runtime on the player's
// machine for the DAT-derived static corpus meshes -- what lets the shipped Lumen remaster
// (ADR 0041, issue #1139) render cookless content. ADR 0041 owns the accepted design.
//
// The signed-distance-field math itself is a self-contained CPU/embree computation that in
// stock UE lives in the editor-only MeshUtilities module (behind WITH_EDITOR). This module
// exists to host an un-gated copy of that builder in a Runtime module that links embree
// directly, exposing a small arrays-in / FDistanceFieldVolumeData-out API.
public class MattekarMeshRepresentation : ModuleRules
{
	public MattekarMeshRepresentation(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Match the AcBridge modules' zero-warnings gate, scoped to this module so it never
		// forces /WX onto recompiled engine modules. See AcBridge.Build.cs for the rationale.
		bWarningsAsErrors = true;
		CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Off;

		PublicDependencyModuleNames.AddRange(new string[] { "Core" });

		// Engine: FDistanceFieldVolumeData (DistanceFieldAtlas.h) + FStaticMeshLODResources.
		// RenderCore/RHI: render-data types the DF volume references.
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject", "Engine", "RenderCore", "RHI",
			// GetTangentBasisFrisvad + shared mesh math used by the vendored card builder.
			"MeshUtilitiesCommon",
		});

		// Embree is an External third-party module with no editor/target gating (see
		// Engine/Source/ThirdParty/Intel/Embree/Embree.Build.cs): it sets USE_EMBREE=1 and
		// USE_EMBREE_MAJOR_VERSION=4 on Win64, links embree4.lib, and stages embree4.dll as a
		// delay-loaded RuntimeDependency. Adding it here is what makes runtime SDF generation
		// linkable in a packaged, cooker-less game -- the core of the #1009 feasibility claim.
		AddEngineThirdPartyPrivateStaticDependencies(Target, "Embree");
	}
}
