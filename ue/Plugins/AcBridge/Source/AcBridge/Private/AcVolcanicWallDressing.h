#pragma once

#include "AcDryGround.h"
#include "AcRegionalScenery.h"
#include "AcWorldStreamer.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace AcVolcanicWall
{
	// Append-only HISM layout: the existing snow/history/variation slots remain 0..2.
	inline constexpr int32 CoverageNormalSlot = 3;
	inline constexpr int32 OutcropSlot = 4;
	inline constexpr int32 CustomDataFloats = 5;

	inline bool IsSpecies(const FString& Species)
	{
		return Species.StartsWith(TEXT("species/volcanic-wall-"), ESearchCase::CaseSensitive);
	}

	inline bool IsCalderaBlock(uint32 Word)
	{
		return (Word >> 8) >= 0xB7 && (Word >> 8) <= 0xBB &&
			(Word & 255) >= 0xEF && (Word & 255) <= 0xF3;
	}

	inline void AppendCustomData(TArray<float>& Data, const FString& Species, const FTransform& Transform)
	{
		if (!IsSpecies(Species)) { return; }
		Data.Add(Transform.GetRotation().GetAxisZ().Z);
		Data.Add(0.0f);
	}

	inline bool IsComponent(const UInstancedStaticMeshComponent& Component)
	{
		return Component.ComponentHasTag(TEXT("volcanic-wall"));
	}

	inline bool BindTerrain(UAcWorldStreamer& Streamer, uint32 Word,
		UInstancedStaticMeshComponent& Component)
	{
		AActor* Terrain = Streamer.GetTerrainActorForBiome(Word);
		UStaticMeshComponent* Surface = Terrain ? Terrain->FindComponentByClass<UStaticMeshComponent>() : nullptr;
		if (!Surface || !Surface->GetMaterial(0)) { return false; }
		UAcRegionalScenerySubsystem* Scenery = Terrain->GetWorld() ? Terrain->GetWorld()->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr;
		Component.SetMaterial(0, Scenery ? Scenery->GetDryGround().FindShared(*Surface) : Surface->GetMaterial(0));
		return true;
	}
}
