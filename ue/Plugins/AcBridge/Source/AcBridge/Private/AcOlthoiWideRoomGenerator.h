#pragma once

#include "AcDungeonGeneration.h"
#include "AcOlthoiWideRoomGeneratorSurvey.h"
#include "HAL/CriticalSection.h"
#include "Misc/SecureHash.h"
#include "Templates/Function.h"

class FAcOlthoiWideRoomRecipe;

/** The pass of olthoi_wide_room_cache.build that claimed a generated cell, in its order. Diagnostic only. */
enum class EAcOlthoiWideRoomPass : uint8 { Wide, Bridge, Gallery, Routes };

/**
 * Run-time generation of the wide Olthoi room fit (ADR 0055, #4432): the C++ port of
 * tools/world_art/olthoi_wide_room_cache.py, one landblock at a time on a worker thread, run by the shared
 * dungeon generation service (AcDungeonGenerationService). It is the only source of the rooms; the Python
 * tool stays the parity oracle (ac.OlthoiWideRoomParity).
 */
namespace AcOlthoiWideRoomGenerator
{
	using FGeneratedBlock = AcDungeonGeneration::FGeneratedBlock;
	struct FGeneratorInputs;

	/** The pass recorded on a generated cell. */
	constexpr uint8 PassOf(EAcOlthoiWideRoomPass Pass) { return static_cast<uint8>(Pass); }

	/** One generated room, shared by every copy of it (olthoi_wide_room_cache.generation_key). */
	struct FRoomFit
	{
		bool bFitted = false;
		TArray<TSharedPtr<FJsonObject>> Records;
		TMap<const FJsonObject*, TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe>> Levels;
		/** Per survey row (cell order): the record it binds, or INDEX_NONE. */
		TArray<int32> RowRecords;
	};

	/**
	 * One olthoi_gallery_route_cache template: per measured-row label, the route record a chamber
	 * with that key binds there. Each bind copies the record (its route_hosts name the chamber)
	 * while the pieces, and so their levels, stay shared.
	 */
	struct FRouteTemplate
	{
		TArray<TPair<int32, TSharedPtr<FJsonObject>>> Entries;
		TMap<const FJsonObject*, TSharedPtr<const TArray<uint8>, ESPMode::ThreadSafe>> Levels;
	};

	/**
	 * The session's generated rooms by generation key, and the parsed recipe inputs. Thread-safe;
	 * share one across every block of a session so repeated room copies build once.
	 */
	class FGenerationCache final
	{
	public:
		TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> Find(const FSHAHash& Key) const;
		/** Keep Fit unless another worker stored the key first; returns the stored room. */
		TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> Add(const FSHAHash& Key, TSharedPtr<const FRoomFit, ESPMode::ThreadSafe> Fit);
		/** The route template of a chamber key (add_routes' templates), or null. */
		TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe> FindRoutes(const FSHAHash& Key) const;
		/** Keep Routes unless another worker stored the key first; returns the stored template. */
		TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe> AddRoutes(const FSHAHash& Key,
			TSharedPtr<const FRouteTemplate, ESPMode::ThreadSafe> Routes);
		/** The recipe's parsed inputs, read once; null when the recipe lacks a section. */
		TSharedPtr<const FGeneratorInputs, ESPMode::ThreadSafe> Inputs(const FAcOlthoiWideRoomRecipe& Recipe);

	private:
		AcDungeonGeneration::TSessionCache<FRoomFit> Rooms;
		AcDungeonGeneration::TSessionCache<FRouteTemplate> RouteTemplates;
		/** Guards the parse of the recipe inputs. */
		FCriticalSection Lock;
		TSharedPtr<const FGeneratorInputs, ESPMode::ThreadSafe> Parsed;
		bool bParsed = false;
	};

	/**
	 * The stored room of each job's key, in job order. Every distinct key the session lacks is fitted
	 * once, in parallel (Fitter gets the first job with that key), then stored in first-appearance
	 * order, so the output never depends on which worker finishes first. bOutFitted[Job] is true for
	 * the jobs that fitted.
	 */
	TArray<TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>> FitRooms(FGenerationCache& Session, TConstArrayView<FSHAHash> Keys,
		TFunctionRef<TSharedPtr<const FRoomFit, ESPMode::ThreadSafe>(int32 Job)> Fitter, TArray<bool>* bOutFitted = nullptr);
	/** Whether a block has any cell a family could start from: a drawn hive finish or a timber bridge. */
	bool HasSeed(const FBlockSnapshot& Block);
	/** olthoi_wide_room_cache.generation_key: the rows relabelled by cell order, hashed. */
	FSHAHash GenerationKey(TConstArrayView<FRow> Rows);
	/**
	 * One block's rooms, in the bake's family order: wide rooms, bridge hall, general galleries, routes.
	 * Without a recipe nothing generates; without a cache every room is fitted afresh.
	 */
	FGeneratedBlock GenerateBlock(const FBlockSnapshot& Block, const FAcOlthoiWideRoomRecipe* Recipe,
		FGenerationCache* Cache = nullptr);
}
