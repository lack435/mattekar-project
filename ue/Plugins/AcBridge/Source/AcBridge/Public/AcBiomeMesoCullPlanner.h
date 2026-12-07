#pragma once

#include "AcBiomeDressingArtifact.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/TypeHash.h"

enum class EAcBiomeMesoCullShape : uint8
{
	Circle = 1,
	Capsule = 2,
};

static_assert(static_cast<uint8>(EAcBiomeMesoCullShape::Circle) ==
	static_cast<uint8>(EAcBiomeDynamicBoundShape::Circle));
static_assert(static_cast<uint8>(EAcBiomeMesoCullShape::Capsule) ==
	static_cast<uint8>(EAcBiomeDynamicBoundShape::Capsule));

enum class EAcBiomeMesoCullReadiness : uint8
{
	Invalid = 0,
	Ready = 1,
	RevealWithMesoHidden = 2,
};

struct FAcBiomeMesoCullLimits
{
	int32 MaximumActiveLandblocks = 256;
	int32 MaximumPlacementsPerLandblock = 65536;
	int32 MaximumPlacementsResident = 2000000;
	int32 MaximumObjectsResident = 16384;
	int32 MaximumOverflowObjectsResident = 16384;
	int32 MaximumSpatialCells = 262144;
	int32 MaximumOverflowSpatialCells = 262144;
	int32 MaximumCellReferences = 4000000;
	int32 MaximumOverflowCellReferences = 4000000;
	int32 MaximumCellsPerObject = 4096;
	int32 CellSizeCm = 2400;
	int64 MaximumCoordinateMagnitudeCm = 100000000;
	int32 MaximumObjectsPerTick = 128;
	int32 MaximumQueriesPerTick = 512;
	int32 MaximumPlacementsPerTick = 4096;
	int32 MaximumCullUpdatesPerTick = 4096;
};

struct FAcBiomeMesoPlacementInput
{
	FAcBiomeDigest PlacementKey;
	int64 WorldXcm = 0;
	int64 WorldYcm = 0;
	int32 WorldZcm = 0;
};

struct FAcBiomeMesoObjectInput
{
	uint32 ObjectId = 0;
	uint64 ObjectEpoch = 0;
	uint32 HomeLandblock = 0;
	EAcBiomeMesoCullShape Shape = EAcBiomeMesoCullShape::Circle;
	int64 StartXcm = 0;
	int64 StartYcm = 0;
	int64 EndXcm = 0;
	int64 EndYcm = 0;
	uint32 RadiusCm = 0;
	int32 MinimumZcm = 0;
	int32 MaximumZcm = 0;
	bool bPlayerLocal = false;
};

struct FAcBiomeMesoCullReadiness
{
	uint64 WorldEpoch = 0;
	uint32 Landblock = 0;
	uint64 StreamGeneration = 0;
	uint64 CullGeneration = 0;
	EAcBiomeMesoCullReadiness Status = EAcBiomeMesoCullReadiness::Invalid;
};

/**
 * Pure ADR 0030 dynamic-Meso planning core. It owns no actors, components, providers,
 * mirror subscriptions, or TeleportGate state. Callers register immutable placement
 * snapshots and object observations, then apply a committed mask only while readiness
 * is Ready. Pending, overflowed, and invalid states always require Meso to stay hidden.
 */
class ACBRIDGE_API FAcBiomeMesoCullPlanner final
{
public:
	explicit FAcBiomeMesoCullPlanner(const FAcBiomeMesoCullLimits& InLimits = {});

	void BeginWorld(uint64 InWorldEpoch);
	void Reset();

	bool RegisterLandblock(
		uint64 InWorldEpoch, uint32 Landblock, uint64 StreamGeneration,
		TConstArrayView<FAcBiomeMesoPlacementInput> Placements, FString& OutError);
	void StreamOutLandblock(uint64 InWorldEpoch, uint32 Landblock, uint64 StreamGeneration);

	bool UpsertObject(uint64 InWorldEpoch, const FAcBiomeMesoObjectInput& Object, FString& OutError);
	bool RemoveObject(uint64 InWorldEpoch, uint32 ObjectId, uint64 ObjectEpoch);

	void Tick();

	FAcBiomeMesoCullReadiness GetReadiness(uint32 Landblock) const;
	bool IsPlacementCulled(uint32 Landblock, const FAcBiomeDigest& PlacementKey) const;
	int32 GetRegisteredLandblockCount() const;
	int32 GetRegisteredPlacementCount() const { return RegisteredPlacementCount; }
	int32 GetRegisteredObjectCount() const { return Objects.Num(); }
	int32 GetPendingLandblockCount() const;

private:
	struct FCellKey
	{
		int64 X = 0;
		int64 Y = 0;

		bool operator==(const FCellKey& Other) const { return X == Other.X && Y == Other.Y; }
		bool operator<(const FCellKey& Other) const
		{
			return X != Other.X ? X < Other.X : Y < Other.Y;
		}
		friend uint32 GetTypeHash(const FCellKey& Key)
		{
			return HashCombineFast(::GetTypeHash(Key.X), ::GetTypeHash(Key.Y));
		}
	};

	struct FPlacementRecord
	{
		FAcBiomeMesoPlacementInput Input;
		FCellKey Cell;
	};

	struct FCellEntry
	{
		TArray<uint32> Landblocks;
		TSet<uint32> ObjectIds;
	};

	struct FLandblockState
	{
		uint64 StreamGeneration = 0;
		uint64 CullGeneration = 0;
		uint64 DirtySerial = 0;
		bool bDirty = true;
		bool bPlayerLocalPriority = false;
		bool bRegistrationFailed = false;
		bool bObjectOverflowed = false;
		TArray<FPlacementRecord> Placements;
		TArray<FCellKey> Cells;
		TMap<FCellKey, TArray<int32>> PlacementIndicesByCell;
		TArray<uint32> OrderedObjectIds;
		TSet<FAcBiomeDigest> CommittedCulled;
	};

	struct FObjectState
	{
		FAcBiomeMesoObjectInput Input;
		TArray<FCellKey> Cells;
	};

	struct FPendingRebuild
	{
		struct FCandidateCursor
		{
			FCellKey Cell;
			int32 CellPlacementIndex = 0;
			int32 PlacementIndex = 0;
		};

		uint32 Landblock = 0;
		uint64 DirtySerial = 0;
		int32 ObjectIndex = 0;
		uint32 CurrentObjectId = 0;
		int32 ObjectCellIndex = 0;
		TArray<FCandidateCursor> CandidateHeap;
		TSet<FAcBiomeDigest> Culled;
	};

	struct FOverflowObjectState
	{
		uint64 ObjectEpoch = 0;
		uint32 HomeLandblock = 0;
		bool bPlayerLocal = false;
		TArray<FCellKey> Cells;
	};

	bool ValidateLimits() const;
	bool ValidateCoordinate(int64 Value) const;
	FCellKey MakeCell(int64 WorldXcm, int64 WorldYcm) const;
	bool BuildObjectCells(const FAcBiomeMesoObjectInput& Object, TArray<FCellKey>& OutCells) const;
	void MarkCellsDirty(
		TConstArrayView<FCellKey> Cells, bool bPlayerLocal);
	void MarkLandblockDirty(uint32 Landblock, bool bPlayerLocal);
	void RecordObjectOverflow(
		const FAcBiomeMesoObjectInput& Object, TConstArrayView<FCellKey> ObjectCells);
	void ClearObjectOverflow(uint32 ObjectId, bool bPlayerLocal);
	bool IsLandblockOverflowed(uint32 Landblock, TConstArrayView<FCellKey> LandblockCells) const;
	void RemoveLandblockIndex(uint32 Landblock, const FLandblockState& State);
	void RemoveObjectIndex(uint32 ObjectId, const FObjectState& State);
	void AddObjectIndex(uint32 ObjectId, TConstArrayView<FCellKey> Cells);
	void RemoveObjectFromLandblocks(uint32 ObjectId, TConstArrayView<FCellKey> ObjectCells);
	void AddObjectToLandblocks(uint32 ObjectId, TConstArrayView<FCellKey> ObjectCells);
	void RebuildLandblockObjectIds(FLandblockState& Landblock);
	bool StartNextRebuild();
	void PushCandidate(FPendingRebuild::FCandidateCursor Cursor);
	FPendingRebuild::FCandidateCursor PopCandidate();
	bool ContainsPlacement(
		const FAcBiomeMesoObjectInput& Object, const FAcBiomeMesoPlacementInput& Placement) const;
	void InvalidatePendingIfStale();

	FAcBiomeMesoCullLimits Limits;
	uint64 WorldEpoch = 0;
	uint64 NextDirtySerial = 1;
	int32 RegisteredPlacementCount = 0;
	int32 CellReferenceCount = 0;
	int32 OverflowCellReferenceCount = 0;
	TMap<uint32, FLandblockState> Landblocks;
	TMap<uint32, FObjectState> Objects;
	TMap<uint32, FOverflowObjectState> OverflowObjects;
	TMap<FCellKey, TSet<uint32>> OverflowObjectIdsByCell;
	TMap<uint32, TSet<uint32>> OverflowObjectIdsByHomeLandblock;
	TMap<FCellKey, FCellEntry> Cells;
	TUniquePtr<FPendingRebuild> Pending;
	bool bGlobalOverflowed = false;
};
