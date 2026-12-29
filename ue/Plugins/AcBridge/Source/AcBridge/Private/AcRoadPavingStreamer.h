#pragma once

#include "AcRoadPaving.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcRoadPavingStreamer.generated.h"

class AActor;
class UAcWorldStreamer;
struct FAcControlReadScratch;
namespace AcRoadPaving { struct FLayout; struct FBlockInputs; }

/** Owns copied paving jobs, bounded layout/input caches and resident prototypes.
 * Components remain children of the streamer's terrain actors and retire with them. */
UCLASS()
class UAcRoadPavingStreamer final : public UObject
{
	GENERATED_BODY()

private:
	friend class UAcWorldStreamer;

	struct FAcRoadPavingBlock
	{
		TWeakObjectPtr<AActor> Owner;
		TArray<TWeakObjectPtr<class UInstancedStaticMeshComponent>> Components;
		TSharedPtr<AcRoadPaving::FLayout> Pending; // layout still being realized, null once complete
		TSharedPtr<AcRoadPaving::FLayout> Realized; // layout of the built components, for FindRoadPavingRise
		TFuture<TSharedPtr<AcRoadPaving::FLayout>> Placing; // worker-thread placement not yet collected
		int32 NextPrototype = 0;
		int32 RealizeTicks = 0;
		double PrepareMs = 0.0;
		double RealizeMs = 0.0;
		bool bCached = false;
	};

	void TickRoadPaving(UAcWorldStreamer& Streamer, bool bHavePlayerLandblock, uint32 PlayerLandblock, bool bIndoors,
		bool bDeferUnseen);
	bool FindRoadPavingRise(uint32 Landblock, const FVector& WorldPoint, double& OutRiseCm, double& OutGroundZ, double ReachCm) const;
	bool PrepareRoadPaving(UAcWorldStreamer& Streamer, uint32 Word);
	void AdvanceRoadPaving(UAcWorldStreamer& Streamer, uint32 Word, FAcRoadPavingBlock& Block, double Deadline);
	void RemoveRoadPaving(UAcWorldStreamer& Streamer, uint32 Word);
	void ResetForHibernation();
	/** Every road in reach that has stones shows them. */
	bool IsSettled() const { return bSettled; }
	void RememberRoadPavingLayout(uint32 Word, const TSharedPtr<AcRoadPaving::FLayout>& Layout);
	bool EnsureRoadPavingAssets();

	TMap<uint32, FAcRoadPavingBlock> RoadPavingBlocks;
	TMap<uint32, TSharedPtr<AcRoadPaving::FLayout>> RoadPavingCache;
	TArray<uint32> RoadPavingCacheOrder;
	/** Decoded, composition-applied control weight planes and terrain-cut ground by landblock;
	 *  neighbours share them. */
	TMap<uint32, TSharedPtr<const AcRoadPaving::FBlockInputs>> RoadPavingInputCache;
	TArray<uint32> RoadPavingInputCacheOrder;
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UStaticMesh>> RoadPavingMeshes;
	TArray<FVector> RoadPavingSizes;
	TArray<AcRoadPaving::FStoneTop> RoadPavingTops;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInterface> RoadPavingMaterial = nullptr;
	/** Prototypes stream in asynchronously on the first in-world tick; paving waits for them. */
	TSharedPtr<struct FStreamableHandle> RoadPavingLoadHandle;
	/** Bounded GameThread scratch for ReadControlPlanes during PrepareRoadPaving; freed when settled. */
	TSharedPtr<FAcControlReadScratch> ControlReadScratch;
	TArray<uint8> ControlIdxScratch;
	void TrimReadScratch();
	bool bSettled = false;
	bool bRoadPavingAssetsRequested = false;
	bool bRoadPavingAssetsResolved = false;
	bool bRoadPavingAssetsValid = false;
};
