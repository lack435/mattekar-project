#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "TimerManager.h"
#include "AcTombAtmosphere.generated.h"

class UAcAssetLibrary;
class UMaterialInterface;
class UMaterialParameterCollection;
class UNiagaraComponent;
class UNiagaraSystem;
class UStaticMesh;
class UStaticMeshComponent;

// One disturbance travels across the streamed roof pieces in this world.
UCLASS()
class UAcTombAtmosphere final : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	void AddRoof(UStaticMeshComponent& Roof, const TArray<FVector>& Sites, uint32 CellId, FName Role,
		UNiagaraSystem& DustSystem, UMaterialInterface& HazeMaterial, UStaticMesh& SphereMesh,
		UMaterialParameterCollection& WeatherCollection, UAcAssetLibrary& Library);
	void Deinitialize() override;

private:
	using FRoofKey = TWeakObjectPtr<UStaticMeshComponent>;
	struct FSite
	{
		FRoofKey Roof;
		FVector Local = FVector::ZeroVector;
		FVector World = FVector::ZeroVector;
	};
	struct FPocket
	{
		FVector Local = FVector::ZeroVector;
		float Radius = 0;
		float Flatness = 0;
		float Seed = 0;
		FRoofKey Lens;
		FRoofKey Plume;
		FVector Travel = FVector::ZeroVector;
		float Weight = 0;
	};
	struct FRoof
	{
		TArray<FVector> Sites;
		TArray<FPocket> Pockets;
	};
	struct FRelease
	{
		FSite Site;
		double Due = 0;
		float Scale = 1;
	};

	static void RemoveLens(FRoofKey& Lens);
	void Update();
	bool SchedulePass(const FVector& Eye, double Now);
	TArray<FSite> Route(const TArray<FSite>& Sites, const FVector& Anchor, const FVector& Direction) const;
	void Release(const FRelease& Event, double Now);
	void SelectPockets(const FVector& Eye);
	void UpdatePockets(double Now);
	void FinishPass(double Now);
	UStaticMeshComponent* CreateLens(UStaticMeshComponent& Roof, const FPocket& Pocket, bool bPlume);
	TMap<FRoofKey, FRoof> Roofs;
	TArray<FRelease> Pending;
	TArray<FSite> Released;
	TMap<TWeakObjectPtr<UNiagaraComponent>, double> ActiveDust;
	UPROPERTY(Transient) TObjectPtr<UNiagaraSystem> Dust = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInterface> Haze = nullptr;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> Sphere = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialParameterCollection> Weather = nullptr;
	TWeakObjectPtr<UAcAssetLibrary> Assets;
	FTimerHandle Timer;
	FVector Wind = FVector::ZeroVector;
	FVector Axis = FVector::ZeroVector;
	double NextPass = 0;
	double NextScan = 0;
	double Completed = -100;
};
