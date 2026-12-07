#pragma once

#include "AcOlthoiWideRoomGeneratorSurvey.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "Templates/Function.h"

/** tools/world_art/olthoi_patch_fit.py: native convex hive patches tessellated with authored relief. */
namespace AcOlthoiWideRoomGenerator
{
	/** One fitted mesh level in centimetres, UE handedness (y negated), clockwise faces. */
	struct FMesh
	{
		TArray<FVector> Vertices;
		TArray<int32> Triangles;
		TArray<FVector2D> Uvs;
		TArray<FVector4> Colors;
	};

	/** olthoi_patch_fit.describe's patch: a native face in its own frame and in the block. */
	struct FPatch
	{
		uint32 Cell = 0;
		uint16 Slot = 0;
		ERole Role = ERole::None;
		FVector Normal{ForceInit};
		double Distance = 0.0;
		FPythonQuat Rotation;
		FVector Position{ForceInit};
		bool bRamp = false;
		TArray<FVector2D> Outline; // centimetres
		FVector U{ForceInit};
		FVector V{ForceInit};
		FVector WorldNormal{ForceInit};
		TArray<FVector> WorldOutline;
		/** The cell-local metre point in landblock centimetres. */
		FVector World(const FVector& Point) const;
	};

	using FReliefSample = TFunctionRef<double(ERole Role, double U, double V)>;

	/** fit.rotate: false for a zero or non-finite rotation. */
	bool Rotate(const FVector& Point, const FPythonQuat& Rotation, FVector& OutPoint);
	/** fit.clip: one convex polygon clipped by a convex border. */
	TArray<FVector2D> Clip(TArray<FVector2D> Polygon, TConstArrayView<FVector2D> Border);
	/** fit.area: the signed area. */
	double Area(TConstArrayView<FVector2D> Polygon);
	/** fit.describe over the rows' hive patches (cave ramps too for RampCells). */
	bool Describe(TConstArrayView<FRow> Rows, TConstArrayView<uint32> RampCells, TArray<FPatch>& OutPatches, FString& OutError);
	/** fit.exposed_edges: per outline edge, whether it is not continued by a coplanar patch. */
	TArray<bool> ExposedEdges(const FPatch& Patch, TConstArrayView<const FPatch*> Patches);
	/** fit.build: Step-centimetre tessellation with relief, tapered at the exposed edges. */
	FMesh Build(const FPatch& Patch, double Step, FReliefSample Sample, TConstArrayView<bool> Boundaries);
	/** fit.combine. */
	FMesh Combine(TConstArrayView<FMesh> Parts);
}
