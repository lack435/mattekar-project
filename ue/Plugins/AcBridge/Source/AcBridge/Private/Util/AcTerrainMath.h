#pragma once

// Pure, dependency-free terrain math shared by the runtime (AcWorldStreamer) and the conformance
// tests (STAGE T4). Deliberately includes no UE headers -- so a standalone C++ test
// can compile and exercise it without the engine, and so there is ONE copy of these deterministic
// calculations rather than a test transcription. The split and triangle winding follow the retail
// client's CLandBlockStruct::ConstructPolygons (0x532A50), as datpipe/LandSplit.cs and datpipe's
// Exporter do; the export and runtime must agree byte-for-byte.
//
// tests/terrain/cpp/test_ac_terrain_math.cpp verifies this header against golden vectors produced by
// the Python model (tools/terrain_conformance/terrain_model.py), so a divergence here fails the suite.

#include <cmath>
#include <cstdint>

namespace AcTerrainMath
{
	struct AcFloat3
	{
		float X;
		float Y;
		float Z;
	};

	struct AcFloat2
	{
		float X;
		float Y;
	};

	// AC's per-cell diagonal split, as the retail client decides it in CLandBlockStruct::ConstructPolygons
	// (0x532A50); datpipe/LandSplit.cs documents the same routine. The global cell (landblock * 8 + cell)
	// is hashed with wrapping uint32 arithmetic, and a hash with its top bit set cuts the cell from SW to
	// NE. TRUE = NW-SE split (LL,LR,TL / LR,TR,TL); FALSE = SW-NE split (LL,LR,TR / TL,LL,TR).
	inline bool AcSplitDir(int LbX, int LbY, int CellX, int CellY)
	{
		const std::uint32_t X = static_cast<std::uint32_t>(LbX * 8 + CellX);
		const std::uint32_t Y = static_cast<std::uint32_t>(LbY * 8 + CellY);
		const std::uint32_t Hash = (X * 0x0CCAC033u + 0x6C1AC587u) * Y - X * 0x421BE3BDu - 0x519B8F25u;
		return (Hash & 0x80000000u) == 0;
	}

	// The two triangles of one grid cell, in AC's winding for the given split. LL/LR/TL/TR are the
	// cell's lower-left / lower-right / top-left / top-right vertex indices; Out receives 6 indices.
	inline void AcCellTriangles(bool bSplit, int LL, int LR, int TL, int TR, int Out[6])
	{
		if (bSplit)
		{
			Out[0] = LL; Out[1] = LR; Out[2] = TL; Out[3] = LR; Out[4] = TR; Out[5] = TL;
		}
		else
		{
			Out[0] = LL; Out[1] = LR; Out[2] = TR; Out[3] = TL; Out[4] = LL; Out[5] = TR;
		}
	}

	// Vertex index into a VertexDim x VertexDim grid, x-major (matches SpawnTerrainGenerated /
	// Exporter.BuildLandblock: index = X*VertexDim + Y).
	inline int AcVertexIndex(int X, int Y, int VertexDim)
	{
		return X * VertexDim + Y;
	}

	// Interpolate a scalar on the exact source triangle selected by AcCellTriangles. Unlike bilinear
	// interpolation, the corner across the cell's diagonal has no influence.
	inline float AcTriangleInterpolate(bool bSplit, float U, float V,
		float LL, float LR, float TL, float TR)
	{
		if (bSplit)
		{
			return U + V <= 1.0f
				? LL + (LR - LL) * U + (TL - LL) * V
				: TR + (LR - TR) * (1.0f - V) + (TL - TR) * (1.0f - U);
		}
		return V <= U
			? LL + (LR - LL) * U + (TR - LR) * V
			: LL + (TL - LL) * V + (TR - TL) * U;
	}

	// Absolute up component of an actual triangle plane. Degenerate faces are ineligible.
	inline float AcTriangleUp(const AcFloat3& A, const AcFloat3& B, const AcFloat3& C)
	{
		const float ABx = B.X - A.X, ABy = B.Y - A.Y, ABz = B.Z - A.Z;
		const float ACx = C.X - A.X, ACy = C.Y - A.Y, ACz = C.Z - A.Z;
		const float Nx = ABy * ACz - ABz * ACy;
		const float Ny = ABz * ACx - ABx * ACz;
		const float Nz = ABx * ACy - ABy * ACx;
		const float LengthSq = Nx * Nx + Ny * Ny + Nz * Nz;
		return LengthSq > 1.0e-8f ? std::fabs(Nz) / std::sqrt(LengthSq) : 0.0f;
	}

	// Match the material's geometric flatness gate on the CPU. Storing this eligibility at vertices,
	// rather than raw upness, gives a full one-triangle 1-to-0 fade beside an eligible flat face.
	inline float AcPuddleSlopeGate(float Up)
	{
		float T = (Up - 0.985f) / (0.998f - 0.985f);
		if (T <= 0.0f) { return 0.0f; }
		if (T >= 1.0f) { return 1.0f; }
		return T * T * (3.0f - 2.0f * T);
	}

	// Diagnostics-only split-independent up component from the RMS gradient of one bilinear heightfield cell. The center
	// gradients measure its cell-scale plane; the twist term is their exact mean-square variance across
	// the cell. That term closes a real saddle whose opposing slopes cancel at the center, without
	// letting one quantized corner make an arbitrary diagonal split categorically steeper than the other.
	inline float AcCellRmsUp(float CellSize, float LL, float LR, float TL, float TR)
	{
		if (CellSize <= 0.0f) { return 0.0f; }
		const float InvCell = 1.0f / CellSize;
		const float CenterGradientX = ((LR + TR) - (LL + TL)) * (0.5f * InvCell);
		const float CenterGradientY = ((TL + TR) - (LL + LR)) * (0.5f * InvCell);
		const float TwistGradient = (TR - LR - TL + LL) * InvCell;
		const float MeanGradientSq =
			CenterGradientX * CenterGradientX + CenterGradientY * CenterGradientY +
			TwistGradient * TwistGradient / 6.0f;
		return 1.0f / std::sqrt(1.0f + MeanGradientSq);
	}

	// Diagnostics/tests only: up component of the central-difference plane at a heightfield vertex. This is geometric smoothing
	// over two cells, separate from the render normal even though both intentionally perceive the same
	// coarse terrain silhouette.
	inline float AcVertexGradientUp(float CellSize, float NegativeX, float PositiveX,
		float NegativeY, float PositiveY)
	{
		if (CellSize <= 0.0f) { return 0.0f; }
		const float InvDiameter = 0.5f / CellSize;
		const float GradientX = (PositiveX - NegativeX) * InvDiameter;
		const float GradientY = (PositiveY - NegativeY) * InvDiameter;
		return 1.0f / std::sqrt(1.0f + GradientX * GradientX + GradientY * GradientY);
	}

	// Shared-vertex macro slope that cannot cancel on alternating ridge/trough height samples. For a
	// monotonic plane this is identical to the central difference; at a local reversal it retains the
	// mean absolute one-sided relief instead of incorrectly reporting flat.
	inline float AcVertexReliefUp(float CellSize, float Center, float NegativeX, float PositiveX,
		float NegativeY, float PositiveY)
	{
		if (CellSize <= 0.0f) { return 0.0f; }
		const float InvDiameter = 0.5f / CellSize;
		const float GradientX =
			(std::fabs(Center - NegativeX) + std::fabs(PositiveX - Center)) * InvDiameter;
		const float GradientY =
			(std::fabs(Center - NegativeY) + std::fabs(PositiveY - Center)) * InvDiameter;
		return 1.0f / std::sqrt(1.0f + GradientX * GradientX + GradientY * GradientY);
	}

	// View-independent downhill response for a shared heightfield vertex. Direction comes from the signed
	// central gradient, while magnitude comes from the non-cancelling absolute relief used by pooling.
	// AC grid +Y maps to UE -Y, hence the positive signed Y difference in the UE downhill vector.
	inline AcFloat2 AcVertexRunoffVector(float CellSize, float Center,
		float NegativeX, float PositiveX, float NegativeY, float PositiveY)
	{
		if (CellSize <= 0.0f) { return { 0.0f, 0.0f }; }
		const float InvDiameter = 0.5f / CellSize;
		const float SignedX = (PositiveX - NegativeX) * InvDiameter;
		const float SignedY = (PositiveY - NegativeY) * InvDiameter;
		const float SignedLength = std::sqrt(SignedX * SignedX + SignedY * SignedY);
		if (SignedLength <= 1.0e-6f) { return { 0.0f, 0.0f }; }
		const float Up = AcVertexReliefUp(
			CellSize, Center, NegativeX, PositiveX, NegativeY, PositiveY);
		const float SlopeSq = 1.0f - Up * Up;
		const float Strength = SlopeSq > 0.0f ? std::sqrt(SlopeSq) : 0.0f;
		return { -SignedX * Strength / SignedLength, SignedY * Strength / SignedLength };
	}

	// Diagnostics-only split-independent saddle guard. It measures only bilinear twist variance, so a visually smoothed
	// slope transition can feather through vertex gradients while opposing steep slopes cannot cancel.
	inline float AcCellTwistUp(float CellSize, float LL, float LR, float TL, float TR)
	{
		if (CellSize <= 0.0f) { return 0.0f; }
		const float TwistGradient = (TR - LR - TL + LL) / CellSize;
		return 1.0f / std::sqrt(1.0f + TwistGradient * TwistGradient / 6.0f);
	}

	// Map an out-of-range grid coordinate to the neighbouring landblock's shared edge vertex, exactly as
	// SpawnTerrainGenerated::HeightZ does before it samples heights. Writes the resolved block coords
	// (BX,BY) and in-block vertex coords (VX,VY). CellDim = VertexDim-1 (adjacent blocks share an edge
	// row, so coord -1 is the previous block's vertex CellDim-1, and coord VertexDim is the next block's
	// vertex 1... expressed here as +/- CellDim, matching the runtime).
	inline void AcNeighborVertex(int LbX, int LbY, int GX, int GY, int VertexDim,
		int& BX, int& BY, int& VX, int& VY)
	{
		const int CellDim = VertexDim - 1;
		BX = LbX; BY = LbY; VX = GX; VY = GY;
		if (VX < 0) { BX -= 1; VX += CellDim; }
		else if (VX >= VertexDim) { BX += 1; VX -= CellDim; }
		if (VY < 0) { BY -= 1; VY += CellDim; }
		else if (VY >= VertexDim) { BY += 1; VY -= CellDim; }
	}
}
