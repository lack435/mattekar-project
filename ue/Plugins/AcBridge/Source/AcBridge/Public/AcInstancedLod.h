#pragma once

class IConsoleVariable;
class UInstancedStaticMeshComponent;
class UObject;
class UStaticMesh;

// Instanced components swap LODs where a plain component would (#4285).
//
// A plain static mesh component picks its level by the asset's bounds sphere, which an import's
// bounds extension (wind padding) enlarges. A hierarchical instanced component picks it by the
// render data's own sphere plus its materials' MaxWorldPositionOffsetDisplacement
// (HierarchicalInstancedStaticMesh.cpp), so a padded mesh drawn instanced swapped 2-7x nearer
// than its screen sizes say. Every instanced component the plugin creates for world art goes
// through MatchComponentSwaps once its mesh, materials and instances are set, so authored screen
// sizes mean the same distance however the mesh is drawn (docs/lod-audit.md).
namespace AcInstancedLod
{
	// The InstanceLODDistanceScale that makes this component swap at the plain-component
	// distance: asset bounds radius over (render-data radius + material WPO), both at the
	// instances' average scale as the hierarchical proxy takes it. 1 when unknown.
	ACBRIDGE_API float MatchScale(const UInstancedStaticMeshComponent& Component);

	// Applies MatchScale (or 1 while ac.Foliage.MatchInstancedLods is 0) and tags the component
	// so the console variable can re-apply it. A GPU-scene component also takes the quality
	// tier's foliage.LODDistanceScale, which the engine applies to hierarchical ones only. Call after the instances are added, and again after
	// changing the mesh, materials or instance scales.
	ACBRIDGE_API void MatchComponentSwaps(UInstancedStaticMeshComponent& Component);

	// A new instanced component for world art (scenery, trees, ground cover, stones, building
	// additions): a plain instanced component, drawn through the GPU scene with GPU culling and
	// per-instance LOD, or the hierarchical one under ac.Foliage.GpuInstancing 0. The hierarchical
	// proxy culls and batches every component on the render thread for every view each frame, which
	// at a few thousand resident components is most of the render thread in a town (#4568). The
	// GPU-scene path relies on the engine fork's bucketed VSM culling buffers: without them a
	// turning camera reallocated several hundred MB per frame once dense ground cover or road
	// paving cast shadows, and frames stalled while VRAM overflowed (docs/building-ue.md).
	ACBRIDGE_API UInstancedStaticMeshComponent* NewComponent(UObject& Outer);

	// Seeds the component's PerInstanceRandom from StableKey, a value naming what the component draws
	// (landblock, model, batch). Left unseeded, the engine hashes the component's object path, whose
	// numbered suffix follows spawn order, so the same tree took a different variation (and an Autumn
	// wetland crown a different turn) from one run to the next (#8586). Call before registering.
	ACBRIDGE_API void SeedVariation(UInstancedStaticMeshComponent& Component, uint64 StableKey);

	// Hierarchical components rebuild their cluster tree after every instance change unless told
	// to wait; staging code adds instances in slices, then builds once. No-ops on a plain component.
	ACBRIDGE_API void DeferTreeBuild(UInstancedStaticMeshComponent& Component);
	ACBRIDGE_API void BuildTree(UInstancedStaticMeshComponent& Component);

	// GPU-scene instanced dithered LOD cross-fade (#9873): off by default (editor, beta, stable),
	// on by default on the test channel only via ApplyLodFadeStartupDefault, with a runtime off
	// switch (ac.Foliage.LodFade).
	ACBRIDGE_API bool IsLodFadeEnabled();
	ACBRIDGE_API bool ApplyLodFadeChannelDefault(IConsoleVariable& Variable, const FString& Channel);
	ACBRIDGE_API void ApplyLodFadeStartupDefault();
}
