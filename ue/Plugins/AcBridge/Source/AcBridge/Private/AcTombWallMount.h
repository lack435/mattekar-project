#pragma once

#include "Components/ActorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "AcTombWallMount.generated.h"

struct FAcEnvCell;
class UMaterialInstanceDynamic;

struct FAcTombWallSample
{
	FVector Position{ForceInit};
	FVector Normal{ForceInit};
	FVector2D Uv{ForceInit};
	FVector2D Gradient{ForceInit};
	FLinearColor Tint{ForceInit};
	double Back = 0.;
};

struct FAcTombWallCut
{
	TWeakObjectPtr<UStaticMeshComponent> Draw;
	TWeakObjectPtr<UMaterialInterface> Finish;
	FTransform Frame = FTransform::Identity;
	uint32 Neighbor = 0;
	int32 Axis = 0;
	int32 Inside = 1;
	int32 Front = 1;
	int32 Kind = 0;
	double Plane = 0.;
	bool bDoorway = false;
	bool bPassage = false;
	TArray<FAcTombWallSample> Rows;
};

struct FAcTombJointFinish
{
	TWeakObjectPtr<UMaterialInstanceDynamic> Material;
	uint32 Checksum = 0;
	int32 Layers = 0;
};

struct FAcTombJointReturn
{
	TWeakObjectPtr<UStaticMeshComponent> Peer;
	TWeakObjectPtr<USceneComponent> Cap;
};

UCLASS()
class UAcTombWallMount final : public UActorComponent
{
	GENERATED_BODY()

	friend class UAcTombWallJoints;
	uint32 Cell = 0;
	TArray<FAcTombWallCut> Cuts;
	TMap<TWeakObjectPtr<UStaticMeshComponent>, FAcTombJointFinish> Finishes;
	TMap<int32,FAcTombJointReturn> Returns;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
};
