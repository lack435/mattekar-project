#pragma once

#include "AcFixtureOwnLight.h"
#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcWallTorchComponent.generated.h"

class UAcAssetLibrary;
struct AcObject;

/**
 * Shared wall-torch identity for retail torch model 0x01000938; native placement, collision and
 * lighting remain authoritative. A lit setup (0x020001EB and its siblings) keeps its own setup light,
 * which follows the kit's flame; 0x0200111F (dungeon torches, #3727) has none, so the kit brings
 * 0x020001EB's (FAcFixtureOwnLight). A placed torch follows its particle program; a server Torch
 * (ReconcileMirror) follows its live emitters, which the client's census draws as native rows (#4615).
 */
UCLASS()
class UAcWallTorchComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcWallTorchComponent();
	static bool IsWallTorchSetup(uint32 SetupId);
	static void Attach(class UAcStaticParticleComponent& Program, uint32 SetupId);
	/** The kit on a server object's mirror while it is a wall Torch at rest (IsServerTorch), released otherwise. */
	static void ReconcileMirror(class UStaticMeshComponent& Mesh, const AcObject& Object, bool bResting,
		const UAcAssetLibrary* Assets);
	/** A server Torch the kit is fitted to: its weenie and setup both, never a creature or player on a torch's setup. */
	static bool IsServerTorch(const AcObject& Object);
	/** Where the kit's parts sit in the setup's frame: seated on the mounting face behind the pivot. */
	static FVector MountOffset();
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcWallTorchTest;
	friend class FAcServerWallTorchTest;
	/** Everything LoadPresentation resolves: the kit's four parts and the fire that replaces its flame. */
	static TArray<FSoftObjectPath> PresentationAssetPaths();
	/** The kit from already-loaded assets (PresentationAssetPaths); false while a part is not loaded. */
	bool LoadPresentation();
	void UpdatePresentation(bool bEnabled, bool bEffects);
	/** UpdatePresentation once the source is read: bCellEligible, the client draws the torch's cell; bFlameDrawn,
	 *  retail's flame would draw now. A server torch's flame burns while retail's would; a placed one's also waits
	 *  for its light, which carries the exterior night schedule. A server torch claims retail's rows only while its
	 *  kit draws in their place. */
	void Present(bool bEnabled, bool bEffects, bool bCellEligible, bool bFlameDrawn);
	void RestoreLight();
	const UAcAssetLibrary* GetAssets() const;
	/** A lightless setup's flame light, lit while the torch draws. */
	UPROPERTY(Transient) FAcFixtureOwnLight OwnLight;
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UStaticMeshComponent>> Parts;
	TWeakObjectPtr<class UStaticMeshComponent> SourceMesh;
	TWeakObjectPtr<class UPointLightComponent> SourceLight;
	/** A server torch's: the mirrored object, its cell and the mirror's asset library (no program to hold them). */
	uint32 ObjectId = 0;
	uint32 CellId = 0;
	uint32 SetupId = 0;
	TWeakObjectPtr<const UAcAssetLibrary> MirrorAssets;
	FVector OriginalLightLocation = FVector::ZeroVector;
	bool bOriginalHidden = false;
	bool bApplied = false;
	bool bLoadAttempted = false;
	bool bReady = false;
};
