#pragma once

#include "AcWorldStreamerTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

/**
 * datpipe's landblock_envcell_portals.bin (ACEP v6, EnvCellPortals.cs): every EnvCell's openings,
 * which the env-cell placements do not carry. Dungeon remasters group cells into spaces and read
 * each cell's walls, openings and ceiling from them (#3398). The blob stays resident (about 10 MB
 * for the world); a landblock's cells are decoded when that block's EnvCells are parsed.
 */
class FAcEnvCellPortals
{
public:
	/** Take ACEP v1-v6; older installs keep their native patch drawing, and before v6 no portal has a plane.
	 *  Failure keeps nothing. */
	bool Parse(TArray<uint8>&& Bytes, FString& OutError);

	/** Fill each listed cell's Portals from this landblock's records; cells without one keep none. */
	void FillBlock(uint32 LandblockWord, TMap<uint32, FAcEnvCell>& CellsByFullId) const;
	/** Add baked shape metadata to a live cell whose links came directly from the DAT. */
	void FillStreamedCellShape(FAcEnvCell& Cell) const;

	bool IsLoaded() const { return !Blocks.IsEmpty(); }

private:
	void FillShape(FAcEnvCell& Cell) const;
	void FillPortal(uint32 ShapeKey, FAcEnvCellPortal& Out) const;
	struct FBlockSpan
	{
		uint32 CellCount = 0;
		uint64 Offset = 0;
	};
	/** A portal polygon of a shape: its cell-local box and, when the export had one, its plane. */
	struct FPolygon
	{
		FVector Min = FVector::ZeroVector;
		FVector Max = FVector::ZeroVector;
		bool bHasPlane = false;
		FVector Normal = FVector::ZeroVector;
		double Distance = 0.0;
	};
	TArray<uint8> Bytes;
	/** (shape key << 16 | polygon id) -> the polygon's cell-local box and plane. */
	TMap<uint64, FPolygon> Polygons;
	TMap<uint32, FAcEnvCellArch> Arches;
	TMap<uint32, TArray<FAcEnvCellRegion>> Regions;
	TMap<uint32, FAcEnvCellTunnel> Tunnels;
	TMap<uint32, TArray<FAcEnvCellPatch>> Patches;
	/** (shape key << 16 | polygon id) -> the opening's position in that shape's record. */
	TMap<uint64, uint8> EarthOpenings;
	TMap<uint16, FBlockSpan> Blocks;
};
