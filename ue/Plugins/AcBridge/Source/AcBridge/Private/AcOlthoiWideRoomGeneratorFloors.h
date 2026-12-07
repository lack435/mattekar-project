#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/**
 * tools/world_art/olthoi_gallery_floors.py with OlthoiWideRoomSpines/Sanctuary/floor_profiles.py:
 * the worked-earth floor fillets, split at cell edges into each owner's floor_fillet.
 */
namespace AcOlthoiWideRoomGenerator
{
	/** floor_profiles.mound: the four-facet mound height at (X, Y). */
	double MoundHeight(double X, double Y, double Radius, double Height, double Stone);
	/** floor_profiles.bank: the foot of a sloping bank; Free fades the rounded shoulder out under the seated roots. */
	double BankHeight(double Along, double Across, double Slope, double Stone, double Free);
	/** olthoi_gallery_floors.mound: the crossing mound of the offset gallery. */
	bool FitCrossingMound(FOwners& Owners, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError);
	/** olthoi_gallery_floors.bank: the bank fillet of the ramp-away short-outlet room, clear of its seated roots. */
	bool FitBankFillet(FOwners& Owners, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError);
}
