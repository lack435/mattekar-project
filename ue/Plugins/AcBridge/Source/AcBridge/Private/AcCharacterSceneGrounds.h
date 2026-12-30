#pragma once

#include "AcGroundWindow.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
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
 * stands (#9793). On a new driver cache each region's ground takes the graphics driver many seconds on one thread, which
 * the player otherwise waits for once the place is asked for. Several go side by side, before what the engine compiles
 * for later (#9989), on about half the threads there are for it: the rest stay free for a place asked for, and for
 * entering the world. The grounds are the ones the places draw with, whatever the quality.
 */
class FAcCharacterSceneGrounds final
{
public:
	struct FArea
	{
		uint32 Landblock = 0;
		/** How many landblocks each side of it. */
		int32 Radius = 0;
		/** When set (a character-scene place), skip landblocks outside this camera's view; entry areas scan every block. */
		TOptional<AcGroundWindow::FScenePlace> View;
		/** FAcCharacterSceneSpot::bGroundWorn. */
		bool bGroundWorn = false;
		bool operator==(const FArea&) const = default;
	};

	/** What the scene knows when choosing which grounds to compile ahead. */
	struct FPlanInput
	{
		uint32 EntryLandblock = 0;
		int32 EntryRadius = 0;
		int32 SceneRadius = 0;
		/** The screen's width over its height: a wide one sees more grounds of a place. */
		double AspectRatio = 16.0 / 9.0;
		/** The place the player waits for; null for none. */
		const FAcCharacterSceneSpot* AwaitedPlace = nullptr;
		/** The place under the pointer or the focus; null for none. */
		const FAcCharacterSceneSpot* PointedPlace = nullptr;
		TConstArrayView<const FAcCharacterSceneSpot*> WantedPlaces;
		/** Every place the creator has, the likely ones first. */
		TConstArrayView<const FAcCharacterSceneSpot*> OtherPlaces;
		/** The server chosen or logging in uses other DATs than the scene's own: ask for none. */
		bool bUsesOtherDats = false;
	};

	enum class EPace : uint8
	{
		/** No two grounds compile side by side. */
		OneAtATime,
		/** On about half the threads there are for it. */
		SideBySide,
		/** The player waits for them: all at once, before everything else. Only those their place keeps, and their
		 *  cards for Lumen only where something else wears them. */
		Awaited,
	};

	/** Call it while there is time for it. The grounds of Areas are wanted, those of the first of them first. Surface is
	 *  a ground that stands: the others are drawn as it is. Null while none does. */
	void Update(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery, const UStaticMeshComponent* Surface,
		TConstArrayView<FArea> Areas, EPace Pace);
	/** Discards the grounds still loading for an area not among Kept, whose pipelines have not been requested yet: a
	 *  plan given up compiles nothing more. */
	void CancelLoads(TConstArrayView<FArea> Kept = {});
	void Reset();

	/** The areas to compile ahead, in order: the entry destination, the place pointed at, the places wanted, then the
	 *  others. While the player waits for a place, that one alone. Empty when the server uses other DATs. */
	static TArray<FArea> PlanAreas(const FPlanInput& Input);

	/** Whether TargetDatDirectory differs from SceneDatDirectory, or either is unresolved so equivalence is unknown. */
	static bool UsesOtherDatDirectory(const FString& SceneDatDirectory, const FString& TargetDatDirectory);

	struct FGround
	{
		FSoftObjectPath Path;
		/** A landblock that keeps it stands near enough for Lumen's bounced light, which takes one more slow pipeline (#10099). */
		bool bNear = false;
		/** Path's version with water code, where Path is the dry one (FAcDryGround). */
		FSoftObjectPath Water;
		/** Some landblock keeps it: else it only stands in until the region's own is there. */
		bool bKept = false;
		/** The variant for cells without a volcanic surface, which only the ground itself wears. */
		bool bQuiet = false;
	};
	/** The grounds Area is drawn with, each once, the nearest first. */
	static TArray<FGround> FindGrounds(const UAcWorldStreamer& Streamer, const UAcRegionalScenerySubsystem& Scenery,
		const FArea& Area);

private:
	friend class FAcCharacterSceneGroundsTest;
	/** One ground on its way. */
	struct FJob
	{
		FGround Ground;
		FArea Area;
		/** While it loads; then null. */
		TSharedPtr<FStreamableHandle> Load;
		TWeakObjectPtr<UMaterialInterface> Material;
		FGraphEventArray Compiling;
		double Seconds = 0.0;
		EPace Pace = EPace::SideBySide;
	};
	void Begin(const FGround& Ground, const FArea& Area, EPace Pace = EPace::SideBySide);
	/** Takes Job a step on; false once there is nothing left to do for it. */
	static bool Advance(FJob& Job, const UStaticMeshComponent* Surface);
	static void Request(FJob& Job, UMaterialInterface& Material, const UStaticMeshComponent* Surface);
	/** Whether the jobs leave a thread for another. */
	bool HasRoom(EPace Pace) const;

	/** Every ground asked for, kept in memory with its pipelines until the scene ends. */
	struct FAsked
	{
		TSharedPtr<FStreamableHandle> Load;
		bool bNear = false;
	};
	TMap<FSoftObjectPath, FAsked> Asked;
	TArray<FJob> Jobs;
	/** What there is nothing left to ask for, until any of it changes: DoneGround, what Surface wears
	 *  (without one, the native ground), does with the tier. */
	TArray<FArea> DoneAreas;
	TWeakObjectPtr<const UMaterialInterface> DoneGround;
	uint64 DoneTerrain = 0;
	/** An awaited place leaves out what others are asked for. */
	bool bDoneAwaited = false;
};
