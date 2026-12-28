#pragma once

#include "AcOriginalViewDatSource.h"
#include "AcRuntimeTexture.h"
#include "Containers/Map.h"
#include "Containers/StaticArray.h"
#include "CoreTypes.h"
#include "Math/Color.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

namespace AcOriginalView { struct FTerrainTileLevels; }

/**
 * Paints the ground of landblocks a server update changed on workers, before they spawn: one picture of the retail
 * tiles of all 64 cells. On the game thread this made one long frame of every such landblock that came into view.
 * A picture is used only for the cells it was painted from, so ground that changes meanwhile never shows an old one.
 */
class FAcDatGroundPrefetch final
{
public:
	static constexpr int32 Cells = 8;
	/** The ground's colour where a cell has no tile. */
	static constexpr FColor PlainGround{95, 92, 76};
	/** Each cell's surface code (UAcWorldStreamer::GetOriginalViewSurfaceCode), as X * Cells + Y. */
	using FCodes = TStaticArray<uint32, Cells * Cells>;
	using FComposeTile = TFunctionRef<bool(uint32 Code, AcOriginalView::FTerrainTileLevels& OutTile)>;

	explicit FAcDatGroundPrefetch(const AcOriginalView::FDatSource& Source);

	/** Starts painting a block unless its picture of these cells is already on the way. */
	void Request(uint32 LandblockWord, const FCodes& Codes);
	/** The block's picture, painted here when no worker did; empty when no tile could be made. Forgets the block. */
	FAcRuntimeTextureUpload Take(uint32 LandblockWord, const FCodes& Codes);
	bool IsReady(uint32 LandblockWord) const;
	/** Forgets every block Keep refuses; a worker still painting one finishes on its own copy. */
	void Prune(TFunctionRef<bool(uint32 LandblockWord)> Keep);
	int32 Num() const { return Pictures.Num(); }

	/** The work itself, on any thread. False when no tile could be made. */
	static bool Paint(const FCodes& Codes, FComposeTile ComposeTile, FAcRuntimeTextureData& Out);

private:
	struct FTiles;
	struct FPicture
	{
		FCodes Codes{InPlace, 0u};
		UE::Tasks::TTask<FAcRuntimeTextureUpload> Task;
	};
	static FAcRuntimeTextureUpload Prepare(FTiles& Tiles, const FCodes& Codes);

	TSharedRef<FTiles> Tiles;
	TMap<uint32, FPicture> Pictures;
};
