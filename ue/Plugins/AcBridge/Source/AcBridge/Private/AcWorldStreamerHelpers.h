#pragma once

#include "AcRuntimeTexture.h"
#include "AcWorldStreamerTypes.h"
#include "AcWorldTeardownHelpers.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Queue.h"
#include "Containers/Set.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtr.h"

class UAcAssetLibrary;
class UAcEffectsDomain;
class UAcStaticParticleComponent;
class UAcWorldStreamer;
namespace AcAutumnGround { class FGrassField; }
class UInstancedStaticMeshComponent;
class UMeshComponent;
class UPrimitiveComponent;
class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;

namespace AcWorldStreamerPrivate
{
	/** The constant glow a surface building's rooms take now (ac.InteriorCellAmbient, exposure-compensated). */
	float InteriorCellGlow();

	/** The generated terrain root that wears the landblock's splat MID. A quality change rebases only it
	 *  (and road paving): an imported fallback root and every rider on the actor keep their own (#8063). */
	inline const FName TerrainSplatSurfaceTag(TEXT("AcTerrainSplatSurface"));

	/**
	 * Stamps a native static placement's component with its retail model identity
	 * (`AcSource_0x01002D1B`). Editor audition tools select by it (art_preview_session.py
	 * `source_id`): a building exterior and its env-cell room share one placement origin, so
	 * position alone cannot tell them apart. Env-cell room geometry carries no tag; a shape key
	 * is not a model identity. A mesh-less effects holder carries it on its root.
	 */
	void TagSourceModel(USceneComponent& Component, uint32 ModelId);
	/** Changes whenever TagSourceModel stamps a component, so a search by model can be kept until then. */
	uint32 GetSourceModelRevision();
	/** Set up the room receiver and its camera body before component registration. */
	void ConfigureCellReceiver(UStaticMeshComponent& Mesh, uint32 FullCellId, uint32 ModelId);
	/** Tag a placed static and apply its model-specific draw policy. */
	void ConfigureStaticModel(UStaticMeshComponent& Mesh, uint32 ModelId);
	/** Whether any of the actor's components carries TagSourceModel's stamp for ModelId. */
	bool HasSourceModel(const AActor& Actor, uint32 ModelId);
	/** The model a component is stamped with (TagSourceModel), or 0. */
	uint32 FindSourceModel(const USceneComponent& Component);
	/** Where a placed static stands, for its ambient. */
	enum class EStaticPlace : uint8
	{
		Outdoors,
		Room,
		DungeonCell,
	};
	inline EStaticPlace StaticPlaceOf(bool bOutdoor, bool bDungeonCell)
	{
		return bOutdoor ? EStaticPlace::Outdoors : bDungeonCell ? EStaticPlace::DungeonCell : EStaticPlace::Room;
	}
	/** A placed static's ambient policy, before any presentation owner copies or replaces it: one standing in a dungeon
	 *  cell is marked so (it keeps the dungeon's policy), and a Remastered static drawn whole (a tree, a menhir) is lit
	 *  like any authored prop, its placed mesh and the component presenting it taking the prop receiver, unless
	 *  AcWallArtAmbient lists ModelId as wall art or a banner hung in the open. */
	void SelectStaticAmbient(const UStaticMesh& Asset, uint32 ModelId, UStaticMeshComponent& Mesh, UMeshComponent& Presented, EStaticPlace Place);

	void AttachPlacedProps(UMeshComponent& Presented, const FAcScenePlacement& Placement,
		const TArray<FAcScenePlacement>& Placements, bool bHasTrialMesh);

	/** Create and configure the instanced component for one landblock scenery model batch. StableKey names
	 * the batch (landblock, model, split) and seeds its per-instance variation, so a tree keeps its variation
	 * whatever order the session streamed it in (#8586). */
	UInstancedStaticMeshComponent* CreateSceneryInstancedComponent(AActor& Actor, USceneComponent& Root,
		UStaticMesh& MeshAsset, uint32 ModelId, int32 PlacementCount, uint64 StableKey);

	/** Append the model-specific instance data following the two weather floats. */
	void AppendScenerySurfaceData(const UAcWorldStreamer& Streamer, uint32 LandblockWord, uint32 ModelId,
		const FVector& Position, const AcAutumnGround::FGrassField& Autumn, TArray<float>& OutData);

	struct FSceneryBatchGroup
	{
		uint32 ModelId = 0;
		TOptional<uint32> PlacementVariant;
		bool bDefaultAnimated = false;
		bool bLeafySplitBatch = false;
		TArray<FAcScenePlacement> Placements;
		uint32 StablePlacementCount = 0;
	};

	// Scene objects also contain copies of the woodland scenery tree.
	inline bool IsWoodlandBroadleaf(uint32 ModelId)
	{
		return ModelId == 0x02000240u || ModelId == 0x02001C31u;
	}

	// The lavender prisms, bare and as their Setup. They stand in groups, so neighbours take different sculpts.
	inline bool IsLavenderPrism(uint32 ModelId)
	{
		return ModelId == 0x01001BC9u || ModelId == 0x0200083Eu;
	}

	inline float StandaloneWinterCover(const FAcScenePlacement& Placement, float BoundCover,
		TFunctionRef<float(const FVector&)> SampleRoot)
	{
		return IsWoodlandBroadleaf(Placement.ModelId) ? SampleRoot(Placement.AcPos) : BoundCover;
	}

	/** Deterministic spatial choice of a placement variant (unset for canonical 0, else 1..VariantCount-1).
	 *  Depends only on landblock, model, and quantized AC position so a tree keeps the same variant at every
	 *  distance, after world-origin rebasing, and across reloads. Always unset when VariantCount <= 1. */
	TOptional<uint32> ChooseSceneryPlacementVariant(
		uint32 LandblockWord, uint32 ModelId, const FVector& AcPos, uint32 VariantCount);

	/** The variant a scene object or a cell's static takes, unset for a model that only comes in one shape there.
	 *  Prefetch, readiness checks and spawn must all ask here, or they wait on one mesh and place another. */
	TOptional<uint32> StandaloneVariant(
		const UAcAssetLibrary& Assets, uint32 LandblockWord, const FAcScenePlacement& Placement);

	/** Group a landblock's scenery placements by model (and authored placement variant when VariantCountFn
	 *  reports > 1), splitting mixed bare-eligible broadleaf models so root-cover >= BareTreeRootCoverThreshold
	 *  instances swap to SM_Bare_* in settled Winter. The callbacks take the presentation model:
	 *  SampleWinterCoverFn returns the root cover the batch's instances carry, and IsOasisCrownFn picks out
	 *  the broadleaves that turn on a sheltered oasis. They get their own batch, first for their (model, variant),
	 *  holding only them, so any one of its placements identifies it. */
	void BuildSceneryBatchGroups(const TArray<FAcScenePlacement>& Placements,
		const TSet<uint32>& AnimatedModels,
		TFunctionRef<bool(uint32)> HasBareTreeMeshFn,
		TFunctionRef<float(uint32, const FVector&)> SampleWinterCoverFn,
		TFunctionRef<bool(uint32, const FVector&)> IsOasisCrownFn, TArray<FSceneryBatchGroup>& OutGroups);

	void BuildSceneryBatchGroups(uint32 LandblockWord, const TArray<FAcScenePlacement>& Placements,
		const TSet<uint32>& AnimatedModels,
		TFunctionRef<uint32(uint32)> VariantCountFn,
		TFunctionRef<bool(uint32, TOptional<uint32>)> HasBareTreeMeshFn,
		TFunctionRef<float(uint32, const FVector&)> SampleWinterCoverFn,
		TFunctionRef<bool(uint32, const FVector&)> IsOasisCrownFn, TArray<FSceneryBatchGroup>& OutGroups);

	/**
	 * Retail markers: setups whose geometry is empty by design (no drawable triangles) and which
	 * exist to carry effects. Light markers are 79 setups on one invisible part, placed ~75k times
	 * across 1,651 dungeon landblocks, 167 of which have no other light. Collision-only markers
	 * draw nothing because retail selects a null degrade band for them (#3416), yet some own a
	 * default particle script. The static-placement paths skip a setup whose mesh resolves to
	 * nothing, so this spawns a mesh-less holder carrying the setup's lights and static particle
	 * program. Returns nullptr when SetupId is not an empty-by-design setup owning lights or a
	 * default particle script; the caller tracks the holder like any placed prop.
	 */
	AActor* SpawnMeshlessEffectsHolder(UWorld& World, const UAcAssetLibrary& Assets,
		UAcEffectsDomain* Effects, uint32 SetupId, const FTransform& SpawnTransform, bool bOutdoor,
		uint32 ParticleCellId, FName LightTag = NAME_None, uint32 SourceCellId = 0);

	/**
	 * Attach a static placement's setup lights (a fixture's, with its housing treatment) and its particle program:
	 * the model's own, or for a lit fixture's bare part its setup's, set where that setup's origin stands
	 * (AcAuthoredProp::EffectsSetup, #4427). Returns the program, if any.
	 */
	/** A placement's setup lights and DefaultScript: its particle program, and the texture scroll the script sets
	 *  (AcTextureScroll) when Assets is given. */
	UAcStaticParticleComponent* AttachPlacementEffects(UAcEffectsDomain& Effects, AActor& Actor, uint32 ModelId,
		bool bOutdoor, uint32 SourceCellId, uint32 ParticleCellId, const UAcAssetLibrary* Assets = nullptr);

	// True when any texel's road channel (weight byte 1) is strong enough to support paving.
	bool ControlPlaneHasRoad(const TArray<uint8>& WeightPlane, int32 BytesPerTexel);
	/** Whether a block needs the terrain variant that carries the obsidian plains surface. TypePlane is the
	 *  block's terrain types with any neighbour gutter its texture filters across. */
	bool ShowsObsidianGround(uint32 LandblockWord, const TArray<uint8>& TypePlane);
	/** Whether the plains can dress any terrain type in the block, not only their own. */
	bool IsObsidianRimBlock(uint32 LandblockWord);
	constexpr int32 VolcanicThermalLightVisibleBudget = 8;
	constexpr int32 VolcanicThermalLightShadowBudget = 2;
	constexpr float VolcanicThermalLightMinCoverage = 0.62f;
	constexpr float VolcanicThermalLightMaxRoadCoverage = 0.12f;
	constexpr float VolcanicThermalLightMinNormalZ = 0.58f;

	/**
	 * Bounded volcanic beautiful-corner study: the exact volcanic island around 0xB9EE. The land
	 * connected to the study is 123 landblocks inside the bounding box 0xB3-0xBF x 0xE8-0xF4, with
	 * no enclosed water blocks. The 26 sea blocks inside that box (the coastal corners and the
	 * lake bay along 0xEC) are NOT study blocks: the terrain material would ignore them anyway, but
	 * the weather overlay and placement gates key off the same predicate and must not fire over open
	 * water. One bit per block, one row per Y from 0xE8 upward, bit 0 = X 0xB3. Source inventory:
	 * art-lab work/volcanic-expansion-inventory (DAT flood fill). Still one region, not world-wide
	 * type-25/26 admission. ue/Tools/volcanic_ground_manifest.py mirrors this table.
	 */
	constexpr uint32 VolcanicStudyMinX = 0xB3u;
	constexpr uint32 VolcanicStudyMaxX = 0xBFu;
	constexpr uint32 VolcanicStudyMinY = 0xE8u;
	constexpr uint32 VolcanicStudyMaxY = 0xF4u;
	constexpr uint16 VolcanicIslandRows[13] = {
		0x07BC, 0x07BC, 0x0FBF, 0x1FBF, 0x1E0F, 0x1FFF, 0x1FFF,
		0x1FFF, 0x1FFE, 0x07FC, 0x07F8, 0x03F8, 0x0040 };
	constexpr int32 VolcanicIslandLandblockCount = 123;

	constexpr bool IsVolcanicStudyLandblock(uint32 LandblockWord)
	{
		const uint32 X = (LandblockWord >> 8) & 0xFFu;
		const uint32 Y = LandblockWord & 0xFFu;
		if (X < VolcanicStudyMinX || X > VolcanicStudyMaxX ||
			Y < VolcanicStudyMinY || Y > VolcanicStudyMaxY)
		{
			return false;
		}
		return ((VolcanicIslandRows[Y - VolcanicStudyMinY] >> (X - VolcanicStudyMinX)) & 1u) != 0u;
	}

	constexpr bool IsActiveVolcanicTerrainType(uint8 TerrainType)
	{
		return TerrainType == 25u || TerrainType == 26u;
	}

	constexpr float VolcanicThermalLavaCoverage(
		uint8 BaseType, uint8 OverlayType, float OverlayShare)
	{
		return (BaseType == 25 ? 1.0f - OverlayShare : 0.0f) +
			(OverlayType == 25 ? OverlayShare : 0.0f);
	}

	constexpr bool IsVolcanicThermalCandidateEligible(
		uint8 BaseType, uint8 OverlayType, float OverlayShare,
		float RoadCoverage, float NormalZ)
	{
		return VolcanicThermalLavaCoverage(BaseType, OverlayType, OverlayShare) >=
				VolcanicThermalLightMinCoverage &&
			RoadCoverage <= VolcanicThermalLightMaxRoadCoverage &&
			NormalZ >= VolcanicThermalLightMinNormalZ;
	}

	constexpr int32 ClampVolcanicThermalVisibleCount(int32 CandidateCount)
	{
		return CandidateCount < 0 ? 0 :
			(CandidateCount < VolcanicThermalLightVisibleBudget ?
				CandidateCount : VolcanicThermalLightVisibleBudget);
	}

	constexpr bool IsVolcanicThermalShadowKey(int32 PoolIndex)
	{
		return PoolIndex >= 0 && PoolIndex < VolcanicThermalLightShadowBudget;
	}

	/** Which chosen candidate each pool slot shows, as an index into ChosenKeys (nearest first). A candidate
	 *  that stays in its tier (shadow key or fill) keeps its slot: a tier's slots are identical, so only its
	 *  order would change, but moving a key light discards its cached shadow map (#9007). */
	TArray<int32> AssignVolcanicThermalSlots(TConstArrayView<uint64> PreviousKeys, TConstArrayView<uint64> ChosenKeys);

	int32 SurfaceDebugOpenObjects();
	// ac.stream.Profile / ac.stream.BudgetMs for readers outside AcWorldStreamer.cpp. Read them
	// here, never through a cached IConsoleVariable*: a Live Coding patch can re-register a
	// plugin-owned cvar and free the old object (issue #1976).
	bool StreamProfileEnabled();
	float StreamBudgetMs();
	/**
	 * Per-layer spawn slice (ms) while the destination is held in portal space, HoldSeconds into
	 * the hold: the smooth-tunnel slice, raised to the catch-up slice once a long load must still
	 * finish well inside the bridge's fail-safe (#8607).
	 */
	inline float PortalSpawnBudgetMs(float SmoothBudgetMs, double HoldSeconds)
	{
		// Past this much hold, finishing the load matters more than the frame rate: the slice
		// returns to the 2 ms that once was the default. 0 means unbounded and stays so.
		constexpr double CatchUpHoldSeconds = 12.0;
		constexpr float CatchUpBudgetMs = 2.0f;
		if (SmoothBudgetMs <= 0.0f || HoldSeconds < CatchUpHoldSeconds)
		{
			return SmoothBudgetMs;
		}
		return FMath::Max(SmoothBudgetMs, CatchUpBudgetMs);
	}

	template <typename TDesired, typename TRealized>
	bool ContainsEveryDesiredKey(const TDesired& Desired, const TRealized& Realized)
	{
		for (const auto Key : Desired)
		{
			if (!Realized.Contains(Key)) { return false; }
		}
		return true;
	}

	/** Every realized block was applied at the current generation, so no refresh is due. */
	inline bool AreStreamedGenerationsCurrent(const TMap<uint32, uint64>& Applied, uint64 CurrentGeneration)
	{
		for (const TPair<uint32, uint64>& Pair : Applied)
		{
			if (Pair.Value != CurrentGeneration) { return false; }
		}
		return true;
	}

	/**
	 * When to look again at a block or room whose meshes are still loading. A first place behind character select waits
	 * seconds for them, and looking at every one in every frame took a third of the frames that load them (#9476).
	 */
	double GetNextMeshPassSeconds();

	// A resumable actor builder always advances at least one step before honoring its deadline.
	// That one-step floor guarantees progress even when an individual actor exceeds the budget.
	inline bool ShouldYieldIncrementalBuild(
		double DeadlineSeconds, double NowSeconds, int32 AdvancedThisCall)
	{
		return DeadlineSeconds > 0.0 && AdvancedThisCall > 0 &&
			NowSeconds >= DeadlineSeconds;
	}

	/** Leave hidden floor marks unmounted. Only the visible art moves to meet the floor. */
	bool ResolveStaticPosition(const FAcScenePlacement& Placement, const UStaticMesh& Prop,
		const FAcEnvCell& Cell, UAcAssetLibrary& Assets, const UStaticMesh* DatRoom, FVector& OutPosition);
	bool IsBuriedOutdoorStain(const UAcWorldStreamer& Streamer, uint32 ModelId,
		const UStaticMesh& Prop, const FVector& AcWorld, double Scale);

	/**
	 * A surface building's room static far larger than any building (#8302). Retail draws a building cell's
	 * contents only through that cell's portals, so a room's sky dome (GfxObj 0x010015EF, a 1 km star
	 * hemisphere in a 0xBC11 hilltop room) shows only through its windows. A placed actor has no portal
	 * clip: from Kara, 1 km away, that dome hung across the daytime sky. A building room static past this
	 * radius is not furniture and is not drawn; dungeon cells (no outside view) keep theirs.
	 */
	constexpr float MaxBuildingRoomStaticRadiusCm = 10000.0f;

	constexpr bool IsSkyScaleBuildingRoomStatic(bool bSurfaceBuildingCell, float MeshSphereRadiusCm)
	{
		return bSurfaceBuildingCell && MeshSphereRadiusCm > MaxBuildingRoomStaticRadiusCm;
	}

	// Streamed actors leave their maps at once and are destroyed across ticks under a shared
	// slice (the streamer's Retirement stage); bridge loss and shutdown drain unbounded.
	inline void RetireStreamedActor(AActor* Actor, TQueue<TWeakObjectPtr<AActor>>& Retired)
	{
		// A return teleport or an interior transition must not expose retired geometry or camera
		// collision while its components await destruction. It no longer owns a streaming key.
		// Remove query bodies instead of updating every instance's collision filter
		// just to destroy those same bodies during retirement. Unregistering also
		// stops component ticks and removes render proxies immediately. It goes first, so that
		// hiding the actor does not first queue every component for a new render state.
		Actor->UnregisterAllComponents();
		Actor->SetActorHiddenInGame(true);
		Actor->SetActorEnableCollision(false);
		Actor->SetActorTickEnabled(false);
		Retired.Enqueue(Actor);
	}

	/** Work that nobody can see is put off at most this long. */
	constexpr double MaxWorkDeferSeconds = 2.0;

	/** #9385: the ticks after a landblock crossing build a strip of blocks. Work that cannot be seen waits for a tick
	 *  that built none; under a loading hold nothing waits. */
	inline bool ShouldDeferWork(bool bSpawning, bool bHolding, double NowSeconds, double& InOutDeferredSince)
	{
		if (!bSpawning || bHolding)
		{
			InOutDeferredSince = 0.0;
			return false;
		}
		if (InOutDeferredSince == 0.0) { InOutDeferredSince = NowSeconds; }
		return NowSeconds - InOutDeferredSince < MaxWorkDeferSeconds;
	}

	inline int32 DrainRetiredStreamActors(TQueue<TWeakObjectPtr<AActor>>& Retired, double DeadlineSeconds)
	{
		int32 Drained = 0;
		TWeakObjectPtr<AActor> Weak;
		while (Retired.Dequeue(Weak))
		{
			if (AActor* Actor = Weak.Get()) { AcWorldTeardown::DestroyActorUnlessTearingDown(Actor); }
			++Drained;
			// Match the spawn loops: guarantee progress, then yield at an actor boundary. Zero is
			// unbounded and is used only for bridge loss/shutdown, never a normal streaming tick.
			if (ShouldYieldIncrementalBuild(
				DeadlineSeconds, FPlatformTime::Seconds(), Drained)) { break; }
		}
		return Drained;
	}

	// Make a single-mip uncompressed byte control texture. Type-index maps need nearest
	// filtering so values such as grass(1) and water(16) stay byte-exact; weight
	// maps use bilinear filtering for smooth blend and road ramps.
	inline UTexture2D* MakeControlTexture(
		int32 Res, const uint8* Data, int32 BytesPerTexel, bool bNearest)
	{
		if (Res <= 0 || Data == nullptr ||
			(BytesPerTexel != 1 && BytesPerTexel != 2 && BytesPerTexel != 4))
		{
			return nullptr;
		}
		UTexture2D* Texture = UTexture2D::CreateTransient(
			Res, Res, BytesPerTexel == 1 ? PF_G8 :
				(BytesPerTexel == 2 ? PF_R8G8 : PF_R8G8B8A8));
		if (Texture == nullptr)
		{
			return nullptr;
		}
		Texture->SRGB = false;
		Texture->Filter = bNearest ? TF_Nearest : TF_Bilinear;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		void* Destination = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Destination, Data, static_cast<int64>(Res) * Res * BytesPerTexel);
		Mip.BulkData.Unlock();
		// Every streamed landblock builds these; kept in RAM they were about 23 MB at Shoushi and growing (#4906).
		FAcRuntimeTexture::FreeMipsOnUpload(*Texture->GetPlatformData());
		Texture->UpdateResource();
		return Texture;
	}
}
