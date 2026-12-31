#pragma once

#include "AcDomain.h"
#include "UObject/WeakObjectPtr.h"
#include "AcVegetationWindDomain.generated.h"

namespace AcVegetationWind
{
	/** How many slices the tracked casters are split into for the seasonal shadow refresh (one slice a tick). */
	inline constexpr uint32 ShadowRefreshSlices = 32;

	/** Over how many ticks the plants take on or leave their Winter pose as the season changes. */
	inline constexpr uint32 WinterPoseSlices = 8;

	/** Below this Winter weight the Winter pose does not show; at it every plant must have the pose. */
	inline constexpr float WinterPoseVisibleWeight = 0.01f;

	/** How far the signed season weight moves between two sweeps of the seasonal shadow refresh while it eases. */
	inline constexpr float ShadowRefreshStep = 0.04f;

	/**
	 * When the seasonal shadow refresh runs (#8049). The MPC alone does not invalidate cached virtual shadow pages, so
	 * a caster's render state is recreated for the season weight to reach its shadow, one slice a tick over a sweep of
	 * ShadowRefreshSlices ticks (recreating every caster in one frame is a ~140 ms hitch). The signed weight is -1 in
	 * Spring, 0 in Default and +1 in Winter. While it eases, a sweep starts once the weight has moved ShadowRefreshStep
	 * since the last sweep began, and a sweep under way always finishes: a quick ease sweeps back to back, and the
	 * schedule's slow ease (ADR 0062 section 11, 300 s) sweeps a few seconds at a time instead of every tick for five
	 * minutes (#8198: +3 ms of render thread for the whole ease). Settling or snapping to -1, 0 or +1 always starts
	 * one more sweep, so each caster gets the final weight.
	 */
	struct FSeasonShadowRefresh
	{
		/** Advance one tick at Weight; true when this tick's slice should be refreshed. */
		bool Advance(float Weight);

	private:
		float LastWeight = 0.0f;
		/** The weight the running (or last) sweep began at. */
		float SweepWeight = 0.0f;
		uint32 SweepTicksLeft = 0;
	};
}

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
	bool IsWorldPresentationDomain() const override { return true; }
	bool DrawsCharacterScene() const override { return true; }

	/** Tracks authored temperate trees and ground cover by mesh path; ignores anything else. A
	 *  sheltered placement (an env cell's static: a potted plant in a shop) never sways, since
	 *  the outdoor wind does not reach it (#3679); its WPO is turned off and it is not tracked. */
	void AddWorldArt(UStaticMeshComponent& Mesh, bool bSheltered);
	/** World art hung from a building's ceiling (UAcWorldStreamer::ShelterCeilingArt, #9010): sheltered and
	 *  untracked, but it drifts faintly by itself, the same in calm and storm, if its material has the
	 *  CeilingIdleCm input. Only M_SilkScreen does today; a piece in any other material hangs still. */
	void AddCeilingArt(UStaticMeshComponent& Mesh);
	/** An enclosed cell's static feels the dungeon breeze instead, so it sways after all. Its shadow
	 *  stays cached: a small sway should not redraw the rigid room's shadow pages every frame. */
	void AddEnclosedWorldArt(UStaticMeshComponent& Mesh);
	/** Winter burial needs vertex offsets even on still dressing. */
	void AddGroundCover(UStaticMeshComponent& Mesh, bool bVisibleMotion, bool bWinterBurial = false);
	/** Preserve a regional kit's own per-instance cutoff outside Winter. */
	void AddRegionalGroundCover(UStaticMeshComponent& Mesh);
	/** Bind after the root affinity is known and the scenery batch is complete. */
	void BindWinterTree(UStaticMeshComponent& Mesh, float StaticAffinity = 0.0f);
	/**
	 * Consume any Winter-baked ground-cover state for Mesh before another domain rewrites its
	 * instance transforms (e.g. Spring flowers). Fills OutRotations and OutScales with the saved
	 * pre-Winter poses without issuing an extra HISM update; returns true if Mesh had baked state.
	 */
	bool ConsumeBakedGroundCover(UStaticMeshComponent& Mesh, TArray<FQuat>& OutRotations, TArray<FVector>& OutScales);

private:
	struct FTracked
	{
		bool bTree = false;
		bool bVisibleMotion = false;
		int32 WinterWindIndex = INDEX_NONE;
		int32 WinterBakedIndex = INDEX_NONE;
		int32 RegionalCutoffCm = 0;
		/** Fixed at tracking (#8049), so removals and additions never move a caster past a sweep's slice. */
		uint32 Slice = 0;
		FName LeafyTree = NAME_None;
		bool bBare = false;
		/** Whether its wind settings are the Winter pose's (UpdateWinterPose). */
		bool bWinterPose = false;
		bool bGroundCoverWinterBake = false;
		bool bBakedGroundCover = false;
		/** Preserves caller-assigned Rigid shadow caching (e.g. enclosed world art). */
		bool bKeepRigidShadows = false;
		/** Pressed mounds fade wind in the material so their shadows follow contact. */
		int32 MoundWindIndex = INDEX_NONE;
		/** Its setting cannot change with the camera until PassPathCm gets here (CameraSlackCm). */
		double DuePathCm = 0.0;
		/** Its bounds from above when it was last read, and whether they held still over a whole round of slices. While
		 *  they do, a spell's wake far from them needs no look at the component itself: reading every plant in view
		 *  for each spell in flight cost 0.6 ms a frame in a fight. */
		FBox2D RestBounds{EForceInit::ForceInit};
		bool bBoundsRest = false;
		bool bBoundsMovedThisRound = false;
	};
	/** Take Entry's bounds as they are now; bInSlice ends its round of slices. */
	static void NoteBounds(FTracked& Entry, const FBox& Bounds, bool bInSlice);

	struct FGroundCoverInstancePose
	{
		FQuat4f Rotation = FQuat4f::Identity;
		FVector3f Scale = FVector3f::OneVector;
	};

	void UpdateTree(UStaticMeshComponent& Mesh, FTracked& Entry, bool bBare, bool bStaging);
	bool UpdateGroundCover(UStaticMeshComponent& Mesh, FTracked& Entry, bool bBaked,
		int32& InOutBudget, int32 MaxBudget, bool& bOutDeferred);
	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<class UStaticMesh>> LeafyTrees;

	/**
	 * Whether a component takes on or leaves its Winter pose this tick. Every plant's draw commands are built again for
	 * that, so the change is spread over WinterPoseSlices ticks (#9433).
	 */
	static bool IsWinterPoseDue(const FTracked& Entry, float WinterWeight, uint32 Tick);
	void Track(UStaticMeshComponent& Mesh, const FTracked& Entry);
	/** Sets a component's wind for where the camera is; returns how far the camera can move before that can change. */
	double Apply(UStaticMeshComponent& Mesh, const FTracked& Entry, const FVector& Camera,
		float GroundCoverRadius, float TreeRadius) const;
	/** How far a component DistanceCm away is from either edge (on, or off past the hysteresis) of its wind radius. */
	static double CameraSlackCm(double DistanceCm, double RadiusCm);

	TMap<TWeakObjectPtr<UStaticMeshComponent>, FTracked> Tracked;
	TMap<TWeakObjectPtr<UStaticMeshComponent>, TArray<FGroundCoverInstancePose>> BakedGroundCoverPoses;
	/** Components whose wind radius a spell's wake raised (#4951; AcVegetationWind::WakeRadiusCm): each is set
	 *  every tick while a wake reaches it, and back to the budget's radius the first tick after. */
	TSet<TWeakObjectPtr<UStaticMeshComponent>> WakeRaised;
	/** The world origin the resting bounds were read at: moving it moves every component. */
	FIntVector RestOrigin{FIntVector::ZeroValue};
	/** The camera, wind radii and engine distance scale of the last full pass. A component's setting turns
	 *  on its distance to the camera against radii of 100 m and more, so the full pass waits until the camera
	 *  has moved a metre or a radius or the view distance changed; standing still it cost about 0.6 ms in
	 *  Shoushi (#4568). Between full passes one slice a tick is re-checked (SliceTick), for bounds that grow
	 *  after tracking. */
	FVector LastPassCamera{FVector::ZeroVector};
	float LastPassEngineScale = -1.0f;
	float LastPassTreeRadius = -1.0f;
	float LastPassGroundCoverRadius = -1.0f;
	bool bLastPassSettledWinter = false;
	bool bGroundCoverBakePending = false;
	/** How far the camera has travelled from full pass to full pass: a component is due again once that has used up the
	 *  slack it had when it was last set. */
	double PassPathCm = 0.0;
	/** The tracked components by slice, so a tick with nothing else to do reads one slice, not the whole map. A key whose
	 *  component is gone or tracked in another slice drops out when its slice is read. */
	TArray<TWeakObjectPtr<UStaticMeshComponent>> TrackedBySlice[AcVegetationWind::ShadowRefreshSlices];
	/** Ticks since the season's weights last moved: every tree and pose they change is done after one round of slices. */
	uint32 SeasonRestTicks = 0;
	float LastSeasonPhase = 0.0f;
	float LastWinterWeight = 0.0f;
	uint32 SliceTick = 0;
	uint32 NextSlice = 0;

	UPROPERTY(Transient)
	TObjectPtr<class UAcSeasonDomain> Season = nullptr;
	AcVegetationWind::FSeasonShadowRefresh ShadowRefresh;

	/** Owns MPC_AcWeather (BiomeMotionMPC), where the wind fade reads the main camera. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcAssetLibrary> Assets = nullptr;

#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcGroundCoverWinterBakeTest;
	friend class FAcCeilingArtTest;
	friend class FAcWinterPoseSpreadTest;
	friend class FAcVegetationWindRestTest;
	friend class FAcVegetationWakeBoundsTest;
#endif
};
