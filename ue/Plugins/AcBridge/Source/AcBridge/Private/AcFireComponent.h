#pragma once

#include "Components/SceneComponent.h"
#include "UObject/SoftObjectPath.h"
#include "AcFireComponent.generated.h"

namespace AcFire { struct FProfile; }
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPointLightComponent;
class UPrimitiveComponent;
class UStaticMesh;
class UStaticMeshComponent;

/** What may stop a fire's smoke overhead (the camera channel's surfaces, #2804). */
enum class EAcFireCeiling : uint8
{
	/** Anything but the fire's own actor: a fixture whose own parts stand over its flame. */
	BeyondOwner,
	/** Its own actor too: a torch mounted on architecture, whose actor is the floor above it (#3651). */
	IncludingOwner,
};

/**
 * One remastered fire drawn by the fire kit (GH #3558; docs/fire.md): the flame volume,
 * simulated tongue cards rising out of it, the ember stream and crackle pops, smoke
 * columns and the haze they pool into under a ceiling. Every piece uses the shared kit
 * materials (AcFire.ush); the profile is only numbers.
 *
 * Presentation only. The owner decides when the fire burns (SetLit, following its native
 * light); the fire reads that light's live flicker to pulse with it and never writes it.
 * Each placement seeds itself from where it stands, so neighbouring fires never flicker,
 * shed embers or pop in step.
 */
UCLASS(Transient)
class UAcFireComponent final : public USceneComponent
{
	GENERATED_BODY()

public:
	UAcFireComponent();

	/** Every asset a fire needs; owners request them with the rest of their bundle. */
	static TArray<FSoftObjectPath> AssetPaths();
	/** True once every asset AssetPaths names is loaded. */
	static bool AreAssetsReady();

	/**
	 * A fire standing on Frame, unlit: Placement is the fixture's frame relative to Frame
	 * (identity for a plain fixture, an instance's transform on instanced scenery), and
	 * Profile.Base is in the fixture's frame. Null when an asset is not loaded: the caller
	 * keeps its native presentation whole.
	 */
	static UAcFireComponent* Attach(USceneComponent& Frame, const FTransform& Placement, const AcFire::FProfile& Profile,
		EAcFireCeiling CeilingSource = EAcFireCeiling::BeyondOwner);
	/**
	 * Fires burning in place of an owner's own flame mesh (a shared fixture's flame part),
	 * one per instance when StandIn is instanced. The owner keeps driving StandIn as before:
	 * each fire burns exactly while StandIn is shown, keeps StandIn out of every view, pulses
	 * with the nearest light on the owner and goes when StandIn does. Profile.Base is in
	 * StandIn's (or its instance's) frame, and the fire is drawn at StandIn's scale (a fort's
	 * 1.4x torch burns a 1.4x flame). False when an asset is not loaded or there is nothing to
	 * stand in for: StandIn then keeps drawing.
	 */
	static bool ReplaceFlame(UStaticMeshComponent& StandIn, const AcFire::FProfile& Profile,
		EAcFireCeiling CeilingSource = EAcFireCeiling::BeyondOwner);
	/**
	 * Destroys the fires ReplaceFlame stood on StandIn, now: for an owner tearing its flame
	 * part down (a destroyed part only hands its children to its own parent).
	 */
	static void Retire(USceneComponent& StandIn);

	void SetLit(bool bInLit);
	bool IsLit() const { return bLit; }
	/** True while a kit fire burns on Owner: its light then takes the kit's look. */
	static bool IsBurning(const AActor& Owner);
	/** True while an open kit fire (not a flame behind glass) burns on Owner. */
	static bool IsOpenFireBurning(const AActor& Owner);
	/** The same two tests over an owner's fires already gathered (one owner scan shared by its lights). */
	static bool IsBurning(TConstArrayView<const UAcFireComponent*> Fires);
	static bool IsOpenFireBurning(TConstArrayView<const UAcFireComponent*> Fires);
	/**
	 * On an actor in a surface building's cell: the wind does not reach a fire there, so it does
	 * not bend (#3913), as a potted plant in a shop does not sway (#3679). A dungeon's fire takes
	 * its own breeze.
	 */
	static const FName ShelteredActorTag;
	/** The light whose flicker the flame follows (read only). */
	void SetPulseLight(UPointLightComponent* Light);

	void PostInitProperties() override;
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcFireComponentTest;
	friend class FAcFireReplaceFlameTest;
	friend class FAcFireLateCeilingTest;
	friend class FAcTorchLightLifecycleTest;

	void Build(const AcFire::FProfile& Profile);
	/** bShaderPlaced: the vertex shader moves it (cards, embers), so its bounds must grow. */
	UStaticMeshComponent* AddPiece(UStaticMesh& Mesh, UMaterialInterface& Material, const FTransform& Relative,
		bool bShaderPlaced, int32 Instances = 0);
	/** Height (cm) of the first surface above the fuel that stops the camera, or the default. */
	float FindCeiling() const;
	/**
	 * Re-traces the ceiling and fits the smoke, embers and haze to it. The surroundings build
	 * after the fire (an authored floor answers the camera only once it is drawn, #3651), so a
	 * burning fire keeps looking.
	 */
	void RefreshCeiling();
	/** Whether Piece draws now: every piece while lit, the haze only under a ceiling. */
	bool IsPieceShown(const UPrimitiveComponent& Piece) const;
	/** Whether the wind reaches this fire now, and its box to hold the lean: its owner's cell may tag it after Attach. */
	void RefreshWindExposure();
	/** A seed from where this fire stands: stable for a placement, different for its neighbours. */
	float PlacementSeed() const;
	/** The owner's light closest to the flame, within a fixture's reach, or null. */
	UPointLightComponent* FindNearestLight() const;

	UPROPERTY(Transient) TArray<TObjectPtr<UPrimitiveComponent>> Pieces;
	/** The flame's own pieces (volume and tongues): they pulse with the light. */
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> FlameMaterials;
	/** The pieces sized by the ceiling: the smoke columns (each rising from its card's base), the swarms, the haze. */
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> SmokeMaterials;
	TArray<float> SmokeBases;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> SwarmMaterials;
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Haze = nullptr;
	/** The flame volume's box, and its size with no wind. */
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> VolumeBox = nullptr;
	FVector StillBoxSize{FVector::ZeroVector};
	float FlameHeight = 0.f;
	bool bFlameInGlass = false;
	/** The profile's ember cap (cm above the fuel), or 0 for the ceiling's. */
	float EmberHeightCm = 0.f;
	float SmokeHeightCm = 0.f;
	float CeilingTraceCooldown = 0.f;
	EAcFireCeiling CeilingSource = EAcFireCeiling::BeyondOwner;
	TWeakObjectPtr<UPointLightComponent> PulseLight;
	/** ReplaceFlame's stand-in: the owner's signal for when this fire burns. */
	TWeakObjectPtr<UStaticMeshComponent> StandIn;
	bool bReplacesFlame = false;
	float LightSearchCooldown = 0.f;
	float MeanIntensity = 0.f;
	float Ceiling = 0.f;
	bool bLit = false;
};
