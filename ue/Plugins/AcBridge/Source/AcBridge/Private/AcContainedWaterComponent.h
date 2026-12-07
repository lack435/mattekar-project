#pragma once

#include "Components/SceneComponent.h"
#include "UObject/SoftObjectPath.h"
#include "AcContainedWaterComponent.generated.h"

namespace AcContainedWater { struct FPour; struct FVessel; }
class UAcAssetLibrary;
class UAcStaticParticleComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPrimitiveComponent;
class UStaticMeshComponent;

/**
 * The water one vessel holds, drawn by the contained-water kit (GH #4180; docs/contained-water.md):
 * a flat surface filling the vessel's opening at its water level, in the kit's one material
 * (AcContainedWater.ush). The vessel is only numbers (AcContainedWater::FVessel); the prop itself
 * stays a plain, empty model.
 *
 * Presentation only: no collision, no shadow. The water draws exactly while the vessel's own part
 * does, so Classic and a hidden owner take it away with the vessel. It looks overhead for open sky:
 * rain and wind reach it by the share it finds.
 *
 * A vessel that names a spout (a fountain) gets its falling water too: a jet, the threads of water
 * it parts into, their splashes and a faint mist (AcWaterSpout.ush). That is an effect, so it draws
 * only while Effects is Remastered; retail's own sprite program for the vessel gives way to it
 * while it does. A vessel that names a pour (a wall fountain) gets the rope of water that falls
 * from its mouth; no retail effect stands for that, so it draws whenever the water does.
 */
UCLASS(Transient)
class UAcContainedWaterComponent final : public USceneComponent
{
	GENERATED_BODY()

public:
	UAcContainedWaterComponent();

	/** Every asset the water needs; owners request them with the rest of their bundle. */
	static TArray<FSoftObjectPath> AssetPaths();
	/** True once every asset AssetPaths names is loaded. */
	static bool AreAssetsReady();

	/**
	 * Water filling Vessel's opening, attached to Host and drawn while Host is. Placement is the
	 * vessel's frame relative to Host (identity for a plain part, an instance's transform on
	 * instanced scenery), and Vessel.Center is in the vessel's frame. Null when an asset is not
	 * loaded: the caller keeps its native presentation whole.
	 */
	static UAcContainedWaterComponent* Attach(UPrimitiveComponent& Host, const FTransform& Placement,
		const AcContainedWater::FVessel& Vessel);

	/**
	 * True while a spout on Actor draws in place of retail's sprites. A server object's sprites are
	 * not a program on its actor but rows of the native particle census, which skips the object's
	 * emitters while this holds.
	 */
	static bool ReplacesRetailSprites(const AActor& Actor);

	/** How much of the sky stands open over the water, 0..1, as last looked. */
	float GetSkyExposure() const { return SkyExposure; }

	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcContainedWaterTest;
	friend class FAcContainedWaterVesselTest;

	static const TCHAR* SpoutThreadMaterialPath();
	static const TCHAR* SpoutDropMaterialPath();
	static const TCHAR* SpoutCardMaterialPath();
	static const TCHAR* PourThreadMaterialPath();
	void Build(const AcContainedWater::FVessel& Vessel);
	void BuildSpout(const AcContainedWater::FVessel& Vessel);
	void BuildPours(const AcContainedWater::FVessel& Vessel);
	/** One pour's rope, splash and foam; where it lands, from the middle of the water. */
	FVector BuildPour(const AcContainedWater::FVessel& Vessel, const AcContainedWater::FPour& Pour);
	/** A thread swarm's instances told which stream and which segment of it each is, in order. */
	static void NumberSegments(UStaticMeshComponent& Threads, int32 SegmentsPerStream);
	/** One drawn piece of the kit, hidden: no collision, no shadow, out of Lumen, lit as the host is. */
	UStaticMeshComponent* AddPiece(UMaterialInterface& PieceMaterial, const FTransform& Relative, int32 Instances = 0);
	/** Draws or hides the spout, and has retail's sprites give way while it draws. */
	void UpdateSpout(bool bDrawn);
	/** Whether the player asked for Remastered effects; false while that cannot be told. */
	bool IsEffectsRemastered();
	/** Retail's sprite program for this vessel among its actor's: its setup's, standing in its opening. */
	UAcStaticParticleComponent* FindRetailSprites() const;
	/** The share of the opening with nothing overhead that stops the camera, the vessel itself aside. */
	float FindSkyExposure() const;
	void SetSkyExposure(float Exposure);

	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> Surface = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Material = nullptr;
	/** The moving water's pieces: a spout's threads, splash droplets, jet body and mist, or a pour's rope, splash and foam. */
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> SpoutPieces;
	/** Retail's own sprite program for this vessel, once it has attached. */
	TWeakObjectPtr<UAcStaticParticleComponent> RetailSprites;
	TWeakObjectPtr<const UAcAssetLibrary> AssetLibrary;
	uint32 SpoutRetailSetup = 0;
	bool bSpoutShown = false;
	/** The moving water is an effect laid over retail's (a spout), not a part of the vessel (a pour). */
	bool bSpoutIsEffect = false;
	/** The vessel's own part: the water draws while it does. */
	TWeakObjectPtr<UPrimitiveComponent> Host;
	FVector2D HalfExtent{FVector2D::ZeroVector};
	/** The opening's turn about the vertical (radians): the surface's material works in the turned frame. */
	double OpeningYaw = 0.;
	/** A point in the water's frame (cm from the middle), in the turned frame the surface's material works in. */
	FVector2D ToOpening(const FVector& Point) const;
	float SkyExposure = 0.f;
	float SkyLookCooldown = 0.f;
};
