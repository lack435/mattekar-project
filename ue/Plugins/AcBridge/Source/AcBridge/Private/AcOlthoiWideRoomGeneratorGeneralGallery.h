#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"
#include "Misc/SecureHash.h"

/**
 * tools/world_art/olthoi_general_gallery.py: the remaining multi-bay hive chambers, fitted cell by
 * cell from their installed patches and kept as gallery_fallback owners over the native shell.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** olthoi_general_gallery.chambers for one block: each chamber's cells sorted, chambers in seed order. */
	TArray<TArray<uint32>> GeneralGalleryChambers(const FBlockSnapshot& Block);

	/** One chamber cell as add_rooms fits it: its own patches, their exposed edges and its owner key. */
	struct FGalleryCell
	{
		uint32 Cell = 0;
		/** add_rooms' shared key: shape, drawn finishes, pose and borders. Equal keys share one owner record. */
		FSHAHash Key;
		TArray<FPatch> Patches;
		TArray<TArray<bool>> Borders;
	};

	/** add_rooms' describe and exposed_edges over one chamber, cells in chamber order. */
	bool DescribeChamber(const FBlockSnapshot& Block, TConstArrayView<uint32> Chamber, TArray<FGalleryCell>& OutCells, FString& OutError);
	/** olthoi_general_gallery.fitted_owner: the relief groups and, on a broad upright wall, a lilac organ. */
	void FitGeneralGalleryOwner(const FGalleryCell& Cell, const FFitInputs& Inputs, FOwner& OutOwner);
}
