#pragma once

#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcHoltburgDetailStreamer.generated.h"

class UAcWorldStreamer;
class UStaticMesh;
class UStaticMeshComponent;
namespace AcHoltburgBuildings { struct FDetail; }
struct FAcPlacedContentCount;

/** Builds detail from copied building shells and keeps generated meshes by model. */
UCLASS()
class UAcHoltburgDetailStreamer final : public UObject
{
	GENERATED_BODY()

private:
	friend class UAcWorldStreamer;

	bool Request(UAcWorldStreamer& Streamer, UStaticMeshComponent& Source, uint32 ModelId, uint32 Landblock);
	void Tick(UAcWorldStreamer& Streamer);
	/** Adds one placed shell to OutCount (#9563). */
	void CountPlaced(UAcWorldStreamer& Streamer, const UStaticMeshComponent& Source, uint32 ModelId,
		FAcPlacedContentCount& OutCount) const;
	/** The model's own saved replacement is whole: its shell asks for no detail. */
	static bool HasWholeReplacement(const UStaticMeshComponent& Source, uint32 ModelId);
	bool IsSettled() const { return HoltburgDetailJobs.IsEmpty(); }
	void CancelPending();
	void ResetCache();

	struct FAcHoltburgDetailTarget
	{
		TWeakObjectPtr<UStaticMeshComponent> Source;
		uint32 Landblock = 0;
	};
	struct FAcHoltburgDetailJob
	{
		TArray<FAcHoltburgDetailTarget> Targets; // the capturing shell first, then later spawns
		TWeakObjectPtr<const UStaticMesh> Shell; // the asset the geometry was captured from
		uint32 ModelId = 0;
		double StartSeconds = 0.0;
		TFuture<TSharedPtr<AcHoltburgBuildings::FDetail>> Generating;
	};
	struct FAcHoltburgDetailCacheEntry
	{
		TWeakObjectPtr<const UStaticMesh> Shell;
		TSharedPtr<AcHoltburgBuildings::FDetail> Detail; // recipes and skip reason; geometry dropped
	};
	TArray<FAcHoltburgDetailJob> HoltburgDetailJobs;
	TMap<uint32, FAcHoltburgDetailCacheEntry> HoltburgDetailCache;
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<UStaticMesh>> HoltburgDetailMeshes;
};
