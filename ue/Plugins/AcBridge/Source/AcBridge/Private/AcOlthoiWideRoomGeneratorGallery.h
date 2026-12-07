#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/**
 * The bank branches of tools/world_art/olthoi_wide_room_cache.build: olthoi_single_mouth_gallery
 * (a closed bank seed whose gallery matches the authored layout gets fitted walls and donor
 * groups) and olthoi_offset_gallery (the offset, stepped and descending Sanctuary galleries with
 * spines, wall organs, floor growth, the crossing mound and the gallery jambs).
 */
namespace AcOlthoiWideRoomGenerator
{
	/** olthoi_single_mouth_gallery.candidate: a wall finish and the closed end's irregular bank. */
	bool IsClosedBankCandidate(const FAcEnvCell& Cell);
	/** olthoi_offset_gallery.candidate: twelve patches, a wall finish and the asymmetric corner bank. */
	bool IsOffsetBankCandidate(const FAcEnvCell& Cell);

	/** The authored gallery specifications, read once from the recipe. */
	class FGalleryLayouts final
	{
	public:
		bool Load(const FAcOlthoiWideRoomRecipe& Recipe);
		/**
		 * gallery.select: the fitted cells and their donor groups (empty for a null donor), in row
		 * order. False when the rows are not the single-mouth gallery (or the frame is degenerate).
		 */
		bool SelectGallery(TConstArrayView<FRow> Rows, uint32 Seed, TArray<TPair<uint32, FString>>& OutGroups) const;
		/** offset.match over the descending gallery (closed bank) or the offset and stepped ones: null when none matches. */
		const FJsonObject* MatchBank(TConstArrayView<FRow> Rows, uint32 Seed, bool bClosedBank, FFrame& OutFrame) const;

	private:
		TSharedPtr<FJsonObject> SingleMouth;
		TSharedPtr<FJsonObject> Offset;
		TSharedPtr<FJsonObject> Stepped;
		TSharedPtr<FJsonObject> Descending;
	};

	/** olthoi_single_mouth_gallery.generate. */
	bool FitSingleMouthGallery(TConstArrayView<FRow> Rows, TConstArrayView<TPair<uint32, FString>> Groups, const FFitInputs& Inputs,
		FOwners& OutOwners, FString& OutError);
	/** olthoi_offset_gallery.generate in the bank frame MatchBank returned. */
	bool FitOffsetGallery(TConstArrayView<FRow> Rows, const FFrame& Frame, const FJsonObject& Specification, const FFitInputs& Inputs,
		FOwners& OutOwners, FString& OutError);
}
