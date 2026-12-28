// The ground that plants, paving and seasonal drifts may use (#9369).

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"

#include "AcRaisedFloors.h"
#include "Util/AcTerrainMath.h"

// Read from the rooms' exported faces, which every install already has. An install without them (an ACEP file
// before v5) keeps the rendered ground.
bool UAcWorldStreamer::GatherRaisedFloors(uint32 LandblockWord, TArray<FAcTerrainGroundCoverage::FPolygon>& OutFloors)
{
	OutFloors.Reset();
	const FAcPlacementBin::FSpan* Span = State().EnvCellsBin.Table.Find(LandblockWord);
	const FAcLandblockTerrain* Terrain = FindRenderTerrain(LandblockWord);
	if (!Span || !Span->bHasBuildings || !Terrain || Terrain->Height.Num() != FMath::Square(AcTerrainMath::AcBlockVertexSide))
	{
		return true;
	}
	TMap<uint32, FAcEnvCell> Cells;
	if (!ReadEnvCellBlockWithSidecars(LandblockWord, Cells))
	{
		return false;
	}
	OverlayWorldDatEnvCells(LandblockWord, Cells);
	AcRaisedFloors::FHeights Heights;
	for (int32 X = 0; X < AcTerrainMath::AcBlockVertexSide; ++X)
	{
		for (int32 Y = 0; Y < AcTerrainMath::AcBlockVertexSide; ++Y)
		{
			Heights[AcTerrainMath::AcVertexIndex(X, Y, AcTerrainMath::AcBlockVertexSide)] =
				RenderTerrainHeight(LandblockWord, X, Y, *Terrain);
		}
	}
	TArray<uint16> Rooms;
	TArray<TArray<FAcTerrainGroundCoverage::FPolygon>> Floors;
	for (const TPair<uint32, FAcEnvCell>& Cell : Cells)
	{
		if (!Cell.Value.bSeenOutside)
		{
			continue;
		}
		TArray<FAcTerrainGroundCoverage::FPolygon> RoomFloors;
		AcRaisedFloors::Append(LandblockWord, Heights, Cell.Value, RoomFloors);
		if (!RoomFloors.IsEmpty())
		{
			Rooms.Add(static_cast<uint16>(Cell.Key));
			Floors.Add(MoveTemp(RoomFloors));
		}
	}
	if (Rooms.IsEmpty())
	{
		return true;
	}
	// A room no building lists is not there for a viewer outside it, so its floor clears nothing (#9343).
	const TSet<uint16> Seen(ReadRoomsSeenFromOutside(LandblockWord, Rooms));
	for (int32 Index = 0; Index < Rooms.Num(); ++Index)
	{
		if (Seen.Contains(Rooms[Index]))
		{
			OutFloors.Append(MoveTemp(Floors[Index]));
		}
	}
	return true;
}

void UAcWorldStreamer::ForgetOpenGround(uint32 LandblockWord)
{
	const uint32 CacheKey = LandblockWord | FAcWorldStreamerState::OpenGroundCacheFlag;
	State().TerrainGroundCache.Remove(CacheKey);
	State().TerrainGroundCacheOrder.Remove(CacheKey);
}

TSharedPtr<const FAcTerrainGroundCoverage> UAcWorldStreamer::FindOpenGround(uint32 LandblockWord)
{
	if (!UsesPreparedOpenings(LandblockWord))
	{
		return nullptr;
	}
	const uint32 CacheKey = LandblockWord | FAcWorldStreamerState::OpenGroundCacheFlag;
	if (const TSharedPtr<const FAcTerrainGroundCoverage>* Cached = State().TerrainGroundCache.Find(CacheKey))
	{
		const TSharedPtr<const FAcTerrainGroundCoverage> Ground = *Cached;
		KeepTerrainGround(CacheKey, Ground);
		return Ground;
	}
	TSharedPtr<const FAcTerrainGroundCoverage> Ground = FindTerrainGround(LandblockWord);
	TArray<FAcTerrainGroundCoverage::FPolygon> Floors;
	if (!GatherRaisedFloors(LandblockWord, Floors))
	{
		return Ground; // a failed read is tried again
	}
	if (!Floors.IsEmpty())
	{
		TArray<FVector2D> Triangles;
		if (Ground)
		{
			Ground->VisitTriangles([&Triangles](const FVector2D& A, const FVector2D& B, const FVector2D& C)
			{
				Triangles.Append({A, B, C});
			});
		}
		else
		{
			Triangles = FAcTerrainGroundCoverage::WholeBlock();
		}
		Ground = MakeShared<const FAcTerrainGroundCoverage>(Triangles, Floors);
	}
	KeepTerrainGround(CacheKey, Ground);
	return Ground;
}
