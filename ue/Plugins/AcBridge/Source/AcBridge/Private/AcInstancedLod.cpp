#include "AcInstancedLod.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "StaticMeshResources.h"
#include "UObject/UObjectIterator.h"

static const FName MatchedTag(TEXT("AcInstancedLodMatched"));

static void OnMatchChanged(IConsoleVariable*);

static TAutoConsoleVariable<int32> CVarMatchInstancedLods(
	TEXT("ac.Foliage.MatchInstancedLods"), 1,
	TEXT("1: instanced world art swaps LODs at the distance a plain component would (asset bounds, wind ")
	TEXT("padding included). 0: the engine's instanced default (geometry bounds; padded meshes swap nearer). ")
	TEXT("For A/B measurement; re-applies to resident components."),
	FConsoleVariableDelegate::CreateStatic(&OnMatchChanged), ECVF_Default);

static TAutoConsoleVariable<int32> CVarGpuInstancing(
	TEXT("ac.Foliage.GpuInstancing"), 1,
	TEXT("1: world art instanced components draw through the GPU scene (GPU culling and per-instance LOD). ")
	TEXT("0: hierarchical instanced components (CPU cluster culling per view). Applies to components ")
	TEXT("created afterwards, so restream (teleport away and back) to compare."),
	ECVF_Default);

// Scalability sets foliage.LODDistanceScale (0.25 Low, 0.5 Medium), which the engine applies to
// hierarchical components only; a GPU-scene component takes it in its own distance scale.
static float FoliageLodDistanceScale()
{
	static IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("foliage.LODDistanceScale"));
	return Variable ? FMath::Max(.01f, Variable->GetFloat()) : 1.0f;
}

static float ScaleFor(const UInstancedStaticMeshComponent& Component)
{
	const float Match = CVarMatchInstancedLods.GetValueOnGameThread() != 0 ? AcInstancedLod::MatchScale(Component) : 1.0f;
	return Cast<UHierarchicalInstancedStaticMeshComponent>(&Component) ? Match : Match * FoliageLodDistanceScale();
}

static void OnMatchChanged(IConsoleVariable*)
{
	for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
	{
		if (IsValid(*It) && It->ComponentHasTag(MatchedTag))
		{
			It->SetLODDistanceScale(ScaleFor(**It));
		}
	}
}

// A quality change sets foliage.LODDistanceScale live; re-apply once when it moves.
static void OnConsoleVariablesChanged()
{
	static float Applied = -1.0f;
	const float Scale = FoliageLodDistanceScale();
	if (Scale != Applied)
	{
		Applied = Scale;
		OnMatchChanged(nullptr);
	}
}
static FAutoConsoleVariableSink FoliageScaleSink(FConsoleCommandDelegate::CreateStatic(&OnConsoleVariablesChanged));

float AcInstancedLod::MatchScale(const UInstancedStaticMeshComponent& Component)
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
	if (!RenderData)
	{
		return 1.0f;
	}
	float MaxWorldPositionOffsetCm = 0.0f;
	for (int32 Index = 0; Index < Component.GetNumMaterials(); ++Index)
	{
		if (const UMaterialInterface* Material = Component.GetMaterial(Index))
		{
			MaxWorldPositionOffsetCm = FMath::Max(MaxWorldPositionOffsetCm,
				Material->GetMaxWorldPositionOffsetDisplacement());
		}
	}
	// The hierarchical proxy scales the sphere by its cluster tree's average instance scale (the
	// middle of the per-axis range) before adding WPO; a plain component scales the asset bounds by
	// its own. Once a tree exists it is read as the proxy reads it: in-place updates such as meso
	// culling flag it outdated but neither rebuild it nor widen its range. Every site first matches
	// before its component's first tree build, when the instances give the range it will be built with.
	const UHierarchicalInstancedStaticMeshComponent* Hierarchical =
		Cast<UHierarchicalInstancedStaticMeshComponent>(&Component);
	if (!Hierarchical)
	{
		// The GPU scene sizes each instance by its asset bounds box diagonal at the instance's own
		// scale (NaniteCullingCommon.ush ScreenSize); a plain component uses the bounds sphere.
		const FBoxSphereBounds Bounds = Mesh->GetBounds();
		const double Diagonal = Bounds.BoxExtent.Length();
		return Diagonal > UE_KINDA_SMALL_NUMBER && Bounds.SphereRadius > UE_KINDA_SMALL_NUMBER
			? static_cast<float>(Bounds.SphereRadius / Diagonal) : 1.0f;
	}
	FVector Average = FVector::ZeroVector;
	if (Hierarchical->ClusterTreePtr.IsValid() && Hierarchical->ClusterTreePtr->Num() > 0)
	{
		Average = Hierarchical->GetAverageScale();
	}
	if (Average.IsNearlyZero())
	{
		FVector MinimumScale(UE_BIG_NUMBER);
		FVector MaximumScale(-UE_BIG_NUMBER);
		FTransform Instance;
		for (int32 Index = 0; Index < Component.GetInstanceCount(); ++Index)
		{
			if (Component.GetInstanceTransform(Index, Instance, false))
			{
				MinimumScale = MinimumScale.ComponentMin(Instance.GetScale3D());
				MaximumScale = MaximumScale.ComponentMax(Instance.GetScale3D());
			}
		}
		Average = MinimumScale.X <= MaximumScale.X
			? MinimumScale + (MaximumScale - MinimumScale) * 0.5 : FVector::OneVector;
	}
	const float AverageScale = static_cast<float>(Average.GetAbsMax());
	const float InstancedRadius = RenderData->Bounds.SphereRadius * AverageScale + MaxWorldPositionOffsetCm;
	const float ComponentRadius = Mesh->GetBounds().SphereRadius * AverageScale;
	if (InstancedRadius <= UE_KINDA_SMALL_NUMBER || ComponentRadius <= UE_KINDA_SMALL_NUMBER)
	{
		return 1.0f;
	}
	return ComponentRadius / InstancedRadius;
}

void AcInstancedLod::MatchComponentSwaps(UInstancedStaticMeshComponent& Component)
{
	Component.ComponentTags.AddUnique(MatchedTag);
	Component.SetLODDistanceScale(ScaleFor(Component));
}

UInstancedStaticMeshComponent* AcInstancedLod::NewComponent(UObject& Outer)
{
	if (CVarGpuInstancing.GetValueOnGameThread() != 0)
	{
		return NewObject<UInstancedStaticMeshComponent>(&Outer);
	}
	return NewObject<UHierarchicalInstancedStaticMeshComponent>(&Outer);
}

void AcInstancedLod::DeferTreeBuild(UInstancedStaticMeshComponent& Component)
{
	if (UHierarchicalInstancedStaticMeshComponent* Hierarchical = Cast<UHierarchicalInstancedStaticMeshComponent>(&Component))
	{
		Hierarchical->bAutoRebuildTreeOnInstanceChanges = false;
	}
}

void AcInstancedLod::BuildTree(UInstancedStaticMeshComponent& Component)
{
	if (UHierarchicalInstancedStaticMeshComponent* Hierarchical = Cast<UHierarchicalInstancedStaticMeshComponent>(&Component))
	{
		Hierarchical->BuildTreeIfOutdated(/*Async=*/true, /*ForceUpdate=*/true);
	}
}
