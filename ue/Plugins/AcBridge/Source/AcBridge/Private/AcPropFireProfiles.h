#pragma once

#include "AcAuthoredPropPolicy.h"
#include "AcFireProfiles.h"
#include "Containers/ArrayView.h"
#include "Math/Vector.h"

/**
 * The fire kit's profiles for fires a placed prop or a retail fixture burns on its own, in place of retail's flame
 * (#4423, #4566), and the tables that pick them: AcFire::FindPropFire for an authored-prop role
 * (UAcAuthoredPropComponent::UpdatePropFire), AcFire::FindFlameFixture for a retail fixture's setup
 * (UAcFlameFixtureComponent). docs/fire.md "Putting a family on the kit".
 */
namespace AcFire
{
	/**
	 * The tiki torch (setup 0x020009A3, batch 18, #4423): retail's blue magical flame (0x060038E9) out of
	 * the remastered iron bowl between its three bamboo posts. The bowl is about 30 cm across, its floor
	 * 208 cm up at the centre and its rim at 228; it holds no fuel, so the flame burns clean out of the empty
	 * bowl, standing about half a metre over the rim as retail's tall sprite did. Burned Tinted in the
	 * torch's own light's colour (FindPropFire).
	 */
	inline const FProfile& TikiTorch()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 212);
			Result.Footprint = FVector2D(22, 22);
			Result.FlameHeight = 70;
			Result.Seed = 83;
			Result.Tongues = {{FVector(0, 0, 0), 24, 0.f}, {FVector(-5, 4, -1), 18, .41f}, {FVector(5, -4, -1), 18, .73f}};
			Result.TongueRise = 6;
			Result.TongueAspect = 3.f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 16;
			Result.EmberSize = .8f;
			Result.EmberBrightness = 1.3f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 90;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The Tumerok torch (setup 0x02000AB9, batch 18, #4423): an ordinary flame on the charred bundle in its
	 * woven basket, the post's head about 34 cm off the setup origin. The basket's rim is 292 cm up and
	 * about 36 cm across; the bundle stands in it to 309 cm. A pitch torch's fire, broader than the
	 * wall torch's slim one: retail's sprite grew to about a metre.
	 */
	inline const FProfile& TumerokTorch()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(-3.5, 34, 298);
			Result.Footprint = FVector2D(15, 15);
			Result.FlameHeight = 75;
			Result.Seed = 89;
			Result.Tongues = {{FVector(0, 0, 0), 30, 0.f}, {FVector(-4, 3, 2), 22, .51f}};
			Result.TongueRise = 6;
			Result.TongueAspect = 3.f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 18;
			Result.EmberSize = .8f;
			Result.EmberBrightness = 1.2f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 100;
			Result.Smoke = {{FVector(0, 0, 40), 90, 0.f, .3f}};
			Result.SmokeDensity = .8f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * One candle of the lit candelabra (setup 0x02000B8D on the batch 18 candelabra's model, #4423): a wick
	 * flame, the standing candle's teardrop, in the hollow top of a wax pillar about 9 cm across. In the
	 * candle's own frame (CandelabraCandles): its rim's centre.
	 */
	inline const FProfile& CandelabraCandle()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, -1);
			Result.Footprint = FVector2D(3.6, 3.6);
			Result.FlameHeight = 14;
			Result.Seed = 97;
			Result.FlameHeat = 1.2f;
			return Result;
		}();
		return Profile;
	}

	/** The candelabra's three candles in its own frame (cm): each one's rim at its centre, as retail's three
	 *  emitters stand (the middle one tallest, the -X one shortest). */
	inline const FVector CandelabraCandles[] = {FVector(0.1, -38.3, 98.6), FVector(25.2, -38.8, 94.9), FVector(-25.3, -38.5, 88.7)};

	/**
	 * The mossy stone fire block (setups 0x020011F8-0x020011FB, models 0x01003569 and 0x0100356A, about 1,900
	 * placements, 984 of them in dungeon 0x00CB; #4566): a block about 35 x 46 cm whose spiked rim tops out 27.5 cm
	 * over its origin, burning retail's blue magical flame (0x060038E9) out of it. The retail model stays; the kit
	 * burns Tinted in the block's own light's colour (UAcFlameFixtureComponent). In the setup's frame (cm).
	 */
	inline const FProfile& FlameBlock()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 26);
			Result.Footprint = FVector2D(20, 24);
			Result.FlameHeight = 55;
			Result.Seed = 101;
			Result.Tongues = {{FVector(0, 0, 0), 20, 0.f}, {FVector(-4, 5, -1), 15, .47f}};
			Result.TongueRise = 5;
			Result.TongueAspect = 3.f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 10;
			Result.EmberSize = .7f;
			Result.EmberBrightness = 1.2f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 70;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The wax pillar candle (setups 0x02000DB4-0x02000DBA, model 0x01002B7D, about 1,300 placements; #4566): a
	 * pillar about 17 cm across hanging 74 cm below its origin, its top 4 cm over it. A wick flame, the standing
	 * candle's teardrop, sized to the wide pillar: retail's flame stood about half the pillar wide and a little taller
	 * than it is wide (reviewed live 2026-11-21: a standing candle's 4 x 16 cm read as a spark on it). In the setup's
	 * frame (cm).
	 */
	inline const FProfile& PillarCandle()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 3.5);
			Result.Footprint = FVector2D(7, 7);
			Result.FlameHeight = 24;
			Result.Seed = 103;
			Result.FlameHeat = 1.2f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The square coal pit (setups 0x020017CA-0x020017CC and the unlit 0x020017CF, model 0x01004115, about 245
	 * placements in dungeons 0x00EA and 0x00D7; #4566): an iron-rimmed pit a metre square bracketed out of a wall corner
	 * at chest height, its coals 14 cm over the origin and its rim 30. The built-in octagonal pit's long, low burn at half
	 * its size, rising off the coals inside the rim (from the rim, its tongues floated over the bed: reviewed live with
	 * the remaster, #4687). In the setup's frame (cm): the retail model's (UAcFlameFixtureComponent) and the remastered
	 * pit's (FindPropFire) alike, which share retail's box and coal height.
	 */
	inline const FProfile& SquareCoalPit()
	{
		static const FProfile Profile = []
		{
			FProfile Result = Scaled(CoalPit(), .5f);
			Result.Base = FVector(0, 0, 14);
			Result.Seed = 107;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The kit's fire on a retail fixture that keeps its retail model and burns its own flame program
	 * (UAcFlameFixtureComponent, #4566): its profile, Base in the setup's frame, and whether it burns magical (in
	 * its own light's colour, clean). Null Profile: none.
	 */
	/**
	 * The magma ball (setup 0x02001659, 5 placements, #4566): a 20 cm ball of cooling lava burning a corrupted magical
	 * fire from its top. Burned in CorruptedFireTint. In the setup's frame (cm).
	 */
	inline const FProfile& MagmaBallFire()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			// Reviewed live 2026-11-21: a 45 cm flame read too small over the ball; about twice that.
			Result.Base = FVector(0, 0, 17);
			Result.Footprint = FVector2D(24, 24);
			Result.FlameHeight = 90;
			Result.Seed = 131;
			Result.Tongues = {{FVector(0, 0, 0), 28, 0.f}, {FVector(-4, 3, -1), 20, .47f}};
			Result.TongueRise = 4;
			Result.TongueAspect = 3.f;
			Result.TonguePlayback = .5f;
			Result.FlameHeat = .8f;
			Result.EmberCount = 24;
			Result.EmberSize = .8f;
			Result.EmberBrightness = 1.2f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 130;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The fire altar (setup 0x020010E2, 4 placements, #4566): a dais 5 m across and 1.2 m high whose retail flames rise
	 * from its centre, from 0.6 to 1.2 m up, the largest growing to 5x scale. A corrupted magical fire about 1.2 m across
	 * roaring 2 m over the dais. Burned in CorruptedFireTint. In the setup's frame (cm).
	 */
	inline const FProfile& FireAltar()
	{
		static const FProfile Profile = []
		{
			FProfile Result = BurningObject(FVector2D(120, 120));
			Result.Base = FVector(0, 0, 110);
			Result.FlameHeight = 200;
			Result.Seed = 137;
			// A cooler core, or the flame's white heart reads orange through any tint (reviewed live 2026-11-21).
			Result.FlameHeat = .8f;
			Result.EmberHeightCm = 280;
			return Result;
		}();
		return Profile;
	}

	/** A corrupted magical fire's colour (the magma ball, the fire altar): a deep, bloody red. */
	inline const FLinearColor CorruptedFireTint(1.f, .02f, .02f);

	struct FFlameFixture
	{
		const FProfile* Profile = nullptr;
		bool bMagical = false;
		/** A fixed magic colour (A > 0), where the fixture has no light of its own to take one from. */
		FLinearColor Tint{FLinearColor::Transparent};
	};

	inline FFlameFixture FindFlameFixture(uint32 SetupId)
	{
		switch (SetupId)
		{
		case 0x020011F8: case 0x020011F9: case 0x020011FA: case 0x020011FB: return {&FlameBlock(), true};
		case 0x02000DB4: case 0x02000DB5: case 0x02000DB6: case 0x02000DB7: case 0x02000DB8: case 0x02000DB9: case 0x02000DBA:
			return {&PillarCandle(), false};
		case 0x020017CA: case 0x020017CB: case 0x020017CC: case 0x020017CF: return {&SquareCoalPit(), false};
		case 0x02001659: return {&MagmaBallFire(), false, CorruptedFireTint};
		case 0x020010E2: return {&FireAltar(), false, CorruptedFireTint};
		default: return {};
		}
	}

	/**
	 * The wood stove's fire (setup 0x02001766, batch 19, #4586): a low wood fire on the coal bed of the remastered
	 * stove's firebox, seen through the barred window low on its front (+Y). The drum is about 60 cm across inside,
	 * its bed heaped 44-50 cm up and the window open from 52 to 74 cm, so the fire burns toward the window and stays
	 * under the drum's top plate. No smoke: the stove is closed. In the stove's frame (cm).
	 */
	inline const FProfile& IronStove()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 8, 47);
			Result.Footprint = FVector2D(30, 20);
			Result.FlameHeight = 28;
			Result.Seed = 139;
			Result.Tongues = {{FVector(0, 0, 0), 16, 0.f}, {FVector(-7, -3, -1), 12, .43f}, {FVector(7, -2, -1), 12, .79f}};
			Result.TongueRise = 3;
			Result.TongueAspect = 2.5f;
			Result.TonguePlayback = .5f;
			Result.EmberCount = 8;
			Result.EmberSize = .6f;
			Result.EmberBrightness = 1.f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 25;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The light a lit prop with no native light of its own casts (FPropFire::OwnLight): one per placement, flickering
	 * with the fire and pulsing its flames. In the kit's frame (cm).
	 */
	struct FPropFireLight
	{
		FVector Location{FVector::ZeroVector};
		FLinearColor Colour{FLinearColor::White};
		float Lumens = 0.f;
		float RadiusCm = 0.f;
	};

	/** The wood stove's firelight (#4586): retail gives the stove no light at all, so the room it heats stayed dark beside
	 *  its fire. It burns inside the firebox, so the drum and the window's bars cast its shadows and only the window lets
	 *  it out: high under the lid and toward the back, so the window throws it down onto the floor about 1-2 m in front
	 *  (level with the window, the sill cut off everything bound for the floor); bright, since the window is a small
	 *  share of its sphere (reviewed live 2026-11-22). */
	inline const FPropFireLight IronStoveLight{FVector(0, -8, 95), FLinearColor(1.f, .3f, .07f), 30000.f, 800.f};

	/**
	 * A wick flame on a thick wax pillar about 17 cm across (batch 19, #4586): the festival light's four candles and
	 * the lever candle on its wall bracket. Retail burns its ordinary torch flame (0x0600394F) on each, warm whatever
	 * the wax's colour (seen live at Glenden Wood). The wax pillar candle's flame, in the candle's own frame: its rim's
	 * centre.
	 */
	inline const FProfile& LargeCandle()
	{
		static const FProfile Profile = []
		{
			FProfile Result = PillarCandle();
			Result.Base = FVector(0, 0, -1);
			Result.Seed = 149;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The dungeon coal pedestal's fire (setups 0x02000242, 0x02000229, 0x02000273, #4561): a low fire over the bed of
	 * coals in its square bowl, about 80 cm across inside, the coals about 12 cm over the setup's origin. Retail draws
	 * only the coals and a smoke sprite; the coal braziers' low fire reads it as alight, its own smoke in place of the
	 * sprite. In the seat's frame (CoalPedestalBed): the coals' surface.
	 */
	inline const FProfile& CoalPedestal()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 12);
			Result.Footprint = FVector2D(52, 52);
			Result.FlameHeight = 30;
			Result.Seed = 157;
			Result.Tongues = {{FVector(0, 0, 0), 24, 0.f}, {FVector(-11, 8, -2), 20, .43f}, {FVector(10, -8, -2), 20, .77f}};
			Result.TongueRise = 3;
			Result.TongueAspect = 1.8f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.3f;
			Result.EmberCount = 14;
			Result.EmberSize = 1.f;
			Result.EmberBrightness = 1.4f;
			Result.EmberShare = .95f;
			Result.EmberRise = .7f;
			Result.EmberHeightCm = 70;
			Result.Smoke = {{FVector(0, 0, 25), 55, 0.f, .35f}};
			Result.SmokeDensity = .6f;
			return Result;
		}();
		return Profile;
	}

	/** The middle of the coal pedestal's bowl in its own frame (cm): the square less its clipped front corner. */
	inline const FVector CoalPedestalBed[] = {FVector(-4, -4, 0)};

	/** The festival light's four candles in its own frame (cm): each rim's centre on the fitted candle (blue on the
	 *  lowest branch, green, orange at the back, the white one on top of the stem), as retail's four emitters stand. */
	inline const FVector CandleTreeCandles[] = {
		FVector(-44.2, .8, 168.7), FVector(37.3, 17, 201), FVector(-.9, -33.4, 252.4), FVector(-2.2, 1.2, 302)};

	/** The lever candle's rim on its wall bracket, 26 cm out from the wall (cm). */
	inline const FVector BracketCandleWick[] = {FVector(0, -26.5, 57.5)};

	/**
	 * The brass oil lamp (setup 0x0200010B, about 90 placements): retail draws no flame on it, only a flat white light. A
	 * small wick flame at the end of its long spout reads it as lit; the candelabra's flame, a little shorter, with a wisp
 * of oily smoke.
	 */
	inline const FProfile& OilLampFlame()
	{
		static const FProfile Profile = []
		{
			FProfile Result = CandelabraCandle();
			Result.Base = FVector(0, 0, -.5);
			Result.FlameHeight = 11;
			Result.Seed = 163;
			// Burning oil smokes a little: a thin, faint wisp off the flame that thins out within a metre.
			Result.Smoke = {{FVector(0, 0, 12), 24, 0.f, .5f}};
			Result.SmokeDensity = .4f;
			Result.SmokeHeightCm = 110;
			return Result;
		}();
		return Profile;
	}

	/** The oil lamp's wick in the mouth of its spout, set back from the lip (reviewed live), in its own frame (cm). */
	inline const FVector OilLampWick[] = {FVector(.8, -33.5, 26.)};

	/**
	 * The gilded wall sconce of the Westwatch house (setup 0x02001238, batch 19, #4586): retail's blue magical flame
	 * (0x060038E9) out of the coals in its silver bowl, about 20 cm across with its coals 19 cm over the origin and
	 * its petals rising to 28. A small flame standing about 30 cm over the coals, burned Tinted in the sconce's own
	 * cyan light (FindPropFire). In the sconce's frame (cm).
	 */
	inline const FProfile& GildedSconce()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(1, 0, 19);
			Result.Footprint = FVector2D(12, 12);
			Result.FlameHeight = 32;
			Result.Seed = 151;
			Result.Tongues = {{FVector(0, 0, 0), 12, 0.f}, {FVector(-2, 2, -1), 9, .52f}};
			Result.TongueRise = 3;
			Result.TongueAspect = 3.f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 8;
			Result.EmberSize = .6f;
			Result.EmberBrightness = 1.2f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 50;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The kit's fire a placed prop burns on its own (UAcAuthoredPropComponent::UpdatePropFire, #4423): its
	 * profile, the seats it stands at in the kit's frame (cm; Profile.Base is in a seat's frame), and whether
	 * it burns in its native light's colour, clean (a magic flame). It burns while the native light does, and
	 * retail's own flame, where the prop has one, gives way to it meanwhile. A prop with no native light at all (the
	 * wood stove, whose retail fire is its program alone) names OwnLight instead: it burns whenever Effects are
	 * Remastered and casts that light. Null Profile: none.
	 */
	struct FPropFire
	{
		const FProfile* Profile = nullptr;
		TConstArrayView<FVector> Seats;
		bool bMagical = false;
		const FPropFireLight* OwnLight = nullptr;
		/** Burns whenever Effects are Remastered, its native light lit or not, as retail's flame program does. */
		bool bBurnsUnlit = false;
	};

	inline FPropFire FindPropFire(AcAuthoredProp::ERole Role)
	{
		static const FVector Centre[] = {FVector::ZeroVector};
		switch (Role)
		{
		// Retail draws no flame on the coal braziers, only the coals' glow (#3668); PartMount carries the tall twin's 1.37x.
		case AcAuthoredProp::ERole::CoalBrazier:
		case AcAuthoredProp::ERole::TallBrazier: return {&CoalBrazier(), CoalBrazierBowls, false};
		case AcAuthoredProp::ERole::TikiTorch: return {&TikiTorch(), Centre, true};
		case AcAuthoredProp::ERole::TumerokTorch: return {&TumerokTorch(), Centre, false};
		// Only the lit twin (0x02000B8D) has a light: the unlit candelabra (0x02000105) never burns.
		case AcAuthoredProp::ERole::Candelabra: return {&CandelabraCandle(), CandelabraCandles, false};
		// The stove has no light: retail's fire is its flame program alone, which always burns.
		case AcAuthoredProp::ERole::IronStove: return {&IronStove(), Centre, false, &IronStoveLight};
		case AcAuthoredProp::ERole::CandleTree: return {&LargeCandle(), CandleTreeCandles, false};
		case AcAuthoredProp::ERole::BlueWallTorch: return {&GildedSconce(), Centre, true};
		// The server's hidden-lever candles (wcid 14468) never light their light; retail burns their flame anyway.
		case AcAuthoredProp::ERole::BracketCandle: return {&LargeCandle(), BracketCandleWick, false, nullptr, true};
		// Every coal pedestal burns low over its coals while its light does; the game's fire set in one gives way to it
		// (AcAuthoredProp::FireHostReachCm).
		case AcAuthoredProp::ERole::CoalPedestal: return {&CoalPedestal(), CoalPedestalBed, false};
		// The square coal pit burns its own flame as the retail model did (UAcFlameFixtureComponent, which keeps it under
		// Classic art). Retail's flame program burns whether a light is on or not; the unlit 0x020017CF has none.
		case AcAuthoredProp::ERole::SquareCoalPit: return {&SquareCoalPit(), Centre, false, nullptr, true};
		case AcAuthoredProp::ERole::OilLamp: return {&OilLampFlame(), OilLampWick, false};
		default: return {};
		}
	}
}
