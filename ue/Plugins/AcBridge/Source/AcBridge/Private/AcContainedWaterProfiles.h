#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

/**
 * The vessels the contained-water kit fills (GH #4180; docs/contained-water.md). A vessel is only
 * numbers: where its water stands, the outline of its opening there, how deep the water is and
 * the colour of what holds it. UAcContainedWaterComponent draws the surface from them.
 */
namespace AcContainedWater
{
	enum class EOpening : uint8
	{
		/** A disc or an oval, by its half extents. */
		Ellipse,
		/** A box with rounded corners, by its half extents and corner radius. */
		RoundedBox,
		/**
		 * Six equal sides with a point at each end of X and flat sides across Y, by its half extents:
		 * the distance to a point, and to a flat side (for a regular hexagon, 0.866 of the first).
		 */
		Hexagon,
		/** Eight equal sides, flat across X and Y, HalfExtent.X off the middle (Y is the same). */
		Octagon,
	};

	/**
	 * A fountain's spout: a jet thrown straight up from a nozzle, breaking into streams of droplets
	 * that fall back into the vessel's fall band. No jet height, no spout.
	 */
	struct FSpout
	{
		/** Where the water leaves, in the vessel's frame (cm). */
		FVector Nozzle{FVector::ZeroVector};
		/** How high the jet rises over the nozzle (cm). */
		float JetHeightCm = 0.f;
		/** How many streams the jet breaks into. */
		int32 Streams = 28;
		/**
		 * How heavy the water is: the jet's body, its streams and their droplets are this many times
		 * as thick as the town fountain's. A fountain the size of a pool throws more water (user: the
		 * Viamontian fountain's jet was "very weak given the size").
		 */
		float Size = 1.f;
		/**
		 * Where its streams come down (cm from under the nozzle), when not in the vessel's fall band:
		 * a steep jet falling back onto its own column, while the band keeps the rings of other water
		 * (the Viamontian fountain's heads). Zero outer: the vessel's band.
		 */
		float LandInnerCm = 0.f;
		float LandOuterCm = 0.f;
		/** Retail's setup whose sprite program stands for this water: it gives way while the spout draws. */
		uint32 RetailSetup = 0;
	};

	/**
	 * A pour: water that runs out of a mouth above the vessel and falls into it as one rope (a wall
	 * fountain's carved face). It is part of its vessel, not an effect laid over retail's, so it
	 * draws whenever the water does. No throw, no pour.
	 */
	struct FPour
	{
		/** Where the water leaves, in the vessel's frame (cm). */
		FVector Mouth{FVector::ZeroVector};
		/** The water's velocity as it leaves, in the vessel's frame (cm/s): it falls from there. */
		FVector Throw{FVector::ZeroVector};
		/** The rope's width at the mouth (cm). */
		float WidthCm = 4.4f;
		/** What the falling water scatters back: nearly colourless unless the vessel's water has a cast. */
		FLinearColor Tint{.55f, .62f, .66f};
		/** How many thin strands ride round the rope's body. */
		int32 Strands = 3;
		/**
		 * Retail's setup whose sprite program stands for this water, where one does (the garden
		 * fountain's turtle heads): the pour is then an effect, as a spout is, drawn only while
		 * Effects is Remastered while retail's gives way. None for a pour retail drew in its model.
		 */
		uint32 RetailSetup = 0;
	};

	struct FVessel
	{
		/** The middle of the water's surface, in the vessel's frame (cm). */
		FVector Center{FVector::ZeroVector};
		/**
		 * Half the opening's size along the vessel's X and Y at the water's level (cm). Name it a
		 * little past the inner wall: the surface is cut to it, and the wall hides the cut.
		 */
		FVector2D HalfExtent{30., 30.};
		EOpening Opening = EOpening::Ellipse;
		/**
		 * How far the opening's outline is turned about the vertical from the vessel's X (degrees): a
		 * many-sided vessel the fit stood a little turned. The water's level and everything that falls
		 * into it stay in the vessel's frame.
		 */
		float OpeningYawDeg = 0.f;
		/** A rounded box's corner radius (cm). */
		float CornerRadiusCm = 0.f;
		/** How deep the water stands (cm): shallow water shows its lining, deep water goes dark. */
		float DepthCm = 30.f;
		/**
		 * The colour of what holds the water (its floor and walls), as seen dry. Over clear water it is
		 * the cast the water lays over the vessel's own floor.
		 */
		FLinearColor Lining{.18f, .13f, .08f};
		/**
		 * Clear water: the vessel's own floor shows through it, bent by the ripples. Opaque water (the
		 * default) paints its lining instead, which keeps the sharpest reflections.
		 */
		bool bClear = false;
		/** Clear water over blue stone that needs less mirror at grazing angles. */
		bool bLowReflection = false;
		/**
		 * Water falling into the vessel (a fountain's spout, a pour): it lands between these two
		 * distances (cm) from Center, or from where a pour comes down, this hard (0..1). At zero
		 * strength nothing falls in: the water keeps only its calm ripple, and wind and rain under
		 * open sky. The rings lie round where one or two pours come down; with a spout, or more mouths
		 * than two (the Viamontian fountain's four heads, landing round its column), they lie in the
		 * band round the spout's nozzle or the middle.
		 */
		float FallInnerCm = 0.f;
		float FallOuterCm = 0.f;
		float FallStrength = 0.f;
		/** What throws that water, where the kit draws it too. Its droplets land in the fall band. */
		FSpout Spout;
		/** And the mouths that pour into it, beside a spout or alone (up to four). */
		TArray<FPour, TInlineAllocator<4>> Pours;
	};

	/**
	 * The wash tub (0x0200016C): a coopered oak tub about 1.26 m across inside, its floor 47 cm up,
	 * filled to a hand below its rim.
	 */
	inline FVessel WaterTub()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 66.);
		Vessel.HalfExtent = FVector2D(66., 66.);
		Vessel.DepthCm = 19.f;
		Vessel.Lining = FLinearColor(.16f, .11f, .06f);
		return Vessel;
	}

	/** The open well (0x02000118): a fieldstone ring 88 cm across inside over a shaft with no floor. */
	inline FVessel OpenWell()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 60.);
		Vessel.HalfExtent = FVector2D(52., 52.);
		Vessel.DepthCm = 400.f;
		Vessel.Lining = FLinearColor(.12f, .12f, .11f);
		return Vessel;
	}

	/**
	 * The wall fountain (0x02000115): a stone basin of three walls standing against a building wall,
	 * which closes its back, so the water runs to the wall. Retail's water stands at 89 cm, a hand
	 * below the rim; the basin's floor is 6 cm under it.
	 */
	inline FVessel WallFountain()
	{
		FVessel Vessel;
		// From the building wall (x = -36) to the front wall's inner face, and end wall to end wall.
		Vessel.Center = FVector(-4.75, 0., 89.);
		Vessel.HalfExtent = FVector2D(31.75, 61.5);
		Vessel.Opening = EOpening::RoundedBox;
		Vessel.CornerRadiusCm = 2.f;
		// Retail's water here is a bright blue, and plain water over this brown stone in a warm, dim
		// room read as mud (user: "thicker and bluer"). The basin is given a blue-grey lining and the
		// pour a blue cast: a fountain's water, not a puddle's.
		Vessel.DepthCm = 6.f;
		Vessel.Lining = FLinearColor(.16f, .52f, 1.25f);
		FPour& Pour = Vessel.Pours.AddDefaulted_GetRef();
		Pour.Tint = FLinearColor(.22f, .52f, 1.f);
		// The carved face's mouth, 65 cm over the water: it runs out level and comes down mid-basin.
		Pour.Mouth = FVector(-20.5, 1.4, 154.5);
		Pour.Throw = FVector(42., 0., 0.);
		Vessel.FallOuterCm = 8.f;
		Vessel.FallStrength = 1.f;
		return Vessel;
	}

	/**
	 * The standard town fountain (0x0200027B) everywhere but the bazaar hall: a square stone basin 1.22 m
	 * across inside its rim, round a column whose flat top throws the jet. The basin's floor is at
	 * 86.5 cm and its rim's top at 101 cm; the water stands a hand under the rim.
	 */
	inline FVessel TownFountain()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 95.);
		Vessel.HalfExtent = FVector2D(63., 63.);
		Vessel.Opening = EOpening::RoundedBox;
		Vessel.CornerRadiusCm = 3.f;
		// Retail's water here is a deep blue, and over plain stone the shallow water read as a grey sheet
		// (user: "needs to be bluer"). Opaque, its ripples had nothing under them to bend (user: "not so
		// opaque"): the water is clear, the basin's stone floor shows through, and it lays a blue cast.
		Vessel.DepthCm = 8.5f;
		Vessel.Lining = FLinearColor(.12f, .40f, .95f);
		Vessel.bClear = true;
		// The jet rises from the top of the column (20 cm across at the water) and comes down all round it.
		Vessel.FallInnerCm = 21.f;
		Vessel.FallOuterCm = 52.f;
		Vessel.FallStrength = 1.f;
		Vessel.Spout.Nozzle = FVector(0., 0., 152.);
		Vessel.Spout.JetHeightCm = 72.f;
		Vessel.Spout.RetailSetup = 0x0200027B;
		return Vessel;
	}

	/**
	 * The fountain basin (0x02000117): a six-sided stone pool on the ground, 3.4 m across, its kerb
	 * 36 cm high. Indoors it is mostly a planter (plants stand in it); outdoors it is often the foot
	 * of a stacked town fountain. Retail fills every one, so the kit does: calm and clear, its floor
	 * at 11 cm, the water a few centimetres under the kerb as retail's is.
	 */
	inline FVessel FountainBasin()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 32.);
		// The kerb's inner faces stand 121 cm off the middle across Y and 124.5-128 cm on the
		// slanted sides; the outline reaches a little past both.
		Vessel.HalfExtent = FVector2D(152., 124.);
		Vessel.Opening = EOpening::Hexagon;
		Vessel.DepthCm = 21.f;
		// The town fountain's water, which stands over it in the stacked fountains.
		Vessel.Lining = FLinearColor(.12f, .40f, .95f);
		Vessel.bClear = true;
		return Vessel;
	}

	/**
	 * The garden fountain's lower basin (0x02000AA3): an eight-sided marble basin 2.7 m across, its rim
	 * 72 cm high and its floor at 40.5 cm. The fit stood the model turned a little, so its flat inner
	 * faces stand 114-117 cm off the middle across directions 3.8 degrees off the vessel's X and Y. The
	 * turtle heads under the upper dish's lip pour into it, and they stand for retail's side streams.
	 */
	inline FVessel GardenFountainBasin()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 64.);
		Vessel.HalfExtent = FVector2D(118., 118.);
		Vessel.Opening = EOpening::Octagon;
		Vessel.OpeningYawDeg = 3.8f;
		Vessel.DepthCm = 23.5f;
		Vessel.Lining = FLinearColor(.12f, .40f, .95f);
		Vessel.bClear = true;
		// At the front of each head's mouth, some 75 cm over the water: from the tip of the snout the
		// water started in the air, and from inside the head it fell through the lower jaw (user). It
		// leaves fast enough to clear the jaw, the way the head faces, and lands a hand inside the wall.
		FPour Turtle;
		Turtle.Mouth = FVector(-90.05, 16.24, 141.5);
		Turtle.Throw = FVector(-39.3, 7.2, 0.);
		Turtle.WidthCm = 2.5f;
		Turtle.Strands = 2;
		Turtle.RetailSetup = 0x02000AA3;
		Vessel.Pours.Add(Turtle);
		Turtle.Mouth = FVector(80., -41.96, 135.5);
		Turtle.Throw = FVector(35.4, -18.6, 0.);
		Vessel.Pours.Add(Turtle);
		Vessel.FallOuterCm = 8.f;
		Vessel.FallStrength = .8f;
		return Vessel;
	}

	/**
	 * The garden fountain's upper dish (0x02000AA3): a shallow six-sided marble dish on the shaft, its
	 * rim 145 cm high all round and its floor at 139 cm, its points 10.4 degrees round from the vessel's
	 * X. The carved fish on top, bent in a V, jets from its upturned mouth and the water comes down into
	 * the dish.
	 */
	inline FVessel GardenFountainBowl()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 143.5);
		// The dish's wall is uneven: its inner face stands 57-74 cm off the middle and its outer face as
		// close as 67.5 cm, so the outline keeps inside the outer face everywhere (a dry hand in places
		// beats water hanging past the rim).
		Vessel.HalfExtent = FVector2D(76., 66.);
		Vessel.Opening = EOpening::Hexagon;
		Vessel.OpeningYawDeg = -10.4f;
		Vessel.DepthCm = 4.5f;
		Vessel.Lining = FLinearColor(.12f, .40f, .95f);
		Vessel.bClear = true;
		// The streams land round the fish's mouth, between the shaft and the dish's wall.
		Vessel.FallInnerCm = 18.f;
		Vessel.FallOuterCm = 38.f;
		Vessel.FallStrength = 1.f;
		// Down inside the mouth: from the top of the head the jet read as starting over it (user).
		Vessel.Spout.Nozzle = FVector(-4.6, -21.6, 286.);
		Vessel.Spout.JetHeightCm = 30.f;
		Vessel.Spout.Streams = 16;
		Vessel.Spout.RetailSetup = 0x02000AA3;
		return Vessel;
	}

	/**
	 * The Viamontian fountain (0x0200123A): a granite pool 7 m across inside, ringed with gilt horns,
	 * round a column whose four horned heads face the vessel's X and Y and which stands on a plinth in
	 * the pool. The pool is a little oval in the kit's basin (stretched onto retail's footprint): its
	 * inner wall stands 350 cm off the middle across X and 384 cm across Y at the water, which stands at
	 * 35 cm over a floor at 10 cm. Retail's one particle script throws a jet from the top of the column
	 * and a stream from each head.
	 */
	inline FVessel ViamontianFountain()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 35.);
		Vessel.HalfExtent = FVector2D(353., 387.);
		Vessel.DepthCm = 25.f;
		Vessel.Lining = FLinearColor(.12f, .40f, .95f);
		Vessel.bClear = true;
		// The heads' pours come down in one band round the column, which stands 157 cm out at the
		// water and reaches 217 cm at its horns.
		Vessel.FallInnerCm = 200.f;
		Vessel.FallOuterCm = 300.f;
		Vessel.FallStrength = 1.f;
		// Retail's jet is a tall column, about half again the cap's height over its tip, and the pool
		// is 7 m across: a town fountain's thin 60 cm jet read weak on it (user).
		Vessel.Spout.Nozzle = FVector(0., 0., 371.);
		Vessel.Spout.JetHeightCm = 190.f;
		Vessel.Spout.Streams = 56;
		Vessel.Spout.Size = 5.f;
		// It falls back steeply onto the cap: thrown out to the pool, its umbrella hid the heads (user).
		Vessel.Spout.LandInnerCm = 30.f;
		Vessel.Spout.LandOuterCm = 90.f;
		Vessel.Spout.RetailSetup = 0x0200123A;
		// At the front of each lower jaw, 181 cm over the water: thrown out fast enough to clear the
		// jaw, the water lands some 37 cm further out.
		FPour Head;
		Head.WidthCm = 5.f;
		Head.RetailSetup = 0x0200123A;
		const FVector Mouths[] = {FVector(1., 0., 0.), FVector(0., 1., 0.), FVector(-1., 0., 0.), FVector(0., -1., 0.)};
		for (const FVector& Out : Mouths)
		{
			Head.Mouth = Out * 184. + FVector(0., 0., 216.);
			Head.Throw = Out * 60.;
			Vessel.Pours.Add(Head);
		}
		return Vessel;
	}

	/**
	 * The Gharu'ndim bazaar hall's fountain (0x0200027B there): a square stone basin with cut corners
	 * round a central column, a hand deep. Its model lays a flat sheet across the basin at 89.5 cm;
	 * the water stands just over that, which hides it.
	 */
	inline FVessel BazaarFountain()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 90.5);
		Vessel.HalfExtent = FVector2D(62.5, 62.5);
		Vessel.Opening = EOpening::RoundedBox;
		Vessel.CornerRadiusCm = 8.f;
		Vessel.DepthCm = 10.f;
		Vessel.Lining = FLinearColor(.30f, .24f, .17f);
		// Its jet rises from the top of the column and comes down all round it.
		Vessel.FallInnerCm = 16.f;
		Vessel.FallOuterCm = 50.f;
		Vessel.FallStrength = 1.f;
		Vessel.Spout.Nozzle = FVector(0., 0., 151.);
		Vessel.Spout.JetHeightCm = 72.f;
		Vessel.Spout.RetailSetup = 0x0200027B;
		return Vessel;
	}

	/**
	 * The Empyrean square basin and its pillar variant (0x0200096E/F) share a bowl, its floor
	 * at 30 cm and its rim at 48.8 cm, filled with still blue water at retail's height (40.05 cm).
	 */
	inline FVessel EmpyreanSquareBasin()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 40.05);
		Vessel.HalfExtent = FVector2D(67.2, 67.2);
		Vessel.Opening = EOpening::RoundedBox;
		Vessel.CornerRadiusCm = 2.f;
		// There is no pour here. Keep the calm ripple over the inlaid floor.
		Vessel.DepthCm = 10.f;
		Vessel.Lining = FLinearColor(.08f, .32f, 1.0f);
		Vessel.bClear = true;
		return Vessel;
	}

	/** Leave the carved rows visible even at a low angle across the column. */
	inline FVessel EmpyreanSquareFountain()
	{
		FVessel Vessel = EmpyreanSquareBasin();
		Vessel.bLowReflection = true;
		Vessel.Lining = FLinearColor(.025f, .245f, 1.f);
		return Vessel;
	}

	/** The low Empyrean pool. Allow the sheet to enter the wall behind the carved leaves. */
	inline FVessel EmpyreanHexPool()
	{
		FVessel Vessel;
		Vessel.Center = FVector(0., 0., 14.02);
		Vessel.HalfExtent = FVector2D(145., 123.7);
		Vessel.Opening = EOpening::Hexagon;
		Vessel.DepthCm = 13.46f;
		Vessel.bLowReflection = true;
		Vessel.Lining = FLinearColor(.08f, .32f, 1.f);
		Vessel.bClear = true;
		return Vessel;
	}
}
