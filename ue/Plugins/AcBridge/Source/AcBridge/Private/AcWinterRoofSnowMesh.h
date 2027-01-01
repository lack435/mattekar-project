#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Array.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/Function.h"

struct FProcMeshSection;

// Winter's lying snow on a building's tops as geometry (ADR 0062, #7940): material snow cannot raise a roof's
// silhouette, so a placement whose top takes winter cover gets a generated slab. Every opaque triangle of the
// placement is rasterised top-down into a height field in the placement's own space; the highest surface of each
// cell is the one the sky reaches, so a roof's underside, the floors under it and the walls stay bare. Where that
// top surface is shallow enough to hold snow, the slab lies on it: thicker in valleys and against chimneys and
// walls that rise above it, thinner on steep pitches, on ridges and on the pitch facing the prevailing wind, and
// smoothed over the shingle courses. Its edge, at the roof's own edge, rolls over in a rounded cornice that
// overhangs the eave. The cells are 5 cm; the slab is meshed at 20 cm by marching squares over each connected
// surface's coverage (up to 50 cm on simple shells, finer to fit narrow tops), so its edge follows the roof instead of
// the grid. Broad drifts and small lumps swell and thin it, so it does not lie as an even sheet and a thin pitch
// opens in patches where the finish's own cap shows.
namespace AcWinterRoofSnowMesh
{
	struct FTriangle
	{
		FVector3f A{ForceInit};
		FVector3f B{ForceInit};
		FVector3f C{ForceInit};
		/** False: the triangle shelters and raises the field (a chimney) but never carries snow itself. */
		bool bTakesSnow = true;
		/** A building's bare stone, which sheds snow at a pitch where shingles and thatch still hold it (#9504). */
		bool bStone = false;
		/** Painted winter cap thresholds read from the material's WinterCap* parameters (#9688). */
		float CapEdge = 0.24f;
		float CapAmount = 1.0f;
		FVector2f CapSlope{0.20f, 0.48f};
	};

	struct FDripSite
	{
		FVector3f Position{ForceInit};
		float Scale = 1.0f;
	};

	/** A thin post or rail placed on its own over the host, in placement space (#8156). */
	struct FBorder
	{
		FVector2f Center{ForceInit};
		/** The footprint's long axis, unit length. */
		FVector2f Axis{1.0f, 0.0f};
		/** Half the footprint along and across Axis. A flat rail card has no width. */
		FVector2f HalfExtent{ForceInit};
		float BottomZ = 0.0f;
		float TopZ = 0.0f;
	};

	struct FSettings
	{
		/** The height field's cell; raised for a placement too large for MaxCells. */
		float CellCm = 5.0f;
		/** Cells per mesh step. */
		int32 MeshStep = 4;
		/** Meshes everything this many times as coarsely, narrow tops too: a slab seen from afar. */
		int32 Coarseness = 1;
		/** Building roofs need ridge clearance even on the close mesh. */
		bool bBuilding = false;
		/** The snow sees only the original shell. Raised trim on the drawn replacement is absent. */
		bool bShellOnly = false;
		/** Sho gates and tiers carry snow right over their narrow, upturned fascia. */
		bool bSweptEaves = false;
		/** The finish shows this placement's own settled snow, so a round pole stays white without a slab. */
		bool bFinishWearsSnow = true;
		/** A low rawhide canopy scoured back from its strained edges. */
		bool bStretchedHide = false;
		/** Selected runoff points on this kit's lower cornice, in local cm. Backed by static data. */
		TConstArrayView<FDripSite> DripSites;
		/** The slab on a level, sheltered top at full winter cover. */
		float ThicknessCm = 20.0f;
		/** On steep pitches thinner snow sinks between courses, revealing the shingle lips. */
		float MinThicknessCm = 3.5f;
		/** Extra depth drifted into valleys and against anything rising above the surface. */
		float MaxBuildupCm = 24.0f;
		/** Surface normal Z below which nothing lies (about 65 degrees), and where the full slab starts. */
		float BareSlope = 0.42f;
		float FullSlope = 0.82f;
		/**
		 * The same for stone on a building with leaning walls: about 49, 37 and 28 degrees. Snow lies in patches
		 * between the last two. From the first to the second it only laps down from the snow above.
		 */
		float StoneBareSlope = 0.66f;
		float StoneThinSlope = 0.80f;
		float StoneFullSlope = 0.88f;
		/** The horizontal direction, in the placement's space, the prevailing wind blows from. */
		FVector2f WindFrom{1.0f, 0.0f};
		void SetWorldWind(const FTransform& Placement, const FVector& WindFromWorld)
		{
			// Keep the sign of mirrored axes so the same world pitch faces the wind.
			const FVector Local = Placement.InverseTransformVector(WindFromWorld);
			WindFrom = FVector2f(Local.X, Local.Y).GetSafeNormal();
		}
		/** How much of the slab the wind scours from a pitch facing it. */
		float WindScour = 0.45f;
		/** Tops lower than this above the placement's origin are left to the ground's own snow. */
		float MinHeightCm = 25.0f;
		/** Ground samples in placement space at possible approaches. */
		TArray<FVector3f> Approaches;
		/** Distance from a dock's shore ramp, negative for other placements. */
		float DockDistanceM = -1.0f;
		/** A crossing can carry a deck without touching land on this span. */
		bool bBridge = false;
		/**
		 * Posts and rails dressed as their own placements over the host. A flat top they ring at railing
		 * height is a balcony or gallery floor, which a parapet built into a roof is not.
		 */
		TArray<FBorder> Borders;
		/** Town traffic at a deck vertex, in placement space. */
		TFunction<float(const FVector3f&)> TownWear;
		/** How far drifts and lumps swell or thin the slab either way, as a share of its depth; 0 lies evenly. */
		float Variation = 0.5f;
		/** Resolve the 17 cm timber rim separately from the soil. The normal
		 * roof grid bridges the two and buries the cut stems in one drift. */
		void FitRecessedBed()
		{
			CellCm = 2.5f;
			MeshStep = 3;
			ThicknessCm = 3.8f;
			MaxBuildupCm = 2.0f;
			Variation = 0.18f;
		}
		/** Picks this placement's drifts. */
		uint32 Seed = 0;
		/** The placement's winter cover (Util/AcWinterCap.h): scales every depth. */
		float Affinity = 1.0f;
		/** Break up the slab at low affinity with the painted cap's world-space patches (#9688). */
		bool bMildBreakup = false;
		/** Placement-local to absolute AC world cm (matches precision_field.add_world_position_cm across rebases). */
		FTransform PlacementToWorld = FTransform::Identity;
		int32 MaxCells = 1500000;
	};

	struct FStats
	{
		int32 Cells = 0;
		int32 SnowCells = 0;
		int32 Surfaces = 0;
		int32 Triangles = 0;
	};

	/**
	 * R is depth (255 = 51 cm) or ice frost, G the rolled edge, B the ice fringe. A=0 marks deck wear in R.
	 * B up to ThinColor is how far the snow on stone has broken up, where ThinColor is bare.
	 */
	inline constexpr float DepthColorScaleCm = 0.2f;
	inline constexpr float ThinColor = 120.0f;

	/** Exact CPU mirror of winter_cap_graph.py PATCH_HLSL at absolute AC world XY in cm (#9688). */
	float SampleWinterCapPatches(double WorldXCm, double WorldYCm);

	/** Pure; any thread. False, with an empty section, when no top holds snow. */
	bool Build(TConstArrayView<FTriangle> Triangles, const FSettings& Settings, FProcMeshSection& OutSection,
		FStats* OutStats = nullptr);
}
