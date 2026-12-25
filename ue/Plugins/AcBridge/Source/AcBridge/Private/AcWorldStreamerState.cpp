#include "AcWorldStreamerState.h"

// The public accessors that read the private state (AcWorldStreamerState.h).

const TSharedPtr<const FAcTownWearArtifact>& UAcWorldStreamer::GetTownWear() const
{
	return State().TownWear;
}

int32 UAcWorldStreamer::GetTerrainActorCount() const
{
	return State().TerrainActors.Num();
}

int32 UAcWorldStreamer::GetSceneActorCount() const
{
	int32 Count = 0;
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : State().SceneActors)
	{
		Count += P.Value.Num();
	}
	return Count;
}

int32 UAcWorldStreamer::GetSceneryActorCount() const
{
	return State().SceneryActors.Num();
}

int32 UAcWorldStreamer::GetEnvCellActorCount() const
{
	return State().EnvCellActors.Num();
}

uint64 UAcWorldStreamer::GetDatRoomGeometryRevision() const
{
	return State().DatRoomGeometryRevision;
}

const FAcEnvCell* UAcWorldStreamer::FindEnvCellData(uint32 FullCellId) const
{
	return State().EnvCellsByCell.Find(FullCellId);
}

void UAcWorldStreamer::SetProbeEnvCells(const TSet<uint32>& Cells)
{
	State().ProbeEnvCells = Cells;
}

void UAcWorldStreamer::SetHeldEnvCellBlocks(const TSet<uint32>& Landblocks)
{
	State().HeldEnvCellBlocks = Landblocks;
}

const TSet<uint32>& UAcWorldStreamer::GetHeldEnvCellBlocks() const
{
	return State().HeldEnvCellBlocks;
}

uint32 UAcWorldStreamer::GetEnvCellSession() const
{
	return State().EnvCellSession;
}

uint64 UAcWorldStreamer::GetEnvCellBuildCount() const
{
	return State().EnvCellBuildCount;
}

bool UAcWorldStreamer::IsEnvCellRealized(uint32 FullCellId) const
{
	return State().EnvCellActors.Contains(FullCellId);
}

bool UAcWorldStreamer::IsPortalBulkComplete(uint32 LandblockWord) const
{
	return LandblockWord != 0 && State().PortalBulkCompleteLandblock == LandblockWord;
}

uint64 UAcWorldStreamer::GetResidencyRevision() const
{
	return State().ResidencyRevision;
}

void UAcWorldStreamer::GetPlacedBlocks(TSet<uint32>& OutLandblocks) const
{
	OutLandblocks.Reset();
	State().SceneActors.GetKeys(OutLandblocks);
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Scenery : State().SceneryActors)
	{
		OutLandblocks.Add(Scenery.Key);
	}
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Cell : State().EnvCellActors)
	{
		OutLandblocks.Add(Cell.Key >> 16);
	}
}

void UAcWorldStreamer::GetPlacedActors(uint32 LandblockWord, TArray<AActor*>& OutActors) const
{
	OutActors.Reset();
	const auto Add = [&OutActors](const TArray<TWeakObjectPtr<AActor>>& Actors)
	{
		for (const TWeakObjectPtr<AActor>& Weak : Actors)
		{
			if (AActor* Actor = Weak.Get())
			{
				OutActors.Add(Actor);
			}
		}
	};
	if (const TArray<TWeakObjectPtr<AActor>>* Scene = State().SceneActors.Find(LandblockWord))
	{
		Add(*Scene);
	}
	if (AActor* Scenery = State().SceneryActors.FindRef(LandblockWord).Get())
	{
		OutActors.Add(Scenery);
	}
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Cell : State().EnvCellActors)
	{
		if (Cell.Key >> 16 == LandblockWord)
		{
			Add(Cell.Value);
		}
	}
}

bool UAcWorldStreamer::IsLandblockSceneBuilt(uint32 LandblockWord) const
{
	return State().SceneActors.Contains(LandblockWord);
}
