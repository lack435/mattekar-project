#include "AcBiomeDressingArtifact.h"

namespace
{
double PatchNoise(double X, double Y)
{
	const auto Hash = [](int32 A, int32 B)
	{
		uint32 H = uint32(A) * 374761393u + uint32(B) * 668265263u;
		H = (H ^ (H >> 13)) * 1274126177u;
		return double((H ^ (H >> 16)) & 65535u) / 65535.0;
	};
	const int32 IX = FMath::FloorToInt(X), IY = FMath::FloorToInt(Y);
	double FX = X - IX, FY = Y - IY;
	FX = FX * FX * (3 - 2 * FX); FY = FY * FY * (3 - 2 * FY);
	return FMath::Lerp(FMath::Lerp(Hash(IX,IY),Hash(IX+1,IY),FX),
		FMath::Lerp(Hash(IX,IY+1),Hash(IX+1,IY+1),FX),FY);
}
}

bool FAcBiomeDressingPlacement::IsWornAway(float Wear) const
{
	return Wear > 0.0f && Layer == EAcBiomeDressingLayer::Micro &&
		(Flags & AcBiomePlacementFlags::FineTownClearance) == 0 &&
		static_cast<float>(PlacementKey.Bytes[6]) / 255.0f < FMath::Min(Wear, 1.0f) * 0.96f;
}

FTransform FAcBiomeDressingPlacement::MakeLocalTransform() const
{
	const float Scale = static_cast<float>(ScaleQ16_16) / 65536.0f;
	FVector InstanceScale(Scale);
	if (SpeciesKey == TEXT("species/holtburg-dry-grass"))
	{
		// Flatten in the plant's local frame before terrain tilt, keeping its
		// horizontal footprint and the conservative baked sphere unchanged.
		InstanceScale.Z *= 0.22f;
	}
	if (SpeciesKey == TEXT("species/holtburg-creeping-weed") ||
		SpeciesKey == TEXT("species/holtburg-white-flowers"))
	{
		InstanceScale.Z *= 0.65f;
	}
	const bool bFineGrass = SpeciesKey == TEXT("species/holtburg-fine-grass");
	const bool bHillGrass = SpeciesKey == TEXT("species/holtburg-hill-grass");
	// A lawn clump keeps its authored proportions: no patch height, no hill stretch.
	const bool bClump = ClumpVariant != INDEX_NONE;
	if (bFineGrass && !bClump)
	{
		// The patch field is sampled world-continuously, so it neither repeats every 192 m nor
		// steps at a landblock edge (ADR 0049).
		const double X = LocalXcm + double(Landblock >> 8) * 19200.0;
		const double Y = LocalYcm + double(Landblock & 255) * 19200.0;
		const double Growth = .7*PatchNoise(X/230+31,Y/230+17)+.3*PatchNoise(X/73,Y/73+53);
		const double T = FMath::Clamp((Growth-.36)/(.64-.36),0.0,1.0);
		const double Patch = (.7+2.1*T*T*(3-2*T))*(.85+.3*PatchNoise(X/19+11,Y/19));
		// The ADR 0049 height_variation field scales the patch spread; 1.75 is the field's mean
		// height, so less variation keeps the overall height.
		InstanceScale.Z *= FieldHeightVariation == 1.0f ? Patch :
			FMath::Max(0.0, FMath::Lerp(1.75, Patch, double(FieldHeightVariation)));
	}
	if (bHillGrass && !bClump) { InstanceScale.Z *= 1.6f; }
	const double RootLift = (bFineGrass || bHillGrass ||
		SpeciesKey == TEXT("species/holtburg-hill-fern") ||
		SpeciesKey == TEXT("species/holtburg-hillside-scrub")) ? 2.5 : 0.0;
	if (SpeciesKey.Equals(TEXT("species/short-grass"), ESearchCase::CaseSensitive) &&
        (Flags & AcBiomePlacementFlags::FineTownClearance) == 0)
	{
		const float Width01 = static_cast<float>(PlacementKey.Bytes[4]) / 255.0f;
		const float Height01 = static_cast<float>(PlacementKey.Bytes[5]) / 255.0f;
		// Keep the authored horizontal envelope used by the bake's keepout tests.
		const float WidthScale = FMath::Lerp(0.90f, 1.0f, Width01);
		const float LowHeight = 0.62f;
		const float HighHeight = 1.18f;
		float HeightScale = FMath::Lerp(LowHeight, HighHeight, Height01);
		if (FieldHeightVariation != 1.0f)
		{
			// ADR 0049 height_variation scales the spread about the range's mean.
			const float MeanHeight = 0.5f * (LowHeight + HighHeight);
			HeightScale = FMath::Max(0.0f, MeanHeight + (HeightScale - MeanHeight) * FieldHeightVariation);
		}
		InstanceScale *= FVector(WidthScale, WidthScale, HeightScale);
	}
	// Town wear (ACBW, ADR 0049's generated wear layer): the planner left out what wear clears
	// (IsWornAway); what it keeps lowers toward worn ground. Only ground cover carries wear.
	InstanceScale.Z *= 1.0f - FMath::Clamp(FieldWear, 0.0f, 1.0f) * 0.78f;
	const float YawDegrees = -static_cast<float>(YawTurnI16) * (360.0f / 32768.0f);
	// ADR 0049 runtime fields the planner sampled: 1 (exact) where no region steers the kit.
	InstanceScale *= FVector(FieldScale, FieldScale, FieldScale * FieldHeight);
	const float PitchDegrees = static_cast<float>(PitchTurnI16) * (360.0f / 32768.0f);
	const float RollDegrees = static_cast<float>(RollTurnI16) * (360.0f / 32768.0f);
	const FQuat SurfaceTilt(FRotator(PitchDegrees, 0.0f, RollDegrees));
	const FQuat LocalYaw(FVector::UpVector, FMath::DegreesToRadians(YawDegrees));
	return FTransform(
		SurfaceTilt * LocalYaw,
		FVector(static_cast<double>(LocalXcm), -static_cast<double>(LocalYcm),
			static_cast<double>(LocalZcm) + RootLift),
		InstanceScale);
}
