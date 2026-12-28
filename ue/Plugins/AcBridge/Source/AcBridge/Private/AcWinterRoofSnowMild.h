#pragma once

#include "AcWinterSnowField.h"

class UMaterialInterface;

namespace AcWinterSnow
{
	/** Painted-cap parameters read straight from winter_cap_graph.py's scalar parameters (#9688). */
	struct FCapProfile
	{
		float Edge = 0.55f;
		float Amount = 0.0f;
		FVector2f Slope{0.80f, 0.95f};
	};

	/** Read WinterCapEdge/Amount/SlopeMin/SlopeMax from Finish; returns false if any parameter is absent. */
	bool ReadWinterCapParams(const UMaterialInterface& Finish, FCapProfile& OutProfile);

	/** 1 at low affinity (<= 0.45), smoothly tapering to 0 by 0.60 so full-winter roofs are untouched (#9688). */
	float MildBreakupWeight(const AcWinterRoofSnowMesh::FSettings& Settings);

	/**
	 * Evaluate the mild-winter slab cover [0, 1] at one raster cell using the painted cap's exact world-space
	 * patch field (SampleWinterCapPatches) and per-surface cap threshold (CapEdge, CapAmount).
	 * Sets bOutDropCell true when a non-roof surface (balcony, fascia, uncapped stone) stays bare.
	 */
	float ComputeMildCover(const FSnowField& Field, int32 Index, float NormalZ, float Above, float Below,
		float Facing, const FVector2f& At, const AcWinterRoofSnowMesh::FSettings& Settings, bool& bOutDropCell);

	/**
	 * Remove thin slivers (< ~28 cm wide, e.g. steep-gable ridge threads and connecting strings) and small
	 * disconnected islands (< 0.45 m^2) from Raw in mild-winter mode (#9688).
	 */
	void PruneMildSlivers(const FSnowField& Field, TArray<float>& Raw,
		const AcWinterRoofSnowMesh::FSettings& Settings);

	/**
	 * Smooth Field.Thin, lower thin mild-winter rims onto sloped shingle courses, and preserve faint
	 * shingle-course telegraphing plus subtle wind sag in thicker patch middles (#9688).
	 */
	void ApplyMildThinAndSink(FSnowField& Field, const TArray<float>& Raw,
		const AcWinterRoofSnowMesh::FSettings& Settings);

	/**
	 * Keep the full-cover eave cornice intact wherever the eave stays covered, tapering smoothly
	 * toward zero only as the roof itself breaks up at the eave (#9688).
	 */
	void MildEaveProfile(uint8 EdgeThin, float MildWeight, float& InOutRadius, float& InOutHang);

	/** Fill single-node marching-squares dents along a mild-winter roof eave before polygonizing (#9688). */
	void FillMildNotches(int32 NodesX, int32 NodesY, float Iso, const TArray<int32>& Count, TArray<float>& Coverage);

	/**
	 * Smooth single-cell marching-squares staircase notches along a mild-winter roof boundary
	 * before cornice extrusion, keeping vertices flush on the roof slope (#9688). Zero extra triangles.
	 */
	void SmoothMildBoundary(const FSnowField& Field, TArray<FVector3f>& Positions, const TArray<FColor>& Colors,
		const TArray<TPair<int32, int32>>& Boundary, TMap<int32, FVector2f>& Outward,
		const TSet<int32>& StoneEdges, int32 Step, float MildWeight);

	/**
	 * Perturb top-surface vertex normals in mild-winter mode using the 5 cm shingle-course residual
	 * (Field.Top - Field.Smooth) and subtle wind ripples so arm's-length relief needs no dense mesh (#9688).
	 */
	void ApplyMildVertexNormalRelief(const FSnowField& Field, const AcWinterRoofSnowMesh::FSettings& Settings,
		const FVector3f& Position, const FColor& Color, FVector3f& InOutNormal);
}
