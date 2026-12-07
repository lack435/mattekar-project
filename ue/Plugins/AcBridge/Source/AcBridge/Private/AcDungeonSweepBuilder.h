#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

class UStaticMesh;
struct FProcMeshSection;

/** One end of a wall-base run: square, or a corner against another run (its inward normal and lean). */
struct FAcSweepEnd
{
	bool bCorner = false;
	FVector2f OtherInward{FVector2f::ZeroVector};
	float OtherLean = 0.0f;
};

/**
 * A wall-base run of a dungeon tile (cell-local AC metres): A -> B along the wall's foot, oriented so
 * that in UE's frame (x, -y) turning from Inward to the run direction turns like +X to +Y. Lean is how
 * far the wall moves into the room per metre of height; Slot indexes the variant's wall surfaces.
 */
struct FAcSweepRun
{
	uint8 Slot = 0;
	FVector2f A{FVector2f::ZeroVector};
	FVector2f B{FVector2f::ZeroVector};
	FVector2f Inward{FVector2f::ZeroVector};
	float Lean = 0.0f;
	FAcSweepEnd Ends[2];
};

/** One tile placement's runs (the recipe family builds it from the run-time features): its environment and wall slots. */
struct FAcSweepVariant
{
	uint16 Environment = 0;
	uint8 SlotCount = 0;
	TArray<FAcSweepRun> Runs;
};

/**
 * Generated dungeon dressing (#3398): a style's course strips laid along a tile's wall-base runs.
 *
 * A strip is authored in the canonical wall frame (UE x = -500 is the wall face, along +y from 0 to
 * its length; art-lab academy-junction-v1). Its bedding gives the length and each stone block
 * is one connected piece; a block that opens or closes its course is re-fitted at a run's end --
 * mitred where two dressed faces meet at a corner, square at an opening -- and every point is
 * sheared with the wall's lean. Everything here runs on any thread except ReadStrip.
 */
namespace AcDungeonSweep
{
	/** One material section of a strip's geometry, as read from the mesh (canonical UE local cm). */
	struct FStripSourceSection
	{
		int32 MaterialIndex = 0;
		bool bBedding = false;
		TArray<FVector3f> Positions;
		TArray<FVector2f> Uvs;
		TArray<FColor> Colors;
		TArray<uint32> Indices;
	};

	/** A strip ready to sweep: points as (depth from the wall face, along, height). */
	struct FStripSection
	{
		int32 MaterialIndex = 0;
		TArray<FVector3f> Points;
		TArray<FVector2f> Uvs;
		TArray<FColor> Colors;
		/** Per point: its block's along span (low, high) and SweepFirstBlock / SweepLastBlock flags. */
		TArray<FVector3f> Blocks;
		TArray<uint32> Indices;
	};

	struct FStrip
	{
		float Length = 0.0f;
		float MaximumDepth = 0.0f;
		float Top = 0.0f;
		TArray<FStripSection> Sections;
	};

	inline constexpr int32 FirstBlock = 1;
	inline constexpr int32 LastBlock = 2;

	/** Game thread: a strip mesh's LOD0 geometry (it must allow CPU access). False when unreadable. */
	bool ReadStrip(const UStaticMesh& Mesh, TArray<FStripSourceSection>& OutSections);

	/** Derive the strip's length and each point's block span and flags. False without a bedding. */
	bool AnalyzeStrip(TConstArrayView<FStripSourceSection> Source, FStrip& OutStrip);

	/** How far past a run's end (negative: short of it) a point at this depth and height lies (cm). */
	float Reach(const FAcSweepEnd& End, const FVector2f& Inward, const FVector2f& Out, float Depth, float Height,
		float Lean);

	/**
	 * Lay the strips along the variant's runs whose slot is styled, into MaterialCount sections in
	 * the tile's UE local frame (cm). Seed varies the strip choice per placement family.
	 */
	void SweepVariant(const FAcSweepVariant& Variant, TConstArrayView<bool> StyledSlots, TConstArrayView<FStrip> Strips,
		int32 MaterialCount, uint32 Seed, TArray<FProcMeshSection>& OutSections);
}
