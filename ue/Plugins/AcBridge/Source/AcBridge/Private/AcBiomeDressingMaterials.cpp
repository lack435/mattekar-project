#include "AcBiomeDressingDomain.h"
#include "AcVolcanicWallDressing.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"

void UAcBiomeDressingDomain::RefreshSurfaceShaderMaterials(UAcWorldStreamer& InStreamer)
{
	const auto Refresh = [this, &InStreamer](uint32 Word, UInstancedStaticMeshComponent* Component)
	{
		if (!Component) { return; }
		if (AcVolcanicWall::IsComponent(*Component) || Component->ComponentHasTag(TEXT("terrain-outcrop")))
		{
			AcVolcanicWall::BindTerrain(InStreamer, Word, *Component);
			return;
		}
		// The tier refresh may swap or rewrite the MID; night-dimmed grass keeps its authored tint.
		UMaterialInstanceDynamic* Before = Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0));
		const FLinearColor* Base = Before ? NightGrassMaterials.Find(Before) : nullptr;
		const FLinearColor AuthoredTint = Base ? *Base : FLinearColor::White;
		InStreamer.RefreshSurfaceWeatherMaterialsForTier(Component);
		UMaterialInstanceDynamic* After = Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0));
		if (Base && After)
		{
			After->SetVectorParameterValue(TEXT("BiomeColorTint"), AuthoredTint);
			RegisterNightGrassMaterial(*After);
		}
	};
	for (TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
	{
		AActor* Actor = Pair.Value.Actor.Get();
		if (!Actor) { continue; }
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Actor);
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			Refresh(Pair.Key, Component);
		}
	}
	if (PendingBlock)
	{
		for (const TWeakObjectPtr<UInstancedStaticMeshComponent>& Weak : PendingBlock->Components)
		{
			Refresh(PendingBlock->Landblock, Weak.Get());
		}
	}
}
