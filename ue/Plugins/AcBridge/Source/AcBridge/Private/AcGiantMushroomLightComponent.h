#pragma once

#include "Components/ActorComponent.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"
#include "AcGiantMushroomLightComponent.generated.h"

class ULightComponent;
class UAcSetupLightService;
struct FAcEnvCell;
struct FAcScenePlacement;

/**
 * A remastered giant mushroom (docs/giant-mushrooms.md) placed in an interior cell owns its light (#4225).
 * Where retail stood its warm marker (0x02000838) at the mushroom, the mushroom claims that marker: the
 * marker stays lit as retail lit it, including in a whole-room Olthoi remaster that retires the room's
 * other retail lights. Where retail stood none, the mushroom brings a copy of that marker's light while it
 * is drawn remastered: spawned through the setup-light policy (retail's colour, reach and curve in a room)
 * a third of the way up and 42 cm off the stalk, where retail stood it. Classic draws the retail mushroom
 * without it. Outdoor scenery mushrooms take none (retail lit none).
 */
UCLASS()
class UAcGiantMushroomLightComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	/** The warm retail light marker retail stood beside some giant mushrooms. */
	static constexpr uint32 RetailMarkerSetupId = 0x02000838;
	UAcGiantMushroomLightComponent();
	/** Every setup on the four giant mushroom shapes (primary and shared-visual setups). */
	static bool IsGiantMushroom(uint32 SetupId);
	/** Whether a retail marker at AcPos (landblock-local AC metres) stands at the giant mushroom at MushroomAcPos. */
	static bool IsMarkerAtMushroom(const FVector& MarkerAcPos, const FVector& MushroomAcPos);
	/**
	 * Give Mesh, the static Self placed in Cell, its own light when it is a giant mushroom. Place maps a
	 * landblock-local placement to its world transform, as the streamer placed Mesh.
	 */
	static void Attach(class UStaticMeshComponent& Mesh, const FAcEnvCell& Cell, const FAcScenePlacement& Self,
		TFunctionRef<FTransform(const FVector&, const FQuat&)> Place);
	/** Whether a giant mushroom claims Light, a retail marker standing at it (UAcSetupLightService). */
	static const UAcGiantMushroomLightComponent* FindMarkerOwner(const ULightComponent& Light);
	static bool ClaimsNativeLight(const ULightComponent& Light) { return FindMarkerOwner(Light) != nullptr; }
	bool FindUnderlightLocation(const FVector& NativeWorldLocation, FVector& OutLocation) const;
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcOlthoiWholeRoomLightTest;
	/** Show or hide the mushroom's own light (made on first show, unless it claims retail's marker). */
	void UpdateLight(bool bShown, class UAcAssetLibrary* Assets);
	void MakeLight(class UAcAssetLibrary& Assets);
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Mesh = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSetupLightService> Service = nullptr;
	TArray<TWeakObjectPtr<ULightComponent>> Lights;
	/** The retail marker at this mushroom, in Mesh's frame (so a world-origin rebase cannot strand it). */
	bool bClaimsMarker = false;
	bool bFlatCap = false;
	bool bDrawnRemastered = false;
	FVector MarkerLocal = FVector::ZeroVector;
};
