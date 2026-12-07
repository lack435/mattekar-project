#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/**
 * The profile family of tools/world_art/olthoi_wide_room_cache.build: olthoi_wide_room_profile
 * (seed and whole-room layout match), audition_olthoi_room.generate (patch fit, spines, entrance,
 * ramp, floor growth) and olthoi_room_kit.fit_wall_spans.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** olthoi_wide_room_profile.candidate: a perforated horizontal hive floor. */
	bool IsWideRoomCandidate(const FAcEnvCell& Cell);

	/** olthoi_wide_room_profile.layouts: the accepted variants, by name, in the profile's order. */
	class FWideRoomLayouts final
	{
	public:
		bool Load(const FAcOlthoiWideRoomRecipe& Recipe);
		/** profile.describe(rows) in layouts: the matching variant's name, empty when none matches. */
		bool Match(TConstArrayView<FRow> Rows, const FFrame& Frame, FString& OutName) const;

		struct FPortal
		{
			FVector Position{ForceInit};
			bool bBounds = false;
			FVector Low{ForceInit};
			FVector High{ForceInit};
		};
		struct FRowShape
		{
			bool bRoom = false;
			FVector Position{ForceInit};
			FVector Facing{ForceInit};
			FVector Low{ForceInit};
			FVector High{ForceInit};
			TArray<FFace> Faces;
			TArray<FPortal> Portals;
		};

	private:
		TArray<TPair<FString, TArray<FRowShape>>> Variants;
	};

	/** audition_olthoi_room.fit_surfaces: the hive patches of Selected fitted with relief (reuse groups left unset). */
	bool FitSurfaceOwners(TConstArrayView<FRow> Rows, TConstArrayView<const FRow*> Selected, TConstArrayView<uint32> Ramps,
		const FFitInputs& Inputs, FOwners& OutOwners, FString& OutError);
	/** olthoi_floor_growth.fit_to_floor without a lip clearance, rays missing the owners' floors falling back. */
	bool FitGrowthToFloor(FOwners& Owners, const FFrame& Frame, const FSurfaces* Fallback, const FFitInputs& Inputs, FString& OutError);
	/**
	 * The profile branch for one matched room: generate, then the authored wall skins, then (for the
	 * ramp-away short-outlet layout) the Sanctuary bank fillet. False skips the seed.
	 */
	bool FitWideRoom(TConstArrayView<FRow> Rows, const FFrame& Frame, const FFitInputs& Inputs, bool bBankFillet, FOwners& OutOwners,
		FString& OutError);
}
