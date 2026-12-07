#pragma once

#include "UObject/Object.h"
#include "Containers/Array.h"
#include "Math/Vector.h"
#include "AcOlthoiMembraneMotion.generated.h"

class USkeletalMeshComponent;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;

struct FAcMembraneReleaseSample
{
	double AgeSeconds = -1.0;
	float Strength = 0.0f;
};

/** The accepted presentation clock; native animation supplies the opening fraction. */
class FAcMembraneRelease final
{
public:
	explicit FAcMembraneRelease(float Threshold = 0.6f);
	FAcMembraneReleaseSample Update(float Opening, double DeltaSeconds);
	void Reset();
private:
	float ReleaseThreshold = 0.6f;
	float PreviousOpening = 0.0f;
	float OpeningSpeed = 0.0f;
	bool bInitialized = false;
	FAcMembraneReleaseSample Sample;
};

/** Per-instance native-part transforms and release clocks for the saved membrane materials. */
UCLASS()
class UAcOlthoiMembraneMotion final : public UObject
{
	GENERATED_BODY()
public:
	bool Initialize(USkeletalMeshComponent& NativeSource,
		const TArray<TObjectPtr<UStaticMeshComponent>>& Pieces);
	void Update();
	void Reset();
private:
	struct FWeb
	{
		int32 OwnerPart = 0;
		int32 NeighborPart = 0;
		int32 MaterialIndex = 0;
		float MiddleWeight = 0.5f;
		FVector RootA = FVector::ZeroVector;
		FVector RootB = FVector::ZeroVector;
		FVector RestRows[3] = {FVector::ForwardVector, FVector::RightVector, FVector::UpVector};
		FVector RestPosition = FVector::ZeroVector;
		FVector HeldMiddleInSource = FVector::ZeroVector;
		bool bHasHeldMiddle = false;
		FAcMembraneRelease Release;
	};
	UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;
	TArray<FWeb> Webs;
	double PreviousSeconds = 0.0;
};
