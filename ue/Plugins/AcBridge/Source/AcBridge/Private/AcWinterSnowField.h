#pragma once

#include "AcWinterRoofSnowMesh.h"
#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Box2D.h"

/** The height field the winter roof snow is laid on, shared by the mesher and its deck tests. */
namespace AcWinterSnow
{
	// A post head, a pole or a lamp arm is at most this wide. Crates, barrels and sills are wider.
	inline constexpr float ThinTopCm = 30.0f;
	// The height field's cell over something that small.
	inline constexpr float FineCellCm = 2.5f;
	// Minimum vertical step between two disconnected snow regions to split them as separate roof tiers (#9918).
	inline constexpr float TierStepMinCm = 35.0f;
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
		TArray<float> Lips; // adjacent crests on the same surface, before smoothing
		TArray<uint8> Takes;
		TArray<float> StoneSlope; // normal Z of the stone face on top, 0 where the top is anything else
		TArray<int32> Surface; // connected surface label, INDEX_NONE where nothing lies
		TArray<float> Smooth;  // Top averaged over its own surface: the shingle courses filled in
		TArray<float> GradientX;
		TArray<float> GradientY;
		TArray<float> Depth; // the slab's depth; 0 where none lies
		TArray<float> Thin; // on stone or mild-winter roofs, how far the cover has broken up: 0 whole, 1 gone
		TArray<float> CapEdge; // painted cap WinterCapEdge per cell
		TArray<float> CapAmount; // painted cap WinterCapAmount per cell (0 uncapped)
		TArray<FVector2f> CapSlope; // painted cap (WinterCapSlopeMin, WinterCapSlopeMax) per cell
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

	/**
	 * Compact snow-cell membership mask for one surface, used to detect bare strips and vertical steps
	 * between adjacent marching-squares nodes so coarse slabs never drape a curtain across upright gables (#9918).
	 */
	struct FSnowSurfaceMask
	{
		int32 MinX = 0;
		int32 MinY = 0;
		int32 Width = 0;
		int32 Height = 0;
		TArray<uint8> Cells;

		void Build(const FSnowField& Field, const FSnowSurfaceCells& Surface);
		bool Contains(int32 X, int32 Y) const
		{
			return X >= MinX && X < MinX + Width && Y >= MinY && Y < MinY + Height &&
				Cells[(Y - MinY) * Width + (X - MinX)] != 0;
		}
		int32 EdgeReach(const FSnowField& Field, int32 FromX, int32 FromY, int32 ToX, int32 ToY, int32 Step,
			float FromZ, float ToZ, bool& bOutConnected) const;
		/**
		 * If the 2*Box square around (NodeCX, NodeCY) holds two or more disconnected snow components
		 * (across a bare strip or a > StepMax cliff), fills OutCells with only the winning component and
		 * returns true. Returns false when all cells in the box belong to one connected component.
		 */
		bool FindMainComponent(const FSnowField& Field, int32 NodeCX, int32 NodeCY, int32 Box,
			TArray<int32, TInlineAllocator<64>>& OutCells) const;
	};

	/**
	 * A node's average can cut across a ridge or a hip, even on the close grid over thatch or shingles.
	 * Raise the nodes round each cell that would show until the skin between them clears it, ignoring nodes on a
	 * different roof tier (#9918).
	 */
	void LiftOverRidges(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Step, const FIntRect& Nodes,
		const TArray<float>& Coverage, float Iso, bool bFineRoof, TFunctionRef<float(int32)> GetHeight,
		TFunctionRef<void(int32, float)> Raise);

	/** Partition a quad's 4 inside corners into connected components along the 4 edge-connectivity flags. */
	void PartitionQuadCorners(const bool (&bIn)[4], const bool (&bEdgeConnected)[4], int32 (&OutComponent)[4]);
}
