#include "AcWorldStreamer.h"

#include "GameFramework/Actor.h"

// WITH_DEV_AUTOMATION_TESTS-only seams that expose UAcWorldStreamer's water-ownership internals to the
// water automation tests, consolidated out of AcWorldStreamerWater.cpp (two separate guarded blocks).
// Verbatim motion -- each is a thin forwarder onto the production method it wraps.
#if WITH_DEV_AUTOMATION_TESTS

bool UAcWorldStreamer::BuildPaddedWaterOwnershipPlanesForTesting(
	const FAcWaterTerrainOwnershipBindingV1& Binding, const FAcWaterArtifactGroup& Artifacts,
	TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
	TArray<uint8>& OutShoreBand, FString& OutError)
{
	TArray<uint8> TypeWeight;
	return BuildPaddedWaterOwnershipPlanes(
		Binding, Artifacts, OutCoverageValidity, OutRouteBoundary, OutShoreBand, TypeWeight,
		OutError);
}

void UAcWorldStreamer::SetTerrainWorldForWaterTesting(int32 VertexDim, float CellSizeM,
	const TArray<float>& HeightTableMeters)
{
	WorldVertexDim = VertexDim;
	WorldCellSizeM = CellSizeM;
	WorldHeightTable = HeightTableMeters;
}

void UAcWorldStreamer::SetTerrainRecordForWaterTesting(uint32 LandblockWord,
	const TArray<uint8>& HeightIndices, const TArray<uint8>& TerrainTypes)
{
	FAcLandblockTerrain& Record = WorldTerrain.FindOrAdd(LandblockWord);
	Record.Height = HeightIndices;
	Record.Terrain.Reset(TerrainTypes.Num());
	for (const uint8 Type : TerrainTypes)
	{
		Record.Terrain.Add(static_cast<uint16>(static_cast<uint16>(Type & 0x1f) << 2));
	}
}

bool UAcWorldStreamer::BuildWaterOwnershipBindingForTesting(
	const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
	uint64 CandidateGeneration, uint64 StreamGeneration, uint64 OwnerEpoch,
	FAcWaterTerrainOwnershipBindingV1& OutBinding, FString& OutError)
{
	return BuildWaterOwnershipBinding(
		Artifacts, BoundLandblock, CandidateGeneration, StreamGeneration, OwnerEpoch,
		OutBinding, OutError);
}

bool UAcWorldStreamer::BuildWaterOwnershipResourcePlanesForTesting(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
	TArray<uint8>& OutShoreBand, FString& OutError)
{
	return BuildWaterOwnershipResourcePlanes(
		Binding, OutCoverageValidity, OutRouteBoundary, OutShoreBand, OutError);
}

void UAcWorldStreamer::SetTerrainActorForWaterTesting(
	uint32 BoundLandblock, AActor* Actor, uint64 StreamGeneration)
{
	check(IsInGameThread());
	AddTerrainActorEntry(BoundLandblock, Actor);
	TerrainStreamGenerations.Add(BoundLandblock, StreamGeneration);
}

void UAcWorldStreamer::ClearTerrainActorForWaterTesting(uint32 BoundLandblock)
{
	check(IsInGameThread());
	PublishWaterLifecycle(EAcWaterLandblockLifecycleV1::Unrealizing, BoundLandblock,
		TerrainStreamGenerations.FindRef(BoundLandblock));
	RemoveWaterOwnershipResources(BoundLandblock);
	RemoveTerrainActorEntry(BoundLandblock);
	TerrainStreamGenerations.Remove(BoundLandblock);
}

#endif // WITH_DEV_AUTOMATION_TESTS
