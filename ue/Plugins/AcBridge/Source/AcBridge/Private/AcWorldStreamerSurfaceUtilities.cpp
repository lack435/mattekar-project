// ============================================================================
// Streamed surface-response sampling helpers: four half-texel bilinear control
// taps and the authored/forced snow-gate climate they feed.
// ============================================================================

#include "AcWorldStreamerSurfaceUtilities.h"

#include "Util/AcSurfaceMath.h"

namespace AcWorldStreamerSurfacePrivate
{
	float SampleBilinearControlWeight(const TArray<uint8>& Plane, int32 Resolution,
		int32 BytesPerTexel, int32 Channel, float SourceX, float SourceY)
	{
		const float ClampedX = FMath::Clamp(SourceX, 0.0f, static_cast<float>(Resolution - 1));
		const float ClampedY = FMath::Clamp(SourceY, 0.0f, static_cast<float>(Resolution - 1));
		const int32 X0 = FMath::FloorToInt(ClampedX);
		const int32 Y0 = FMath::FloorToInt(ClampedY);
		const int32 X1 = FMath::Min(X0 + 1, Resolution - 1);
		const int32 Y1 = FMath::Min(Y0 + 1, Resolution - 1);
		const float Tx = ClampedX - static_cast<float>(X0);
		const float Ty = ClampedY - static_cast<float>(Y0);
		auto Sample = [&](int32 X, int32 Y)
		{
			return static_cast<float>(Plane[
				(static_cast<int64>(Y) * Resolution + X) * BytesPerTexel + Channel]) / 255.0f;
		};
		return AcSurfaceMath::BilinearControlWeight(
			Sample(X0, Y0), Sample(X1, Y0), Sample(X0, Y1), Sample(X1, Y1), Tx, Ty);
	}

	float SampleFourTapControlWeight(const TArray<uint8>& Plane, int32 Resolution,
		int32 BytesPerTexel, int32 Channel, float SourceX, float SourceY)
	{
		return 0.25f * (
			SampleBilinearControlWeight(Plane, Resolution, BytesPerTexel, Channel,
				SourceX - 0.5f, SourceY - 0.5f) +
			SampleBilinearControlWeight(Plane, Resolution, BytesPerTexel, Channel,
				SourceX + 0.5f, SourceY - 0.5f) +
			SampleBilinearControlWeight(Plane, Resolution, BytesPerTexel, Channel,
				SourceX - 0.5f, SourceY + 0.5f) +
			SampleBilinearControlWeight(Plane, Resolution, BytesPerTexel, Channel,
				SourceX + 0.5f, SourceY + 0.5f));
	}

	float SampleSnowGateClimate(bool bBaseSnow, bool bOverlaySnow,
		const TArray<uint8>& Weights, int32 Resolution, int32 BytesPerTexel,
		float SourceX, float SourceY, float ClimateOverride)
	{
		// Road/overlay interpolation cannot make an authored non-snow texel snowy. Likewise an
		// explicit zero override is always dry. Avoid eight bilinear samples in these common cases.
		if (ClimateOverride == 0.0f ||
			(ClimateOverride < 0.0f && !bBaseSnow && !bOverlaySnow)) { return 0.0f; }
		const float RoadWeight = SampleFourTapControlWeight(Weights, Resolution,
			BytesPerTexel, 1, SourceX, SourceY);
		if (ClimateOverride >= 0.0f)
		{
			// A forced climate still respects roads, but does not consume authored overlay weights.
			return AcSurfaceMath::Clamp01(ClimateOverride) *
				(1.0f - AcSurfaceMath::Clamp01(RoadWeight));
		}
		const float OverlayWeight = SampleFourTapControlWeight(Weights, Resolution,
			BytesPerTexel, 0, SourceX, SourceY);
		return AcSurfaceMath::SnowGate(bBaseSnow, bOverlaySnow, OverlayWeight, RoadWeight, 1.0f);
	}
}
