#include "AcCharacterSceneCloak.h"

#include "AcBridgeLog.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

/** Built by ue/Tools/character_scene_cloak.py: a solid shape, and over it the look, a light along its outline. */
static const TCHAR* const CloakMeshPath =
	TEXT("/Game/Mattekar/RuntimeContent/CharacterScreens/SM_CharacterSceneCloak.SM_CharacterSceneCloak");
static const TCHAR* const CloakLookPath =
	TEXT("/Game/Mattekar/RuntimeContent/CharacterScreens/M_CharacterSceneCloak.M_CharacterSceneCloak");

AActor* AcCharacterSceneCloak::Spawn(UWorld& World, const FTransform& Place)
{
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AStaticMeshActor* Actor = World.SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Place, Parameters);
	if (!Actor)
	{
		return nullptr;
	}
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, CloakMeshPath);
	UMaterialInterface* Look = LoadObject<UMaterialInterface>(nullptr, CloakLookPath);
	if (!Mesh || !Look)
	{
		UE_LOG(LogAcBridge, Error, TEXT("Character scene: the cloaked figure's content is missing"));
	}
	Actor->SetMobility(EComponentMobility::Movable);
	UStaticMeshComponent& Component = *Actor->GetStaticMeshComponent();
	Component.SetStaticMesh(Mesh);
	Component.SetOverlayMaterial(Look);
	Component.SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component.SetCastShadow(false);
	Component.bAffectDistanceFieldLighting = false;
	Component.bAffectDynamicIndirectLighting = false;
	Component.bVisibleInRayTracing = false;
	Component.MarkRenderStateDirty();
	Actor->SetActorHiddenInGame(true);
	return Actor;
}
