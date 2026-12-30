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
static void OnLodFadeChanged(IConsoleVariable*);

static constexpr float LodFadeRangeDefault = 0.08f;
static constexpr float LodFadeMaxWorldWidthCmDefault = 400.0f;
static constexpr float LodFadeLargeScreenSizeDefault = 0.40f;
static bool GAcLodFadeApplied = false;

static TAutoConsoleVariable<int32> CVarLodFade(
	TEXT("ac.Foliage.LodFade"), 1,
	TEXT("GPU-scene instanced dithered LOD cross-fade (#9873).\n")
	TEXT(" 0: off, hard LOD cut\n")
	TEXT(" 1: cross-fade dithered foliage LODs (0.08 range / 400 cm cap / 0.40 taper; default)"),
	FConsoleVariableDelegate::CreateStatic(&OnLodFadeChanged), ECVF_Default);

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
	return Variable ? Variable->GetFloat() : 1.0f;
}

// r.StaticMeshLODDistanceScale (DefaultEngine.ini, #10326), which the engine applies to plain meshes and
// GPU-scene instances but not to hierarchical ones.
static float MeshLodDistanceScale()
{
	static IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.StaticMeshLODDistanceScale"));
	return Variable ? Variable->GetFloat() : 1.0f;
}

// Bare Winter trees sit on open snowy sightlines where Low's raw foliage.LODDistanceScale (0.25)
// crushes every swap into ~55 m. Remap positive foliage scales below 1.0 onto [0.82, 1.0] for bare
// trees so Low swaps stay >= 36.9 m out and >= 41 m apart while High keeps nearer 45 m first swaps (#8512).
static float EffectiveFoliageLodDistanceScale(const UInstancedStaticMeshComponent& Component, float Raw)
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	if (Raw > UE_KINDA_SMALL_NUMBER && Raw < 1.0f && Mesh && Mesh->GetName().StartsWith(TEXT("SM_Bare_")))
	{
		return FMath::Clamp(0.76f + 0.24f * Raw, 0.82f, 1.0f);
	}
	return Raw;
}

static float ScaleFor(const UInstancedStaticMeshComponent& Component)
{
	const float Match = CVarMatchInstancedLods.GetValueOnGameThread() != 0 ? AcInstancedLod::MatchScale(Component) : 1.0f;
	const float Raw = FoliageLodDistanceScale();
	const float Effective = EffectiveFoliageLodDistanceScale(Component, Raw);
	if (Cast<UHierarchicalInstancedStaticMeshComponent>(&Component))
	{
		// Engine multiplies HISM LODDistanceScale by raw foliage.LODDistanceScale; counter-scale only
		// when a positive scale was remapped so nonpositive values match both rendering paths.
		return Raw > UE_KINDA_SMALL_NUMBER && Effective != Raw ? Match * (Effective / Raw) : Match;
	}
	// The mesh scale puts plain meshes at their screen sizes' distance. Instanced art was tuned in game
	// without it, so its own scale cancels it and every swap stays where it was judged.
	return Match * Effective * MeshLodDistanceScale();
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

// A quality change sets foliage.LODDistanceScale live; re-apply once when it or the mesh scale moves.
static void OnConsoleVariablesChanged()
{
	static bool bHasApplied = false;
	static float Applied = 1.0f;
	static float AppliedMesh = 1.0f;
	const float Scale = FoliageLodDistanceScale();
	const float MeshScale = MeshLodDistanceScale();
	if (!bHasApplied || Scale != Applied || MeshScale != AppliedMesh)
	{
		bHasApplied = true;
		Applied = Scale;
		AppliedMesh = MeshScale;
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

void AcInstancedLod::SeedVariation(UInstancedStaticMeshComponent& Component, uint64 StableKey)
{
	// A 64-bit finalizer spreads neighbouring keys (adjacent landblocks, the same model) apart.
	uint64 Mixed = StableKey + 0x9E3779B97F4A7C15ull;
	Mixed = (Mixed ^ (Mixed >> 30)) * 0xBF58476D1CE4E5B9ull;
	Mixed = (Mixed ^ (Mixed >> 27)) * 0x94D049BB133111EBull;
	Mixed ^= Mixed >> 31;
	const int32 Seed = static_cast<int32>(static_cast<uint32>(Mixed >> 32));
	// Zero asks the engine to pick a seed of its own.
	Component.InstancingRandomSeed = Seed != 0 ? Seed : 1;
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

static void SyncLodFadeEngineCvars(bool bEnable)
{
	IConsoleManager& Console = IConsoleManager::Get();
	IConsoleVariable* const FadeRange = Console.FindConsoleVariable(TEXT("r.InstanceCulling.LODFadeRange"));
	IConsoleVariable* const MaxWorldWidth = Console.FindConsoleVariable(TEXT("r.InstanceCulling.LODFadeMaxWorldWidth"));
	IConsoleVariable* const LargeScreenSize = Console.FindConsoleVariable(TEXT("r.InstanceCulling.LODFadeLargeScreenSize"));
	if (bEnable)
	{
		if (FadeRange)
		{
			FadeRange->Set(LodFadeRangeDefault, ECVF_SetByGameOverride);
		}
		if (MaxWorldWidth)
		{
			MaxWorldWidth->Set(LodFadeMaxWorldWidthCmDefault, ECVF_SetByGameOverride);
		}
		if (LargeScreenSize)
		{
			LargeScreenSize->Set(LodFadeLargeScreenSizeDefault, ECVF_SetByGameOverride);
		}
		GAcLodFadeApplied = true;
	}
	else if (GAcLodFadeApplied)
	{
		if (FadeRange)
		{
			FadeRange->Unset(ECVF_SetByGameOverride);
		}
		if (MaxWorldWidth)
		{
			MaxWorldWidth->Unset(ECVF_SetByGameOverride);
		}
		if (LargeScreenSize)
		{
			LargeScreenSize->Unset(ECVF_SetByGameOverride);
		}
		GAcLodFadeApplied = false;
	}
}

static void OnLodFadeChanged(IConsoleVariable*)
{
	SyncLodFadeEngineCvars(CVarLodFade.GetValueOnGameThread() != 0);
}

bool AcInstancedLod::IsLodFadeEnabled()
{
	return CVarLodFade.GetValueOnGameThread() != 0;
}

void AcInstancedLod::ApplyLodFadeStartupDefault()
{
	if (CVarLodFade.GetValueOnGameThread() != 0)
	{
		SyncLodFadeEngineCvars(true);
	}
}
