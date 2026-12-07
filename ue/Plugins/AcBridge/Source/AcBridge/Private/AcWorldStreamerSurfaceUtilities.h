#pragma once

#include "CoreMinimal.h"

// Free helpers shared by the streamed surface-response units: the snow-gate builder in
// AcWorldStreamerSurface.cpp and its automation test in AcWorldStreamerSurfaceTests.cpp both
// sample control planes with the terrain material's four half-texel bilinear weight taps. See
// AcWorldStreamerSurface.cpp for the surrounding snow-gate contract.
namespace AcWorldStreamerSurfacePrivate
{
	// Bilinear-filtered sample of one control-plane channel at (SourceX, SourceY), clamped to the
	// plane edges.
	float SampleBilinearControlWeight(const TArray<uint8>& Plane, int32 Resolution,
		int32 BytesPerTexel, int32 Channel, float SourceX, float SourceY);

	// Average of four half-texel bilinear taps -- matches the terrain material's weight filter.
	float SampleFourTapControlWeight(const TArray<uint8>& Plane, int32 Resolution,
		int32 BytesPerTexel, int32 Channel, float SourceX, float SourceY);

	// Authored (or forced) snow-gate climate at a texel: road/overlay four-tap weights gated by the
	// base/overlay snow flags and an optional climate override.
	float SampleSnowGateClimate(bool bBaseSnow, bool bOverlaySnow,
		const TArray<uint8>& Weights, int32 Resolution, int32 BytesPerTexel,
		float SourceX, float SourceY, float ClimateOverride);
}
