#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "PSOPrecacheFwd.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalScenerySubsystem;
class UAcWorldStreamer;
class UMaterialInterface;
class UStaticMeshComponent;
struct FStreamableHandle;

/**
 * Compiles the grounds of the places the player may go to from the character scene, while they look at the one that
 * stands (#9793). On a new driver cache each region's ground takes the graphics driver many seconds, which the player
 * otherwise waits for once the place is asked for. One ground at a time and after all else, so little is in the way
 * when they enter the world. The grounds are the ones the places draw with, whatever the quality.
 */
class FAcCharacterSceneGrounds final
{
public:
	struct FArea
	{
		uint32 Landblock = 0;
		/** How many landblocks each side of it. */
		int32 Radius = 0;
		/** High for one the player is sure to need. Medium waits behind all else, and while they enter the world; its
		 *  grounds take one of the driver's compile threads at a time, so that an entry finds the other free. */
		EPSOPrecachePriority Priority = EPSOPrecachePriority::Medium;
		bool operator==(const FArea&) const = default;
	};

	/** Call it while there is time for it. The grounds of Areas are wanted, those of the first of them first. Surface is
	 *  a ground that stands: the others are drawn as it is. */
	void Update(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery, const UStaticMeshComponent& Surface,
		TConstArrayView<FArea> Areas);
	void Reset();

	/** The grounds Area is drawn with, each once, the nearest first. */
	static TArray<FSoftObjectPath> FindGrounds(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery,
		const FArea& Area);

private:
	void Request(UMaterialInterface& Ground, const UStaticMeshComponent& Surface, bool bCards);

	/** Every ground asked for, kept in memory with its pipelines until the scene ends. */
	TMap<FSoftObjectPath, TSharedPtr<FStreamableHandle>> Asked;
	/** The one on its way; null for none. */
	TSharedPtr<FStreamableHandle> Loading;
	EPSOPrecachePriority Priority = EPSOPrecachePriority::Medium;
	/** The one that compiles, and what of it. */
	TWeakObjectPtr<UMaterialInterface> Current;
	FGraphEventArray Compiling;
	double CurrentSeconds = 0.0;
	bool bCardsRequested = false;
	/** Its shaders were still to compile when its pipelines were asked for, so they have to be asked for again. */
	bool bShadersMissing = false;
	/** What there is nothing left to do for, until any of it changes: DoneGround, what Surface wears, does with the tier. */
	TArray<FArea> DoneAreas;
	TWeakObjectPtr<const UMaterialInterface> DoneGround;
	uint64 DoneTerrain = 0;
};
