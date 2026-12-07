#pragma once

#include "AcOlthoiWideRoomGeneratorFit.h"

/** tools/world_art/olthoi_ramp_spine_fit.py: the ramp feed, descent, saddle and mucus at a hive floor aperture. */
namespace AcOlthoiWideRoomGenerator
{
	/** ramp.context's (ramp, cap, outlet). */
	struct FRampContext
	{
		const FRow* Ramp = nullptr;
		const FRow* Cap = nullptr;
		const FRow* Outlet = nullptr;
	};
	/** ramp.context: false on an ambiguous scope (Python raises); OutContext.Ramp is null when there is none. */
	bool RampContext(TConstArrayView<FRow> Rows, FRampContext& OutContext, FString& OutError);
	/** ramp.ledge: the rear ledge's two ends, its tip and the forward direction, in the room frame. */
	bool Ledge(const FRow& Ramp, const FRow& Outlet, const FFrame& Frame, FVector& OutA, FVector& OutTip, FVector& OutB,
		FVector& OutForward, FString& OutError);
	/** ramp.tail_end. */
	bool TailEnd(const FRow& Ramp, const FVector& Start, const FVector& Tip, const FFrame& Frame, FVector& OutEnd, FString& OutError);
	/** A ramp.contact sample with no field: the tube ring sits on the sample's own frame. */
	struct FTubeSample
	{
		FVector P{ForceInit};
		FVector N{ForceInit};
		uint32 Cell = 0;
		double Radius = 0.0;
		double Fade = 1.0;
	};
	/** ramp.append_tube over field-less samples: each cell's chunk extends that owner's Name spine. */
	bool AppendTube(FOwners& Owners, const FFrame& Frame, TConstArrayView<FTubeSample> Samples, const FString& Name, double Seed,
		FString& OutError);
	/** ramp.extend (its LOD policy is the record packer's plain lod_plan). */
	bool FitRamp(FOwners& Owners, TConstArrayView<FRow> Rows, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError);
}
