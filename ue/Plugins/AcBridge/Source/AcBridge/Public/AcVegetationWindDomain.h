#pragma once

#include "AcDomain.h"
#include "UObject/WeakObjectPtr.h"
#include "AcVegetationWindDomain.generated.h"

class UStaticMeshComponent;

/**
 * The vegetation wind budget (issue #1604): owns world position offset on authored trees and
 * ground cover. The streamer and the dressing domain hand it their components; each tick it
 * turns WPO off on every component wholly beyond its scalability-controlled wind radius
 * (ac.vegetation.TreeWindRadiusM / GroundCoverWindRadiusM), which takes it out of the velocity
 * pass and the per-frame shadow-page redraw. The per-instance disable distance draws the edge,
 * and MF_AcBiomeMotion fades the sway out before it using the camera published in WindView.
 * Registered before the streamer and the dressing domain, which feed it; a component added
 * this tick is resolved on the spot and re-checked from the next tick.
 */
UCLASS()
class ACBRIDGE_API UAcVegetationWindDomain final : public UAcDomain
{
	GENERATED_BODY()
public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Tracks authored temperate trees and ground cover by mesh path; ignores anything else. A
	 *  sheltered placement (an env cell's static: a potted plant in a shop) never sways, since
	 *  the outdoor wind does not reach it (#3679); its WPO is turned off and it is not tracked. */
	void AddWorldArt(UStaticMeshComponent& Mesh, bool bSheltered);
	/** An enclosed cell's static feels the dungeon breeze instead, so it sways after all. Its shadow
	 *  stays cached: a small sway should not redraw the rigid room's shadow pages every frame. */
	void AddEnclosedWorldArt(UStaticMeshComponent& Mesh);
	/** Tracks biome dressing; dressing without visible authored motion never evaluates WPO. */
	void AddGroundCover(UStaticMeshComponent& Mesh, bool bVisibleMotion);

private:
	struct FTracked
	{
		bool bTree = false;
		bool bVisibleMotion = false;
	};

	void Track(UStaticMeshComponent& Mesh, const FTracked& Entry);
	static void Apply(UStaticMeshComponent& Mesh, const FTracked& Entry, const FVector& Camera,
		float GroundCoverRadius, float TreeRadius);

	TMap<TWeakObjectPtr<UStaticMeshComponent>, FTracked> Tracked;
	/** Components whose wind radius a spell's wake raised (#4951; AcVegetationWind::WakeRadiusCm): each is set
	 *  every tick while a wake reaches it, and back to the budget's radius the first tick after. */
	TSet<TWeakObjectPtr<UStaticMeshComponent>> WakeRaised;
	/** The camera, wind radii and engine distance scale of the last full pass. A component's setting turns
	 *  on its distance to the camera against radii of 100 m and more, so the full pass waits until the camera
	 *  has moved a metre or a radius or the view distance changed; standing still it cost about 0.6 ms in
	 *  Shoushi (#4568). Between full passes one slice a tick is re-checked (SliceTick), for bounds that grow
	 *  after tracking. */
	FVector LastPassCamera{FVector::ZeroVector};
	float LastPassEngineScale = -1.0f;
	float LastPassTreeRadius = -1.0f;
	float LastPassGroundCoverRadius = -1.0f;
	uint32 SliceTick = 0;

	/** Owns MPC_AcWeather (BiomeMotionMPC), where the wind fade reads the main camera. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcAssetLibrary> Assets = nullptr;
};
