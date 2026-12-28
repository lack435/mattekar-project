#pragma once

#include "AcGroundWindow.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "PSOPrecacheFwd.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRegionalScenerySubsystem;
class UAcWorldStreamer;
class UMaterialInterface;
class UStaticMeshComponent;
struct FAcCharacterSceneSpot;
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
		/** When set (a character-scene place), skip landblocks outside this camera's view; entry areas scan every block. */
		TOptional<AcGroundWindow::FScenePlace> View;
		bool operator==(const FArea&) const = default;
	};

	/** What the scene knows when choosing which grounds to compile ahead. */
	struct FPlanInput
	{
		uint32 EntryLandblock = 0;
		int32 EntryRadius = 0;
		uint32 ShownHeritage = 0;
		int32 SceneRadius = 0;
		/** The screen's width over its height: a wide one sees more grounds of a place. */
		double AspectRatio = 16.0 / 9.0;
		TConstArrayView<const FAcCharacterSceneSpot*> WantedPlaces;
		/** Still on the server list or logging in, before the character list stands. */
		bool bBeforeList = false;
		/** The server chosen or logging in uses other DATs than the scene's own: ask for none. */
		bool bUsesOtherDats = false;
	};

	/** Call it while there is time for it. The grounds of Areas are wanted, those of the first of them first. Surface is
	 *  a ground that stands: the others are drawn as it is. */
	void Update(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery, const UStaticMeshComponent& Surface,
		TConstArrayView<FArea> Areas);
	/** Discards any in-flight async asset load whose pipelines have not been requested yet, so an invalidated plan
	 *  cannot compile the previous selection's ground once planning resumes. */
	void CancelPendingLoad();
	void Reset();

	/** The areas to compile ahead, in order: the entry destination first, then the places wanted, or with no history
	 *  the starting towns followed by the creator's places. Empty when the server uses other DATs. */
	static TArray<FArea> PlanAreas(const FPlanInput& Input);

	/** Whether TargetDatDirectory differs from SceneDatDirectory, or either is unresolved so equivalence is unknown. */
	static bool UsesOtherDatDirectory(const FString& SceneDatDirectory, const FString& TargetDatDirectory);

	struct FGround
	{
		FSoftObjectPath Path;
		/** A landblock that keeps it stands near enough for Lumen's bounced light, which takes one more slow pipeline (#10099). */
		bool bNear = false;
	};
	/** The grounds Area is drawn with, each once, the nearest first. */
	static TArray<FGround> FindGrounds(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery,
		const FArea& Area);

private:
	friend class FAcCharacterSceneGroundsTest;
	void BeginLoad(const FGround& Ground, EPSOPrecachePriority InPriority, TConstArrayView<FArea> InAreas);
	void Request(UMaterialInterface& Ground, const UStaticMeshComponent& Surface, bool bCards);

	/** Every ground asked for, kept in memory with its pipelines until the scene ends. */
	struct FAsked
	{
		TSharedPtr<FStreamableHandle> Load;
		bool bNear = false;
	};
	TMap<FSoftObjectPath, FAsked> Asked;
	/** The one on its way; null for none. */
	TSharedPtr<FStreamableHandle> Loading;
	FSoftObjectPath LoadingPath;
	/** The plan that started Loading; if Areas changes before it is requested, Loading is cancelled. */
	TArray<FArea> LoadingAreas;
	EPSOPrecachePriority Priority = EPSOPrecachePriority::Medium;
	/** The one that compiles, and what of it. */
	TWeakObjectPtr<UMaterialInterface> Current;
	FGraphEventArray Compiling;
	double CurrentSeconds = 0.0;
	bool bNear = false;
	bool bCardsRequested = false;
	/** Its shaders were still to compile when its pipelines were asked for, so they have to be asked for again. */
	bool bShadersMissing = false;
	/** What there is nothing left to do for, until any of it changes: DoneGround, what Surface wears, does with the tier. */
	TArray<FArea> DoneAreas;
	TWeakObjectPtr<const UMaterialInterface> DoneGround;
	uint64 DoneTerrain = 0;
};
