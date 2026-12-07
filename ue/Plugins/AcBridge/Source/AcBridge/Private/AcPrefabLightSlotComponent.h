#pragma once

#include "Components/ActorComponent.h"
#include "AcPrefabLightSlots.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AcPrefabLightSlotComponent.generated.h"

class AActor;
class UAcAssetLibrary;
class UAcEffectsDomain;
class UAcSetupLightService;
class UPointLightComponent;
class UStaticMeshComponent;
struct FAcEnvCell;

/**
 * One lit prefab light slot (#2927), owned by a room cell's shell actor so it streams out with the
 * room. It builds what its kind places -- the wall torch kit and its flame light, or a retail light
 * fixture spawned as furniture -- once the assets are resident, and shows them only while World Art
 * is Remastered: Classic and Restored keep the retail room, retail fill included. A ghost is the
 * slot editor's preview of a slot that does not light (#2928): the kit's meshes, translucent, with
 * no light, flame effect or authored replacement.
 */
UCLASS()
class UAcPrefabLightSlotComponent final : public UActorComponent
{
	GENERATED_BODY()

public:
	UAcPrefabLightSlotComponent();

	/** Light Slot (or show its ghost) on the room whose shell mesh Anchor carries; CellId is that shell's full cell id. */
	static UAcPrefabLightSlotComponent* Create(UStaticMeshComponent& Anchor, uint32 CellId, const FAcLightSlot& Slot,
		bool bGhost, UAcAssetLibrary* Assets, UAcEffectsDomain* Effects);

	/** A fitted dungeon recipe owns one matching placed chandelier while its slot is shown. */
	static UAcPrefabLightSlotComponent* CreateFitted(UStaticMeshComponent& Anchor, uint32 CellId, const FAcLightSlot& Slot,
		UAcAssetLibrary* Assets, UAcEffectsDomain* Effects, const FAcEnvCell& Cell,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell);

	const FString& GetSlotId() const { return SlotId; }
	/** Whether this component already places Slot as it stands (kind, fixture, rock, chain, mount, lit or ghost). */
	bool Matches(const FAcLightSlot& Slot, bool bAsGhost) const;
	/** The full cell id of the room shell this slot is built on. */
	uint32 GetAnchorCell() const { return AnchorCellId; }
	bool IsBuilt() const { return bBuilt; }
	bool IsGhost() const { return bGhost; }

	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcPrefabLightSlotChainTest;
	bool TryBuild();
	bool BuildWallTorch(UStaticMeshComponent& Anchor);
	bool BuildFixture(UStaticMeshComponent& Anchor);
	void Present(bool bEnabled);
	void MakeGhost(UStaticMeshComponent& Mesh);
	bool IsRemastered() const;

	FString SlotId;
	EAcLightSlotKind Kind = EAcLightSlotKind::WallTorch;
	FTransform Mount = FTransform::Identity;
	uint32 FixtureSetup = 0;
	bool bRock = false;
	bool bStoryTorch = false;
	bool bBroadChandelier = false;
	EAcChandelierChain Chain = EAcChandelierChain::Short;
	uint32 AnchorCellId = 0;
	bool bGhost = false;
	bool bBuilt = false;
	bool bFailed = false;
	bool bPresented = false;
	float BuildRetrySeconds = 0.0f;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> AnchorMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEffectsDomain> Effects = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> TorchMeshes;
	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> TorchLight = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> QuartzHaze = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcSetupLightService> TorchLightService = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<AActor> FixtureActor = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> GhostMaterial = nullptr;
};
