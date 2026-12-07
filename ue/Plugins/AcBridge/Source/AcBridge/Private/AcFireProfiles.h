#pragma once

#include "AcAuthoredPropPolicy.h"
#include "AcFixtureLight.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

/**
 * The fire kit's per-family parameters (GH #3558; docs/fire.md). A family is only
 * numbers: where its fuel is, how big its fire is, and how much ember, smoke and
 * crackle it sheds. UAcFireComponent draws any profile with the same shared assets.
 * Values were tuned live in game; the reviewed ones carry the review note.
 */
namespace AcFire
{
	/** A simulated tongue card rising out of the volume (cm from the fuel base, in the fixture frame). */
	struct FTongueCard
	{
		FVector Offset{FVector::ZeroVector};
		float Width = 0.f;
		float Phase = 0.f;
	};

	/** A smoke column card standing above the flame; it runs up to the ceiling. */
	struct FSmokeCard
	{
		FVector Offset{FVector::ZeroVector};
		float Width = 0.f;
		float Phase = 0.f;
		float Speed = 0.f;
	};

	struct FProfile
	{
		/** The fuel's centre in the fixture's own frame (cm): where the fire stands. */
		FVector Base{FVector::ZeroVector};
		/** Fuel footprint across x and y and the mean flame height (cm). */
		FVector2D Footprint{FVector2D::ZeroVector};
		float FlameHeight = 0.f;
		float Seed = 0.f;
		TArray<FTongueCard> Tongues;
		/** How far the tongue cards stand above the fuel, and how much of their base fades in. */
		float TongueRise = 0.f;
		float TongueBaseFade = .3f;
		/** A tongue card's height over its width (the simulation's cell is 2). */
		float TongueAspect = 2.f;
		/** The simulation's playback against its Froude rate: below 1 a small flame burns calmer. */
		float TonguePlayback = 1.f;
		/** Above 1 the flame burns hotter: a whiter core, the edges barely changed. */
		float FlameHeat = 1.f;
		int32 EmberCount = 0;
		float EmberSize = 0.f;
		float EmberBrightness = 0.f;
		float EmberShare = 1.f;
		float EmberRise = 1.6f;
		/** How high (cm above the fuel) embers and sparks live at most; 0: up to the ceiling. */
		float EmberHeightCm = 0.f;
		int32 PopCount = 0;
		float PopSize = 0.f;
		float PopBrightness = 0.f;
		float PopPeriodSeconds = 0.f;
		float PopChance = 0.f;
		TArray<FSmokeCard> Smoke;
		float SmokeDensity = .7f;
		/** Maximum plume height above the fuel for a small open fire; 0 uses the ceiling. */
		float SmokeHeightCm = 0.f;
		/** Diameter (cm) of the smoke pooled under a ceiling; 0 for none. */
		float HazeDiameter = 0.f;
		float HazeDensity = 1.f;
		/** A flame behind glass (a lantern's) stays upright in the wind (#3913). */
		bool bFlameInGlass = false;
		/** A magic fire's colour (#3855): the flame and embers take Tint's hue by its alpha (0, warm fire). */
		FLinearColor Tint{1.f, 1.f, 1.f, 0.f};
	};

	/** The Academy stone brazier (setup 0x02000285, and the dungeon pedestal brazier 0x02000625 on the same model): a log fire about a metre across. */
	inline const FProfile& StoneBrazier()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(-7, -11, 212);
			Result.Footprint = FVector2D(100, 86);
			Result.FlameHeight = 110;
			Result.Seed = 2;
			Result.Tongues = {{FVector(0, 0, 0), 96, 0.f}, {FVector(-24, 12, -4), 80, .37f}, {FVector(22, -12, -4), 84, .71f}};
			Result.TongueRise = 16;
			// Reviewed 2026-10-26: the first stream was too eye-catching. Rise 1.6 -> 1.2 slows
			// embers 25 percent (and lengthens their life by 4/3); share .93 then births 30
			// percent fewer per second.
			Result.EmberCount = 150;
			Result.EmberSize = 3.2f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.2f;
			// Reviewed 2026-10-26: a pop every 8.8 s, three in four of them firing.
			Result.PopCount = 28;
			Result.PopSize = 3.6f;
			Result.PopBrightness = 4.5f;
			Result.PopPeriodSeconds = 8.8f;
			Result.PopChance = .75f;
			Result.Smoke = {{FVector(0, 0, 45), 120, 0.f, .6f}, {FVector(-14, 10, 55), 95, .47f, .7f}};
			Result.SmokeDensity = .7f;
			Result.HazeDiameter = 340;
			Result.HazeDensity = 1;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The frontier forts' iron brazier (setup 0x0200034C): a coal basket about 90 cm square
	 * on a 1.6 m stand, under a low tower roof.
	 */
	inline const FProfile& FortBrazier()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			// Reviewed 2026-10-27: the first pass (the stone brazier's look, 85 cm tall) lacked the
			// old flame's "super hot core", sat small in the large basket and, paradoxically, reached
			// too high under the roof. The fire now fills the coal bed, burns low and white-hot, and
			// its embers live longer by rising slower, dying 110 cm up rather than at the roof.
			Result.Base = FVector(-1, 49, 170);
			Result.Footprint = FVector2D(92, 90);
			Result.FlameHeight = 60;
			Result.Seed = 5;
			Result.Tongues = {{FVector(0, 0, 0), 72, 0.f}, {FVector(-20, 10, -3), 72, .37f}, {FVector(18, -10, -3), 72, .71f}};
			Result.TongueRise = 12;
			Result.TongueAspect = 96.f / 72.f;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 120;
			Result.EmberSize = 3.f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = .75f;
			Result.EmberHeightCm = 110;
			Result.PopCount = 20;
			Result.PopSize = 3.2f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 10.f;
			Result.PopChance = .6f;
			Result.Smoke = {{FVector(0, 0, 40), 100, 0.f, .6f}};
			Result.SmokeDensity = .7f;
			Result.HazeDiameter = 300;
			Result.HazeDensity = 1;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The Sanctuary pillar-top guardian's continuous beacon (0200039C), on its stepped front
	 * ledge. This is in the native setup frame; the stone mesh alone has a half-size visual fit.
	 */
	inline const FProfile& PillarGuardian()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 44.4, 200.4);
			Result.Footprint = FVector2D(28, 18);
			Result.FlameHeight = 40;
			Result.Seed = 73;
			Result.Tongues = {{FVector(0, 0, 0), 26, 0.f}, {FVector(4, 1, -1), 18, .47f}};
			Result.TongueRise = 2;
			Result.TongueAspect = 2.4f;
			Result.TonguePlayback = .7f;
			Result.FlameHeat = 1.4f;
			Result.EmberCount = 12;
			Result.EmberSize = 1.f;
			Result.EmberBrightness = 1.7f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 70;
			Result.Smoke = {{FVector(0, 0, 25), 40, 0.f, .6f}};
			Result.SmokeDensity = .12f;
			Result.SmokeHeightCm = 180;
			return Result;
		}();
		return Profile;
	}

	/**
	 * A dungeon pillar's fire (#3668): the game's fire on a square stone column top about a metre
	 * across (setups 0x02000415, 0x02000413, 0x02000AB0), often half a metre under the ceiling. Retail's
	 * fire covered the whole top, nearly over its edges: a low, wide, hot fire across it, like the fort
	 * brazier's, its flames licking up to the ceiling and its embers dying before it. Its frame is the
	 * top's centre, on the top.
	 */
	/**
	 * The meeting halls' pillar fires (retail's flat fire 0x020005AE on the 0x02000415 pillars either side of the
	 * door, #3668): a tall beacon, as retail's metre-high flame read, not the low dungeon column fire. It stands
	 * across the pillar's top in the fixture's frame (PillarTop's), under a hall's high ceiling.
	 */
	inline const FProfile& HallPillarTop()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 6);
			Result.Footprint = FVector2D(88, 84);
			Result.FlameHeight = 220;
			Result.Seed = 43;
			Result.Tongues = {{FVector(0, 0, 0), 84, 0.f}, {FVector(-22, 12, -2), 70, .37f}, {FVector(21, -12, -2), 70, .71f},
				{FVector(-8, -22, -3), 62, .19f}, {FVector(9, 22, -3), 62, .53f}};
			Result.TongueRise = 30;
			Result.TongueAspect = 2.6f;
			Result.TonguePlayback = .7f;
			// Hot: retail's flame read as a bright ball with a halo round it, which the bloom gives back.
			Result.FlameHeat = 3.f;
			Result.EmberCount = 110;
			Result.EmberSize = 2.8f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 180;
			Result.PopCount = 14;
			Result.PopSize = 3.2f;
			Result.PopBrightness = 4.2f;
			Result.PopPeriodSeconds = 9.f;
			Result.PopChance = .65f;
			Result.Smoke = {{FVector(0, 0, 60), 90, 0.f, .6f}};
			Result.SmokeDensity = .45f;
			Result.HazeDiameter = 320;
			Result.HazeDensity = .8f;
			return Result;
		}();
		return Profile;
	}

	inline const FProfile& PillarTop()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			// Reviewed live 2026-11-10: 42 cm of flame hid behind a bowl's lip from the floor, and a fire
			// 90 cm across sat small in the middle of the top, where retail's covered it edge to edge.
			Result.Base = FVector(0, 0, 6);
			Result.Footprint = FVector2D(100, 96);
			Result.FlameHeight = 68;
			Result.Seed = 31;
			Result.Tongues = {{FVector(0, 0, 0), 60, 0.f}, {FVector(-30, 16, -2), 54, .37f}, {FVector(29, -16, -2), 54, .71f},
				{FVector(-14, -30, -3), 50, .19f}, {FVector(15, 31, -3), 50, .53f}};
			Result.TongueRise = 10;
			Result.TongueAspect = 1.6f;
			Result.TonguePlayback = .7f;
			Result.FlameHeat = 1.7f;
			Result.EmberCount = 80;
			Result.EmberSize = 2.6f;
			Result.EmberBrightness = 2.4f;
			Result.EmberShare = .93f;
			Result.EmberRise = .75f;
			Result.EmberHeightCm = 50;
			Result.PopCount = 12;
			Result.PopSize = 3.f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 10.f;
			Result.PopChance = .6f;
			Result.Smoke = {{FVector(0, 0, 30), 90, 0.f, .6f}};
			Result.SmokeDensity = .5f;
			Result.HazeDiameter = 280;
			Result.HazeDensity = 1;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The tall column's flared round bowl (setup 0x020003C7, its rim 1.3 x 1.15 m at 5.55 m, #3668):
	 * the square top's fire spread across the wider bowl, to just inside its rim.
	 */
	inline const FProfile& ColumnBowl()
	{
		static const FProfile Profile = []
		{
			FProfile Result = PillarTop();
			Result.Footprint = FVector2D(124, 108);
			Result.Seed = 37;
			Result.Tongues = {{FVector(0, 0, 0), 62, 0.f}, {FVector(-38, 18, -2), 56, .37f}, {FVector(37, -18, -2), 56, .71f},
				{FVector(-18, -34, -3), 52, .19f}, {FVector(19, 35, -3), 52, .53f}};
			Result.EmberCount = 100;
			Result.PopCount = 14;
			Result.HazeDiameter = 320;
			return Result;
		}();
		return Profile;
	}

	/** The dungeon small brazier (02000624): a small steady fire in its 48 cm bowl. */
	inline const FProfile& SmallBrazier()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 41);
			Result.Footprint = FVector2D(34, 32);
			Result.FlameHeight = 38;
			Result.Seed = 67;
			Result.Tongues = {{FVector(-4, -2, 0), 26, 0.f}, {FVector(5, 3, -1), 22, .47f}};
			Result.TongueRise = 3;
			Result.TonguePlayback = .7f;
			Result.FlameHeat = 1.4f;
			Result.TongueAspect = 2.2f;
			Result.EmberCount = 18;
			Result.EmberSize = 2.f;
			Result.EmberBrightness = 2.4f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 70;
			Result.PopCount = 3;
			Result.PopSize = 2.6f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 10.f;
			Result.PopChance = .5f;
			Result.Smoke = {{FVector(0, 0, 25), 36, 0.f, .6f}};
			Result.SmokeDensity = .3f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The game's fire set in a smoking stone pedestal's bowl (setups 0x02000229, 0x02000242, 0x02000273, model
	 * 0x010009BF, #3668): a bowl about 65 cm across and 16 cm deep, its rim at the setup's origin
	 * plus 30 cm. A small fire on its coals, the small brazier's character. Its frame is the rim's
	 * centre.
	 */
	inline const FProfile& PedestalBowl()
	{
		static const FProfile Profile = []
		{
			// Reviewed live 2026-11-10: the small brazier's size read as one candle flame in the bowl.
			FProfile Result = SmallBrazier();
			Result.Base = FVector(0, 0, 0);
			Result.Footprint = FVector2D(58, 56);
			Result.FlameHeight = 62;
			Result.Seed = 59;
			Result.Tongues = {{FVector(-8, -4, 0), 40, 0.f}, {FVector(9, 5, -1), 36, .47f}, {FVector(0, -9, 1), 32, .79f}};
			Result.TongueRise = 5;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 30;
			Result.EmberHeightCm = 110;
			Result.Smoke = {{FVector(0, 0, 40), 50, 0.f, .6f}};
			Result.SmokeDensity = .35f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The pedestal brazier (setup 0x02001025, #3727): a fire in the dish on a stone pedestal, its rim
	 * 111 cm up and about 80 cm across, in the brazier's own frame. Retail's flames rose to 1.8 m.
	 */
	inline const FProfile& PedestalBrazier()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 106);
			Result.Footprint = FVector2D(54, 50);
			Result.FlameHeight = 55;
			Result.Seed = 41;
			Result.Tongues = {{FVector(-8, -4, 0), 34, 0.f}, {FVector(9, 5, -1), 30, .41f}, {FVector(1, -9, 1), 26, .77f}};
			Result.TongueRise = 4;
			Result.TonguePlayback = .8f;
			Result.FlameHeat = 1.4f;
			Result.TongueAspect = 2.2f;
			Result.EmberCount = 24;
			Result.EmberSize = 2.2f;
			Result.EmberBrightness = 2.4f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.2f;
			Result.EmberHeightCm = 110;
			Result.PopCount = 3;
			Result.PopSize = 2.8f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 9.f;
			Result.PopChance = .5f;
			Result.Smoke = {{FVector(0, 0, 40), 50, 0.f, .6f}};
			Result.SmokeDensity = .35f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * Where every cup sconce's light burns while the kit's fire does, in the setup's frame: in the
	 * flame (CupSconce's Base, a little over half way up). Retail's light stood straight over the
	 * mount, a centimetre or so off the wall's face, so the wall barely took its light; its size is
	 * the flame's, so it cannot reach through the wall into the room behind (#4297).
	 */
	inline const FVector CupSconceLightCm(0., 7., 50.);
	inline constexpr float CupSconceLightSourceCm = 12.f;

	/**
	 * The dungeon cup sconce (model 0x010009B3, #3727): a small fire low in the stone-and-iron cup's
	 * bowl (its rim about 33 x 43 cm inside, its top 36.9 cm up), in the setup's own frame. Retail's
	 * flame stood at 40 cm, just over the rim.
	 */
	inline const FProfile& CupSconce()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 7, 31);
			Result.Footprint = FVector2D(24, 30);
			Result.FlameHeight = 30;
			Result.Seed = 23;
			Result.Tongues = {{FVector(-3, -2, 0), 20, 0.f}, {FVector(4, 3, -1), 17, .53f}};
			Result.TongueRise = 4;
			Result.TonguePlayback = .65f;
			Result.FlameHeat = 1.4f;
			Result.TongueAspect = 2.3f;
			Result.EmberCount = 12;
			Result.EmberSize = 1.6f;
			Result.EmberBrightness = 2.2f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 60;
			Result.PopCount = 2;
			Result.PopSize = 2.2f;
			Result.PopBrightness = 3.5f;
			Result.PopPeriodSeconds = 12.f;
			Result.PopChance = .4f;
			Result.Smoke = {{FVector(0, 0, 24), 30, 0.f, .6f}};
			Result.SmokeDensity = .3f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The Gharundim smith furnace (setup 0x0200033C), lit where the game places its fire
	 * (0x02000485) in its mouth: a fire across its coal bed (about 2.7 x 2.7 m, its top 0.85-1.1 m
	 * up), burning toward the back and sides of the dome as a working forge does. In the furnace's
	 * own frame (cm); its mouth faces +Y. Drawn up the flue: no smoke or haze.
	 */
	inline const FProfile& FurnaceMouth()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			// Reviewed 2026-10-29: the first pass (46 cm at the emitter, in the mouth) was "far too
			// small" and up front; the second's lone side cards, standing past the fire's body,
			// "look a bit odd by themselves". The cards now overlap in one arc round the back.
			Result.Base = FVector(0, 15, 100);
			Result.Footprint = FVector2D(200, 160);
			Result.FlameHeight = 100;
			Result.Seed = 23;
			Result.Tongues = {{FVector(-68, -22, 0), 58, 0.f}, {FVector(-44, -46, -2), 58, .53f},
				{FVector(-15, -58, -3), 58, .29f}, {FVector(15, -58, -3), 58, .81f}, {FVector(44, -46, -2), 58, .13f},
				{FVector(68, -22, 0), 58, .67f}};
			Result.TongueRise = 10;
			Result.TongueAspect = 2.f;
			Result.TonguePlayback = .6f;
			Result.FlameHeat = 1.8f;
			Result.EmberCount = 120;
			Result.EmberSize = 2.8f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = .75f;
			Result.EmberHeightCm = 150;
			Result.PopCount = 18;
			Result.PopSize = 3.2f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 10.f;
			Result.PopChance = .6f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The Sho forge (Gfx 0x010009CD), lit where the game places its fire: a fire across its own
	 * remastered coal bed (about 1.9 x 1.6 m, its top 1.1 m up), toward the back and sides. In the
	 * forge's own frame (cm); its open side faces -X. Its hood carries the smoke away: one thin
	 * column and no haze.
	 */
	inline const FProfile& ShoForge()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(-15, 0, 108);
			Result.Footprint = FVector2D(170, 140);
			Result.FlameHeight = 80;
			Result.Seed = 29;
			Result.Tongues = {{FVector(35, -45, 0), 48, 0.f}, {FVector(50, 0, -2), 48, .53f}, {FVector(35, 45, -1), 48, .29f},
				{FVector(-15, -55, -2), 44, .81f}, {FVector(-15, 55, -2), 44, .13f}};
			Result.TongueRise = 8;
			Result.TongueAspect = 2.f;
			Result.TonguePlayback = .6f;
			Result.FlameHeat = 1.8f;
			Result.EmberCount = 90;
			Result.EmberSize = 2.6f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = .75f;
			Result.EmberHeightCm = 120;
			Result.PopCount = 14;
			Result.PopSize = 3.f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 11.f;
			Result.PopChance = .6f;
			Result.Smoke = {{FVector(0, 0, 35), 70, 0.f, .6f}};
			Result.SmokeDensity = .5f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The stone fire ring (setup 0x02000354), lit where the game places its fire over its centre:
	 * a fire about 60 cm across over the ring's heap of charred logs and coals, in the ring's own
	 * frame (cm, ground at 0). Often under a tripod and pot; indoors its smoke pools a little.
	 */
	inline const FProfile& FireRing()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 12);
			Result.Footprint = FVector2D(62, 62);
			Result.FlameHeight = 70;
			Result.Seed = 37;
			Result.Tongues = {{FVector(-14, -6, 0), 46, 0.f}, {FVector(12, -8, -2), 46, .53f}, {FVector(0, 13, -1), 46, .29f}};
			Result.TongueRise = 10;
			Result.TongueAspect = 2.f;
			Result.TonguePlayback = .6f;
			Result.FlameHeat = 1.6f;
			Result.EmberCount = 90;
			Result.EmberSize = 2.6f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 130;
			Result.PopCount = 14;
			Result.PopSize = 3.f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 9.f;
			Result.PopChance = .65f;
			Result.Smoke = {{FVector(0, 0, 40), 90, 0.f, .6f}};
			Result.SmokeDensity = .6f;
			Result.HazeDiameter = 260;
			Result.HazeDensity = .8f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The fire ring's fire under a cooking kettle (setup 0x02000345 over the ring): the same fire
	 * kept lower. The flame volume's box (1.55 times the flame height) stays under the kettle's
	 * point, 70 cm up; inside it, the volume's glow would wash the kettle out. The tongue cards
	 * lick up round the kettle's cone, which hides those behind it.
	 */
	inline const FProfile& FireRingUnderPot()
	{
		static const FProfile Profile = []
		{
			FProfile Result = FireRing();
			Result.Footprint = FVector2D(56, 56);
			Result.FlameHeight = 36;
			Result.Tongues = {{FVector(-12, -6, 0), 40, 0.f}, {FVector(11, -7, -2), 40, .53f}, {FVector(0, 12, -1), 40, .29f}};
			Result.TongueRise = 6;
			Result.TongueAspect = 2.2f;
			Result.EmberHeightCm = 40;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The octagonal coal pit built into the cell family 0506 room (cell geometry, still retail):
	 * not a hot fire but a great mass of coals that keeps the room warm for days. Low, slow
	 * tongues lick here and there across most of the pit, embers glow all over it, and a thin
	 * smoke rises; it stands where the game places its fire, at the pit's centre on the coals.
	 */
	inline const FProfile& CoalPit()
	{
		static const FProfile Profile = []
		{
			FProfile Result = FireRing();
			Result.Base = FVector(0, 0, 2);
			Result.Footprint = FVector2D(170, 170);
			Result.FlameHeight = 26;
			Result.Seed = 41;
			Result.Tongues = {{FVector(-48, -20, 0), 28, 0.f}, {FVector(40, -34, -1), 26, .53f},
				{FVector(6, 46, -1), 30, .29f}, {FVector(-10, 2, 1), 24, .71f},
				{FVector(52, 22, 0), 22, .17f}, {FVector(-30, 44, -1), 24, .87f}, {FVector(14, -58, 0), 22, .41f}};
			Result.TongueRise = 2;
			Result.TongueAspect = 1.6f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.1f;
			// A long, low burn: a few dim embers drift slowly just over the coals, and only now and
			// then does one pop. More, brighter or higher read as sparks off a lively fire.
			Result.EmberCount = 50;
			Result.EmberSize = 2.f;
			Result.EmberBrightness = 1.5f;
			Result.EmberRise = .45f;
			Result.EmberHeightCm = 30;
			Result.PopCount = 4;
			Result.PopBrightness = 2.4f;
			Result.PopPeriodSeconds = 14.f;
			Result.PopChance = .3f;
			Result.SmokeDensity = .35f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The cooking stove (setup 0x02000351, #3665): the coal pit's long, low burn in the ring of
	 * coals round a pot of bread set down in them, about 0.9 m across in the stove's own frame
	 * (cm, ground at 0). Short tongues lick up the pot's sides all round it.
	 */
	inline const FProfile& CookingStove()
	{
		static const FProfile Profile = []
		{
			FProfile Result = CoalPit();
			Result.Base = FVector(0, 0, 14);
			Result.Footprint = FVector2D(88, 88);
			Result.FlameHeight = 20;
			Result.Seed = 43;
			Result.Tongues = {{FVector(36, 0, 2), 16, 0.f}, {FVector(22, 29, 3), 15, .53f},
				{FVector(-9, 35, 2), 17, .29f}, {FVector(-32, 17, 3), 15, .71f},
				{FVector(-33, -15, 2), 16, .17f}, {FVector(-8, -35, 3), 15, .87f}, {FVector(24, -27, 2), 17, .41f}};
			Result.TongueRise = 4;
			Result.EmberCount = 36;
			Result.EmberHeightCm = 40;
			Result.Smoke = {{FVector(0, 0, 70), 70, 0.f, .5f}};
			Result.SmokeDensity = .3f;
			Result.HazeDiameter = 200;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The magma pool at the foot of the volcano's 03F2 cave entrance, about 3.5 m across: no fuel,
	 * molten rock. Low, slow tongues lick up here and there over it, a few embers rise off it and
	 * a thin heat haze drifts up; the pool's own glow does the rest. Centred on the pool, its
	 * surface a few centimetres over the floor.
	 */
	inline const FProfile& MagmaPool()
	{
		static const FProfile Profile = []
		{
			FProfile Result = CoalPit();
			Result.Base = FVector(0, 0, 4);
			Result.Footprint = FVector2D(260, 260);
			Result.FlameHeight = 34;
			Result.Seed = 59;
			Result.Tongues = {{FVector(-70, -40, 0), 30, 0.f}, {FVector(60, -60, -1), 28, .53f},
				{FVector(10, 70, -1), 32, .29f}, {FVector(-30, 10, 1), 26, .71f}, {FVector(80, 40, 0), 24, .17f}};
			Result.TongueAspect = 1.8f;
			Result.TonguePlayback = .4f;
			Result.FlameHeat = 1.3f;
			Result.EmberCount = 40;
			Result.EmberHeightCm = 90;
			Result.PopCount = 6;
			Result.SmokeDensity = .25f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * A log stack (setup 0x0200010A) the game sets alight (0x02000485 at its origin): an open log
	 * fire about 90 x 55 cm burning on the stack, in its own frame. Indoors, so its smoke pools
	 * a little under the ceiling.
	 */
	inline const FProfile& LogFire()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 18);
			Result.Footprint = FVector2D(90, 55);
			Result.FlameHeight = 75;
			Result.Seed = 31;
			Result.Tongues = {{FVector(-26, 0, 0), 50, 0.f}, {FVector(0, 6, -3), 54, .41f}, {FVector(26, -4, -2), 50, .77f}};
			Result.TongueRise = 12;
			Result.TongueAspect = 2.f;
			Result.TonguePlayback = .6f;
			Result.FlameHeat = 1.6f;
			Result.EmberCount = 110;
			Result.EmberSize = 2.8f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 140;
			Result.PopCount = 18;
			Result.PopSize = 3.2f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 9.f;
			Result.PopChance = .65f;
			Result.Smoke = {{FVector(0, 0, 45), 100, 0.f, .6f}};
			Result.SmokeDensity = .6f;
			Result.HazeDiameter = 280;
			Result.HazeDensity = .8f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * A fire with no bed (0x02000485 set straight on what burns, #3657) on a floor or a roof, where
	 * nothing the size of furniture holds it (on furniture it burns across it: BurningObject): a
	 * fire about 70 cm across licking up from where the game places it (the profile's origin).
	 * Its smoke rises thin; the burning tent's own haze would gather from all of them.
	 */
	inline const FProfile& BurningWreckage()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Footprint = FVector2D(70, 70);
			Result.FlameHeight = 75;
			Result.Seed = 43;
			Result.Tongues = {{FVector(-12, -5, 0), 46, 0.f}, {FVector(12, 6, -2), 44, .47f}};
			Result.TongueRise = 4;
			Result.TongueAspect = 2.2f;
			Result.TonguePlayback = .6f;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 40;
			Result.EmberSize = 2.4f;
			Result.EmberBrightness = 2.4f;
			Result.EmberShare = .93f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 120;
			Result.PopCount = 6;
			Result.PopSize = 3.f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 10.f;
			Result.PopChance = .5f;
			Result.Smoke = {{FVector(0, 0, 35), 60, 0.f, .6f}};
			Result.SmokeDensity = .35f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * A fire spread across what it burns on (a bench, a table, a crate, an anvil), Footprint (cm) its
	 * top across its own x and y: tongues stand in a loose grid over the whole top, the flames rise
	 * higher over a larger object, and the embers and pops scale with it. Its origin is the top's
	 * centre. A fire the game sets on an object reads as the object burning, not a fire set on it.
	 */
	inline FProfile BurningObject(const FVector2D& Footprint)
	{
		FProfile Result = BurningWreckage();
		Result.Footprint = Footprint;
		const float Across = static_cast<float>(FMath::Min(Footprint.X, Footprint.Y));
		const float Area = static_cast<float>(Footprint.X * Footprint.Y);
		Result.FlameHeight = FMath::Clamp(40.f + Across * .5f, 60.f, 115.f);
		Result.Seed = 47;
		// About one tongue per 45 cm square, in a jittered grid no wider than the top.
		const int32 Columns = FMath::Clamp(FMath::RoundToInt32(Footprint.X / 45.), 1, 5);
		const int32 Rows = FMath::Clamp(FMath::RoundToInt32(Footprint.Y / 45.), 1, 3);
		const float Width = FMath::Clamp(Across * .6f, 30.f, 52.f);
		Result.Tongues.Reset();
		for (int32 Row = 0; Row < Rows; ++Row)
		{
			for (int32 Column = 0; Column < Columns; ++Column)
			{
				const int32 Index = Row * Columns + Column;
				const float Jitter = FMath::Frac(Index * .618f + .31f) - .5f;
				const FVector Offset((Column + .5f) / Columns - .5f, (Row + .5f) / Rows - .5f, -Jitter * 3.f);
				Result.Tongues.Add({FVector(Offset.X * Footprint.X * .8f + Jitter * 8.f, Offset.Y * Footprint.Y * .8f - Jitter * 6.f,
					Offset.Z), Width, FMath::Frac(Index * .53f)});
			}
		}
		Result.TongueRise = 4;
		Result.EmberCount = FMath::Clamp(FMath::RoundToInt32(Area / 60.f), 30, 150);
		Result.EmberHeightCm = Result.FlameHeight * 1.8f;
		Result.PopCount = FMath::Clamp(FMath::RoundToInt32(Area / 600.f), 6, 20);
		Result.Smoke = {{FVector(0, 0, 40), FMath::Clamp(Across * 1.1f, 60.f, 140.f), 0.f, .6f}};
		Result.SmokeDensity = .45f;
		return Result;
	}

	/**
	 * The impassable wall of fire across a dungeon passage (0x020006F9, #4566): retail births its puffs up to 5 m out
	 * across the plane facing its local Y, from about 1.3 m over the floor, so they fill the passage from wall to wall
	 * and floor to ceiling. The kit's fire stands as a sheet about 8.5 m across X and thin along Y, roaring about 4.5 m up
	 * from the floor to the vault (reviewed live 2026-11-21: 3.2 m filled only the arch's lower half, 4 m
	 * across left the passage open at its sides); it clips
	 * into the walls as retail's did. Its origin is on the floor under the emitter, turned
	 * with it.
	 */
	inline const FProfile& FireWall()
	{
		static const FProfile Profile = []
		{
			FProfile Result = BurningObject(FVector2D(850, 80));
			Result.FlameHeight = 450;
			Result.Seed = 113;
			for (FTongueCard& Tongue : Result.Tongues) { Tongue.Width = 175; }
			Result.TongueRise = 30;
			Result.TongueAspect = 3.2f;
			Result.FlameHeat = 2.f;
			Result.EmberCount = 260;
			Result.EmberHeightCm = 560;
			Result.PopCount = 24;
			Result.Smoke = {{FVector(0, 0, 220), 300, 0.f, .6f}};
			Result.SmokeDensity = .6f;
			Result.HazeDiameter = 500;
			Result.HazeDensity = .9f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The same wall of fire set in a row along a corridor (0x02000BD9, #4566: dungeon 0x02EC burns six 4.5 m apart):
	 * half the alcove wall's intensity, or the walls together blow out the exposure in so small a space (reviewed live
	 * 2026-11-21). A normal-heat flame, two-thirds as tall, half the embers, pops and smoke.
	 */
	inline const FProfile& FireWallRow()
	{
		static const FProfile Profile = []
		{
			FProfile Result = FireWall();
			Result.Seed = 127;
			Result.FlameHeight = 300;
			Result.FlameHeat = 1.f;
			for (FTongueCard& Tongue : Result.Tongues) { Tongue.Width = 130; }
			Result.EmberCount = 130;
			Result.EmberBrightness *= .5f;
			Result.EmberHeightCm = 380;
			Result.PopCount = 12;
			Result.PopBrightness *= .5f;
			Result.SmokeDensity = .3f;
			Result.HazeDiameter = 300;
			Result.HazeDensity = .45f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * A blaze engulfing a pile (#3668, the burning dungeon's flame sheets, fire walls and large fire):
	 * a burning object's fire spread over Footprint (cm, the pile's extent across the floor) from the
	 * floor up, its tongues tall and wide enough to stand up past the pile's top as retail's sheets of
	 * flame did. Its origin is the pile's centre on the floor.
	 */
	inline FProfile Blaze(const FVector2D& Footprint, float FlameHeightCm)
	{
		// Reviewed live 2026-11-10: tongues standing on the pile's top read as a fire on it, not the pile
		// engulfed. The fire spreads past the pile's edges, and the tongues round its rim stand lower and
		// lean out over the sides, so the flames wrap it.
		const FVector2D Spread = Footprint * 1.15;
		FProfile Result = BurningObject(Spread);
		Result.FlameHeight = FlameHeightCm;
		Result.Seed = 61;
		const float Across = static_cast<float>(FMath::Min(Spread.X, Spread.Y));
		const float Width = FMath::Clamp(Across * .9f, 70.f, 140.f);
		for (FTongueCard& Tongue : Result.Tongues)
		{
			Tongue.Width = Width;
			const bool bRim = FMath::Abs(Tongue.Offset.X) > Spread.X * .25 || FMath::Abs(Tongue.Offset.Y) > Spread.Y * .25;
			if (bRim) { Tongue.Offset.Z -= 45.f; }
		}
		const int32 Inner = Result.Tongues.Num();
		for (int32 Index = 0; Index < Inner; ++Index)
		{
			const FTongueCard& Tongue = Result.Tongues[Index];
			Result.Tongues.Add({FVector(Tongue.Offset.X * 1.25f, Tongue.Offset.Y * 1.25f, Tongue.Offset.Z - 70.f), Width * .8f,
				FMath::Frac(Tongue.Phase + .5f)});
		}
		Result.TongueRise = 20;
		Result.TongueAspect = 3.2f;
		Result.FlameHeat = 2.3f;
		Result.EmberCount = FMath::Clamp(Result.EmberCount * 2, 80, 260);
		Result.EmberHeightCm = FlameHeightCm * 1.4f;
		Result.PopCount = FMath::Clamp(Result.PopCount * 2, 12, 36);
		Result.Smoke = {{FVector(0, 0, FlameHeightCm * .5f), FMath::Clamp(Across * 1.4f, 120.f, 260.f), 0.f, .6f}};
		Result.SmokeDensity = .6f;
		Result.HazeDiameter = FMath::Clamp(static_cast<float>(FMath::Max(Footprint.X, Footprint.Y)) * 1.6f, 300.f, 700.f);
		Result.HazeDensity = .9f;
		return Result;
	}

	/**
	 * A column of fire (0x020017EF, #4566): retail stacks four emitters 5 m apart up a shaft, each puff growing to 12x
	 * scale, so it roars from the floor to well over 15 m. The kit's blaze about 2.2 m across, its flames standing 8 m,
	 * clipped by any ceiling under that. Its origin is on the floor under the emitter.
	 */
	inline const FProfile& FireColumn()
	{
		static const FProfile Profile = []
		{
			FProfile Result = Blaze(FVector2D(220, 220), 800.f);
			Result.Seed = 139;
			return Result;
		}();
		return Profile;
	}

	/**
	 * One of the plain fire's ring of fires (0x02000B22, #4566). Retail's swarm emitter sends a fire puff every 1/6 s
	 * round a ring 1.5 m out at about 3.3 rad/s, each living 6 s and shrinking from 3 m, so a wheel of fire some 4 m
	 * across and 2 m tall spins over the floor. The kit stands
	 * OrbitFireCount of these round OrbitRadiusCm and turns them at retail's mean rate (UAcFireplaceFireComponent).
	 */
	inline const FProfile& OrbitingFire()
	{
		static const FProfile Profile = []
		{
			FProfile Result = BurningObject(FVector2D(120, 120));
			Result.FlameHeight = 190;
			Result.Seed = 151;
			Result.EmberHeightCm = 280;
			Result.SmokeDensity = .25f;
			return Result;
		}();
		return Profile;
	}
	inline constexpr int32 OrbitFireCount = 4;
	inline constexpr double OrbitRadiusCm = 150.;
	/** Retail's 0.55 x 6 rad/s, counter-clockwise seen from above (AC's x toward y): a negative UE yaw, UE's Y being AC's -y. */
	inline constexpr double OrbitDegreesPerSecond = -189.;

	/**
	 * The stone vat lit (0x0200043C, batch 14, with retail's fire card 0x02000899 set in it, #4566): a fire on the vat's
	 * floor, 66 cm up inside its 1.4 m bowl, licking about half a metre over its 117 cm rim. In the vat's own frame (cm).
	 */
	inline const FProfile& VatFire()
	{
		static const FProfile Profile = []
		{
			FProfile Result = BurningObject(FVector2D(100, 100));
			Result.Base = FVector(0, 0, 68);
			Result.FlameHeight = 100;
			Result.Seed = 149;
			Result.EmberHeightCm = 180;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The burning A-frame (setup 0x020006FA): a wooden frame about 1.3 x 1.5 m and 1.4 m tall that
	 * the game burns with a fire program of its own: an 8 m flame column over the frame. The kit's
	 * fire engulfs the frame from the floor (18 cm under its origin) and roars about 8 m up, in its
	 * own frame, clipped by a lower ceiling, where its smoke pools.
	 */
	inline const FProfile& BurningFrame()
	{
		static const FProfile Profile = []
		{
			FProfile Result = BurningWreckage();
			Result.Base = FVector(0, -8, -18);
			Result.Footprint = FVector2D(110, 130);
			Result.FlameHeight = 750;
			Result.Seed = 53;
			// Reviewed 2026-11-04 against retail's: a blaze roaring 8-9 m up from the frame (1.4 m), as
			// retail's 8 m flame column does, its tongues standing up out of the logs, and burning hot.
			Result.Tongues = {{FVector(-24, -24, 0), 170, 0.f}, {FVector(22, -18, -2), 160, .53f},
				{FVector(-18, 26, -1), 160, .29f}, {FVector(24, 24, 0), 170, .81f}, {FVector(0, 0, 40), 190, .13f}};
			Result.TongueRise = 60;
			Result.TongueAspect = 4.2f;
			Result.FlameHeat = 2.2f;
			Result.EmberCount = 200;
			Result.EmberHeightCm = 900;
			Result.PopCount = 18;
			Result.Smoke = {{FVector(0, 0, 90), 140, 0.f, .6f}};
			Result.SmokeDensity = .6f;
			Result.HazeDiameter = 360;
			Result.HazeDensity = .8f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The standing candle (setup 0x020005D9): a wick flame about 2 cm across, laminar, with
	 * the blue base small clean flames burn. Sizes are world cm; Base is in the frame of the
	 * torch flame mesh the candle draws at 0.35: its bottom centre, 0.8 cm below the wick tip
	 * so the flame wraps the wick (the old flame sat 0.4 cm below).
	 */
	inline const FProfile& StandingCandle()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 21, 46 + (.4 - .8) / .32);
			// Reviewed 2026-10-27: the first pass was a flat-bottomed blob, so a candle-sized
			// flame is now a teardrop wrapping the wick (AcFire.ush). These candles light their
			// room, so the flame reads larger than life ("lean towards more flame visible"), a
			// touch hotter, and calmer than a fire its width ("the movement is a tad fast").
			Result.Footprint = FVector2D(3.6, 3.6);
			Result.FlameHeight = 13;
			Result.Seed = 4;
			Result.FlameHeat = 1.2f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The Holtburg street lamp (setup 0x020005D8): an oil lamp's flame, the standing candle's
	 * teardrop, inside a glass head about 26 x 22 x 32 cm on a 2 m post. In the lamp's own
	 * frame (cm), at the base of the flame card it replaces.
	 */
	inline const FProfile& StreetLamp()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.bFlameInGlass = true;
			// Reviewed 2026-10-27: the first pass (the candle's 3.8 x 15 cm) read a little like a
			// gas jet and "a bit small ... given the size of the lantern"; narrower and taller.
			Result.Base = FVector(0, 0, 165);
			Result.Footprint = FVector2D(3.4, 3.4);
			Result.FlameHeight = 20;
			Result.Seed = 7;
			Result.FlameHeat = 1.2f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The dungeon standing lantern (setup 0x0200071A): the street lamp's oil flame on the burner
	 * of a 143 cm post lantern, whose sooty glass head is about 23 x 27 x 26 cm. In the lantern's
	 * own frame (cm), at the base of the flame mesh it replaces; the hood is 19 cm above it.
	 */
	inline const FProfile& StandingLantern()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.bFlameInGlass = true;
			// Reviewed 2026-10-27 in the Academy earth tunnel: accepted on the first pass.
			Result.Base = FVector(0.29, 0, 113);
			Result.Footprint = FVector2D(3.4, 3.4);
			Result.FlameHeight = 17;
			Result.Seed = 11;
			Result.FlameHeat = 1.2f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The hexagonal iron chandelier (setup 0x02000081, Gfx 0x01000622): one flame on the fuel of
	 * each of its six cups, about 10 cm across, a small torch's flame. In the cup's
	 * own frame (cm): the fuel's surface at its centre.
	 */
	inline const FProfile& Chandelier()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 0, 43.5);
			// Reviewed 2026-10-27: a candle-sized first pass (4.6 x 18 cm) was "far too small" for
			// cups this size, and a bare 6.5 x 26 volume little better; the wall torch's licking
			// tongue over its volume, smaller ("the size is about right"), then slower, with a
			// few embers ("the embers are good") and a thin smoke of its own, then a quarter as dense.
			Result.Footprint = FVector2D(6.5, 6.5);
			Result.FlameHeight = 40;
			Result.Seed = 13;
			Result.Tongues = {{FVector(0, 0, 0), 14, 0.f}};
			Result.TongueRise = 4;
			Result.TongueAspect = 3.5f;
			Result.TonguePlayback = .28f;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 6;
			Result.EmberSize = .5f;
			Result.EmberBrightness = 1.f;
			Result.EmberRise = 1.f;
			Result.EmberHeightCm = 70;
			Result.Smoke = {{FVector(0, 0, 18), 45, 0.f, .3f}};
			Result.SmokeDensity = .225f;
			return Result;
		}();
		return Profile;
	}

	/** The chandelier's six cups in its own frame (cm), at their fuel's centre line. */
	inline constexpr FVector::FReal ChandelierCups[6][2] = {{72, -3}, {36, 63}, {-36, 63}, {-72, -3}, {-36, -63}, {36, -63}};

	/**
	 * The hanging coal brazier (setups 0x02000348, 0x02000349, 0x0200034A; Gfx 0x01000E5B, #3668): a
	 * low fire over the coals of one of its three bowls, each about 90 cm across. Retail draws no
	 * flame, only glowing coals, so the kit's fire is what reads it as alight in a dark room. In the
	 * bowl's own frame (CoalBrazierBowls): the coals' surface at its centre. 0x02000347 is a fourth setup on
	 * the model, and 0x02000356-0x02000358 three on the tall twin's (#4423).
	 */
	inline const FProfile& CoalBrazier()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			// Reviewed 2026-11-19 from the floor of a dungeon hall: a 28 cm flame barely cleared the rims
			// 4 m overhead, so the fire stands taller than a hearth's smoulder and its smoke reads.
			Result.Base = FVector(0, 0, 125);
			Result.Footprint = FVector2D(60, 60);
			Result.FlameHeight = 45;
			Result.Seed = 79;
			Result.Tongues = {{FVector(0, 0, 0), 34, 0.f}, {FVector(-14, 9, -2), 28, .43f}, {FVector(13, -10, -2), 28, .77f}};
			Result.TongueRise = 4;
			Result.TongueAspect = 1.8f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.4f;
			Result.EmberCount = 24;
			Result.EmberSize = 1.2f;
			Result.EmberBrightness = 1.6f;
			Result.EmberShare = .95f;
			Result.EmberRise = .7f;
			Result.EmberHeightCm = 90;
			Result.Smoke = {{FVector(0, 0, 30), 70, 0.f, .35f}};
			Result.SmokeDensity = .7f;
			return Result;
		}();
		return Profile;
	}

	/** The coal brazier's three bowls in its own frame (cm), at their coals' centre. */
	inline const FVector CoalBrazierBowls[] = {FVector(-94, -48, 0), FVector(92, -53, 0), FVector(-2, 106, 0)};
	/**
	 * Where the coal brazier's light burns in its own frame (cm): just over the hub, beside the stem
	 * and between two bowls, at the height of their fires. Retail's emitter sits inside the authored
	 * stem; below the hub (reviewed 2026-11-19) it blew out the undersides of the bowls nearest it.
	 * The brazier's parts cast no shadow, so the floor under the bowls is lit as well.
	 */
	inline const FVector CoalBrazierLightCm(0., -30., 165.);

	/**
	 * The furnished chamber's hearth (setup 0x0200034D, authored for the Academy greeter room and
	 * burnt by every placement of it, #4088): a log fire
	 * across a bed of char and embers about 2.1 x 0.9 m, under a hood 1.7 m above the bed. In
	 * the hearth's own frame (cm), at the top of its ember bed. The fort brazier, widened.
	 */
	inline const FProfile& FurnishedHearth()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(2, -31, -119);
			// Reviewed 2026-10-27: the first pass (the fort brazier's 72 cm tongues at heat 1.5 over
			// a 70 cm volume) read low and flat ("already an improvement"); taller, stronger tongues
			// spread across the bed and a hotter core.
			Result.Footprint = FVector2D(205, 88);
			Result.FlameHeight = 95;
			Result.Seed = 17;
			// Every tongue stands on the bed from any side: a card turns to face the camera, so it is
			// no wider than the 88 cm bed is deep. Wider cards floated beside the fire at the ends,
			// then past its front from a steep angle ("kind of just floating").
			Result.Tongues = {{FVector(-72, 6, 0), 48, 0.f}, {FVector(-48, -8, -3), 48, .53f},
				{FVector(-24, 4, -2), 48, .29f}, {FVector(0, -6, -3), 48, .81f}, {FVector(24, 8, -2), 48, .13f},
				{FVector(48, -4, -3), 48, .67f}, {FVector(72, 6, 0), 48, .41f}};
			Result.TongueRise = 12;
			Result.TongueAspect = 2.4f;
			// A hearth should read cozy, not chaotic: "slow by 30%", then slower still.
			Result.TonguePlayback = .55f;
			Result.FlameHeat = 1.85f;
			Result.EmberCount = 160;
			Result.EmberSize = 3.f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = .75f;
			Result.EmberHeightCm = 140;
			Result.PopCount = 24;
			Result.PopSize = 3.2f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 10.f;
			Result.PopChance = .6f;
			// Drawn up into the hood: no haze pooled under a ceiling.
			Result.Smoke = {{FVector(0, 0, 40), 120, 0.f, .6f}};
			Result.SmokeDensity = .6f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The Holtburg fireplace (Gfx 0x01000A2F), lit where the game places its fire (setup
	 * 0x02000485): a log fire on a bed about 0.75 m deep and 1.45 m wide, 1 m under the mantel.
	 * In the fireplace's own frame (cm), at the top of its ember bed; its mouth faces -X. The
	 * Academy hearth's fire, fitted to the smaller opening.
	 */
	inline const FProfile& Fireplace()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(-20, -2, -126);
			Result.Footprint = FVector2D(70, 140);
			Result.FlameHeight = 70;
			Result.Seed = 19;
			// No tongue wider than the bed is deep, so none floats beside it from any side.
			Result.Tongues = {{FVector(4, -54, 0), 42, 0.f}, {FVector(-6, -27, -3), 42, .53f},
				{FVector(4, 0, -2), 42, .29f}, {FVector(-6, 27, -3), 42, .81f}, {FVector(4, 54, 0), 42, .13f}};
			Result.TongueRise = 10;
			Result.TongueAspect = 2.f;
			Result.TonguePlayback = .55f;
			Result.FlameHeat = 1.85f;
			Result.EmberCount = 110;
			Result.EmberSize = 2.6f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = .75f;
			Result.EmberHeightCm = 95;
			Result.PopCount = 16;
			Result.PopSize = 3.f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 10.f;
			Result.PopChance = .6f;
			// Drawn up the chimney: no haze pooled under a ceiling.
			Result.Smoke = {{FVector(0, 0, 40), 80, 0.f, .6f}};
			Result.SmokeDensity = .5f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The 0364 room's large built-in hearth (cell geometry, still retail): the fireplace's log
	 * fire spread along a firebox about 3 m wide, across all its log stacks, in the same frame
	 * convention as Fireplace() (its mouth faces -X, the bed's top at Base).
	 */
	inline const FProfile& BuiltInHearth()
	{
		static const FProfile Profile = []
		{
			FProfile Result = Fireplace();
			Result.Footprint = FVector2D(70, 260);
			Result.Seed = 23;
			Result.Tongues = {{FVector(4, -108, 0), 42, 0.f}, {FVector(-6, -72, -3), 42, .53f},
				{FVector(4, -36, -2), 42, .29f}, {FVector(-6, 0, -3), 42, .81f}, {FVector(4, 36, 0), 42, .13f},
				{FVector(-6, 72, -2), 42, .67f}, {FVector(4, 108, -3), 42, .41f}};
			Result.EmberCount = 180;
			Result.PopCount = 24;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The Holtburg fireplace where the game lights no fire (the tavern's): low flames licking
	 * over its embers, in the same frame as Fireplace(), which burns in their place when lit.
	 */
	inline const FProfile& FireplaceSmoulder()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(-20, -2, -126);
			Result.Footprint = FVector2D(60, 120);
			Result.FlameHeight = 22;
			Result.Seed = 23;
			Result.Tongues = {{FVector(2, -36, 0), 22, 0.f}, {FVector(-4, 2, -1), 22, .47f}, {FVector(2, 38, 0), 22, .79f}};
			Result.TongueRise = 2;
			Result.TongueAspect = 1.5f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.4f;
			Result.EmberCount = 50;
			Result.EmberSize = 2.f;
			Result.EmberBrightness = 2.f;
			Result.EmberShare = .95f;
			Result.EmberRise = .6f;
			Result.EmberHeightCm = 50;
			// Smoking like it is about to go out, across the whole bed.
			Result.Smoke = {{FVector(0, -28, 20), 90, 0.f, .4f}, {FVector(0, 28, 24), 90, .5f, .35f}};
			Result.SmokeDensity = .9f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The ancient green coal hearth (setup 0x02000344, in dungeons): no logs, a bed of coals the
	 * Academy hearth's size and frame (about 2.1 x 0.9 m, 1.7 m under the hood), so a low, hot coal
	 * fire: the fort brazier's character across the Academy hearth's bed.
	 */
	inline const FProfile& SwampHearth()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(2, -31, -119);
			Result.Footprint = FVector2D(205, 88);
			Result.FlameHeight = 55;
			Result.Seed = 29;
			// No tongue wider than the bed is deep, so none floats beside it from any side.
			Result.Tongues = {{FVector(-72, 6, 0), 40, 0.f}, {FVector(-48, -8, -3), 40, .53f},
				{FVector(-24, 4, -2), 40, .29f}, {FVector(0, -6, -3), 40, .81f}, {FVector(24, 8, -2), 40, .13f},
				{FVector(48, -4, -3), 40, .67f}, {FVector(72, 6, 0), 40, .41f}};
			Result.TongueRise = 6;
			Result.TongueAspect = 1.8f;
			Result.TonguePlayback = .55f;
			Result.FlameHeat = 1.95f;
			Result.EmberCount = 180;
			Result.EmberSize = 3.f;
			Result.EmberBrightness = 2.6f;
			Result.EmberShare = .93f;
			Result.EmberRise = .75f;
			Result.EmberHeightCm = 120;
			Result.PopCount = 24;
			Result.PopSize = 3.2f;
			Result.PopBrightness = 4.f;
			Result.PopPeriodSeconds = 10.f;
			Result.PopChance = .6f;
			// Drawn up into the hood: no haze pooled under a ceiling.
			Result.Smoke = {{FVector(0, 0, 30), 110, 0.f, .5f}};
			Result.SmokeDensity = .4f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * Profile drawn Scale times its size about its base: a fixture authored at a larger scale
	 * keeps its fire in proportion. Base, the seed and every rate stay as they are.
	 */
	/**
	 * Profile burning in Colour's hue (a magic flame, #3855), with no smoke: it burns clean. A setup
	 * light's colour is a soft pastel (green 70, 200, 100); the flame takes it deepened, most of its
	 * grey taken out, or it burns near white.
	 */
	inline FProfile Tinted(const FProfile& Profile, const FLinearColor& Colour)
	{
		FProfile Result = Profile;
		const float Low = .8f * FMath::Min3(Colour.R, Colour.G, Colour.B);
		const float Span = FMath::Max(.001f, FMath::Max3(Colour.R, Colour.G, Colour.B) - Low);
		Result.Tint = FLinearColor((Colour.R - Low) / Span, (Colour.G - Low) / Span, (Colour.B - Low) / Span, 1.f);
		Result.Smoke.Reset();
		Result.HazeDiameter = 0.f;
		return Result;
	}

	inline FProfile Scaled(const FProfile& Profile, float Scale)
	{
		FProfile Result = Profile;
		Result.Footprint *= Scale;
		Result.FlameHeight *= Scale;
		Result.TongueRise *= Scale;
		for (FTongueCard& Tongue : Result.Tongues) { Tongue.Offset *= Scale; Tongue.Width *= Scale; }
		Result.EmberSize *= Scale;
		Result.EmberHeightCm *= Scale;
		Result.SmokeHeightCm *= Scale;
		Result.PopSize *= Scale;
		for (FSmokeCard& Smoke : Result.Smoke) { Smoke.Offset *= Scale; Smoke.Width *= Scale; }
		Result.HazeDiameter *= Scale;
		return Result;
	}

	/**
	 * The shared wall torch (the four-part SM_torch_* kit every torch owner draws): a
	 * pitch-soaked head about 10 cm across. Base is in the torch mesh's own frame.
	 */
	inline const FProfile& WallTorch()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			// Reviewed 2026-10-27: the first pass clipped out of the sconce, moved like a small
			// bonfire and smoked too much. One tall tongue inside the cup, played at a third of
			// its Froude rate, reads as a torch; the volume adds the hot core; the smoke rises
			// slowly and billows wide (weak convection) rather than streaming up thin. Heat 1.6
			// (chosen over 1.0 and 1.3) gives the small source its white-hot core.
			Result.Base = FVector(0, 21, 44);
			Result.Footprint = FVector2D(7, 7);
			Result.FlameHeight = 60;
			Result.Seed = 1;
			Result.Tongues = {{FVector(0, 0, 0), 20, 0.f}};
			Result.TongueRise = 5;
			Result.TongueAspect = 4.f;
			Result.TonguePlayback = .35f;
			Result.FlameHeat = 1.6f;
			Result.EmberCount = 14;
			Result.EmberSize = .6f;
			Result.EmberBrightness = 1.1f;
			Result.EmberRise = 1.f;
			Result.Smoke = {{FVector(0, 0, 22), 80, 0.f, .3f}};
			Result.SmokeDensity = 1.3f;
			return Result;
		}();
		return Profile;
	}

	/**
	 * The dungeon rat stake (setup 0x02000AA0, #3727): a pitch-crusted spike about 12 cm across
	 * standing about 30 cm out of a rat's back, its tip 3.5 m up on a pole leaning toward +Y, in the
	 * stake's own frame. The fuel is the whole crusted spike, so the fire stands at its root on the
	 * rat's back (322 cm) and burns up past the tip (348 cm), as the accepted concept's does.
	 * Retail's flame flared to about a metre and half as wide: a broad pitch fire, not the wall
	 * torch's slim one (reviewed 2026-11-04: the torch's flame, even at 1.8x, read as a wisp).
	 */
	inline const FProfile& RatStake()
	{
		static const FProfile Profile = []
		{
			FProfile Result;
			Result.Base = FVector(0, 47, 322);
			Result.Footprint = FVector2D(18, 18);
			Result.FlameHeight = 100;
			Result.Seed = 59;
			Result.Tongues = {{FVector(0, 0, 0), 38, 0.f}, {FVector(-5, 4, 3), 28, .51f}};
			Result.TongueRise = 6;
			Result.TongueAspect = 3.f;
			Result.TonguePlayback = .45f;
			Result.FlameHeat = 1.5f;
			Result.EmberCount = 20;
			Result.EmberSize = .9f;
			Result.EmberBrightness = 1.3f;
			Result.EmberRise = 1.f;
			Result.Smoke = {{FVector(0, 0, 45), 110, 0.f, .3f}};
			Result.SmokeDensity = 1.f;
			return Result;
		}();
		return Profile;
	}
}
