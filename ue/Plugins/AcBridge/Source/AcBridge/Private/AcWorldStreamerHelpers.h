#pragma once

#include "AcRuntimeTexture.h"
#include "AcWorldTeardownHelpers.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "Containers/Queue.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "UObject/WeakObjectPtr.h"

class UAcAssetLibrary;
class UAcEffectsDomain;
class UAcStaticParticleComponent;
class UInstancedStaticMeshComponent;
class UPrimitiveComponent;
class USceneComponent;
class UStaticMesh;

namespace AcWorldStreamerPrivate
{
	/**
	 * Stamps a native static placement's component with its retail model identity
	 * (`AcSource_0x01002D1B`). Editor audition tools select by it (art_preview_session.py
	 * `source_id`): a building exterior and its env-cell room share one placement origin, so
	 * position alone cannot tell them apart. Env-cell room geometry carries no tag; a shape key
	 * is not a model identity. A mesh-less effects holder carries it on its root.
	 */
	void TagSourceModel(USceneComponent& Component, uint32 ModelId);
	/** Whether any of the actor's components carries TagSourceModel's stamp for ModelId. */
	bool HasSourceModel(const AActor& Actor, uint32 ModelId);

	/** Create and configure the instanced component for one landblock scenery model batch. */
	UInstancedStaticMeshComponent* CreateSceneryInstancedComponent(
		AActor& Actor, USceneComponent& Root, UStaticMesh& MeshAsset, uint32 ModelId, int32 PlacementCount);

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

	int32 SurfaceDebugOpenObjects();
	// ac.stream.Profile / ac.stream.BudgetMs for readers outside AcWorldStreamer.cpp. Read them
	// here, never through a cached IConsoleVariable*: a Live Coding patch can re-register a
	// plugin-owned cvar and free the old object (issue #1976).
	bool StreamProfileEnabled();
	float StreamBudgetMs();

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

	// A resumable actor builder always advances at least one step before honoring its deadline.
	// That one-step floor guarantees progress even when an individual actor exceeds the budget.
	inline bool ShouldYieldIncrementalBuild(
		double DeadlineSeconds, double NowSeconds, int32 AdvancedThisCall)
	{
		return DeadlineSeconds > 0.0 && AdvancedThisCall > 0 &&
			NowSeconds >= DeadlineSeconds;
	}

	// Streamed actors leave their maps at once and are destroyed across ticks under a shared
	// slice (the streamer's Retirement stage); bridge loss and shutdown drain unbounded.
	inline void RetireStreamedActor(AActor* Actor, TQueue<TWeakObjectPtr<AActor>>& Retired)
	{
		// A return teleport or an interior transition must not expose retired geometry or camera
		// collision while its components await destruction. It no longer owns a streaming key.
		Actor->SetActorHiddenInGame(true);
		// Remove query bodies instead of updating every instance's collision filter
		// just to destroy those same bodies during retirement. Unregistering also
		// stops component ticks and removes render proxies immediately.
		Actor->UnregisterAllComponents();
		Actor->SetActorEnableCollision(false);
		Actor->SetActorTickEnabled(false);
		Retired.Enqueue(Actor);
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
