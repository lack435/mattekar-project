#pragma once

#include "AcDomain.h"
#include "AcAuthoredSurfaceTier.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcSpringPetals.h"
#include "Util/AcSeasonVegetation.h"
#include "Containers/Map.h"
#include "Math/IntVector.h"
#include "ProceduralMeshComponent.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "AcSpringPetalDomain.generated.h"

class AActor;
class UAcSeasonDomain;
class UAcWaterDomain;
class UAcWeatherDomain;
class UAcWorldStreamer;
class UInstancedStaticMeshComponent;
class UMaterialParameterCollection;
class UStaticMesh;
class UStaticMeshComponent;

/** One moving or standing body overlapping a nearby DarkMoss leafy mound this tick (#9844). */
struct FAcMoundBodyContact
{
	uint32 SourceObjectId = 0;
	FVector LocationUe = FVector::ZeroVector;
	float SpeedCmPerSecond = 0.0f;
	float RadiusCm = 35.0f;
	float WinterCover = 0.0f;
	bool bIsPlayer = false;
	bool bStrideEvent = false;
};

/**
 * Spring's petal falls (#8031): while Spring stands, the blooming crowns nearest the camera out of doors shed a few
 * petals from their own shoots now and then, and the ones that land on verified ground rest there briefly as a sparse
 * trace. AcSpringPetals::FSimulation holds the petals and their budgets; this domain finds the crowns, verifies the
 * ground and draws the petals as one instanced mesh. Nothing sheds, and nothing is left, indoors, in Original View,
 * with reduced environmental motion, at zero Spring weight, or once a crown unloads or hides.
 *
 * A crown is a fitted orchard mesh whose bloom, AcSeasonSpringBloom for the apple at the
 * tree's own growth stage times the Spring weight, is above zero. Its shoots are the mesh's Shoot_NN sockets (#8030
 * crowns carry them, the socket tag "phase=<0..1>"); a mesh without them sheds from points in its upper bounds.
 * Registered after the season (the weight), the streamer (the host trees and the terrain) and the weather (the wind).
 * In Autumn this same simulation sheds a smaller number of folded leaves from the litter sources instead.
 */
UCLASS()
class UAcSpringPetalDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }

	/** The ac.Seasons.Petals.Status line: whether petals shed, the crowns shedding and the petals held. */
	FString DescribeStatus() const;

	/** Share the cached nearby broadleaves with spatial audio, including trees behind the listener. */
	void VisitLeafHosts(const UWorld& World, const FVector& Centre,
		TFunctionRef<void(const UStaticMeshComponent&, const FTransform&, int32)> Visit);

	/** Shake loose a few petals (Spring) or leaves (Autumn) from visible crowns near AbsoluteCm (#8207). */
	int32 ShakeCrowns(UWorld& World, const FVector& AbsoluteCm, const FVector& Direction, float RangeCm, bool bStrong);

	/** Scatter folded Autumn leaves up from ground litter at GroundAbsoluteCm (#8207, #8503). */
	int32 ScatterAutumnLeaves(UWorld& World, const FVector& GroundAbsoluteCm, const FVector& Direction,
		float LitterDensity, bool bForceWind, float Turn, bool bTrail = false,
		float RadiusOverrideCm = 0.0f, int32 MaxBurstOverride = 0);

	/** Lift buttercup and stitchwort petals from a Spring meadow at GroundAbsoluteCm (#8503). */
	int32 ScatterSpringMeadowPetals(UWorld& World, const FVector& GroundAbsoluteCm, const FVector& Direction,
		float RadiusCm, int32 MaxBurst, bool bStrong, bool bTrail);

	/** Scatter sparse loose leaves/petals from a leafy mound around a moving body (#9844, #10300). */
	int32 ScatterMoundLeaves(UWorld& World, const FVector& BodyAbsoluteCm, const FVector& VelocityCmPerSec,
		float BodyRadiusCm, float WinterCover, float FrostCover, uint32 LandblockWord,
		AcSeasonVegetation::ELeafyMoundKind Kind = AcSeasonVegetation::ELeafyMoundKind::DarkMoss,
		float MoundTopWorldZCm = 0.0f);

	/** Bodies currently inside nearby Remastered leafy mounds for AcAutumnRustle audio (#9844). */
	TConstArrayView<FAcMoundBodyContact> GetMoundContacts() const { return ActiveMoundContacts; }

	/** Accumulate audio-side microsecond cost for ac.MoundExtras.Stats (#9844). */
	void RecordMoundAudioCostUs(double Microseconds);
	/** Summary of per-part #9844 GameThread cost in microseconds/frame. */
	FString DescribeMoundPerfStats(bool bReset);

private:
	friend class FAcSpringPetalShootsTest;
	friend class FAcSpringOrchardBlossomDistanceTest;

	struct FBlossomPlacement
	{
		FTransform Transform = FTransform::Identity;
		float Window = 0.0f;
		uint64 HostHash = 0;
	};
	struct FBlockBlossom
	{
		TObjectPtr<UInstancedStaticMeshComponent> Component = nullptr;
		uint64 Signature = 0;
		int32 InstanceCount = 0;
	};

	/** Seasonal leaf or petal fall, out of doors with motion allowed. */
	bool IsEnabled(const FAcFrameContextV2& Ctx) const;
	/** Gather the nearest shedding crowns and return the steady wind in cm/s. */
	FVector GatherCrowns(UWorld& World, const FVector& Camera, const FVector& Forward,
		TArray<AcSpringPetals::FCrown>& OutCrowns, bool bRequireRecentlyRendered = true);
	/** The shoots of Mesh in its own space, read once per mesh and seasonal mode. */
	const TArray<AcSpringPetals::FShoot>& FindLocalShoots(const UStaticMesh& Mesh, bool bLeafMode);
	/** Mesh's shoots: its Shoot_NN sockets, else points spread through the upper part of its bounds. */
	static TArray<AcSpringPetals::FShoot> ReadLocalShoots(const UStaticMesh& Mesh);
	/** Autumn releases inside the lower canopy, excluding wind clearance around the tree. */
	static TArray<AcSpringPetals::FShoot> ReadLeafShoots(const UStaticMesh& Mesh);
	/** The verified ground under From: a trace down that meets the streamed terrain itself. */
	bool FindGround(const UWorld& World, const FVector& From, float& OutGroundZ) const;
	void FollowOrigin(const UWorld& World);
	bool EnsureRig(UWorld& World);
	void Draw();
	void Clear();
	void DestroyRig();
	void UpdateBlossom(const FAcFrameContextV2& Ctx);
	bool EnsureBlossomRig(UWorld& World);
	bool EnsureBlossomMesh();
	static uint64 HashBlossomPlacements(const TArray<FBlossomPlacement>& Placements, const FVector& Origin);
	void SyncBlossomBlocks(UWorld& World, bool bSpring, const TSet<uint32>& PlacedBlocks,
		TFunctionRef<void(uint32, TArray<FBlossomPlacement>&)> GatherBlock,
		TFunctionRef<void(UInstancedStaticMeshComponent&, uint32)> StyleComponent);
	int32 CountFittedBlossoms() const;
	void ClearBlossom();

	struct FLeafHost
	{
		TWeakObjectPtr<UStaticMeshComponent> Tree;
		int32 Instance = INDEX_NONE;
	};
	void GatherLeafHosts(const UWorld& World, const FVector& Camera);
	bool CreateLeafRig(UWorld& World);
	bool EnsureLeafMesh(UWorld& World);
	bool EnsureMoundLeafRig(UWorld& World, uint32 LandblockWord);
	bool HasAnyMoundLeaf() const;
	void DrawLeaves();
	void DrawMoundLeaves();
	void GatherNearbyMounds(const UWorld& World, const FVector& Camera);
	bool UpdateMoundInteractions(const FAcFrameContextV2& Ctx, UWorld& World, const FVector& Camera, bool bReducedMotion);
	void ReleaseMoundDemand();
	void GatherFloatingLeaves(const UWorld& World, const FVector& Camera);
	bool TryGatherRiverSnag(const FVector2D& Root, const FVector2D& View, int32 First);
	struct FFloatingLeaf
	{
		FVector Centre = FVector::ZeroVector;
		float Phase = 0.0f;
		float Heading = 0.0f;
		float Length = 0.0f;
		FColor Pigment = FColor::Black;
	};
	static constexpr int32 MaxFloatingLeaves = 96;
	TArray<FFloatingLeaf> FloatingLeaves;
	double NextWaterSearch = 0.0;
	FVector LastWaterSearch = FVector::ZeroVector;
	UPROPERTY(Transient)
	TObjectPtr<UAcWaterDomain> Water = nullptr;
	TArray<FLeafHost> LeafHosts;
	double NextLeafSearch = 0.0;
	FVector LastSearch = FVector::ZeroVector;
	FAcAuthoredSurfaceTier LeafTier;
	TArray<FVector> LeafPositions;
	TArray<FVector> LeafNormals;
	TArray<FColor> LeafColors;
	TArray<FProcMeshTangent> LeafTangents;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> LeafMesh = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcWeatherDomain> WeatherDomain = nullptr;

	TMap<uint32, FBlockBlossom> BlockBlossoms;
	double NextBlossomSearch = 0.0;
	uint64 LastBlossomResidencyRevision = MAX_uint64;
	bool bTriedBlossom = false;
	UPROPERTY(Transient)
	TObjectPtr<AActor> BlossomRig = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> BlossomMesh = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcSeasonDomain> Season = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEnvironmentInteractionDomain> EnvironmentInteraction = nullptr;
	FEnvironmentContactDemandLeaseV1 MoundContactLease;
	struct FMoundHost
	{
		FBox WorldBounds = FBox(ForceInit);
		FTransform InverseWorldTransform = FTransform::Identity;
		FBox LocalBounds = FBox(ForceInit);
		FVector WorldScale = FVector::OneVector;
		float TopWorldZCm = 0.0f;
		float WinterCover = 0.0f;
		float FrostCover = 0.0f;
		uint32 LandblockWord = 0;
		AcSeasonVegetation::ELeafyMoundKind Kind = AcSeasonVegetation::ELeafyMoundKind::DarkMoss;
	};
	struct FMoundMoverState
	{
		bool bInsideLastTick = false;
		bool bHasLastPosition = false;
		FVector LastAbsoluteCm = FVector::ZeroVector;
		double LastPositionSeconds = 0.0;
		float SmoothedSpeedCmPerSec = 0.0f;
		float StrideDistanceCm = 0.0f;
		float NextStrideDistanceCm = 0.0f;
		double NextStrideSeconds = 0.0;
		double NextLeafSeconds = 0.0;
		double NextSnowSeconds = 0.0;
		double LastSeenSeconds = 0.0;
	};
	struct FMoundPerfStats
	{
		uint64 Ticks = 0;
		uint64 ActiveTicks = 0;
		double GatherUs = 0.0;
		double DetectUs = 0.0;
		double LeafSimUs = 0.0;
		double LeafDrawUs = 0.0;
		double SnowPuffUs = 0.0;
		double AudioUs = 0.0;
	};
	TArray<FMoundHost> NearbyMounds;
	FBox NearbyMoundsUnion = FBox(ForceInit);
	double NextMoundSearch = 0.0;
	FVector LastMoundSearch = FVector::ZeroVector;
	TArray<FAcMoundBodyContact> ActiveMoundContacts;
	TMap<uint32, FMoundMoverState> MoundMovers;
	FMoundPerfStats MoundPerf;
	FAcAuthoredSurfaceTier MoundLeafTier;
	TArray<FTransform> MoundLeafTransforms;
	TArray<float> MoundLeafCoverCache;
	TArray<uint8> MoundLeafKindCache;
	int32 MoundLeafActiveCount = 0;
	float MoundLeafLastWinterAffinity = -1.0f;
	uint32 MoundLeafLandblock = MAX_uint32;
	bool bMoundLeafRigFailed = false;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> MoundLeafInstances = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> MoundLeafMeshAsset = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<AActor> Rig = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> Instances = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> ButtercupInstances = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UInstancedStaticMeshComponent> StitchwortInstances = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> Weather = nullptr;

	AcSpringPetals::FSimulation Simulation;
	TArray<AcSpringPetals::FCrown> CachedCrowns;
	TMap<TObjectKey<UStaticMesh>, TArray<AcSpringPetals::FShoot>> LocalShoots;
	TMap<TObjectKey<UStaticMesh>, TArray<AcSpringPetals::FShoot>> LocalLeafShoots;
	FIntVector CachedOrigin = FIntVector::ZeroValue;
	bool bRigFailed = false;
	bool bEnabled = false;
	int32 CrownCount = 0;
	float PeakBloom = 0.0f;
};
