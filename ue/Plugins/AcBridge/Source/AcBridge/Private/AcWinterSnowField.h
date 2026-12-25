#pragma once

#include "AcWinterRoofSnowMesh.h"
#include "Containers/Array.h"
#include "Math/Box.h"

/** The height field the winter roof snow is laid on, shared by the mesher and its deck tests. */
namespace AcWinterSnow
{
	// A post head, a pole or a lamp arm is at most this wide. Crates, barrels and sills are wider.
	inline constexpr float ThinTopCm = 30.0f;
	// The height field's cell over something that small.
	inline constexpr float FineCellCm = 2.5f;
	inline constexpr float NoSurface = -1.0e30f;

	// The placement's top-down height field. Top is the highest surface over each cell centre.
	struct FSnowField
	{
		int32 NX = 0;
		int32 NY = 0;
		float Cell = 5.0f;
		bool bSmallProp = false;
		bool bSweptEaves = false;
		TConstArrayView<AcWinterRoofSnowMesh::FDripSite> DripSites;
		FVector2f Origin{ForceInit};
		TArray<float> Top;
		TArray<uint8> Takes;
		TArray<float> StoneSlope; // normal Z of the stone face on top, 0 where the top is anything else
		TArray<int32> Surface; // connected surface label, INDEX_NONE where nothing lies
		TArray<float> Smooth;  // Top averaged over its own surface: the shingle courses filled in
		TArray<float> GradientX;
		TArray<float> GradientY;
		TArray<float> Depth; // the slab's depth; 0 where none lies
		TArray<float> Thin; // on stone, how far the cover has broken up: 0 whole, 1 gone
		TArray<float> EdgeDistance;
		TArray<float> HalfWidth; // per surface label: its widest inscribed half-width, in cells
		TArray<int32> Area; // per surface label: its cells
		TArray<uint8> Border; // a separately placed post or rail stands on this cell's top
		bool bHasBorders = false;
		// Stone running up to these sides goes on in the next section of the same wall.
		FBox2f Joints{ForceInit};

		bool IsPastJoint(int32 X, int32 Y) const
		{
			const FVector2f At = Origin + FVector2f(X + 0.5f, Y + 0.5f) * Cell;
			return At.X < Joints.Min.X || At.Y < Joints.Min.Y || At.X > Joints.Max.X || At.Y > Joints.Max.Y;
		}

		// Only little props like barrels and deck rails keep a thin layer. A similar
		// width along the top of a full wall or gate holds an architectural cornice.
		bool IsNarrow(int32 Label) const
		{
			const float Width = 2.0f * HalfWidth[Label] * Cell;
			if (bSmallProp) { return Width <= 95.0f; }
			// The 20 cm crown of a gate carries a continuous lip, unlike a deck rail.
			return bSweptEaves ? Width < 20.0f : Width <= 20.0f;
		}
		bool IsStone(int32 Index) const { return StoneSlope[Index] > 0.0f; }
		// A ledge and the leaning stone it juts from are apart, however small the step between them.
		bool AreSplit(int32 A, int32 B) const { return IsStone(A) && IsStone(B) && Takes[A] != Takes[B]; }
		float WidthCm(int32 Label) const { return 2.0f * HalfWidth[Label] * Cell; }
		// The head of a post: about as long as it is wide, where a rail runs on (#9210).
		bool IsPostHead(int32 Label) const
		{
			return bSmallProp && WidthCm(Label) <= ThinTopCm && Area[Label] <= 2.5f * FMath::Square(2.0f * HalfWidth[Label]);
		}
		// Laid out for one small thing, so that its top's own slopes show.
		bool IsFine() const { return Cell <= FineCellCm; }
		int32 Index(int32 X, int32 Y) const { return Y * NX + X; }
		bool Contains(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < NX && Y < NY; }
	};

	// One connected surface's snow, meshed on its own node grid.
	struct FSnowSurfaceCells
	{
		TArray<int32> Cells;
		int32 MinX = MAX_int32;
		int32 MinY = MAX_int32;
		int32 MaxX = MIN_int32;
		int32 MaxY = MIN_int32;
	};

	inline float StepMaxCm(float CellCm)
	{
		return CellCm * 2.4f + 4.0f;
	}

	void AddCell(const FSnowField& Field, int32 Index, FSnowSurfaceCells& Cells);

	/** Marks the tops a post or rail stands on: its foot just above the top and its own top at railing height. */
	void MarkBorders(FSnowField& Field, TConstArrayView<AcWinterRoofSnowMesh::FBorder> Borders);

	/**
	 * A landing meets the terrain. Only a known crossing can use a raised border in lieu of a ground connection:
	 * flat roofs can have parapets too.
	 */
	bool IsWalkableDeck(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Label,
		const AcWinterRoofSnowMesh::FSettings& Settings);

	/** A ladder or an open flight of stairs, which one sheet of snow would turn into a ramp (#8307). */
	bool IsSteppedFlight(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Label);

	/**
	 * A balcony floor can meet its own roof's eave at the same height, so the two label as one surface. Finds the
	 * level, railed floors within it (#8156). OutRest is the remainder, filled only when a floor is found.
	 */
	void SplitRailedFloors(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Label,
		const AcWinterRoofSnowMesh::FSettings& Settings, TArray<FSnowSurfaceCells>& OutFloors, FSnowSurfaceCells& OutRest);
}
