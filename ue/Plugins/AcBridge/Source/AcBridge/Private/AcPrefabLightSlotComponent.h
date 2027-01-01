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
struct FAcPlacedContentCount;
struct FMattekarRenditionFamilyStatus;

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
	/** Adds this lit slot to OutCount (#9563). */
	void CountPlaced(FAcPlacedContentCount& OutCount) const;

	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcPrefabLightSlotChainTest;
	friend class FAcPrefabLightSlotHoldingGateTest;
	friend class FAcPrefabLightSlotLanternFixingTest;

	/** What a light slot is waiting for, given the state that keeps it dark. */
	struct FHoldState
	{
		bool bBuilt = false;
		bool bBuildFailed = false;
		// Remastered World Art is requested and available, so the slot should show.
		bool bRemasteredWanted = false;
		bool bEffectiveRemastered = false;
		bool bOwnerHidden = false;
		bool bAnchorDrawn = false;
		bool bWallMissing = false;
	};
	/** The gate keeping a slot dark although Remastered World Art is requested; null when nothing holds it (#8625). */
	static const TCHAR* HoldingGate(const FHoldState& State);
	FHoldState FindHoldState(const FMattekarRenditionFamilyStatus* WorldArt) const;
	/** Count how long the slot has been held dark and warn once past the limit, naming the gate. */
	void ReportHold(float DeltaTime, const FMattekarRenditionFamilyStatus* WorldArt);

	bool TryBuild();
	bool BuildWallTorch(UStaticMeshComponent& Anchor);
	bool BuildFixture(UStaticMeshComponent& Anchor);
	/** Add a part of the ironwork that holds a wall lantern (#10175), OffsetCm over its ring; Lantern is the
	 *  fixture's root. */
	void AddFixing(UStaticMeshComponent& Lantern, UStaticMesh& Mesh, double OffsetCm);
	void Present(bool bEnabled);
	void UpdateMineral(bool bEnabled);
	void MakeGhost(UStaticMeshComponent& Mesh);

	FString SlotId;
	EAcLightSlotKind Kind = EAcLightSlotKind::WallTorch;
	EAcLanternWick LanternWick = EAcLanternWick::Full;
	FTransform Mount = FTransform::Identity;
	uint32 FixtureSetup = 0;
	bool bRock = false;
	bool bSanctuaryTrial = false;
	bool bStoryTorch = false;
	bool bChamberQuartz = false;
	bool bRecessedQuartz = false;
	bool bCeilingQuartz = false;
	bool bCoolQuartz = false;
	float MineralIntensity = 100.f;
	float MineralReachCm = 920.f;
	float MoodyQuartzSpill = 1.f;
	bool bMoodyMineral = false;
	TWeakObjectPtr<UStaticMeshComponent> MineralWall;
	bool bBroadChandelier = false;
	EAcChandelierChain Chain = EAcChandelierChain::Short;
	EAcLanternFixing Fixing = EAcLanternFixing::None;
	bool bWarm = false;
	/** Keeps the fixing's meshes loaded until the slot is built. */
	TSharedPtr<struct FStreamableHandle> FixingLoad;
	uint32 AnchorCellId = 0;
	bool bGhost = false;
	bool bBuilt = false;
	bool bFailed = false;
	bool bPresented = false;
	float BuildRetrySeconds = 0.0f;
	float HeldSeconds = 0.0f;
	bool bHoldReported = false;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> AnchorMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEffectsDomain> Effects = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> TorchMeshes;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> LanternGlass = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> LanternFlame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> LanternSwing = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialParameterCollection> WindCollection = nullptr;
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
