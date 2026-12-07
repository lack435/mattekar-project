#pragma once

#include "Components/ActorComponent.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcFurnishedChamberDoorComponent.generated.h"

class USkeletalMeshComponent;
class UStaticMeshComponent;
class UAcOlthoiMembraneMotion;

/**
 * Shared native-part door dressing (#3398): each setup uses its complete fixture globally.
 * Native hinge poses, collision, interaction and lifetime stay authoritative.
 *
 * Each fixture brings its own fitted surround, so while it is drawn it claims the doorway it stands
 * in (UAcHoltburgPresentationComponent::MarkDoorway): an earth crossing's plaster mouth then drops
 * its stone collar for the body that meets the retained wall cut, until the door's pieces stop
 * drawing (#4252).
 */
UCLASS()
class UAcFurnishedChamberDoorComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcFurnishedChamberDoorComponent();
	static bool Supports(uint32 SetupId);
	static void AttachIfSupported(AActor& Actor, uint32 SetupId);
	/** A doorway placed after the door streamed in: the drawn door standing in it claims it. */
	static void GiveWayToDoor(UStaticMeshComponent& Opening);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcFurnishedChamberDoorTest;
	friend class FAcOlthoiMembraneDoorTest;
	bool CreatePieces();
	void SetPresentationVisible(bool bEnabled);
	/** The door's origin lies within the doorway addition's own bounds. */
	bool StandsIn(const UStaticMeshComponent& Opening) const;
	void UpdateDoorwayClaim(bool bPiecesDrawn);
	void ClaimDoorway(UStaticMeshComponent& Opening);
	TWeakObjectPtr<UStaticMeshComponent> ClaimedDoorway;
	/** The pieces are drawn, so the door holds (or would take) the doorway it stands in. */
	bool bDoorwayWanted = false;
	FAcPresentationAssetLoad PresentationLoad;
	uint32 NativeSetupId = 0;
	UPROPERTY(Transient) TObjectPtr<USkeletalMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Pieces;
	UPROPERTY(Transient) TObjectPtr<UAcOlthoiMembraneMotion> MembraneMotion = nullptr;
	TArray<float> LastPrimitiveData;
	bool bApplied = false;
	bool bSourceMainPass = true;
	bool bSourceDepthPass = true;
	bool bSourceShadow = true;
};
