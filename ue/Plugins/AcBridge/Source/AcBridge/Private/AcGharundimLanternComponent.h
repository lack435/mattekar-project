#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcGharundimLanternComponent.generated.h"

class UAcAssetLibrary;
struct AcObject;

/**
 * Terrace fixture presentation; native particles, activation and physics retain ownership. A placed lantern
 * follows its particle program; the server's Gharu'ndim Lamp (ReconcileMirror, a housing wall decoration on the
 * same retail model) follows its live emitters, which the client's census draws as native rows (#4660).
 */
UCLASS()
class UAcGharundimLanternComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcGharundimLanternComponent();
	static void Attach(class UAcStaticParticleComponent& Program);
	/** The housing on a server object's mirror while it is a Gharu'ndim Lamp at rest (IsServerLamp), released otherwise. */
	static void ReconcileMirror(class UStaticMeshComponent& Mesh, const AcObject& Object, bool bResting,
		const UAcAssetLibrary* Assets);
	/** The lamp this housing is fitted to: its weenie and setup both, never a creature or player. */
	static bool IsServerLamp(const AcObject& Object);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcGharundimLanternTest;
	friend class FAcServerGharundimLampTest;
	bool Prepare();
	void Present(bool bEnabled, bool bEffects);
	/** Present once the source is read: bCellEligible, the client draws the lamp's cell; bFlame, retail's flame would
	 *  draw now. A server lamp claims retail's rows only while its housing draws in their place. */
	void Show(bool bEnabled, bool bEffects, bool bCellEligible, bool bFlame);
	void Restore();
	const UAcAssetLibrary* GetAssets() const;
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Housing = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Flame = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UPointLightComponent> NearLight = nullptr;
	TWeakObjectPtr<class UStaticMeshComponent> NativeMesh;
	TWeakObjectPtr<class UPointLightComponent> NativeLight;
	TMap<TWeakObjectPtr<class UAcParticleComponent>, FVector> EmitterLocations;
	/** A server lamp's: the mirrored object, its cell and the mirror's asset library (no program to hold them). */
	uint32 ObjectId = 0;
	uint32 CellId = 0;
	TWeakObjectPtr<const UAcAssetLibrary> MirrorAssets;
	FVector OriginalLightLocation = FVector::ZeroVector;
	FLinearColor OriginalLightColor = FLinearColor::White;
	FLinearColor TonedLightColor = FLinearColor::White;
	bool bOriginalHidden = false;
	bool bApplied = false;
};
