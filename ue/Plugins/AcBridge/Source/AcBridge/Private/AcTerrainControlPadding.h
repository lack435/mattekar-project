#pragma once

#include "AcSeasonCover.ush"
#include "Containers/Array.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"

// Copy the center, an edge, or a corner of a control plane into its padded texture.
// Missing neighbours repeat the center's nearest edge, including every texel of a wide gutter.
static void CopyTerrainControlSection(TArray<uint8>& Destination, const TArray<uint8>& Source,
	int32 Resolution, int32 BytesPerTexel, int32 Padding, int32 NeighborX, int32 NeighborY,
	bool bHaveNeighbor)
{
	const int32 Size = Resolution + 2 * Padding;
	const int32 BeginX = NeighborX < 0 ? 0 : (NeighborX > 0 ? Padding + Resolution : Padding);
	const int32 BeginY = NeighborY < 0 ? 0 : (NeighborY > 0 ? Padding + Resolution : Padding);
	const int32 Width = NeighborX == 0 ? Resolution : Padding;
	const int32 Height = NeighborY == 0 ? Resolution : Padding;
	for (int32 Y = BeginY; Y < BeginY + Height; ++Y)
	{
		for (int32 X = BeginX; X < BeginX + Width; ++X)
		{
			const int32 SourceX = FMath::Clamp(X - Padding -
				(bHaveNeighbor ? NeighborX * Resolution : 0), 0, Resolution - 1);
			const int32 SourceY = FMath::Clamp(Y - Padding -
				(bHaveNeighbor ? NeighborY * Resolution : 0), 0, Resolution - 1);
			FMemory::Memcpy(Destination.GetData() + (static_cast<int64>(Y) * Size + X) * BytesPerTexel,
				Source.GetData() + (static_cast<int64>(SourceY) * Resolution + SourceX) * BytesPerTexel,
				BytesPerTexel);
		}
	}
}

// #8579: settled snow feathers across a terrain-type seam over a few metres: the per-texel Winter cover is
// blended over land with a Gaussian of SeasonSeamBlurSigma control texels (1.5 m each), cut at
// SeasonSeamBlurRadius, so dirt, sand, olthoi ground or a sedimentary face beside snowing grass takes a thinning
// margin instead of a ruler line. Each type keeps its own cover away from its edges.
inline constexpr int32 SeasonSeamBlurRadius = 5;
inline constexpr float SeasonSeamBlurSigma = 2.0f;
// #8579: a paved housing plaza is a cell whose four corners are road; datpipe bakes it as this base type
// (TerrainBaker.RoadType). Its reach spreads over the road fringe around the cell; its core is the paving at least
// PlazaCoreRadius texels from the plaza's edge, the trodden centre.
inline constexpr uint8 PlazaTerrainType = 32;
inline constexpr int32 PlazaReachRadius = 3;
inline constexpr int32 PlazaCoreRadius = 4;
// The gutter a non-uniform block needs so every filter above is exact wherever the materials read it: the plaza
// core's erosion and blur plus a bilinear tap (4 + 5 + 1), which also covers the seam blur plus the material's
// meander and bilinear tap (5 + 1.35 + 1).
inline constexpr int32 SeasonControlPadding = PlazaCoreRadius + SeasonSeamBlurRadius + 1;

// Water and the types that are already snow (2 Ice, 15 Snow, 27 BlueIce) take no part in the seam blend: a shore
// or a retail snowfield keeps the edge it has, rather than thinning the snow on the land beside it.
static float SeasonSeamExcludedType(uint8 Type)
{
	return (AcSeasonIsWaterType(static_cast<float>(Type)) > 0.0f || Type == 2 || Type == 15 || Type == 27) ? 1.0f : 0.0f;
}

struct FAcTerrainControlPaddingScratch
{
	TArray<float> FloatA;
	TArray<float> FloatB;
	TArray<float> FloatC;
	TArray<float> FilterRows;
	TArray<uint8> RawAffinity;
	TArray<uint8> RowMin;
	TArray<uint8> RowMax;

	void Empty()
	{
		FloatA.Empty();
		FloatB.Empty();
		FloatC.Empty();
		FilterRows.Empty();
		RawAffinity.Empty();
		RowMin.Empty();
		RowMax.Empty();
	}

	SIZE_T GetAllocatedSize() const
	{
		return FloatA.GetAllocatedSize() + FloatB.GetAllocatedSize() + FloatC.GetAllocatedSize() +
			FilterRows.GetAllocatedSize() + RawAffinity.GetAllocatedSize() +
			RowMin.GetAllocatedSize() + RowMax.GetAllocatedSize();
	}
};

// Separable Gaussian (normalized, SeasonSeamBlurSigma) over a Size x Size plane; taps past the border repeat it.
static void BlurTerrainControlPlane(TArray<float>& Plane, int32 Size, TArray<float>& Rows)
{
	float Weights[SeasonSeamBlurRadius + 1];
	float Sum = 0.0f;
	for (int32 Offset = 0; Offset <= SeasonSeamBlurRadius; ++Offset)
	{
		Weights[Offset] = FMath::Exp(-static_cast<float>(Offset * Offset) / (2.0f * SeasonSeamBlurSigma * SeasonSeamBlurSigma));
		Sum += Offset == 0 ? Weights[Offset] : 2.0f * Weights[Offset];
	}
	for (float& Weight : Weights)
	{
		Weight /= Sum;
	}
	const int32 MaxCoord = Size - 1;
	Rows.SetNumUninitialized(Plane.Num(), EAllowShrinking::No);
	for (int32 Y = 0; Y < Size; ++Y)
	{
		const int64 Row = static_cast<int64>(Y) * Size;
		for (int32 X = 0; X < Size; ++X)
		{
			float Value = 0.0f;
			for (int32 Offset = -SeasonSeamBlurRadius; Offset <= SeasonSeamBlurRadius; ++Offset)
			{
				Value += Weights[FMath::Abs(Offset)] * Plane[Row + FMath::Clamp(X + Offset, 0, MaxCoord)];
			}
			Rows[Row + X] = Value;
		}
	}
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			float Value = 0.0f;
			for (int32 Offset = -SeasonSeamBlurRadius; Offset <= SeasonSeamBlurRadius; ++Offset)
			{
				Value += Weights[FMath::Abs(Offset)] * Rows[static_cast<int64>(FMath::Clamp(Y + Offset, 0, MaxCoord)) * Size + X];
			}
			Plane[static_cast<int64>(Y) * Size + X] = Value;
		}
	}
}

static void BlurTerrainControlPlane(TArray<float>& Plane, int32 Size)
{
	TArray<float> Rows;
	BlurTerrainControlPlane(Plane, Size, Rows);
}

// Separable square min (erosion) or max (dilation) of the given radius over a Size x Size plane.
static void RankFilterTerrainControlPlane(TArray<float>& Plane, int32 Size, int32 Radius, bool bMax,
	TArray<float>& Rows)
{
	const int32 MaxCoord = Size - 1;
	const auto Pick = [bMax](float A, float B) { return bMax ? FMath::Max(A, B) : FMath::Min(A, B); };
	Rows.SetNumUninitialized(Plane.Num(), EAllowShrinking::No);
	for (int32 Y = 0; Y < Size; ++Y)
	{
		const int64 Row = static_cast<int64>(Y) * Size;
		for (int32 X = 0; X < Size; ++X)
		{
			float Value = Plane[Row + X];
			for (int32 Offset = -Radius; Offset <= Radius; ++Offset)
			{
				Value = Pick(Value, Plane[Row + FMath::Clamp(X + Offset, 0, MaxCoord)]);
			}
			Rows[Row + X] = Value;
		}
	}
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			float Value = Rows[static_cast<int64>(Y) * Size + X];
			for (int32 Offset = -Radius; Offset <= Radius; ++Offset)
			{
				Value = Pick(Value, Rows[static_cast<int64>(FMath::Clamp(Y + Offset, 0, MaxCoord)) * Size + X]);
			}
			Plane[static_cast<int64>(Y) * Size + X] = Value;
		}
	}
}

static void RankFilterTerrainControlPlane(TArray<float>& Plane, int32 Size, int32 Radius, bool bMax)
{
	TArray<float> Rows;
	RankFilterTerrainControlPlane(Plane, Size, Radius, bMax, Rows);
}

static uint8 QuantizeTerrainControl(float Value)
{
	return static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(FMath::Clamp(Value, 0.0f, 1.0f) * 255.0f), 0, 255));
}

// Pack a 4-channel ControlWt plane (PF_R8G8B8A8) from the padded ControlIdx and ControlWt planes
// (both v2/v3 2-byte and legacy v1 4-byte formats) so AcSeasonBlurredWinterAffinity can evaluate
// hardware-bilinear Winter terrain affinity without manual Texture2D.Load calls per pixel:
//   R = OverWeight (unchanged)
//   G = RoadCov    (unchanged)
//   B = Winter terrain affinity AcSeasonTypeAffinity(BaseType, OverType, OverWeight), blended over land across
//       seams (#8579: SeasonSeamBlurSigma); water and snow types keep their own value
//   A = 255 where B varies within +/-3 texels (seam band needing the world-space meander),
//       0 where B is constant across [x-3..x+3] x [y-3..y+3] (covering the +/-1.35 meander and its bilinear tap).
static void BuildControlWeightRgbaPlane(const TArray<uint8>& PaddedIdx, const TArray<uint8>& PaddedWt,
	int32 Size, int32 BytesPerTexel, TArray<uint8>& OutRgba, FAcTerrainControlPaddingScratch& Scratch)
{
	if (Size <= 0 || (BytesPerTexel != 2 && BytesPerTexel != 4))
	{
		OutRgba.Reset();
		return;
	}
	const int64 TexelCount = static_cast<int64>(Size) * Size;
	OutRgba.Reset();
	OutRgba.SetNumZeroed(TexelCount * 4);
	if (PaddedIdx.Num() < TexelCount * BytesPerTexel || PaddedWt.Num() < TexelCount * BytesPerTexel)
	{
		return;
	}

	TArray<float>& Cover = Scratch.FloatA;
	TArray<float>& Land = Scratch.FloatB;
	Cover.SetNumUninitialized(TexelCount, EAllowShrinking::No);
	Land.SetNumUninitialized(TexelCount, EAllowShrinking::No);
	uint8 RawMin = 255;
	uint8 RawMax = 0;
	for (int64 Index = 0; Index < TexelCount; ++Index)
	{
		const int64 SrcOffset = Index * BytesPerTexel;
		const uint8 BaseType = PaddedIdx[SrcOffset];
		const uint8 OverType = PaddedIdx[SrcOffset + 1];
		const uint8 OverWeight = PaddedWt[SrcOffset];
		const uint8 RoadCov = PaddedWt[SrcOffset + 1];
		OutRgba[Index * 4] = OverWeight;
		OutRgba[Index * 4 + 1] = RoadCov;
		const float Weight = static_cast<float>(OverWeight) * (1.0f / 255.0f);
		const float Affinity = AcSeasonTypeAffinity(static_cast<float>(BaseType), static_cast<float>(OverType), Weight);
		const uint8 Quantized = QuantizeTerrainControl(Affinity);
		// Excluded types have no cover, so the texel's affinity is all land cover: the land share's own cover
		// is Affinity / Land.
		Cover[Index] = Affinity;
		Land[Index] = 1.0f - FMath::Lerp(SeasonSeamExcludedType(BaseType), SeasonSeamExcludedType(OverType), Weight);
		OutRgba[Index * 4 + 2] = Quantized;
		RawMin = FMath::Min(RawMin, Quantized);
		RawMax = FMath::Max(RawMax, Quantized);
	}

	if (RawMin == RawMax)
	{
		for (int64 Index = 0; Index < TexelCount; ++Index)
		{
			OutRgba[Index * 4 + 3] = 0;
		}
		return;
	}

	// The land-weighted average of the land's cover around each texel, scaled by the texel's own land share.
	TArray<float>& LandBlurred = Scratch.FloatC;
	LandBlurred.SetNumUninitialized(TexelCount, EAllowShrinking::No);
	FMemory::Memcpy(LandBlurred.GetData(), Land.GetData(), static_cast<SIZE_T>(TexelCount) * sizeof(float));
	BlurTerrainControlPlane(Cover, Size, Scratch.FilterRows);
	BlurTerrainControlPlane(LandBlurred, Size, Scratch.FilterRows);
	TArray<uint8>& RawAffinity = Scratch.RawAffinity;
	RawAffinity.SetNumUninitialized(TexelCount, EAllowShrinking::No);
	for (int64 Index = 0; Index < TexelCount; ++Index)
	{
		if (Land[Index] > 0.0f && LandBlurred[Index] > 1.0e-4f)
		{
			OutRgba[Index * 4 + 2] = QuantizeTerrainControl(Land[Index] * Cover[Index] / LandBlurred[Index]);
		}
		RawAffinity[Index] = OutRgba[Index * 4 + 2];
	}

	// Separable +/-3-texel min/max filter: when all four corners of a pixel's unwarped bilinear cell
	// have A == 0, B is strictly constant across [x-3..x+4] x [y-3..y+4], which contains the entire
	// +/-1.35-texel seam meander and its bilinear tap.
	constexpr int32 SeamRadius = 3;
	const int32 MaxCoord = Size - 1;
	TArray<uint8>& RowMin = Scratch.RowMin;
	TArray<uint8>& RowMax = Scratch.RowMax;
	RowMin.SetNumUninitialized(TexelCount, EAllowShrinking::No);
	RowMax.SetNumUninitialized(TexelCount, EAllowShrinking::No);
	for (int32 Y = 0; Y < Size; ++Y)
	{
		const int64 RowOffset = static_cast<int64>(Y) * Size;
		for (int32 X = 0; X < Size; ++X)
		{
			uint8 MinVal = 255;
			uint8 MaxVal = 0;
			for (int32 Dx = -SeamRadius; Dx <= SeamRadius; ++Dx)
			{
				const uint8 Val = RawAffinity[RowOffset + FMath::Clamp(X + Dx, 0, MaxCoord)];
				MinVal = FMath::Min(MinVal, Val);
				MaxVal = FMath::Max(MaxVal, Val);
			}
			RowMin[RowOffset + X] = MinVal;
			RowMax[RowOffset + X] = MaxVal;
		}
	}
	for (int32 Y = 0; Y < Size; ++Y)
	{
		const int64 RowOffset = static_cast<int64>(Y) * Size;
		for (int32 X = 0; X < Size; ++X)
		{
			uint8 MinVal = 255;
			uint8 MaxVal = 0;
			for (int32 Dy = -SeamRadius; Dy <= SeamRadius; ++Dy)
			{
				const int64 SampleRow = static_cast<int64>(FMath::Clamp(Y + Dy, 0, MaxCoord)) * Size;
				MinVal = FMath::Min(MinVal, RowMin[SampleRow + X]);
				MaxVal = FMath::Max(MaxVal, RowMax[SampleRow + X]);
			}
			OutRgba[(RowOffset + X) * 4 + 3] = (MinVal == MaxVal) ? 0 : 255;
		}
	}
}

static void BuildControlWeightRgbaPlane(const TArray<uint8>& PaddedIdx, const TArray<uint8>& PaddedWt,
	int32 Size, int32 BytesPerTexel, TArray<uint8>& OutRgba)
{
	FAcTerrainControlPaddingScratch Scratch;
	BuildControlWeightRgbaPlane(PaddedIdx, PaddedWt, Size, BytesPerTexel, OutRgba, Scratch);
}

static void PackUniformControlWeightRgba(const uint8 Uniform[4], uint8 OutRgba[4])
{
	const float Affinity = AcSeasonTypeAffinity(
		static_cast<float>(Uniform[0]), static_cast<float>(Uniform[1]),
		static_cast<float>(Uniform[2]) * (1.0f / 255.0f));
	OutRgba[0] = Uniform[2];
	OutRgba[1] = Uniform[3];
	OutRgba[2] = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Affinity * 255.0f), 0, 255));
	OutRgba[3] = 0;
}

// Pack a 4-channel ControlIdx plane (PF_R8G8B8A8, still point-sampled for the type indices) from the padded
// planes (2- or 4-byte formats):
//   R, G = the two strongest terrain types (unchanged)
//   B = #8579 plaza reach: the plaza type's share, dilated over the road fringe around it and blurred
//   A = #8579 plaza core: the plaza type's share, eroded to the paving well inside the plaza and blurred
// The seasonal materials read B and A through a bilinear sampler.
static void BuildControlIdxRgbaPlane(const TArray<uint8>& PaddedIdx, const TArray<uint8>& PaddedWt,
	int32 Size, int32 BytesPerTexel, TArray<uint8>& OutRgba, FAcTerrainControlPaddingScratch& Scratch)
{
	if (Size <= 0 || (BytesPerTexel != 2 && BytesPerTexel != 4))
	{
		OutRgba.Reset();
		return;
	}
	const int64 TexelCount = static_cast<int64>(Size) * Size;
	OutRgba.Reset();
	OutRgba.SetNumZeroed(TexelCount * 4);
	if (PaddedIdx.Num() < TexelCount * BytesPerTexel || PaddedWt.Num() < TexelCount * BytesPerTexel)
	{
		return;
	}
	TArray<float>& Reach = Scratch.FloatA;
	Reach.SetNumUninitialized(TexelCount, EAllowShrinking::No);
	bool bAnyPlaza = false;
	for (int64 Index = 0; Index < TexelCount; ++Index)
	{
		const int64 SrcOffset = Index * BytesPerTexel;
		const uint8 BaseType = PaddedIdx[SrcOffset];
		const uint8 OverType = PaddedIdx[SrcOffset + 1];
		OutRgba[Index * 4] = BaseType;
		OutRgba[Index * 4 + 1] = OverType;
		const float Weight = static_cast<float>(PaddedWt[SrcOffset]) * (1.0f / 255.0f);
		Reach[Index] = FMath::Lerp(BaseType == PlazaTerrainType ? 1.0f : 0.0f, OverType == PlazaTerrainType ? 1.0f : 0.0f, Weight);
		bAnyPlaza |= Reach[Index] > 0.0f;
	}
	if (!bAnyPlaza)
	{
		return;
	}
	TArray<float>& Core = Scratch.FloatB;
	Core.SetNumUninitialized(TexelCount, EAllowShrinking::No);
	FMemory::Memcpy(Core.GetData(), Reach.GetData(), static_cast<SIZE_T>(TexelCount) * sizeof(float));
	RankFilterTerrainControlPlane(Reach, Size, PlazaReachRadius, true, Scratch.FilterRows);
	BlurTerrainControlPlane(Reach, Size, Scratch.FilterRows);
	RankFilterTerrainControlPlane(Core, Size, PlazaCoreRadius, false, Scratch.FilterRows);
	BlurTerrainControlPlane(Core, Size, Scratch.FilterRows);
	for (int64 Index = 0; Index < TexelCount; ++Index)
	{
		OutRgba[Index * 4 + 2] = QuantizeTerrainControl(Reach[Index]);
		OutRgba[Index * 4 + 3] = QuantizeTerrainControl(Core[Index]);
	}
}

static void BuildControlIdxRgbaPlane(const TArray<uint8>& PaddedIdx, const TArray<uint8>& PaddedWt,
	int32 Size, int32 BytesPerTexel, TArray<uint8>& OutRgba)
{
	FAcTerrainControlPaddingScratch Scratch;
	BuildControlIdxRgbaPlane(PaddedIdx, PaddedWt, Size, BytesPerTexel, OutRgba, Scratch);
}
