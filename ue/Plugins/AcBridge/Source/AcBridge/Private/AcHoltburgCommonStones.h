#pragma once
#include "Containers/Array.h"
#include "CoreTypes.h"
class AActor;
class UInstancedStaticMeshComponent;
struct FAcCharacterSceneClearing;
// Both leave Clearings free, as the rest of the ground cover does.
UInstancedStaticMeshComponent* AddHoltburgCommonStones(AActor& Owner, uint32 Word, bool bVisible,
	const TArray<FAcCharacterSceneClearing>& Clearings);
UInstancedStaticMeshComponent* AddHoltburgContact(AActor& Owner, uint32 Word, bool bGrass,
	const TArray<FAcCharacterSceneClearing>& Clearings);
// The stones are built on a hidden staging actor with their camera body prepared but its query off,
// so they cannot stop the camera before they draw (#2804). Turn the query on when the actor reveals.
void RevealHoltburgStoneCamera(AActor& Owner);
