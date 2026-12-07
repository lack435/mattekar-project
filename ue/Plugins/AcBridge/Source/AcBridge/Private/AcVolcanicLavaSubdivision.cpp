#include "AcVolcanicLavaSubdivision.h"
#include "Util/AcTerrainMath.h"

static constexpr uint8 CoolingLavaTerrainType = 25u;

static int32 MarkLavaCells(
	int32 VertexDim, const TArray<uint16>& TerrainWords,
	const TArray<uint8>& ControlIdx, int32 ControlRes, int32 ControlPadding, int32 BytesPerTexel,
	TArray<uint8>& OutCellIsLava)
{
	const int32 CellDim = VertexDim - 1;
	OutCellIsLava.SetNumZeroed(CellDim * CellDim);
	int32 LavaCellCount = 0;

	for (int32 X = 0; X < CellDim; ++X)
	{
		for (int32 Y = 0; Y < CellDim; ++Y)
		{
			const int32 Corners[4] = {
				X * VertexDim + Y,
				(X + 1) * VertexDim + Y,
				X * VertexDim + (Y + 1),
				(X + 1) * VertexDim + (Y + 1)
			};
			bool bTouchesLava = false;
			for (int32 Corner : Corners)
			{
				if (((TerrainWords[Corner] >> 2) & 0x1Fu) == CoolingLavaTerrainType)
				{
					bTouchesLava = true;
					break;
				}
			}
			if (bTouchesLava)
			{
				OutCellIsLava[X * CellDim + Y] = 1;
				++LavaCellCount;
			}
		}
	}

	const int32 PaddedRes = ControlRes + 2 * ControlPadding;
	if (ControlRes > 0 && ControlPadding >= 0 && BytesPerTexel >= 2 &&
		ControlIdx.Num() >= PaddedRes * PaddedRes * BytesPerTexel)
	{
		// Include the 1-texel neighbor gutter when padded and expand each lava texel by its
		// 2x2 bilinear footprint (+/- 1 texel) so any internal or landblock cell boundary
		// reached by the bilinear WPO gather is subdivided on both sides.
		const int32 Margin = ControlPadding > 0 ? 1 : 0;
		for (int32 Ty = -Margin; Ty < ControlRes + Margin; ++Ty)
		{
			const int32 CellYLo = FMath::Clamp(FMath::FloorToInt((static_cast<float>(Ty - 1) * CellDim) / ControlRes), 0, CellDim - 1);
			const int32 CellYHi = FMath::Clamp(FMath::FloorToInt((static_cast<float>(Ty + 1) * CellDim) / ControlRes), 0, CellDim - 1);
			const int32 PaddedY = Ty + ControlPadding;
			for (int32 Tx = -Margin; Tx < ControlRes + Margin; ++Tx)
			{
				const int32 PaddedX = Tx + ControlPadding;
				const int32 Offset = (PaddedY * PaddedRes + PaddedX) * BytesPerTexel;
				if (ControlIdx[Offset] == CoolingLavaTerrainType ||
					ControlIdx[Offset + 1] == CoolingLavaTerrainType)
				{
					const int32 CellXLo = FMath::Clamp(FMath::FloorToInt((static_cast<float>(Tx - 1) * CellDim) / ControlRes), 0, CellDim - 1);
					const int32 CellXHi = FMath::Clamp(FMath::FloorToInt((static_cast<float>(Tx + 1) * CellDim) / ControlRes), 0, CellDim - 1);
					for (int32 Cx = CellXLo; Cx <= CellXHi; ++Cx)
					{
						for (int32 Cy = CellYLo; Cy <= CellYHi; ++Cy)
						{
							uint8& Flag = OutCellIsLava[Cx * CellDim + Cy];
							if (!Flag)
							{
								Flag = 1;
								++LavaCellCount;
							}
						}
					}
				}
			}
		}
	}
	return LavaCellCount;
}

static bool SubdivideClippedLava(
	int32 CellDim, const TArray<uint8>& CellIsLava,
	const AcTerrainMeshRep::FTerrainLandblockGeometry& BaseGeometry,
	TArray<FVector>& OutPositions, TArray<FVector>& OutNormals,
	TArray<FVector2D>& OutUVs, TArray<FLinearColor>& OutColors, TArray<int32>& OutTriangles)
{
	// Clipped landblock (building/ruin cutout): recursively midpoint-subdivide every triangle
	// touching a cooling-lava cell until all edges are <= 55 cm (~0.50 m spacing; depth 6 lets
	// a 33.9 m cell diagonal reach ~0.53 m <= 55 cm).
	constexpr float MaxEdgeCmSq = 55.0f * 55.0f;
	constexpr int32 MaxDepth = 6;
	const int32 NumBaseTris = BaseGeometry.Triangles.Num() / 3;
	OutPositions.Reset(BaseGeometry.Positions.Num() * 4);
	OutNormals.Reset(BaseGeometry.Normals.Num() * 4);
	OutUVs.Reset(BaseGeometry.UVs.Num() * 4);
	OutColors.Reset(BaseGeometry.Colors.Num() * 4);
	OutTriangles.Reset(BaseGeometry.Triangles.Num() * 4);

	auto UvTouchesLava = [&](const FVector2D& Uv) -> bool
	{
		const int32 Cx = FMath::Clamp(FMath::FloorToInt(Uv.X * static_cast<float>(CellDim)), 0, CellDim - 1);
		const int32 Cy = FMath::Clamp(FMath::FloorToInt(Uv.Y * static_cast<float>(CellDim)), 0, CellDim - 1);
		return CellIsLava[Cx * CellDim + Cy] != 0;
	};

	auto PushVert = [&](const FVector& Pos, const FVector& Nrm, const FVector2D& Uv, const FLinearColor& Col) -> int32
	{
		const int32 Idx = OutPositions.Num();
		OutPositions.Add(Pos);
		OutNormals.Add(Nrm);
		OutUVs.Add(Uv);
		OutColors.Add(Col);
		return Idx;
	};

	struct FSubTri
	{
		int32 I0 = 0;
		int32 I1 = 0;
		int32 I2 = 0;
		int32 Depth = 0;
	};
	TArray<FSubTri> Stack;
	Stack.Reserve(256);

	for (int32 TIdx = 0; TIdx < NumBaseTris; ++TIdx)
	{
		const int32 B0 = BaseGeometry.Triangles[TIdx * 3];
		const int32 B1 = BaseGeometry.Triangles[TIdx * 3 + 1];
		const int32 B2 = BaseGeometry.Triangles[TIdx * 3 + 2];
		const FVector2D CentroidUv = (BaseGeometry.UVs[B0] + BaseGeometry.UVs[B1] + BaseGeometry.UVs[B2]) / 3.0;
		const bool bLavaTri = UvTouchesLava(BaseGeometry.UVs[B0]) ||
			UvTouchesLava(BaseGeometry.UVs[B1]) ||
			UvTouchesLava(BaseGeometry.UVs[B2]) ||
			UvTouchesLava(CentroidUv);

		const int32 V0 = PushVert(BaseGeometry.Positions[B0], BaseGeometry.Normals[B0], BaseGeometry.UVs[B0], BaseGeometry.Colors[B0]);
		const int32 V1 = PushVert(BaseGeometry.Positions[B1], BaseGeometry.Normals[B1], BaseGeometry.UVs[B1], BaseGeometry.Colors[B1]);
		const int32 V2 = PushVert(BaseGeometry.Positions[B2], BaseGeometry.Normals[B2], BaseGeometry.UVs[B2], BaseGeometry.Colors[B2]);

		if (!bLavaTri)
		{
			OutTriangles.Append({ V0, V1, V2 });
			continue;
		}

		Stack.Reset();
		Stack.Add({ V0, V1, V2, 0 });
		while (Stack.Num() > 0)
		{
			const FSubTri Cur = Stack.Pop(EAllowShrinking::No);
			const float E01 = static_cast<float>(FVector::DistSquared(OutPositions[Cur.I0], OutPositions[Cur.I1]));
			const float E12 = static_cast<float>(FVector::DistSquared(OutPositions[Cur.I1], OutPositions[Cur.I2]));
			const float E20 = static_cast<float>(FVector::DistSquared(OutPositions[Cur.I2], OutPositions[Cur.I0]));
			if (Cur.Depth >= MaxDepth || FMath::Max3(E01, E12, E20) <= MaxEdgeCmSq)
			{
				OutTriangles.Append({ Cur.I0, Cur.I1, Cur.I2 });
				continue;
			}
			auto Mid = [&](int32 A, int32 B) -> int32
			{
				return PushVert(
					(OutPositions[A] + OutPositions[B]) * 0.5,
					(OutNormals[A] + OutNormals[B]).GetSafeNormal(),
					(OutUVs[A] + OutUVs[B]) * 0.5,
					(OutColors[A] + OutColors[B]) * 0.5f);
			};
			const int32 M01 = Mid(Cur.I0, Cur.I1);
			const int32 M12 = Mid(Cur.I1, Cur.I2);
			const int32 M20 = Mid(Cur.I2, Cur.I0);
			const int32 NextDepth = Cur.Depth + 1;
			Stack.Add({ Cur.I0, M01, M20, NextDepth });
			Stack.Add({ M01, Cur.I1, M12, NextDepth });
			Stack.Add({ M20, M12, Cur.I2, NextDepth });
			Stack.Add({ M01, M12, M20, NextDepth });
		}
	}
	return true;
}

static bool SubdivideGridLava(
	int32 LbX, int32 LbY, int32 VertexDim, int32 LavaCellCount,
	const TArray<uint8>& CellIsLava,
	const AcTerrainMeshRep::FTerrainLandblockGeometry& BaseGeometry,
	TArray<FVector>& OutPositions, TArray<FVector>& OutNormals,
	TArray<FVector2D>& OutUVs, TArray<FLinearColor>& OutColors, TArray<int32>& OutTriangles)
{
	constexpr int32 SubDiv = 40; // 24 m / 40 = 0.60 m vertex spacing across lava fissures.
	const int32 CellDim = VertexDim - 1;
	if (BaseGeometry.Positions.Num() != VertexDim * VertexDim)
	{
		return false;
	}

	const int32 SubStride = SubDiv + 1;
	const int32 ExtraVerts = LavaCellCount * SubStride * SubStride;
	const int32 TotalIndices = ((CellDim * CellDim - LavaCellCount) + LavaCellCount * SubDiv * SubDiv) * 6;
	OutPositions = BaseGeometry.Positions;
	OutNormals = BaseGeometry.Normals;
	OutUVs = BaseGeometry.UVs;
	OutColors = BaseGeometry.Colors;
	OutPositions.Reserve(OutPositions.Num() + ExtraVerts);
	OutNormals.Reserve(OutNormals.Num() + ExtraVerts);
	OutUVs.Reserve(OutUVs.Num() + ExtraVerts);
	OutColors.Reserve(OutColors.Num() + ExtraVerts);
	OutTriangles.Reset(TotalIndices);

	const float InvSubDiv = 1.0f / static_cast<float>(SubDiv);
	for (int32 X = 0; X < CellDim; ++X)
	{
		for (int32 Y = 0; Y < CellDim; ++Y)
		{
			const int32 LL = X * VertexDim + Y;
			const int32 LR = (X + 1) * VertexDim + Y;
			const int32 TL = X * VertexDim + (Y + 1);
			const int32 TR = (X + 1) * VertexDim + (Y + 1);
			const bool bSplit = AcTerrainMath::AcSplitDir(LbX, LbY, X, Y);

			if (!CellIsLava[X * CellDim + Y])
			{
				int Cell[6];
				AcTerrainMath::AcCellTriangles(bSplit, LL, LR, TL, TR, Cell);
				OutTriangles.Append({ Cell[0], Cell[1], Cell[2], Cell[3], Cell[4], Cell[5] });
				continue;
			}

			const int32 BaseVertex = OutPositions.Num();
			for (int32 Sx = 0; Sx <= SubDiv; ++Sx)
			{
				const float U = static_cast<float>(Sx) * InvSubDiv;
				const float InvU = 1.0f - U;
				const float PosX = FMath::Lerp(BaseGeometry.Positions[LL].X, BaseGeometry.Positions[LR].X, U);
				const float UvX = FMath::Lerp(BaseGeometry.UVs[LL].X, BaseGeometry.UVs[LR].X, U);
				for (int32 Sy = 0; Sy <= SubDiv; ++Sy)
				{
					const float V = static_cast<float>(Sy) * InvSubDiv;
					const float InvV = 1.0f - V;
					const float PosY = FMath::Lerp(BaseGeometry.Positions[LL].Y, BaseGeometry.Positions[TL].Y, V);
					const float UvY = FMath::Lerp(BaseGeometry.UVs[LL].Y, BaseGeometry.UVs[TL].Y, V);
					const float Z = AcTerrainMath::AcTriangleInterpolate(
						bSplit, U, V,
						BaseGeometry.Positions[LL].Z, BaseGeometry.Positions[LR].Z,
						BaseGeometry.Positions[TL].Z, BaseGeometry.Positions[TR].Z);
					OutPositions.Emplace(PosX, PosY, Z);

					const FVector Nrm =
						BaseGeometry.Normals[LL] * (InvU * InvV) +
						BaseGeometry.Normals[LR] * (U * InvV) +
						BaseGeometry.Normals[TL] * (InvU * V) +
						BaseGeometry.Normals[TR] * (U * V);
					OutNormals.Add(Nrm.GetSafeNormal());
					OutUVs.Emplace(UvX, UvY);

					FLinearColor Color =
						BaseGeometry.Colors[LL] * (InvU * InvV) +
						BaseGeometry.Colors[LR] * (U * InvV) +
						BaseGeometry.Colors[TL] * (InvU * V) +
						BaseGeometry.Colors[TR] * (U * V);
					Color.G = AcTerrainMath::AcTriangleInterpolate(
						bSplit, U, V,
						BaseGeometry.Colors[LL].G, BaseGeometry.Colors[LR].G,
						BaseGeometry.Colors[TL].G, BaseGeometry.Colors[TR].G);
					Color.B = AcTerrainMath::AcTriangleInterpolate(
						bSplit, U, V,
						BaseGeometry.Colors[LL].B, BaseGeometry.Colors[LR].B,
						BaseGeometry.Colors[TL].B, BaseGeometry.Colors[TR].B);
					Color.A = AcTerrainMath::AcTriangleInterpolate(
						bSplit, U, V,
						BaseGeometry.Colors[LL].A, BaseGeometry.Colors[LR].A,
						BaseGeometry.Colors[TL].A, BaseGeometry.Colors[TR].A);
					OutColors.Add(Color);
				}
			}

			for (int32 Sx = 0; Sx < SubDiv; ++Sx)
			{
				for (int32 Sy = 0; Sy < SubDiv; ++Sy)
				{
					const int32 SubLL = BaseVertex + Sx * SubStride + Sy;
					const int32 SubLR = BaseVertex + (Sx + 1) * SubStride + Sy;
					const int32 SubTL = BaseVertex + Sx * SubStride + (Sy + 1);
					const int32 SubTR = BaseVertex + (Sx + 1) * SubStride + (Sy + 1);
					int SubCell[6];
					AcTerrainMath::AcCellTriangles(bSplit, SubLL, SubLR, SubTL, SubTR, SubCell);
					OutTriangles.Append({ SubCell[0], SubCell[1], SubCell[2], SubCell[3], SubCell[4], SubCell[5] });
				}
			}
		}
	}
	return true;
}

bool AcVolcanicLavaSubdivision::Build(
	int32 LbX, int32 LbY, int32 VertexDim, const TArray<uint16>& TerrainWords,
	const TArray<uint8>& ControlIdx, int32 ControlRes, int32 ControlPadding, int32 BytesPerTexel,
	const AcTerrainMeshRep::FTerrainLandblockGeometry& BaseGeometry,
	TArray<FVector>& OutPositions, TArray<FVector>& OutNormals,
	TArray<FVector2D>& OutUVs, TArray<FLinearColor>& OutColors, TArray<int32>& OutTriangles)
{
	const int32 CellDim = VertexDim - 1;
	if (CellDim <= 0 || TerrainWords.Num() < VertexDim * VertexDim)
	{
		return false;
	}
	TArray<uint8> CellIsLava;
	const int32 LavaCellCount = MarkLavaCells(
		VertexDim, TerrainWords, ControlIdx, ControlRes, ControlPadding, BytesPerTexel, CellIsLava);
	if (LavaCellCount == 0)
	{
		return false;
	}
	if (BaseGeometry.bClipped)
	{
		return SubdivideClippedLava(
			CellDim, CellIsLava, BaseGeometry,
			OutPositions, OutNormals, OutUVs, OutColors, OutTriangles);
	}
	return SubdivideGridLava(
		LbX, LbY, VertexDim, LavaCellCount, CellIsLava, BaseGeometry,
		OutPositions, OutNormals, OutUVs, OutColors, OutTriangles);
}
