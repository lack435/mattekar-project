#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Quat.h"
#include "Math/Vector.h"

class UWorld;

/**
 * The dungeon atlas (docs/dungeon-coverage-audit.md "Walking the families"): stops written by
 * tools.world_art.dungeon_atlas, one built context of a coverage report each. Visiting a stop teleports the
 * character onto that cell's floor so the game streams the real dungeon around it, and keeps the stop's
 * family in an overlay on the game viewport. The ac.DungeonAtlas console command and the editor's Dungeon
 * Atlas panel share this state. Editor only.
 */
namespace AcDungeonAtlas
{
#if WITH_EDITOR
	struct FStop
	{
		FString Cell;
		/** Where the character stands for it: the stop's cell, or a cell it opens onto when it has no floor. */
		FString StandCell;
		FVector Position{FVector::ZeroVector};
		FQuat Rotation{FQuat::Identity};
		/** The overlay's lines. */
		TArray<FString> Lines;
		FString Outcome;
		FString Lighting;
		/** The context's review mark (tools/world_art/coverage_status.py): empty, agent fit/lit, approved, intentional or
		 * changed since approval. */
		FString Review;
		FString ProbeKey;
		FString ReviewOutcome;
		FString Shape;
		FString Scope;
		FString Drawn;
		FString Kits;
		int32 Cells = 0;
		int32 Landblocks = 0;
		int32 ContextCells = 0;
	};

	/** Where tools.world_art.dungeon_atlas writes the stops. */
	ACBRIDGE_API FString GetAtlasPath();
	/** Read the stops again; the current stop resets. False with a reason when the file is missing or malformed. */
	ACBRIDGE_API bool Load(FString& OutError);
	/** Load when nothing is loaded or the file changed since; true when stops are loaded. */
	ACBRIDGE_API bool LoadIfChanged(FString& OutError);
	/** Older atlas files gain the review source on their next Build stops. */
	ACBRIDGE_API bool HasReviewSource();
	/** Update the review labels from the set's saved marks, keeping the current visit and stop order. */
	ACBRIDGE_API bool RefreshReviews(FString& OutError);
	ACBRIDGE_API int32 GetStopCount();
	/** The stop at Index, or null; valid until the next load. */
	ACBRIDGE_API const FStop* FindStop(int32 Index);
	/** Bumped by every load, so a view can tell its rows are stale even when the count is the same. */
	ACBRIDGE_API int32 GetGeneration();
	/** The stop last visited, or INDEX_NONE. */
	ACBRIDGE_API int32 GetCurrent();
	/** The report the stops came from, as written. */
	ACBRIDGE_API const FString& GetReport();
	/** Teleport to the stop (wrapping) and show it; the current stop changes only if the bridge takes the request. */
	ACBRIDGE_API bool Visit(UWorld* World, int32 Index, FString& OutCommand, FString& OutError);
	ACBRIDGE_API void HideOverlay();
	/** When the last visit landed in another cell than the one it stands in, says where; empty otherwise. */
	ACBRIDGE_API const FString& GetArrivalNote();
	/**
	 * The stop for the cell the player stands in: that cell's own stop, else the largest context of the same family
	 * (shape and drawn finishes), else INDEX_NONE. OutDescription says which, or why there is none.
	 */
	ACBRIDGE_API int32 FindStopForPlayer(UWorld* World, FString& OutDescription);
#endif
}
