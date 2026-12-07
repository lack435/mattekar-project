#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"

#include "AcSanctuarySpireLightComponent.generated.h"

class UAcAssetLibrary;
class UAcDefaultAnimatedSceneryComponent;
class UAcEffectsDomain;
class UAcPrefabLightService;
class UMaterialInterface;
class UPointLightComponent;
class USceneComponent;
class USpotLightComponent;

UCLASS()
class UAcSanctuarySpireLightComponent final : public UActorComponent
{
	GENERATED_BODY()

public:
	UAcSanctuarySpireLightComponent();

	/** Fit the shafts and key to a spire crown's retail beam (0x020006B2) when the cell hangs one (#3281); else nothing. */
	static void Attach(uint32 FullCellId, uint32 ShapeKey, const TArray<TWeakObjectPtr<AActor>>& CellActors,
		UAcAssetLibrary& Assets, UAcEffectsDomain& Effects, UAcPrefabLightService* PrefabLights);
	/** The accepted spire key (a steady amber point light, hidden until shown), WorldOffset from Parent's origin. */
	static UPointLightComponent* CreateKey(AActor& Owner, USceneComponent& Parent, const FVector& WorldOffset);
	/** The same key, fitted to a crown that hangs farther over its floor. */
	static UPointLightComponent* CreateKey(AActor& Owner, USceneComponent& Parent, const FVector& WorldOffset,
		float Lumens, float RadiusCm);
	/** The spire's lights present under Remastered World Art with Remastered Effects; Classic shows retail's. */
	static bool IsRemastered(const UAcAssetLibrary& Library);

private:
	friend class FAcRemasterSourceMaterialSlotsTest;
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	bool PrepareLighting(UAcDefaultAnimatedSceneryComponent& Beam);
	void ApplyPresentation(UAcDefaultAnimatedSceneryComponent& Beam);
	void RestorePresentation();

	TWeakObjectPtr<UAcAssetLibrary> Assets;
	TWeakObjectPtr<UAcEffectsDomain> Effects;
	TWeakObjectPtr<UAcPrefabLightService> PrefabLights;
	TWeakObjectPtr<UAcDefaultAnimatedSceneryComponent> BeamSource;
	TArray<TWeakObjectPtr<AActor>> NativeFixtures;
	TArray<bool> NativeFixtureHidden;
	/** Per NativeFixtures entry: a bare retail light marker, not a sprite. */
	TArray<bool> NativeFixtureIsMarker;
	/** The fit's key lights the floor; else the marker stands in while the spots are off. */
	bool bKeyReachesFloor = true;
	/** The crown cell the beam hangs in, its shape (whose family picks the fit), and its building's cells (refreshed
	 *  each tick). */
	uint32 CellId = 0;
	uint32 ShapeKey = 0;
	TArray<uint32> BuildingCells;
	FAcPresentationAssetLoad MaterialLoad;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> ShaftMaterial = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> OriginalOverrides;
	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> Key = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<USpotLightComponent>> Spots;
	bool bPrepared = false;
	bool bApplied = false;
	bool bSweepVisible = false;
};
