#pragma once

#include "AcDungeonGeneration.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class UAcDungeonGenerationService;
class UStaticMeshComponent;
struct FAcEnvCell;

/**
 * One run-time generated dungeon family (ADR 0055) as UAcDungeonGenerationService runs it: the worker
 * job that generates a block, and the family's game-thread rules for a cell it claimed. The service owns
 * scheduling, readiness, the cache, asset admission and building and attaching the pieces.
 */
class IAcDungeonGenerationFamily
{
public:
	using FJob = TUniqueFunction<AcDungeonGeneration::FGeneratedBlock()>;

	virtual ~IAcDungeonGenerationFamily() = default;

	/** The family's log prefix. The release rehearsal reads the service's "block ... ready" line under it. */
	virtual const TCHAR* GetLogName() const = 0;

	/**
	 * Game thread, polled: whether the family's inputs have finished loading, or failed to. Until then the
	 * service holds its blocks ungenerated, so their cells wait (within the hold budget) instead of staying native.
	 */
	virtual bool HasSettled() = 0;

	/**
	 * Whether dressing a claimed cell is all of it (the cell is the family's), or the existing kit dressing
	 * still runs for the rest of the cell, without the parts the family replaces (UAcDungeonDressing::DressCell).
	 */
	virtual bool OwnsCell() const = 0;

	/**
	 * Game thread: the job that generates the block on a worker, or none when the family has nothing to
	 * fit there (no recipe, no seed cell); the block is then ready at once and stays native. The job runs
	 * after Reset may have dropped the family's state, so it must hold everything it reads.
	 */
	virtual FJob MakeJob(const TSharedRef<const AcDungeonGeneration::FBlockSnapshot, ESPMode::ThreadSafe>& Block) = 0;

	/**
	 * Game thread: dress a built cell whose owner record is Record. Ask the service to Request each record
	 * whose pieces the cell should carry (its own, its extras); a family may also attach other kits here.
	 */
	virtual void Dress(UAcDungeonGenerationService& Service, UStaticMeshComponent& Shell, const FAcEnvCell& Cell, uint32 FullCellId,
		int32 Record, const TMap<FName, int32>& Slots, TFunctionRef<const FAcEnvCell*(uint16)> FindCell) = 0;

	/** The tag each attached piece carries. */
	virtual FName GetPieceTag() const = 0;

	/** The tag a shell carries once a record's pieces are attached to it, so a record attaches once per shell. */
	virtual FName GetBindingTag(const FJsonObject& Record, int32 Index) const = 0;

	/** Game thread: after a record's pieces were attached to Shell (lights, motion, markers). */
	virtual void OnAttached(UStaticMeshComponent& Shell, const FJsonObject& Record, const TArray<UStaticMeshComponent*>& Pieces) = 0;

	/** Drop the family's session state (streamer teardown). */
	virtual void Reset() = 0;

	/** Start over from its inputs as they are now (an authoring edit): drop the session and read them again. */
	virtual void Reload() = 0;
};
