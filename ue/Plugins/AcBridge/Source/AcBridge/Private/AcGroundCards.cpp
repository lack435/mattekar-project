#include "AcGroundCards.h"

#include "AcBridgeLog.h"
#include "AcDryGround.h"
#include "AcRegionalScenery.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstance.h"
#include "StaticMeshResources.h"
#include "Util/AcPlacePipelines.h"

static TAutoConsoleVariable<bool> CVarNearGroundCards(TEXT("ac.Terrain.NearGroundCards"), true,
	TEXT("Prepare the ground's Lumen card pipelines only for landblocks near the camera (applies as blocks stream in)."));

using FGroundParents = TArray<UMaterialInterface*, TInlineAllocator<2>>;

static FGroundParents FindParents(const UStaticMeshComponent& Block)
{
	FGroundParents Parents;
	for (int32 Slot = 0; Slot < Block.GetNumMaterials(); ++Slot)
	{
		const UMaterialInstance* Material = Cast<UMaterialInstance>(Block.GetMaterial(Slot));
		if (Material && Material->Parent && FAcDryGround::DrawsSlot(Block, Slot))
		{
			Parents.AddUnique(Material->Parent);
		}
	}
	return Parents;
}

static bool HasCards(const UStaticMeshComponent& Block)
{
	const UStaticMesh* Mesh = Block.GetStaticMesh();
	const FStaticMeshRenderData* RenderData = Mesh ? Mesh->GetRenderData() : nullptr;
	return RenderData && !RenderData->LODResources.IsEmpty() && RenderData->LODResources[0].CardRepresentationData;
}

/** Low draws without Lumen, and needs none of these pipelines. */
static bool UsesLumen()
{
	static const IConsoleVariable* const Indirect = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.DiffuseIndirect.Allow"));
	static const IConsoleVariable* const Reflections = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.Reflections.Allow"));
	return !Indirect || !Reflections || Indirect->GetInt() != 0 || Reflections->GetInt() != 0;
}

bool FAcGroundCards::IsNearOnly()
{
	return CVarNearGroundCards.GetValueOnGameThread();
}

double FAcGroundCards::FindDistanceSquared(const UStaticMeshComponent& Block, const FVector& Camera)
{
	return Block.Bounds.GetBox().ComputeSquaredDistanceToPoint(Camera);
}

void FAcGroundCards::Update(TConstArrayView<UStaticMeshComponent*> Blocks, const FVector& Camera)
{
	const bool bNearOnly = IsNearOnly();
	if (bNearOnly && !UsesLumen())
	{
		return;
	}
	bool bCompiling = UpdateRequests();
	UStaticMeshComponent* Next = nullptr;
	double NextDistance = FMath::Square(AheadCm);
	UStaticMeshComponent* Ahead = nullptr;
	double AheadDistance = NextDistance;
	for (UStaticMeshComponent* Block : Blocks)
	{
		if (Block->bAffectDynamicIndirectLighting)
		{
			continue;
		}
		// On a first visit a block's cards take many seconds to build: its pipeline compiles meanwhile.
		const bool bHasCards = HasCards(*Block);
		if (!bNearOnly)
		{
			if (bHasCards)
			{
				Block->SetAffectDynamicIndirectLighting(true);
			}
			continue;
		}
		const double Distance = FindDistanceSquared(*Block, Camera);
		if (Distance >= FMath::Square(AheadCm))
		{
			continue;
		}
		bool bAsked = true;
		for (UMaterialInterface* Parent : FindParents(*Block))
		{
			if (!Grounds.Contains(Parent))
			{
				if (Distance < FMath::Square(RangeCm))
				{
					Ask(*Parent, *Block);
					bCompiling = true;
				}
				else
				{
					bAsked = false;
				}
			}
		}
		if (!bAsked && Distance < AheadDistance)
		{
			Ahead = Block;
			AheadDistance = Distance;
		}
		if (bHasCards && Distance < NextDistance && IsReady(*Block))
		{
			Next = Block;
			NextDistance = Distance;
		}
	}
	if (Next)
	{
		Next->SetAffectDynamicIndirectLighting(true);
		UE_LOG(LogAcWorldStream, Verbose, TEXT("ground cards: a landblock joins Lumen at %.0f m"), FMath::Sqrt(NextDistance) / 100.0);
	}
	if (Ahead && !bCompiling && PipelineStateCache::NumActivePrecacheRequests() == 0)
	{
		for (UMaterialInterface* Parent : FindParents(*Ahead))
		{
			if (!Grounds.Contains(Parent))
			{
				Ask(*Parent, *Ahead);
			}
		}
	}
}

bool FAcGroundCards::IsReady(const UStaticMeshComponent& Block) const
{
	const FGroundParents Parents = FindParents(Block);
	return !Parents.IsEmpty() && AreReady(TArray<const UMaterialInterface*, TInlineAllocator<2>>(Parents));
}

bool FAcGroundCards::Prepare(UMaterialInterface& Parent, const UStaticMeshComponent& Block)
{
	if (!IsNearOnly() || !UsesLumen())
	{
		return true;
	}
	if (!Grounds.Contains(&Parent))
	{
		Ask(Parent, Block);
	}
	return AreReady({&Parent});
}

void FAcGroundCards::PrepareChange(UMeshComponent& Surface, TConstArrayView<const UMaterialInterface*> Parents) const
{
	if (IsNearOnly() && Surface.bAffectDynamicIndirectLighting && Surface.IsA<UStaticMeshComponent>() && !AreReady(Parents))
	{
		Surface.SetAffectDynamicIndirectLighting(false);
	}
}

bool FAcGroundCards::AreReady(TConstArrayView<const UMaterialInterface*> Parents) const
{
	for (const UMaterialInterface* Parent : Parents)
	{
		const FGround* Ground = Grounds.Find(const_cast<UMaterialInterface*>(Parent));
		if (!Ground || !Ground->bReady)
		{
			return false;
		}
	}
	return true;
}

void FAcGroundCards::Ask(UMaterialInterface& Parent, const UStaticMeshComponent& Block)
{
	// Medium: behind everything something on screen waits for.
	FGround& Ground = Grounds.Add(&Parent);
	Ground.Compiling = UAcRegionalScenerySubsystem::RequestGroundPipelines(Parent, &Block, EPSOPrecachePriority::Medium, /*bLumenCards=*/true);
	Ground.bShadersMissing = !UAcRegionalScenerySubsystem::HasGroundShaders(Parent);
	UE_LOG(LogAcWorldStream, Verbose, TEXT("ground cards: %s asked for"), *Parent.GetName());
}

bool FAcGroundCards::UpdateRequests()
{
	bool bCompiling = false;
	for (auto It = Grounds.CreateIterator(); It; ++It)
	{
		FGround& Ground = It.Value();
		const UMaterialInterface* Parent = It.Key().Get();
		if (!Parent)
		{
			It.RemoveCurrent();
			continue;
		}
		if (Ground.bReady)
		{
			continue;
		}
		if (AcUtil::CountCompiling(Ground.Compiling) > 0 || !UAcRegionalScenerySubsystem::HasGroundShaders(*Parent))
		{
			bCompiling = true;
		}
		else if (Ground.bShadersMissing)
		{
			It.RemoveCurrent(); // The request found no shaders to compile a pipeline from: ask again.
		}
		else
		{
			Ground.bReady = true;
			UE_LOG(LogAcWorldStream, Verbose, TEXT("ground cards: %s ready"), *Parent->GetName());
		}
	}
	return bCompiling;
}
