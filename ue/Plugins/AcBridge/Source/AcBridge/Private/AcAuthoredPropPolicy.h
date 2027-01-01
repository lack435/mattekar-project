#pragma once

#include "HAL/Platform.h"

#include <cstdint>
#include <cmath>
#include <unordered_map>

namespace AcAuthoredProp
{
enum class ERole
{
	None, RoundTable, Stool, RectangularTable, LargeTable, Bottle, Grapes, Fireplace, Connector,
	SmallTable, TallBottle, Pitcher, Mug, StewBowl, CheeseWheel, Candlestick,
	LooseLog, LogStack, OpenBarrel, ClosedBarrel, TappedKeg, Chandelier, CookingForge,
	Arrow, Bookcase, Bread, Chair, ChestBody, ChestLid, ClosedBook, Crate, Desk, FloorFlask, Knife, Paper, SmallBottle, StackedCrates, Bed, Basin, Goblet, TallVase, TripleCrates, WallLantern,
	Lettuce, MeatSlab, RailingPost, RailingOpen, RailingPanel, OpenWell, PewterCup, GreenBottle, LockpickForge, WaterTub, SalvagingForge, AlchemyForge, FletchingForge, EstateSign,
	FishingRod, FishingFishRed, FishingFishGreen, FishingFishSilver, FishingFishHorizontal,
	FishingCatchBlue, FishingCatchRed, FishingCatchGreen, FishingCatchSilver,
	TealJar, WorkBoots, WoodenStaff, HookedKnife, CarvingKnife, RopeCoil,
	SwampFireplace, Bonsai, StoneDais, PewterPlate, LargeStair, SmallStair,
	PavilionPole, PavilionLantern, PavilionArrowheads, PavilionArrow,
	PavilionFlask, PavilionJar, PavilionBottle, PavilionMortar, PavilionPot, PavilionPan,
	PavilionBasket, PavilionLog, FortTorch, FortBrazier, GharundimLamp, GharundimSmithFurnace,
	GharundimSmithSteps, GharundimHangingLantern,
	ShoForge, ShoChimney, ShoShortStair, ShoLongStair, ShoLantern, ShoLanternVariant,
	SettlementMarker, ShoTraderStair316, ShoTraderStair317, ShoTraderStair318, FlamePillar,
	ShoFletcherStairAC5, ShoFletcherStairAC6, ShoFletcherStairAC7, ShoFletcherStairACA, ShoFletcherStairACB, ShoFletcherStairACC, ShoFletcherStairACD, ShoScribeEntryStair, ShoScribeInnerStair, ShoInnStair, StandingLantern, ShoBlackSwanStair, ShoJewelerStair, StoneBrazier, ShoTowerInnerStair, ShoTowerEntryStair, ShoGrocerStair,
	FireRing, CookingTripod, RoadArrowSign, HelpMarker, CookingStove, RatStake,
	BareWallTorch, BareCupSconce, OlthoiAcidBasin,
	// Tableware the world sets on tables that had no placed prop before the Meshy batch (batch-01-tableware).
	Tankard, Chalice, Ewer, Platter, OrnamentalBowl,
	// Household goods and dungeon growths and remains with no placed prop before batch-04.
	Bench, Amphora, Couch, Apple, OrangeMushroom, BlueMushroom, Skeleton,
	// Tombs, seats and cave fungi with no placed prop before batch-05.
	Sarcophagus, CoffinLid, StoneBench, Throne, OrnateChair, Bedroll, PurpleMushrooms, GiantParasolMushroom,
	// Town market goods and fixtures with no placed prop before batch-06.
	Scroll, RolledScroll, Sack, CrimsonSack, BlackSack, TiedSack, Bucket, OilLamp, PotionBottle, PurpleBook, GoldRing, JewelRing, PlainRing, Necklace, RoastFowl, CakeSlice, Ham, Fish,
	// The wall fountain (a carved face on the wall pouring into a stone basin), drawn retail before batch-07.
	WallFountain,
	// The standard town fountain (a square basin round a jetting column), drawn retail before batch-08.
	TownFountain,
	// The six-sided stone pool (a planter indoors, the foot of the stacked town fountains), drawn retail before batch-09.
	FountainBasin,
	// The two-tier marble garden fountain (a fish jetting into a bowl, turtle heads pouring into the basin), drawn retail before batch-10.
	GardenFountain, OlthoiAcidGeyser,
	// The Viamontian town fountain (a gilt-bladed granite ring round a column of four horned heads), drawn retail
	// before batch-23.
	ViamontianFountain,
	// The street lamp of the Viamontian towns. Its lantern is a mesh of its own, so the light's housing rule reaches it
	// and leaves the tall pole alone.
	ViamontianStreetLamp,
	// The worm-bored hive dripstone pair that replaced the green crystals in Olthoi tunnels (#4275).
	OlthoiDripstoneHanging, OlthoiDripstoneStanding, OlthoiFlowstonePair, OlthoiCeilingFan, OlthoiHiveEgg, OlthoiGroundClaws,
	// The stone-and-timber halls' frame: the wall post and the upper piece that carries it to the ceiling
	// and braces it into the room, alone or two at right angles in a corner, drawn retail (painted
	// boxes) before the Drudge kit's hewn oak.
	HallPost, HallBrace, HallCorner, BracedTimberStairs,
	DungeonJamb, DungeonKnee, DungeonCorner, BoardedRamp, BoardedLanding,
	// Smithy and shop goods drawn retail before batch-11 (Holtburg's town remaster had discarded its own).
	Anvil, Bellows, OpenBook, SmithHammer, Lectern, WallGauntlets, Decanter, TreeStump, SmallTreeStump,
	// The Gharu'ndim vendor steps without their deck (batch-12): cut from the steps' recipe, not a Meshy run.
	GharundimSmithTreads,
	// Town curios drawn retail before batch-12.
	PortalArch, TravelPack, FloorCushion, SilkSpool, GildedSkull, ScrollCase,
	// A life stone prong standing alone (rings, threes, an avenue): our life stone's support, gone dark.
	LifeStoneProng,
	// Kitchen goods and town fixtures drawn retail before batch-13.
	BeerStein, HoneyJar, RennetJar, BakingPan, Steak, FishFilet, Carrot, SmallTub,
	JojiiShrine, DryingRack, CultistAltar, Haystack,
	// Ruins and curios drawn retail before batch-14.
	Pie, LowTable, LogTable, GharundimUrn, FatVase, RobedStatue, StoneVat, WineRack,
	Gatestone, SandstoneAltar, SandstoneThrone, SandstoneVase, StuddedTankard,
	// Food and drink drawn retail before batch-15.
	Mucor, SilverGoblet, MushroomSack, Cookie, Kebab, Egg, GoldenEgg, Pizza, UmbrellaDrink, FriedChicken,
	FriedRabbit, Holtburger, Gingerbread, FriedEgg, VineLeafRoll, Sandwich, AleBottle, TuskerSpitAle, AngryAle,
	// Gharu'ndim furnishings and curios drawn retail before batch-16.
	ManaOil, ThorstenArmor, EvisceratorHead, UrsuinRug, GharundimRug, PlankBench, WeaponRack, FloralPedestal,
	SandstoneTable, InlaidTable, LongInlaidTable, RoundInlaidTable, SandstoneBench, SandstoneSofa, OctagonalPlanter,
	MemorialTomb,
	// Weapons a dungeon hangs on its walls as their bare parts (Glenden Wood's armouries, batch 17): each draws its
	// accepted portable item.
	DisplayBattleAxe, DisplayScimitar, DisplaySimi, DisplayLongSword, DisplayYari, DisplayDagger,
	// The hanging coal brazier and its 1.37x twin, one model (batch 17).
	CoalBrazier, TallBrazier, DarkCrystalSpire, FarmedSnowPine, FlowerWreath,
	SilkRise, SilkRight, SilkLeft, SilkArch,
	// Ruins, stones and relics of the wilds and dungeons, ranked by landblock over the statics and the server's
	// spawns (batch 18).
	StoneSign, BrokenMenhir, MenhirStump, Candelabra, BrokenTable, GateFrame, FlatRock, RockPile, TikiTorch,
	BrokenCrate, Wreckage, BronzeGear, GildedScrolls, PwyllsCrown, KojisBeast, OlthoiHead, TumerokTorch,
	OrbStaff, MenhirChip,
	TimberBridgeStandalone, TimberBridgeEnd, TimberBridgeMiddle, TimberBridgeLongMiddle,
	TimberBridgeLongEnd, TimberBridgeInfill, TimberBridgeJunction,
	DockRamp, DockLanding, DockSection, DockEnd, FloorGrating, GauntletArena, CrystalRing,
	// Lit fixtures drawn retail before batch-19, each burning the fire kit in place of retail's flame (#4586).
	IronStove, CandleTree, BlueWallTorch, BracketCandle,
	RunedChestBody,
	// The dungeon coal pedestal brazier, drawn retail before batch-20 (#4561).
	CoalPedestal,
	// The square dungeon coal pit, the pedestal's bowl standing alone (batch-21, #4687).
	SquareCoalPit,
	// The drudges' burning log A-frame, drawn retail before batch-22 (#4777).
	DrudgeBonfire,
	// Dungeon ruins, Falatacot tomb monuments, Empyrean furniture and stronghold fixtures (batch-25).
	FalatacotSarcophagus, RecluseSarcophagus, OfferingTable, FontGuardian,
	FalatacotStatueBroken, FalatacotStatueWorn,
	EmpyreanTable, EmpyreanBed, DarkEmpyreanTable, DarkEmpyreanLectern, DarkEmpyreanThrone, StonePedestal,
	CreepyStatue, Wheelbarrow, BrewVat, Pillory, IronMaiden, IronCage, ArcheryTarget, TumerokChair,
	// Dungeon sewers, Empyrean/Falatacot monuments, workshop tools and camp props (batch-26).
	SewerGrate, SewerPipeOutlet, SewerWallGrate, ViamontianChair, DarkEmpyreanLowTable,
	EmpyreanOrnateAltar, EmpyreanSmallPedestal, EmpyreanSquareBasin, EmpyreanSquareFountain, EmpyreanHexPool,
	StoneCairn, FalatacotObelisk, FalatacotBustMonolith,
	FalatacotSoulTrap, Gravestone, TumerokHideRackDark, TumerokHideRackTan, StewCauldronGreen,
	StewCauldronBrown, HeavyGrinder, MetalPress, TreasureHoard, TallCoinStack, GardenDrudge,
	NannersBunch, RabbitCarcass, LogStool, SandbagStack, FurRug,
	// Cemetery monuments, Falatacot tomes, Olthoi hive props, furniture and rock piles (batch-27).
	StoneBaseLectern, FalatacotTomeRed, FalatacotJournalGreen, WoodenPlankShelf, TreasureHoardWeapons,
	SacrificialBones, AncientSkull, OlthoiJellyVat, OlthoiIncubator, NestMound, DarkEmpyreanStool,
	LogChair, WickerBasket, GravestoneCarved, GravestoneArched, GravestoneSquare, TombCairnLarge,
	TombCairnSmall, RockPileLight, DarkRockPile, CaveInBoulder, StackedCobblePile,
	// Relics, idols, tavern fixtures, food and seasonal props (batch-28).
	BurialUrn, ChoriziteOre, LockedTome, ArcanePedestal, Ribcage, AncientBone, ZombieHead, KingVaricci,
	BurunIdol, TotemTanae, GharuJug, AleKeg, DyePot, Shovel, Chisel, Skewer, Sausage, SideOfBeef,
	HotPepper, Pumpkin, JackOLantern, Snowman, SandstoneSlab,
	// Dungeon monuments, statues, lecterns, vaults, logs and stepping stones (batch-29).
	WailingStatue, GuardianSacrificialUrns, JudgmentStatue, StatueOfAurlanna, LairOfHolcha,
	ChorizitePillar, PillarOfTheHeart, DirectivesCache, ColosseumVault, TimberRoofedCrypt,
	CollegiumConveyance, DocumentsDesk, IndecipherableLectern, LivingTomeLectern, FletchingTable,
	StonePedestalBrazier, PlainWoodenKeg, HolidayGiftBox, LargeGoldenCoin, MossyHollowLogs,
	PileOfSticks, SteppingStoneMed, SteppingStoneSmall, DarkBasaltSlab,
	// The great cloth standards that the server plants: two banners back to back on a tall pole (#9220).
	BlightStandard, HandStandard, WebStandard, BloodStandard,
	VioletStew, AmberStew,
	UndeadSlab, UndeadProne2, UndeadSupine1, UndeadSupine2,
	EmpyreanTableBroken,
	GravestoneTall, GravestoneLeafArch, GravestoneLeafSquare
};

inline bool IsUndeadCorpse(ERole Role)
{
	return Role == ERole::UndeadSlab || Role == ERole::UndeadProne2 ||
		Role == ERole::UndeadSupine1 || Role == ERole::UndeadSupine2;
}

/** A great cloth standard. It takes the light of the other crest banners (AcWallArtAmbient). */
inline bool IsGreatStandard(ERole Role)
{
	return Role == ERole::BlightStandard || Role == ERole::HandStandard ||
		Role == ERole::WebStandard || Role == ERole::BloodStandard;
}

inline bool IsFortFixture(ERole Role)
{
	return Role == ERole::FortTorch || Role == ERole::FortBrazier;
}

inline bool IsPlankDock(ERole Role)
{
	return Role == ERole::DockRamp || Role == ERole::DockLanding ||
		Role == ERole::DockSection || Role == ERole::DockEnd;
}

// Drawn only in a cell whose whole-room Olthoi remaster is shown (AcOlthoiWholeRoom): the same
// crystals stand in a delve and a mossy cavern whose rooms are still retail, where the hive kit's
// dripstone would be out of place (#4275).
inline bool IsFittedFlowstone(ERole Role)
{
	return Role == ERole::OlthoiFlowstonePair || Role == ERole::OlthoiCeilingFan;
}

inline bool RequiresOlthoiCellPlacement(ERole Role)
{
	return Role == ERole::OlthoiHiveEgg || Role == ERole::OlthoiGroundClaws;
}

inline bool IsOlthoiRoomFixture(ERole Role)
{
	return Role == ERole::OlthoiDripstoneHanging || Role == ERole::OlthoiDripstoneStanding ||
		RequiresOlthoiCellPlacement(Role) || IsFittedFlowstone(Role);
}

// Lamp housings, cages, sconces, torches and chandeliers: thin parts standing a few cm off a wall or
// hanging in a room. Their distance fields are far coarser than their bars and discs, so under the
// Remastered dungeon floor Lumen traced a dark blurred rim along them onto the wall behind (#4135).
// They stay out of Lumen's scene (no distance field, no cards) and keep their ordinary shadows, as
// door hardware does (#4111). Solid fixtures (braziers, hearths, forges, basins) keep both.
inline bool IsThinLightHousing(ERole Role)
{
	switch (Role)
	{
	case ERole::StandingLantern: case ERole::WallLantern: case ERole::PavilionLantern:
	case ERole::GharundimLamp: case ERole::GharundimHangingLantern:
	case ERole::ShoLantern: case ERole::ShoLanternVariant:
	case ERole::BareCupSconce: case ERole::Candlestick: case ERole::Chandelier:
	case ERole::FortTorch: case ERole::BareWallTorch:
	case ERole::BlueWallTorch: case ERole::BracketCandle: case ERole::IronCage:
		return true;
	default:
		return false;
	}
}

// The blue mushroom's lit setups carry a cyan light 1 m up, inside the remastered cap (#4283). Retail's small
// mushroom fell under the fixture-housing shadow gate; the remaster is too large to, so it casts no shadow of its
// own and the light reaches the ring around it. The unlit setups keep their shadows, which that light throws.
inline bool IsGlowingMushroom(uint32_t Id)
{
	return Id == 0x02001140 || Id == 0x0200113F || Id == 0x02001142 || Id == 0x02001141;
}

// A fungus is a living cap, not a roof: the roof-snow slab captured from its dome floats over it as a puck or
// shelf the cap pokes through (#8937). It keeps the material snow cap every outdoor static wears.
inline bool IsFungus(ERole Role)
{
	return Role == ERole::OrangeMushroom || Role == ERole::BlueMushroom || Role == ERole::PurpleMushrooms ||
		Role == ERole::GiantParasolMushroom;
}

// The authored lantern glass/flame "LampGlow" (custom primitive data 0) follows its retained
// fixture light. The masters square it (1.2 * Glow^2) so flicker stays visible through the tone
// curve, so the square root of the night glow gain (#2970) scales their emission by the full gain.
inline float LampGlow(float LightIntensity, float GlowGain)
{
	return std::fmax(LightIntensity / 360.f, 0.f) * std::sqrt(std::fmax(GlowGain, 0.f));
}

/** One placement identity and the role whose kit draws it. Within a role the first entry listed is the model its
 *  kit was fitted to (FittedSetup): any other placement of the role, a bare part or a twin Setup, mounts the kit
 *  through that Setup's bake, read from the corpus's part tables (UAcAuthoredPropComponent::RestingMount, #4467).
 *  A role whose kit was fitted to its bare part lists that part first. List a role's fitted model first. */
struct FRoleEntry
{
	uint32_t Id = 0;
	ERole Role = ERole::None;
};

inline constexpr FRoleEntry RoleEntries[] =
{
	// A retail model is often placed under more than one setup: the same parts, scale, light and
	// emitters, so a remaster drawn for one setup is drawn for every such twin.
	// The Olthoi tunnels' green wall ooze is the acid basin's and the acid geyser's retail models under an
	// older texture (the same parts, light and emitters), so each draws that remaster (#4270).
	{0x02000AB3, ERole::OlthoiAcidBasin}, {0x0200028D, ERole::OlthoiAcidBasin},
	{0x02000222, ERole::TimberBridgeStandalone},
	{0x02000898, ERole::FloorGrating}, {0x02000C2D, ERole::FloorGrating},
	{0x020019E3, ERole::GauntletArena},
	{0x02000B61, ERole::CrystalRing},
	{0x02000F22, ERole::DockRamp},
	{0x02000F01, ERole::DockLanding},
	{0x02000F02, ERole::DockSection},
	{0x02000F25, ERole::DockEnd},
	{0x02000224, ERole::TimberBridgeEnd},
	{0x02000225, ERole::TimberBridgeMiddle},
	{0x02000E56, ERole::TimberBridgeLongMiddle},
	{0x02000E58, ERole::TimberBridgeLongEnd},
	{0x02000E5B, ERole::TimberBridgeInfill},
	{0x02001B32, ERole::TimberBridgeJunction},
	// The bare post, where it is itself the placement: the castle platform (0x0200088D) lays the same
	// GfxObj on its side as a part and is not this.
	// The post as its own GfxObj and as Setup 0x02000202 round the same 48 x 124 x 599 cm slab (the Underground City's halls).
	{0x010000DE, ERole::HallPost}, {0x02000202, ERole::HallPost},
	{0x010000D1, ERole::BracedTimberStairs},
	{0x01000DEB, ERole::DungeonCorner}, {0x020006F5, ERole::DungeonCorner},
	{0x01000DEC, ERole::DungeonKnee}, {0x020006F6, ERole::DungeonKnee},
	{0x01000DED, ERole::DungeonJamb}, {0x020006F7, ERole::DungeonJamb},
	{0x010000D6, ERole::BoardedRamp}, {0x010009AB, ERole::BoardedLanding},
	{0x02000382, ERole::HallBrace}, {0x010000DF, ERole::HallBrace},
	// The corner piece and its twin round the same GfxObj 0x010000D7 (0x02000200: five corners in landblock 0x01EF).
	{0x02000201, ERole::HallCorner}, {0x02000200, ERole::HallCorner},
	{0x02000AB4, ERole::OlthoiAcidGeyser}, {0x0200028F, ERole::OlthoiAcidGeyser},
	{0x0200098A, ERole::OlthoiDripstoneHanging},
	{0x02000988, ERole::OlthoiDripstoneStanding},
	// The pair and its twin Setup (0x02000208: 312 copies, nearly all in retail caves the hive gate keeps retail; #4283).
	{0x010009C4, ERole::OlthoiFlowstonePair}, {0x02000208, ERole::OlthoiFlowstonePair},
	{0x02000206, ERole::OlthoiCeilingFan},
	{0x02000BA5, ERole::SettlementMarker},
	{0x02000BBF, ERole::FlamePillar},
	{0x020002FC, ERole::RoundTable}, {0x01000176, ERole::RoundTable},
	{0x02000123, ERole::Stool}, {0x010006C8, ERole::Stool},
	{0x0200011F, ERole::RectangularTable}, {0x010006BA, ERole::RectangularTable},
	{0x020002FB, ERole::LargeTable}, {0x01000D30, ERole::LargeTable},
	{0x020000AB, ERole::Bottle}, {0x010005EF, ERole::Bottle},
	{0x020000F3, ERole::Grapes}, {0x0100067B, ERole::Grapes},
	// 0x02000BC8 is the same fireplace turned on its setup's part frame, burning its own fire program in its mouth (#4566):
	// the remastered fireplace burns its full fire there while that program is lit (BurnsOwnHearthFire).
	{0x01000A2F, ERole::Fireplace}, {0x02000BC8, ERole::Fireplace},
	{0x01000BC8, ERole::Connector},
	{0x02000185, ERole::SmallTable}, {0x010007B3, ERole::SmallTable},
	{0x020000AA, ERole::TallBottle}, {0x010005E9, ERole::TallBottle},
	{0x020000EA, ERole::Pitcher}, {0x0100060B, ERole::Pitcher},
	{0x020000E9, ERole::Mug}, {0x0100065D, ERole::Mug}, {0x02000EE5, ERole::Mug},
	{0x020000EC, ERole::StewBowl}, {0x0100066B, ERole::StewBowl},
	{0x020000F0, ERole::CheeseWheel}, {0x010006DF, ERole::CheeseWheel},
	{0x02000106, ERole::Candlestick}, {0x0100068E, ERole::Candlestick},
	{0x02000109, ERole::LooseLog}, {0x01000692, ERole::LooseLog},
	{0x0200010A, ERole::LogStack}, {0x01000695, ERole::LogStack},
	{0x020000A4, ERole::OpenBarrel}, {0x010005DF, ERole::OpenBarrel},
	{0x020000A5, ERole::ClosedBarrel}, {0x01000521, ERole::ClosedBarrel}, {0x02000ED6, ERole::ClosedBarrel}, {0x02001888, ERole::ClosedBarrel},
	{0x02000975, ERole::TappedKeg}, {0x01001EFA, ERole::TappedKeg},
	{0x02000081, ERole::Chandelier}, {0x01000622, ERole::Chandelier}, {0x02001208, ERole::Chandelier}, {0x02000B50, ERole::Chandelier},
	{0x0200124B, ERole::CookingForge}, {0x01003651, ERole::CookingForge},
	{0x0200012A, ERole::Arrow}, {0x010002A7, ERole::Arrow},
	// Twins (#4882): Setups retail places on a duplicate of a role's GfxObj (its collision stripped), often knocked
	// over in another Resting frame; listed after the fitted Setup, they mount through their own bake (#4467). The
	// bookcase lies on its back (0x02000BAF), leans (0x02000BB0) and stands on its side (0x02000BB1).
	{0x02000183, ERole::Bookcase}, {0x010007B1, ERole::Bookcase},
	{0x02000BAF, ERole::Bookcase}, {0x02000BB0, ERole::Bookcase}, {0x02000BB1, ERole::Bookcase},
	{0x0200096C, ERole::Bookcase}, {0x01001EE3, ERole::Bookcase},
	{0x02001205, ERole::Bookcase}, {0x0100357A, ERole::Bookcase},
	{0x02000176, ERole::Bread}, {0x010006DB, ERole::Bread},
	// 0x02000BB4 is the same chair knocked over onto its back (its own GfxObj, the chair's mesh in that pose):
	// the chair kit draws it through RestingPartFrameOverride.
	{0x02000121, ERole::Chair}, {0x010006C1, ERole::Chair}, {0x02000BB4, ERole::Chair},
	{0x0100058F, ERole::ChestBody},
	{0x01002C77, ERole::RunedChestBody},
	{0x01000592, ERole::ChestLid},
	// The Forbidden Chest (0x0200109D) draws copies of the chest's body and lid under its own surfaces; its body
	// sits within 2 cm of the chest's (#4948). AcChestFinish gives it its own finish.
	{0x01003268, ERole::ChestBody}, {0x01003267, ERole::ChestLid},
	{0x01002ED8, ERole::ChestBody}, {0x01002ED9, ERole::ChestLid},
	{0x01003F7B, ERole::ChestBody}, {0x01003F7C, ERole::ChestLid},
	{0x02000153, ERole::ClosedBook}, {0x01000620, ERole::ClosedBook}, {0x02000EEF, ERole::ClosedBook}, {0x02000EF1, ERole::ClosedBook},
	{0x0200011E, ERole::Crate}, {0x010006B7, ERole::Crate},
	{0x02000272, ERole::Desk}, {0x01000C13, ERole::Desk},
	{0x02000295, ERole::FloorFlask}, {0x01000AD5, ERole::FloorFlask}, {0x0200100A, ERole::FloorFlask},
	{0x02000139, ERole::Knife}, {0x010002C5, ERole::Knife},
	{0x02000155, ERole::Paper}, {0x010006CE, ERole::Paper}, {0x02000E9D, ERole::Paper},
	{0x020000A6, ERole::SmallBottle}, {0x010005E7, ERole::SmallBottle},
	{0x02000267, ERole::StackedCrates}, {0x01000A4A, ERole::StackedCrates},
	{0x0200016D, ERole::Bed}, {0x010007A7, ERole::Bed},
	{0x020000AC, ERole::Basin}, {0x0100064B, ERole::Basin},
	{0x020000E7, ERole::Goblet}, {0x010005FD, ERole::Goblet}, {0x02000EE4, ERole::Goblet},
	{0x02000294, ERole::TallVase}, {0x01000AD9, ERole::TallVase}, {0x02001009, ERole::TallVase},
	{0x02000266, ERole::TripleCrates}, {0x01000A49, ERole::TripleCrates},
	{0x020001BC, ERole::WallLantern}, {0x020001BD, ERole::WallLantern}, {0x020001BE, ERole::WallLantern}, {0x01000621, ERole::WallLantern}, {0x020001BF, ERole::WallLantern}, {0x02000283, ERole::WallLantern}, {0x02000284, ERole::WallLantern}, {0x020001BA, ERole::WallLantern}, {0x020001BB, ERole::WallLantern},
	// The lantern with no light of its own (#4283): most hang on a chain in a tower house's roof. It burns as its lit
	// twins do (EffectsSetup), so it lights the room the slot table would otherwise light with a wall lantern.
	{0x0200010C, ERole::WallLantern},
	{0x020000ED, ERole::Lettuce}, {0x0100066E, ERole::Lettuce},
	{0x020000F5, ERole::MeatSlab}, {0x020000F7, ERole::MeatSlab},
	{0x0200022C, ERole::RailingPost}, {0x010007CE, ERole::RailingPost},
	// Its twin Setup (0x020003B3: 436 copies, the pit in 0x0137) lifts the part 0.5 m in its own frame (#4283).
	{0x010007C4, ERole::RailingOpen}, {0x020003B3, ERole::RailingOpen},
	{0x01000A44, ERole::RailingPanel},
	{0x02000118, ERole::OpenWell}, {0x010005F9, ERole::OpenWell},
	{0x020000E6, ERole::PewterCup}, {0x010005FF, ERole::PewterCup}, {0x02000EE3, ERole::PewterCup},
	{0x02001288, ERole::GreenBottle}, {0x010036B7, ERole::GreenBottle},
	{0x02001248, ERole::LockpickForge}, {0x0100364E, ERole::LockpickForge},
	{0x0200016C, ERole::WaterTub}, {0x010005EA, ERole::WaterTub},
	{0x0200124A, ERole::SalvagingForge}, {0x01003650, ERole::SalvagingForge},
	{0x0200124C, ERole::AlchemyForge}, {0x01003652, ERole::AlchemyForge},
	{0x02001249, ERole::FletchingForge}, {0x0100364F, ERole::FletchingForge},
	{0x02000B8E, ERole::EstateSign}, {0x01002800, ERole::EstateSign},
	{0x02000610, ERole::RoadArrowSign},
	{0x0200062E, ERole::HelpMarker},
	{0x02000344, ERole::SwampFireplace},
	{0x020001E5, ERole::FortTorch},
	{0x0200034C, ERole::FortBrazier}, {0x02000346, ERole::FortBrazier}, {0x0200034B, ERole::FortBrazier},
	{0x0200071A, ERole::StandingLantern},
	{0x02000AE1, ERole::OlthoiHiveEgg}, {0x02001706, ERole::OlthoiHiveEgg},
	{0x02000F36, ERole::OlthoiGroundClaws},
	// Every lit setup on the Academy brazier's model (0x01000687, #4029): the same part, frame and
	// light point, each with its own fire program, colour and light falloff. Each keeps its native
	// fire program and light activation; the magical colours are IsMagicalStoneBrazier's.
	// The bare setup on the same model with no light and no program (0x02000104, #3668): its fire is
	// the game's (0x02000485) set in the bowl, which lights the kit's fire while it burns.
	{0x02000285, ERole::StoneBrazier}, {0x02000286, ERole::StoneBrazier}, {0x02000287, ERole::StoneBrazier}, {0x02000625, ERole::StoneBrazier}, {0x02000627, ERole::StoneBrazier}, {0x020005B5, ERole::StoneBrazier}, {0x020005B6, ERole::StoneBrazier}, {0x02000626, ERole::StoneBrazier}, {0x02000628, ERole::StoneBrazier}, {0x02000629, ERole::StoneBrazier}, {0x0200062A, ERole::StoneBrazier}, {0x02001A7E, ERole::StoneBrazier}, {0x02000104, ERole::StoneBrazier},
	{0x02000354, ERole::FireRing}, {0x01000E5D, ERole::FireRing},
	{0x02000345, ERole::CookingTripod}, {0x01000E5C, ERole::CookingTripod},
	// The stove: a curb round a coal pit with a pot of bread set in the coals (#3665).
	{0x02000351, ERole::CookingStove},
	// The dungeon rat stake (model 0x010021E1, #3727): lit (0x02000AA0, burning its own fire
	// program on the spike) and bare (0x02000A41, 0x0200107B).
	{0x02000AA0, ERole::RatStake}, {0x02000A41, ERole::RatStake}, {0x0200107B, ERole::RatStake},
	// Fixtures on a remastered owner's model with no particle program for that owner to attach to
	// (#3852): the wall torch's (0x01000938) unlit, unburning torch, drawn as the torch kit without
	// its flame, and two lit sconces on the cup sconce's (0x010009B3) with no flame, drawn as the cup.
	{0x02000E16, ERole::BareWallTorch},
	{0x020007F2, ERole::BareCupSconce}, {0x020007F3, ERole::BareCupSconce},
	{0x02000719, ERole::GharundimLamp}, {0x01001A6E, ERole::GharundimLamp},
	{0x0200032E, ERole::GharundimHangingLantern},
	{0x0200033C, ERole::GharundimSmithFurnace}, {0x01000E41, ERole::GharundimSmithFurnace},
	{0x0200033D, ERole::GharundimSmithSteps},
	// The same steps' two parts (01000E2C, 01000E2D) without the deck (01000E2A).
	{0x0200033E, ERole::GharundimSmithTreads},
	{0x010009CD, ERole::ShoForge},
	{0x010009CE, ERole::ShoChimney},
	{0x020002EF, ERole::ShoShortStair},
	{0x020002F0, ERole::ShoLongStair},
	{0x020002FE, ERole::ShoInnStair},
	{0x02000303, ERole::ShoBlackSwanStair},
	{0x020002F7, ERole::ShoTowerInnerStair},
	{0x020002F8, ERole::ShoTowerEntryStair},
	{0x0200030C, ERole::ShoGrocerStair},
	{0x02000291, ERole::ShoJewelerStair},
	{0x02000300, ERole::ShoScribeEntryStair},
	{0x02000301, ERole::ShoScribeInnerStair},
	{0x02000316, ERole::ShoTraderStair316},
	{0x02000317, ERole::ShoTraderStair317},
	{0x02000318, ERole::ShoTraderStair318},
	{0x01000AC5, ERole::ShoFletcherStairAC5},
	{0x01000AC6, ERole::ShoFletcherStairAC6},
	{0x01000AC7, ERole::ShoFletcherStairAC7},
	{0x01000ACA, ERole::ShoFletcherStairACA},
	{0x01000ACB, ERole::ShoFletcherStairACB},
	{0x01000ACC, ERole::ShoFletcherStairACC},
	{0x01000ACD, ERole::ShoFletcherStairACD},
	{0x0200033A, ERole::ShoLantern}, {0x0100063F, ERole::ShoLantern},
	{0x02000337, ERole::ShoLanternVariant}, {0x02000338, ERole::ShoLanternVariant},
	// The same lit lantern in the same frame under three more Setups (#4882): FitShoLantern moves only the curated
	// lanterns of the remastered buildings, so these stay where retail sets them.
	{0x02000334, ERole::ShoLanternVariant}, {0x02000336, ERole::ShoLanternVariant}, {0x02000339, ERole::ShoLanternVariant},
	// Standing Sho Lantern Setup and its bare part: same geometry as 0x0100063F in an upright Resting frame (batch-28).
	{0x0200018D, ERole::ShoLanternVariant}, {0x01000A20, ERole::ShoLanternVariant},
	{0x02000227, ERole::Bonsai}, {0x01000A22, ERole::Bonsai},
	{0x02000275, ERole::StoneDais}, {0x01000C19, ERole::StoneDais},
	{0x020001F0, ERole::PewterPlate}, {0x01000618, ERole::PewterPlate},
	{0x020000E8, ERole::Tankard}, {0x01000605, ERole::Tankard},
	{0x020000E5, ERole::Chalice}, {0x01000609, ERole::Chalice},
	{0x02000173, ERole::Ewer}, {0x0100060A, ERole::Ewer},
	{0x020001F2, ERole::Platter},
	{0x020001F1, ERole::OrnamentalBowl}, {0x01000613, ERole::OrnamentalBowl},
	{0x02000120, ERole::Bench}, {0x010006BE, ERole::Bench},
	{0x0200035E, ERole::Amphora}, {0x0200100C, ERole::Amphora}, {0x01000EA4, ERole::Amphora},
	{0x02000122, ERole::Couch}, {0x010006C5, ERole::Couch},
	{0x020000EB, ERole::Apple}, {0x01000668, ERole::Apple},
	{0x02000175, ERole::OrangeMushroom}, {0x02001411, ERole::OrangeMushroom}, {0x010007AC, ERole::OrangeMushroom},
	{0x02001138, ERole::BlueMushroom}, {0x0200113E, ERole::BlueMushroom}, {0x0200114B, ERole::BlueMushroom}, {0x0100344A, ERole::BlueMushroom},  // one model, three setups
	// The same model with a cyan light of its own (#4283), the glowing heart of a dungeon mushroom ring: it keeps its
	// light (EffectsSetup). 0x02001141, the fourth such setup, is the Enhanced Mucor's (batch 15).
	{0x02001140, ERole::BlueMushroom}, {0x0200113F, ERole::BlueMushroom}, {0x02001142, ERole::BlueMushroom},
	{0x020003CD, ERole::Skeleton}, {0x020003CC, ERole::Skeleton}, {0x020009B5, ERole::Skeleton}, {0x020009B4, ERole::Skeleton},  // two setups, one model
	{0x020000CE, ERole::Sarcophagus},
	{0x0200111D, ERole::CoffinLid}, {0x020009AB, ERole::CoffinLid}, {0x01002001, ERole::CoffinLid},
	{0x02000971, ERole::StoneBench},
	{0x02000187, ERole::Throne}, {0x02001A99, ERole::Throne}, {0x010007B4, ERole::Throne},
	{0x0200093B, ERole::OrnateChair}, {0x01001E3B, ERole::OrnateChair},
	{0x02000270, ERole::Bedroll}, {0x01000C00, ERole::Bedroll},
	{0x02001139, ERole::PurpleMushrooms}, {0x0200113C, ERole::PurpleMushrooms}, {0x0200113A, ERole::PurpleMushrooms}, {0x0200113B, ERole::PurpleMushrooms}, {0x0200113D, ERole::PurpleMushrooms},
	// The same cluster without the setup light (#4283).
	{0x0200114A, ERole::PurpleMushrooms}, {0x02001137, ERole::PurpleMushrooms},
	{0x02001135, ERole::GiantParasolMushroom},
	{0x0200018A, ERole::Scroll}, {0x02000B55, ERole::Scroll},
	{0x02000158, ERole::RolledScroll}, {0x010006D1, ERole::RolledScroll},
	{0x02000181, ERole::Sack}, {0x0100029A, ERole::Sack},
	// Colour-variant static sacks sharing 0x02000181's exact geometry and placement frames (#8402).
	{0x02000F82, ERole::CrimsonSack}, {0x01002EE8, ERole::CrimsonSack},
	{0x02000F7E, ERole::BlackSack}, {0x01002EE4, ERole::BlackSack},
	{0x02000606, ERole::TiedSack}, {0x010017E9, ERole::TiedSack},
	{0x020000AD, ERole::Bucket}, {0x010005C0, ERole::Bucket},
	{0x0200010B, ERole::OilLamp}, {0x01000697, ERole::OilLamp},
	{0x02000309, ERole::PotionBottle}, {0x01000D8C, ERole::PotionBottle},
	// 0x02000EEE is also the Tomes' (weenies 24107-24121): their PaletteBase draws the same purple and gold (#4283).
	{0x020009C1, ERole::PurpleBook}, {0x02000EF0, ERole::PurpleBook}, {0x02000EEE, ERole::PurpleBook}, {0x01002061, ERole::PurpleBook},
	{0x020000FB, ERole::GoldRing},
	{0x02000102, ERole::JewelRing}, {0x01000469, ERole::JewelRing},
	{0x02000103, ERole::PlainRing}, {0x01000468, ERole::PlainRing},
	{0x02000101, ERole::Necklace}, {0x0100050A, ERole::Necklace},
	{0x02000177, ERole::RoastFowl},
	{0x020002F9, ERole::CakeSlice},
	{0x0200016F, ERole::Ham}, {0x010005F1, ERole::Ham},
	{0x020000F2, ERole::Fish}, {0x02000F29, ERole::Fish}, {0x010006E0, ERole::Fish},
	{0x02000115, ERole::WallFountain}, {0x010006E4, ERole::WallFountain},
	// 0x0200027F is the same model run by another particle script: the server's town fountains
	// (weenies 153, 4129, 4130; 82 spawns), where 0x0200027B is the cell and landblock statics.
	{0x0200027B, ERole::TownFountain}, {0x0200027F, ERole::TownFountain}, {0x01000C23, ERole::TownFountain}, {0x02000467, ERole::TownFountain},
	{0x02000117, ERole::FountainBasin}, {0x010006AB, ERole::FountainBasin},
	{0x02000AA3, ERole::GardenFountain}, {0x01002516, ERole::GardenFountain},
	{0x0200123A, ERole::ViamontianFountain},
	{0x02001239, ERole::ViamontianStreetLamp},
	// Batch-11 smithy and shop goods. Not the bandage roll, the apothecary jar or the armour displays:
	// their Setups are shared with items the server recolours, which a placed prop would paint one colour (#4292).
	{0x020000A7, ERole::Anvil}, {0x010007B7, ERole::Anvil},
	{0x020000A8, ERole::Bellows}, {0x01000647, ERole::Bellows},
	{0x02000154, ERole::OpenBook}, {0x010006CD, ERole::OpenBook},
	{0x0200016E, ERole::SmithHammer}, {0x010007A8, ERole::SmithHammer},
	{0x020002FD, ERole::Lectern}, {0x01000D33, ERole::Lectern},
	{0x020001DB, ERole::WallGauntlets}, {0x010004AB, ERole::WallGauntlets},
	{0x020000A9, ERole::Decanter}, {0x010005F3, ERole::Decanter},
	{0x020003DE, ERole::TreeStump},
	{0x020003DF, ERole::SmallTreeStump},
	// Batch-12 town curios.
	{0x0200004F, ERole::PortalArch}, {0x02000BD8, ERole::PortalArch},
	{0x02000150, ERole::TravelPack}, {0x01000572, ERole::TravelPack}, {0x02000FB4, ERole::TravelPack},
	{0x02000E89, ERole::FloorCushion}, {0x01000A6A, ERole::FloorCushion},
	{0x02000CCF, ERole::SilkSpool},
	{0x02000305, ERole::GildedSkull}, {0x01000AC2, ERole::GildedSkull}, {0x0200035D, ERole::GildedSkull},
	{0x02000E18, ERole::GildedSkull},
	{0x02000182, ERole::ScrollCase},
	// Three Setups on the same prong (the life stone's parts 01000D06, 01000D02 and 01000D00, one drawn shape); not the
	// life stone itself. Their Setup heights (3.09, 3.33, 3.01 m) are only the collision cylinders: each draws 2.28 m.
	{0x020003B7, ERole::LifeStoneProng}, {0x020003B8, ERole::LifeStoneProng}, {0x020003B9, ERole::LifeStoneProng},
	// Batch-13 kitchen goods and town fixtures. None is shared with an item the server recolours (#4292).
	{0x02000976, ERole::BeerStein}, {0x02000EE6, ERole::BeerStein},
	{0x02000609, ERole::HoneyJar}, {0x010017ED, ERole::HoneyJar},
	{0x02000641, ERole::RennetJar},
	{0x02000601, ERole::BakingPan}, {0x010017E3, ERole::BakingPan},
	{0x020000F6, ERole::Steak}, {0x01000682, ERole::Steak},
	{0x02000605, ERole::FishFilet}, {0x010017E8, ERole::FishFilet},
	{0x020006FC, ERole::Carrot}, {0x010019D4, ERole::Carrot},
	{0x020000AE, ERole::SmallTub},
	{0x02000F48, ERole::JojiiShrine}, {0x01000EB4, ERole::JojiiShrine},
	{0x02000A40, ERole::DryingRack},
	{0x02000274, ERole::CultistAltar}, {0x01000BB7, ERole::CultistAltar}, {0x02001663, ERole::CultistAltar},
	{0x01003F5B, ERole::CultistAltar},
	{0x0200040F, ERole::Haystack}, {0x0100116D, ERole::Haystack},
	// Batch-14 ruins and curios. The pie's recoloured weenies (the Snow Pie and others) keep retail (#4292).
	{0x0200060A, ERole::Pie}, {0x010017EF, ERole::Pie},
	{0x0200129D, ERole::LowTable},
	{0x02000E7D, ERole::LogTable},
	{0x02000948, ERole::GharundimUrn},
	{0x02001008, ERole::FatVase}, {0x01000AD7, ERole::FatVase},
	{0x02001055, ERole::RobedStatue}, {0x02001179, ERole::RobedStatue}, {0x0200117D, ERole::RobedStatue},
	{0x0200043C, ERole::StoneVat},
	{0x02001289, ERole::WineRack},
	// The ancient sandstone ruins: their sun symbols and frieze carry lore, kept from retail's textures.
	{0x0200096A, ERole::Gatestone}, {0x02001664, ERole::Gatestone},
	{0x02000969, ERole::SandstoneAltar},
	{0x02000965, ERole::SandstoneThrone},
	{0x0200096B, ERole::SandstoneVase},
	{0x02000EE7, ERole::StuddedTankard},
	// Batch-15 food and drink. Recoloured copies (the champagne, two cookies, two eggs) keep retail (#4292).
	{0x02001141, ERole::Mucor},
	{0x02000211, ERole::SilverGoblet}, {0x0100065B, ERole::SilverGoblet},
	{0x02000F80, ERole::MushroomSack},
	{0x02000640, ERole::Cookie},
	{0x0200060D, ERole::Kebab},
	{0x020000F1, ERole::Egg},
	{0x0200167C, ERole::GoldenEgg},
	{0x0200060B, ERole::Pizza},
	{0x02000E59, ERole::UmbrellaDrink},
	{0x02000178, ERole::FriedChicken}, {0x01000675, ERole::FriedChicken},
	{0x0200063F, ERole::FriedRabbit}, {0x010018E4, ERole::FriedRabbit},
	{0x020008C8, ERole::Holtburger},
	{0x02000BFC, ERole::Gingerbread},
	{0x02000607, ERole::FriedEgg},
	{0x0200060E, ERole::VineLeafRoll}, {0x010017F3, ERole::VineLeafRoll},
	{0x02000BFB, ERole::Sandwich},
	{0x02001257, ERole::AleBottle},
	{0x02001258, ERole::TuskerSpitAle},
	{0x02001256, ERole::AngryAle},
	// Batch-16 Gharu'ndim furnishings and curios.
	{0x02000B1F, ERole::ManaOil}, {0x01002700, ERole::ManaOil},
	{0x02000ADD, ERole::ThorstenArmor},
	{0x02000E45, ERole::EvisceratorHead}, {0x0100223B, ERole::EvisceratorHead},
	// Keep the fitted setup first; the hearth variant offsets the same rug part.
	{0x02000A94, ERole::UrsuinRug}, {0x02000A93, ERole::UrsuinRug},
	{0x02000E8A, ERole::GharundimRug}, {0x01000170, ERole::GharundimRug},
	{0x02000EE8, ERole::GharundimRug}, {0x02000ED5, ERole::GharundimRug}, {0x02000E46, ERole::GharundimRug},
	{0x02000BB5, ERole::PlankBench}, {0x02000BB6, ERole::PlankBench},
	{0x02001287, ERole::WeaponRack},
	{0x02000E94, ERole::FloralPedestal},
	{0x02000970, ERole::SandstoneTable},
	{0x0200094B, ERole::InlaidTable},
	{0x0200094D, ERole::LongInlaidTable},
	{0x0200094F, ERole::RoundInlaidTable},
	{0x02000967, ERole::SandstoneBench},
	{0x02000966, ERole::SandstoneSofa},
	{0x02000950, ERole::OctagonalPlanter},
	// 0x02000FEC is the server creature twin (Tomb of Adhorix / Sarcophagus) of MemorialTomb on the same GfxObj 0x01002002.
	{0x020009AC, ERole::MemorialTomb}, {0x02000FEC, ERole::MemorialTomb},
	// Only the bare parts: a weapon item at rest is its Setup, which the item replacement owns.
	{0x0100029D, ERole::DisplayBattleAxe},
	{0x010002D6, ERole::DisplayScimitar},
	{0x010002D9, ERole::DisplaySimi},
	{0x010002E9, ERole::DisplayLongSword},
	{0x010002FF, ERole::DisplayYari},
	{0x01000309, ERole::DisplayDagger},
	// The hanging coal brazier: retail places the same model (Gfx 0x01000E5B) under four setups that
	// differ only in their light (#3668, #4423), and the tall twin's (Gfx 0x01000E5A) under four more.
	{0x02000348, ERole::CoalBrazier}, {0x02000349, ERole::CoalBrazier}, {0x0200034A, ERole::CoalBrazier}, {0x02000347, ERole::CoalBrazier},
	{0x02000355, ERole::TallBrazier}, {0x02000356, ERole::TallBrazier}, {0x02000357, ERole::TallBrazier}, {0x02000358, ERole::TallBrazier},
	{0x020015CE, ERole::DarkCrystalSpire},
	{0x02000CCA, ERole::SilkRise}, {0x02000CCB, ERole::SilkRight},
	{0x02000CCC, ERole::SilkLeft}, {0x02000CCD, ERole::SilkArch},
	{0x02000BC9, ERole::FarmedSnowPine}, {0x02000BCA, ERole::FlowerWreath}, {0x02000BD0, ERole::FlowerWreath},
	// The taller twin of 0x02000BC9 uses the same farmed pine with a vertical fit in PartMount.
	{0x02000BD1, ERole::FarmedSnowPine},
	// The monolith is also the Stone Sign, the Portal Linkspot and a few town signs (server objects).
	{0x0200031D, ERole::StoneSign}, {0x01000D90, ERole::StoneSign}, {0x020007D6, ERole::StoneSign},
	{0x020008FE, ERole::BrokenMenhir},
	{0x02000908, ERole::MenhirStump},
	{0x020008FF, ERole::MenhirChip}, {0x02001AA7, ERole::MenhirChip},
	// The unlit candelabra, its bare part, and the lit one burning three candles (#4423).
	{0x02000105, ERole::Candelabra}, {0x0100068A, ERole::Candelabra}, {0x02000B8D, ERole::Candelabra},
	{0x0200061E, ERole::BrokenTable}, {0x01001898, ERole::BrokenTable},
	{0x02000CA3, ERole::GateFrame},
	{0x020003E0, ERole::FlatRock},
	{0x0200068C, ERole::RockPile}, {0x01000AB8, ERole::RockPile},
	{0x020009A3, ERole::TikiTorch}, {0x01001FEA, ERole::TikiTorch},
	{0x02000BB3, ERole::BrokenCrate}, {0x02000BB2, ERole::BrokenCrate},
	{0x02000919, ERole::Wreckage},
	{0x02000CB1, ERole::BronzeGear}, {0x02000D3B, ERole::BronzeGear}, {0x02000D3C, ERole::BronzeGear},
	{0x0200127E, ERole::GildedScrolls}, {0x01003679, ERole::GildedScrolls},
	{0x02000B88, ERole::PwyllsCrown}, {0x010027CC, ERole::PwyllsCrown},
	{0x02000B8A, ERole::KojisBeast}, {0x010027D3, ERole::KojisBeast},
	// The trophy rooms also hang the head's bare part on their walls (86 cells, the 0x7202 study among them).
	{0x02000CD7, ERole::OlthoiHead}, {0x01002256, ERole::OlthoiHead},
	// 0x02000B5B is the same torch with its light and no flame program (#4423): the kit's fire burns from the light.
	{0x02000AB9, ERole::TumerokTorch}, {0x01002611, ERole::TumerokTorch}, {0x02000B5B, ERole::TumerokTorch},
	{0x02000451, ERole::OrbStaff}, {0x010012AF, ERole::OrbStaff},
	// Batch 19's lit fixtures (#4586): the wood stove, the Aluvian festival light, the gilded wall sconce of the
	// Westwatch house and the dungeons' lever candle (a switch weenie with no motion table: it never animates).
	{0x02001766, ERole::IronStove},
	{0x02000706, ERole::CandleTree},
	{0x02001238, ERole::BlueWallTorch},
	{0x02000BE9, ERole::BracketCandle},
	// The dungeon coal pedestal (#4561): one model, 0x010009BF, under three setups that differ only in their light's
	// reach (about 3,800 placements). Retail's light and smoke stay; the kit's fire burns in it when the game sets one.
	{0x02000242, ERole::CoalPedestal}, {0x02000229, ERole::CoalPedestal}, {0x02000273, ERole::CoalPedestal},
	// The square coal pit (#4687): one model, 0x01004115, which is the coal pedestal's bowl without its post, under four
	// setups (about 245 placements in dungeons 0x00EA and 0x00D7) that differ only in their light: three reaches and
	// the unlit 0x020017CF. Each keeps its own light's reach, lifted over the bowl in the braziers' amber while the kit's
	// fire burns over its coals as retail's flame does (AcFire::FindLightLook).
	{0x020017CA, ERole::SquareCoalPit}, {0x020017CB, ERole::SquareCoalPit}, {0x020017CC, ERole::SquareCoalPit},
	{0x020017CF, ERole::SquareCoalPit},
	// The drudges' log A-frame (#4777): placed in the burning tent and in dungeons, where the kit's fire burns on it
	// (AcBurning::FrameSetup), and the Drudge Bonfire server object (wcid 35464).
	{0x020006FA, ERole::DrudgeBonfire},
	// Dungeon ruins, Falatacot monuments, Empyrean furniture and stronghold fixtures (batch-25), with single-part twins.
	{0x02001051, ERole::FalatacotSarcophagus}, {0x0200117E, ERole::FalatacotSarcophagus},
	{0x020011BF, ERole::RecluseSarcophagus}, {0x020011BE, ERole::RecluseSarcophagus},
	{0x0200104F, ERole::OfferingTable},
	{0x020011AA, ERole::FontGuardian}, {0x01003528, ERole::FontGuardian}, {0x020011A2, ERole::FontGuardian},
	{0x02001053, ERole::FalatacotStatueBroken}, {0x02001178, ERole::FalatacotStatueBroken}, {0x0200117C, ERole::FalatacotStatueBroken},
	{0x02001052, ERole::FalatacotStatueWorn}, {0x02001176, ERole::FalatacotStatueWorn}, {0x0200117A, ERole::FalatacotStatueWorn},
	{0x02000955, ERole::EmpyreanTable},
	{0x0200097F, ERole::EmpyreanBed},
	{0x02000936, ERole::DarkEmpyreanTable},
	{0x02000933, ERole::DarkEmpyreanLectern},
	{0x02000931, ERole::DarkEmpyreanThrone},
	{0x02000C81, ERole::StonePedestal},
	{0x0200042B, ERole::CreepyStatue}, {0x010011D5, ERole::CreepyStatue},
	{0x02000710, ERole::Wheelbarrow}, {0x01000E5F, ERole::Wheelbarrow},
	{0x02001077, ERole::BrewVat},
	{0x02001281, ERole::Pillory},
	{0x0200126E, ERole::IronMaiden},
	{0x02001277, ERole::IronCage},
	{0x02000F31, ERole::ArcheryTarget}, {0x01002E41, ERole::ArcheryTarget},
	{0x02000ABB, ERole::TumerokChair},
	// Dungeon sewers, Empyrean/Falatacot monuments, workshop tools and camp props (batch-26), with bare parts.
	{0x02000469, ERole::SewerGrate},
	{0x0200046B, ERole::SewerPipeOutlet}, {0x01001316, ERole::SewerPipeOutlet},
	{0x0200046A, ERole::SewerWallGrate}, {0x01001315, ERole::SewerWallGrate},
	{0x02001267, ERole::ViamontianChair},
	{0x02000935, ERole::DarkEmpyreanLowTable},
	{0x02000968, ERole::EmpyreanOrnateAltar},
	{0x0200096D, ERole::EmpyreanHexPool},
	{0x0200096E, ERole::EmpyreanSquareBasin},
	{0x0200096F, ERole::EmpyreanSquareFountain},
	{0x0200164C, ERole::EmpyreanSmallPedestal}, {0x01003F3F, ERole::EmpyreanSmallPedestal},
	// 0x0200071D is the half-scale dungeon twin (DefaultScale 0.5) of StoneCairn on the same GfxObj 0x01001171;
	// listed after 0x02000418 so RestingMount scales the kit through 0x0200071D's part table.
	{0x02000418, ERole::StoneCairn}, {0x0200071D, ERole::StoneCairn},
	{0x020011A9, ERole::FalatacotObelisk}, {0x020011A1, ERole::FalatacotObelisk}, {0x020011A5, ERole::FalatacotObelisk},
	{0x020011A7, ERole::FalatacotBustMonolith}, {0x01003526, ERole::FalatacotBustMonolith}, {0x0200119F, ERole::FalatacotBustMonolith}, {0x020011A3, ERole::FalatacotBustMonolith},
	{0x020015E0, ERole::FalatacotSoulTrap},
	// Keep each setup (including its mist script) as the source. Only the visible stone is shared.
	{0x020016B4, ERole::Gravestone}, {0x02001631, ERole::Gravestone},
	{0x0200107C, ERole::TumerokHideRackDark},
	{0x02000ABA, ERole::TumerokHideRackTan},
	{0x02000A3F, ERole::StewCauldronGreen},
	{0x02000ADB, ERole::VioletStew},
	{0x02000ADC, ERole::AmberStew},
	{0x02000ADE, ERole::StewCauldronBrown},
	{0x020008C7, ERole::HeavyGrinder},
	{0x020008C9, ERole::MetalPress},
	{0x02000EC4, ERole::TreasureHoard},
	{0x020000E2, ERole::TallCoinStack},
	{0x02000A98, ERole::GardenDrudge},
	{0x02000E5A, ERole::NannersBunch}, {0x01002C73, ERole::NannersBunch},
	{0x020006F2, ERole::RabbitCarcass}, {0x010019C3, ERole::RabbitCarcass},
	{0x02000E86, ERole::LogStool}, {0x01002D06, ERole::LogStool},
	{0x02000DE9, ERole::SandbagStack},
	{0x02001279, ERole::FurRug}, {0x010036C8, ERole::FurRug},
	{0x02000C5A, ERole::StoneBaseLectern},
	{0x0200105C, ERole::FalatacotTomeRed},
	{0x020011C4, ERole::FalatacotJournalGreen},
	{0x02000EEB, ERole::WoodenPlankShelf}, {0x01002D8D, ERole::WoodenPlankShelf},
	{0x02000F79, ERole::TreasureHoardWeapons},
	{0x0200105B, ERole::SacrificialBones},
	{0x02000959, ERole::AncientSkull}, {0x020009BC, ERole::AncientSkull}, {0x01001E5F, ERole::AncientSkull},
	{0x02000452, ERole::OlthoiJellyVat},
	{0x02000F42, ERole::OlthoiIncubator},
	{0x02000E5D, ERole::NestMound}, {0x02000E5C, ERole::NestMound},
	{0x02000934, ERole::DarkEmpyreanStool},
	{0x02000E7E, ERole::LogChair},
	{0x020001EF, ERole::WickerBasket}, {0x01000610, ERole::WickerBasket},
	{0x020016B5, ERole::GravestoneCarved}, {0x020016AD, ERole::GravestoneCarved},
	{0x020016B6, ERole::GravestoneArched}, {0x020016AE, ERole::GravestoneArched},
	{0x020016B8, ERole::GravestoneSquare}, {0x020016B0, ERole::GravestoneSquare},
	{0x020016B7, ERole::GravestoneTall}, {0x020016AF, ERole::GravestoneTall},
	{0x020016B9, ERole::GravestoneLeafArch}, {0x020016B1, ERole::GravestoneLeafArch},
	{0x020016BA, ERole::GravestoneLeafSquare}, {0x020016B2, ERole::GravestoneLeafSquare},
	{0x020016BB, ERole::TombCairnLarge},
	{0x020016BC, ERole::TombCairnSmall},
	{0x02000FA2, ERole::RockPileLight},
	{0x02001024, ERole::DarkRockPile},
	{0x02000597, ERole::CaveInBoulder},
	{0x02000916, ERole::StackedCobblePile},
	{0x020011C0, ERole::BurialUrn},
	{0x020006CC, ERole::ChoriziteOre},
	{0x02001517, ERole::LockedTome},
	{0x02000AAE, ERole::ArcanePedestal},
	{0x02000CD6, ERole::Ribcage}, {0x01000AA2, ERole::Ribcage},
	{0x02001621, ERole::AncientBone}, {0x01002F10, ERole::AncientBone},
	{0x02000B73, ERole::ZombieHead}, {0x010027B9, ERole::ZombieHead},
	{0x02001236, ERole::KingVaricci},
	{0x020010AB, ERole::BurunIdol},
	{0x02000B16, ERole::TotemTanae},
	{0x0200100B, ERole::GharuJug}, {0x01000EBD, ERole::GharuJug},
	{0x02001270, ERole::AleKeg}, {0x010036C2, ERole::AleKeg},
	{0x02000911, ERole::DyePot},
	{0x0200142F, ERole::Shovel}, {0x010007AA, ERole::Shovel},
	{0x02000B86, ERole::Chisel},
	{0x0200060C, ERole::Skewer},
	{0x020008CA, ERole::Sausage},
	{0x02000709, ERole::SideOfBeef},
	{0x0200070A, ERole::HotPepper},
	{0x020014E0, ERole::Pumpkin},
	{0x0200094C, ERole::JackOLantern}, {0x02000949, ERole::JackOLantern},
	{0x020006FD, ERole::Snowman}, {0x020006FE, ERole::Snowman},
	{0x02001A45, ERole::SandstoneSlab},
	// Dungeon monuments, statues, lecterns, vaults, logs and stepping stones (batch-29), with bare parts and twins.
	{0x0200104E, ERole::WailingStatue},
	{0x02001054, ERole::GuardianSacrificialUrns}, {0x02001177, ERole::GuardianSacrificialUrns}, {0x0200117B, ERole::GuardianSacrificialUrns},
	{0x02000E6C, ERole::JudgmentStatue}, {0x01002CC1, ERole::JudgmentStatue}, {0x02001718, ERole::JudgmentStatue},
	{0x020011CD, ERole::StatueOfAurlanna},
	{0x0200099B, ERole::LairOfHolcha},
	{0x02000B83, ERole::ChorizitePillar},
	{0x0200175B, ERole::PillarOfTheHeart},
	{0x02000A09, ERole::DirectivesCache},
	{0x020016A2, ERole::ColosseumVault},
	{0x02000C58, ERole::TimberRoofedCrypt},
	{0x02000EFC, ERole::CollegiumConveyance}, {0x01002DCA, ERole::CollegiumConveyance},
	{0x0200126A, ERole::DocumentsDesk}, {0x010036E5, ERole::DocumentsDesk},
	{0x020011C2, ERole::IndecipherableLectern},
	{0x02000FAB, ERole::LivingTomeLectern},
	{0x02001000, ERole::FletchingTable},
	{0x020017D0, ERole::StonePedestalBrazier}, {0x02001025, ERole::StonePedestalBrazier},
	{0x0200188D, ERole::PlainWoodenKeg}, {0x010036C1, ERole::PlainWoodenKeg},
	{0x02000E74, ERole::HolidayGiftBox},
	{0x02000172, ERole::LargeGoldenCoin},
	{0x02000BBD, ERole::MossyHollowLogs},
	{0x020007B9, ERole::PileOfSticks},
	{0x02001A44, ERole::SteppingStoneMed}, {0x01004628, ERole::SteppingStoneMed},
	{0x02001A43, ERole::SteppingStoneSmall},
	{0x02001AC8, ERole::DarkBasaltSlab},
	{0x0200037B, ERole::UndeadSlab}, {0x0200088B, ERole::UndeadSlab},
	{0x0200037C, ERole::UndeadProne2}, {0x0200088C, ERole::UndeadProne2},
	{0x0200037A, ERole::UndeadSupine1}, {0x0200088A, ERole::UndeadSupine1},
	{0x02000379, ERole::UndeadSupine2}, {0x02000889, ERole::UndeadSupine2},
	// Broken Empyrean stone table derived from the accepted intact EmpyreanTable (#8403).
	{0x0200094E, ERole::EmpyreanTableBroken},
	{0x020017F1, ERole::BlightStandard},
	{0x020017F2, ERole::HandStandard},
	{0x020017F3, ERole::WebStandard},
	{0x020017F4, ERole::BloodStandard},
	{0x02000396, ERole::LargeStair},
	{0x02000A4A, ERole::SmallStair},
	{0x01002DE6, ERole::FishingRod},
	{0x01002DE7, ERole::FishingCatchBlue},
	{0x01002E28, ERole::FishingFishSilver},
	{0x01002E29, ERole::FishingFishRed},
	{0x01002E2A, ERole::FishingFishGreen},
	{0x01002E2B, ERole::FishingCatchSilver},
	{0x01002E2C, ERole::FishingCatchRed},
	{0x01002E2D, ERole::FishingCatchGreen},
	{0x02000F2B, ERole::FishingFishHorizontal},
	{0x02000602, ERole::TealJar}, {0x010017F4, ERole::TealJar},
	{0x02000288, ERole::WorkBoots}, {0x01000C60, ERole::WorkBoots},
	{0x0200013D, ERole::WoodenStaff}, {0x010002D0, ERole::WoodenStaff},
	{0x020005FA, ERole::HookedKnife},
	{0x02000603, ERole::CarvingKnife}, {0x010017E4, ERole::CarvingKnife},
	{0x02000CB0, ERole::RopeCoil}, {0x02000D3A, ERole::RopeCoil}, {0x02000D39, ERole::RopeCoil},
	{0x0200059E, ERole::PavilionPole}, {0x010016BC, ERole::PavilionPole},
	{0x02000705, ERole::PavilionLantern}, {0x01001A35, ERole::PavilionLantern},
	{0x020005F6, ERole::PavilionArrowheads}, {0x010017CA, ERole::PavilionArrowheads},
	{0x020005F7, ERole::PavilionArrow}, {0x010017CB, ERole::PavilionArrow},
	{0x020005FB, ERole::PavilionFlask}, {0x010017DB, ERole::PavilionFlask},
	{0x020005FC, ERole::PavilionJar}, {0x010017DC, ERole::PavilionJar},
	{0x020005FD, ERole::PavilionBottle}, {0x010017DD, ERole::PavilionBottle},
	{0x020005FE, ERole::PavilionMortar}, {0x010017DE, ERole::PavilionMortar},
	{0x02000604, ERole::PavilionPot}, {0x010017F6, ERole::PavilionPot},
	{0x02000608, ERole::PavilionPan}, {0x010017F7, ERole::PavilionPan},
	{0x02000600, ERole::PavilionBasket}, {0x010017E1, ERole::PavilionBasket},
	// Its twin Setup (0x02000277: 193 copies, the Tumerok camps' log benches) rests the part 9.8 cm up (#4283).
	{0x01000C02, ERole::PavilionLog}, {0x02000277, ERole::PavilionLog},
};

inline ERole Role(uint32_t Id)
{
	static const std::unordered_map<uint32_t, ERole> ById = []
	{
		std::unordered_map<uint32_t, ERole> Map;
		for (const FRoleEntry& Entry : RoleEntries) { Map.emplace(Entry.Id, Entry.Role); }
		return Map;
	}();
	const auto Found = ById.find(Id);
	return Found == ById.end() ? ERole::None : Found->second;
}

// The model a placement's kit was fitted to (#4467): a fitted Setup is its own, a fitted bare part and a model with no
// kit return 0. A kit is fitted to one Setup's canonical bake (datpipe CanonicalFrames, its Resting placement) or to a
// bare part's own GfxObj frame: within a role it is the first entry listed in RoleEntries. Any other placement of the same model mounts the kit
// through that and its own (UAcAuthoredPropComponent::RestingMount, from the corpus's part tables): against a fitted
// Setup, a bare part draws in the GfxObj's frame and a twin Setup in its own bake; against a fitted bare part (#4283),
// a twin Setup draws on its own part frame. These bare parts' kits were fitted to a Setup with no role of its own.
inline uint32_t FittedSetup(uint32_t Id)
{
	switch (Id)
	{
	// The Glenden Wood wall weapons: only the bare parts have roles, since a weapon item at rest is its Setup, which
	// the item replacement owns. Their kits are fitted to those Setups' Resting bakes (lying on their side).
	case 0x0100029D: return 0x02000125; // BattleAxe
	case 0x010002D6: return 0x0200013E; // Scimitar
	case 0x010002D9: return 0x0200013F; // Simi
	case 0x010002E9: return 0x02000065; // LongSword
	case 0x010002FF: return 0x02000188; // Yari
	case 0x01000309: return 0x0200012F; // Dagger
	default: break;
	}
	static const std::unordered_map<ERole, uint32_t> ByRole = []
	{
		std::unordered_map<ERole, uint32_t> Map;
		for (const FRoleEntry& Entry : RoleEntries) { Map.emplace(Entry.Role, Entry.Id); }
		return Map;
	}();
	const auto Found = ByRole.find(Role(Id));
	if (Found == ByRole.end())
	{
		return 0;
	}
	// A role listed from its bare part had its kit fitted to the GfxObj itself (the fireplace, the open railing, the
	// pavilion log, #4283): the part draws in its own frame, and a twin Setup mounts the kit on that Setup's part frame
	// (RestingMount), which may lift or turn the part.
	if ((Found->second >> 24) == 0x01)
	{
		return (Id >> 24) == 0x02 ? Found->second : 0;
	}
	return Found->second;
}

/** The part GfxObj a role's kit was fitted to, for a copy retail placed under another id (#4882): the same geometry
 *  as a new record, its collision stripped, which a twin Setup places in its own Resting frame (the toppled
 *  bookcase). `py -m tools.props.pipeline rank --twins` lists the pairs. Any other id is its own. */
inline uint32_t OriginalPart(uint32_t GfxId)
{
	switch (GfxId)
	{
	case 0x0100281A: return 0x010007B1; // Bookcase
	case 0x01003F5B: return 0x01000BB7; // CultistAltar
	case 0x01003F5C: return 0x01001EE1; // Gatestone
	case 0x010028C7: return 0x01001CD6; // FloorGrating
	case 0x01003268: return 0x0100058F; // ChestBody (the Forbidden Chest)
	case 0x01003267: return 0x01000592; // ChestLid (the Forbidden Chest)
	case 0x01002ED8: return 0x0100058F; // Filigree chest body
	case 0x01002ED9:
	case 0x01003F7C: return 0x01000592; // Filigree and reliquary lids
	case 0x0100275F: return 0x010007B5; // Scroll (Magic Scroll, 0x02000B55)
	case 0x01000A20: return 0x0100063F; // ShoLanternVariant (standing Sho Lantern, 0x0200018D)
	default: return GfxId;
	}
}

// A placement whose kit mount is not its fitted Setup's bake against its own, in AC metres and a (w, x, y, z)
// quaternion: retail placed this model in another pose than any Setup's bake.
struct FPartFrame
{
	double Origin[3] = {0, 0, 0};
	double Rotation[4] = {1, 0, 0, 0};
};

inline bool RestingPartFrameOverride(uint32_t Id, FPartFrame& OutFrame)
{
	switch (Id)
	{
	// The knocked-over chair has its own GfxObj (the chair's mesh in that pose): the inverse of retail's own placement
	// of the upright chair on its back (lifted 0.517, quaternion (0.454, 0.891, 0.003, 0.002)), which lands the
	// chair's mesh on this one within 1.4 cm.
	case 0x02000BB4: OutFrame = {{-.0004, -.4183, .3039}, {.454, -.891, -.003, -.002}}; return true;
	default: return false;
	}
}

/**
 * The setup whose lights and particle program a placement takes (#4427): a lit fixture's bare part takes its fitted
 * setup's, standing where that setup's origin would (UAcAuthoredPropComponent::RestingMount), and every other
 * placement its own. Retail
 * places some torches, lamps, fire rings and chandeliers as the bare part, with no light or flame of their own: its
 * rooms were lit by implication, and the fixture reads as lit beside its lit twins. An unlit twin Setup is lit the
 * same way. Static placements only: a server object keeps its own setup's lights under the server's light state, so a
 * dropped Lantern item (weenie 284, on the hanging lantern's Setup) stays dark as in retail.
 */
inline uint32_t EffectsSetup(uint32_t ModelId)
{
	switch (ModelId)
	{
	case 0x01001FEA: return 0x020009A3; // TikiTorch
	case 0x01002611: return 0x02000AB9; // TumerokTorch
	case 0x01001A6E: return 0x02000719; // GharundimLamp
	case 0x0100063F: return 0x0200033A; // ShoLantern
	case 0x01000E5D: return 0x02000354; // FireRing
	case 0x01000697: return 0x0200010B; // OilLamp
	case 0x01000622: return 0x02000081; // Chandelier
	case 0x01000621: return 0x020001BD; // WallLantern, its most placed setup
	case 0x0200010C: return 0x020001BD; // WallLantern, the unlit hanging twin (#4283)
	case 0x01001316: return 0x0200046B; // SewerPipeOutlet bare part
	case 0x01001315: return 0x0200046A; // SewerWallGrate bare part
	default: return ModelId;
	}
}

/** A vessel that stands full of water: its model is empty and the contained-water kit fills it (#4180). */
inline bool HoldsWater(ERole Value)
{
	return Value == ERole::WaterTub || Value == ERole::OpenWell || Value == ERole::WallFountain ||
		Value == ERole::TownFountain || Value == ERole::FountainBasin || Value == ERole::GardenFountain ||
		Value == ERole::ViamontianFountain || Value == ERole::EmpyreanSquareBasin ||
		Value == ERole::EmpyreanSquareFountain || Value == ERole::EmpyreanHexPool;
}

inline bool HasForgeHeat(ERole Value)
{
	return Value == ERole::CookingForge || Value == ERole::SalvagingForge || Value == ERole::AlchemyForge;
}

inline bool IsHearth(ERole Value)
{
	return Value == ERole::Fireplace || Value == ERole::SwampFireplace;
}

/** A fireplace setup that burns a fire program of its own (#4566): its kit burns the full fireplace fire while that
 *  program is lit, in place of its sprites, not the smoulder of a hearth the game lights no fire in. */
inline bool BurnsOwnHearthFire(uint32 Id)
{
	return Id == 0x02000BC8;
}

/**
 * How far from its origin a kit holds the game's fire (0x02000485) as its own, in cm; 0 for none
 * (#3657). The furnace's mouth stands about 1.8 m out, the brazier's bowl 2.2 m up and the Sho
 * forge's coal up to 2.3 m away; a log stack is lit at its own origin, so one beside a furnace never
 * takes the furnace's fire. A fire ring's stands over its centre, up to half a metre up; a
 * stove's in its pit beside the pot, about 0.35 m out (A1A7's, at 1.3x).
 */
inline double FireHostReachCm(ERole Value)
{
	switch (Value)
	{
	case ERole::GharundimSmithFurnace: case ERole::ShoForge: case ERole::StoneBrazier: return 260.;
	case ERole::LogStack: return 50.;
	case ERole::FireRing: case ERole::CookingStove: return 80.;
	// The vat's fire card stands at its origin (#4566).
	case ERole::StoneVat: return 30.;
	// The coal pedestal burns its own fire in its bowl (#4561): the game's, set a hand over the rim, gives way to it.
	case ERole::CoalPedestal: return 70.;
	// The coal braziers burn their own fire in each of their three bowls (#4898): the game's, set on a bowl, gives way
	// to it. Measured to the bowl's fire seat, not the origin (FireHostReachesSeats): retail's, where it set them, stand
	// 11-30 cm over the seats, 1.7-2.4 m from the origin.
	case ERole::CoalBrazier: case ERole::TallBrazier: return 50.;
	default: return 0.;
	}
}

/** Whether FireHostReachCm runs from each of the kit's own fire seats (AcFire::FindPropFire) rather than from its origin:
 *  a kit with several bowls holds only a fire set on one of them, never another fixture's that stands as far off. */
inline bool FireHostReachesSeats(ERole Value)
{
	return Value == ERole::CoalBrazier || Value == ERole::TallBrazier;
}

/** A stone brazier whose fire program burns a magical colour (green, blue or purple): the kit's
 *  fire takes its native light's colour and burns clean, over cold fuel. */
inline bool IsMagicalStoneBrazier(uint32_t Id)
{
	switch (Id)
	{
	case 0x020005B5: case 0x02000629: case 0x0200062A: // green
	case 0x020005B6: case 0x02000626: case 0x02000628: // blue
	case 0x02001A7E: // purple
		return true;
	default: return false;
	}
}

inline bool IsSkeletalForge(uint32_t Id)
{
	const auto Value = Role(Id);
	return HasForgeHeat(Value) || Value == ERole::LockpickForge || Value == ERole::FletchingForge;
}

inline bool IsAnimatedSilk(ERole Value)
{
	return Value == ERole::SilkRise || Value == ERole::SilkRight || Value == ERole::SilkLeft || Value == ERole::SilkArch;
}

/** A fixture the mirror spawns on its runtime rig (a skeletal actor) that still takes an authored kit. */
inline bool HasSkeletalSource(uint32_t Id)
{
	const auto Value = Role(Id);
	// The server's Old Gravestone (34104) and History Shelf (8864) arrive on rigs.
	// Keep the selectable actor and its scripts and replace the visible shell.
	if (IsAnimatedSilk(Value) || Id == 0x02001631 || Id == 0x0200096C)
	{
		return true;
	}
	// The Jojii shrines, the robed guardian statues, the gatestones and the sandstone altar (the Master's
	// Lectern) are also server NPCs (creature weenies), which the mirror spawns on a rig; their landblock
	// copies are static and take the kit the usual way. The monolith is the 'Pillar' creatures too. The lever candle's
	// server switches (wcid 14468, the hidden levers) carry a default animation, so they spawn on a rig too (#4586), as do
	// the fort torch's (the Torch levers, wcid 7323, #4615). The Drudge Bonfire (wcid 35464) spawns on a rig too, and so
	// does the Keh Fire creature that wears the same A-frame (#4777).
	return IsSkeletalForge(Id) || Value == ERole::FarmedSnowPine || Value == ERole::SettlementMarker || Value == ERole::HelpMarker ||
		Value == ERole::BracketCandle || Value == ERole::FortTorch || Value == ERole::DrudgeBonfire ||
		Value == ERole::JojiiShrine || Value == ERole::RobedStatue || Value == ERole::Gatestone ||
		Value == ERole::SandstoneAltar || Value == ERole::DarkCrystalSpire || Value == ERole::StoneSign ||
		Value == ERole::GauntletArena || Value == ERole::FlowerWreath ||
		Value == ERole::MemorialTomb || Value == ERole::FalatacotSarcophagus || Value == ERole::RecluseSarcophagus || Value == ERole::OfferingTable ||
		Value == ERole::FontGuardian || Value == ERole::CreepyStatue || Value == ERole::ArcheryTarget ||
		Value == ERole::TreasureHoard || Value == ERole::StoneBaseLectern || Value == ERole::OlthoiJellyVat ||
		Value == ERole::RockPileLight || Value == ERole::DarkRockPile || Value == ERole::CaveInBoulder ||
		Value == ERole::BurialUrn || Value == ERole::Pumpkin || Value == ERole::Snowman ||
		Value == ERole::WailingStatue || Value == ERole::GuardianSacrificialUrns ||
		Value == ERole::JudgmentStatue || Value == ERole::StatueOfAurlanna ||
		Value == ERole::LairOfHolcha || Value == ERole::PillarOfTheHeart ||
		Value == ERole::DirectivesCache || Value == ERole::DocumentsDesk ||
		Value == ERole::IndecipherableLectern || Value == ERole::LivingTomeLectern ||
		Value == ERole::StonePedestalBrazier || Value == ERole::PlainWoodenKeg ||
		Value == ERole::HolidayGiftBox || Value == ERole::DarkBasaltSlab ||
		// The Creeping Blight's banners are also creatures (wcid 37544), planted for a Player Killer to take.
		IsGreatStandard(Value);
}

/** Roles whose authored mesh already carries their server texture or palette remap (no recolored item fallback). */
inline bool AdmitsRecolored(uint32_t Id)
{
	const auto Value = Role(Id);
	return Value == ERole::ChorizitePillar || Value == ERole::DirectivesCache || Value == ERole::LairOfHolcha;
}

/** Base chromatic hue (degrees), saturation, and retail palette ramp offset of a baked prop whose material
 *  rotates hue at run time from live AC palette shifts via CustomPrimitiveData 19 (cos*sat - 1) and 20 (sin*sat). */
inline bool PaletteTintBase(ERole Value, float& OutBaseHueDeg, float& OutBaseSat, uint32_t& OutRampStart)
{
	if (Value == ERole::DirectivesCache)
	{
		OutBaseHueDeg = 265.2f;
		OutBaseSat = 0.41f;
		OutRampStart = 1792u; // 0x08000DD6 draws from chunk 7 [1792..2048) of 0x040009B2
		return true;
	}
	return false;
}

inline bool IsTable(ERole Value)
{
	return Value == ERole::RoundTable || Value == ERole::RectangularTable ||
		Value == ERole::LargeTable || Value == ERole::SmallTable || Value == ERole::Desk ||
		Value == ERole::LowTable || Value == ERole::LogTable || Value == ERole::SandstoneTable ||
		Value == ERole::InlaidTable || Value == ERole::LongInlaidTable || Value == ERole::RoundInlaidTable ||
		Value == ERole::EmpyreanTable || Value == ERole::DarkEmpyreanTable ||
		Value == ERole::DarkEmpyreanLowTable || Value == ERole::EmpyreanOrnateAltar ||
		Value == ERole::TumerokHideRackDark || Value == ERole::TumerokHideRackTan ||
		Value == ERole::DarkEmpyreanStool || Value == ERole::WoodenPlankShelf ||
		Value == ERole::FletchingTable ||
		Value == ERole::DockLanding || Value == ERole::DockSection || Value == ERole::DockEnd;
}

inline bool IsBoardedDeck(ERole Value)
{
	return Value == ERole::BoardedRamp || Value == ERole::BoardedLanding;
}

inline bool IsLoadTimber(ERole Value)
{
	return IsBoardedDeck(Value) || Value == ERole::DungeonJamb || Value == ERole::DungeonKnee ||
		Value == ERole::DungeonCorner;
}

/** Supporting furniture and flat surfaces that carry resting props (#8444): their visible replacement parts
 *  carry a query-only ECC_Camera body (PrepareCameraBody / SetDrawnWithCameraBody) and release the hidden
 *  retail source from camera queries, so UAcRestingPropSettleComponent traces the Remastered tabletop or
 *  shelf directly instead of skipping a NoCollision replacement over a hidden CameraProxy. */
inline bool IsSupportSurface(ERole Value)
{
	if (IsTable(Value) || IsPlankDock(Value) || IsBoardedDeck(Value))
	{
		return true;
	}
	switch (Value)
	{
	case ERole::OfferingTable:
	case ERole::BrokenTable:
	case ERole::EmpyreanTableBroken:
	case ERole::Bookcase:
	case ERole::Lectern:
	case ERole::DarkEmpyreanLectern:
	case ERole::StoneDais:
	case ERole::CultistAltar:
	case ERole::SandstoneAltar:
	case ERole::StonePedestal:
	case ERole::EmpyreanSmallPedestal:
	case ERole::Crate:
	case ERole::StackedCrates:
	case ERole::TripleCrates:
	case ERole::ClosedBarrel:
	case ERole::Bench:
	case ERole::StoneBench:
	case ERole::PlankBench:
	case ERole::SandstoneBench:
	case ERole::SandstoneSofa:
	case ERole::Stool:
	case ERole::LogStool:
	case ERole::Chair:
	case ERole::OrnateChair:
	case ERole::TumerokChair:
	case ERole::ViamontianChair:
	case ERole::Couch:
	case ERole::Bed:
	case ERole::EmpyreanBed:
	case ERole::Sarcophagus:
	case ERole::FalatacotSarcophagus:
	case ERole::RecluseSarcophagus:
	case ERole::CoffinLid:
	case ERole::MemorialTomb:
	case ERole::TimberRoofedCrypt:
	case ERole::DocumentsDesk:
	case ERole::FlatRock:
	case ERole::SandstoneSlab:
	case ERole::SteppingStoneMed:
	case ERole::SteppingStoneSmall:
	case ERole::DarkBasaltSlab:
	case ERole::TreeStump:
	case ERole::SmallTreeStump:
	case ERole::FloorGrating:
	case ERole::LargeStair:
	case ERole::SmallStair:
	case ERole::BracedTimberStairs:
	case ERole::TimberBridgeStandalone:
	case ERole::TimberBridgeEnd:
	case ERole::TimberBridgeMiddle:
	case ERole::TimberBridgeLongMiddle:
	case ERole::TimberBridgeLongEnd:
	case ERole::TimberBridgeInfill:
	case ERole::TimberBridgeJunction:
		return true;
	default:
		return false;
	}
}

/** The batch-15 food and drink that rest on tables (everything but the giant mucor and the sack). */
inline bool IsBatch15Food(ERole Value)
{
	return Value == ERole::SilverGoblet || Value == ERole::Cookie || Value == ERole::Kebab || Value == ERole::Egg ||
		Value == ERole::GoldenEgg || Value == ERole::Pizza || Value == ERole::UmbrellaDrink ||
		Value == ERole::FriedChicken || Value == ERole::FriedRabbit || Value == ERole::Holtburger ||
		Value == ERole::Gingerbread || Value == ERole::FriedEgg || Value == ERole::VineLeafRoll ||
		Value == ERole::Sandwich || Value == ERole::AleBottle || Value == ERole::TuskerSpitAle ||
		Value == ERole::AngryAle;
}

inline bool IsTableware(ERole Value)
{
	return Value == ERole::Bottle || Value == ERole::Grapes || Value == ERole::TallBottle ||
		Value == ERole::Pitcher || Value == ERole::Mug || Value == ERole::StewBowl ||
		Value == ERole::CheeseWheel || Value == ERole::Candlestick || Value == ERole::ClosedBook ||
		Value == ERole::Paper || Value == ERole::Goblet || Value == ERole::Basin ||
		Value == ERole::Lettuce || Value == ERole::MeatSlab ||
		Value == ERole::PewterCup || Value == ERole::GreenBottle || Value == ERole::PewterPlate ||
		Value == ERole::Tankard || Value == ERole::Chalice || Value == ERole::Ewer || Value == ERole::Platter ||
		Value == ERole::OrnamentalBowl || Value == ERole::Apple ||
		Value == ERole::Scroll || Value == ERole::RolledScroll || Value == ERole::OilLamp || Value == ERole::PotionBottle || Value == ERole::PurpleBook || Value == ERole::GoldRing || Value == ERole::JewelRing || Value == ERole::PlainRing || Value == ERole::Necklace || Value == ERole::RoastFowl || Value == ERole::CakeSlice || Value == ERole::Ham || Value == ERole::Fish ||
		Value == ERole::PavilionFlask || Value == ERole::PavilionJar || Value == ERole::PavilionBottle ||
		Value == ERole::PavilionMortar || Value == ERole::PavilionPot || Value == ERole::PavilionPan ||
		Value == ERole::PavilionBasket || Value == ERole::PavilionArrow ||
		Value == ERole::PavilionArrowheads ||
		Value == ERole::Bellows || Value == ERole::OpenBook || Value == ERole::SmithHammer ||
		Value == ERole::WallGauntlets || Value == ERole::Decanter ||
		Value == ERole::SilkSpool || Value == ERole::GildedSkull || Value == ERole::ScrollCase ||
		Value == ERole::BeerStein || Value == ERole::HoneyJar || Value == ERole::RennetJar ||
		Value == ERole::BakingPan || Value == ERole::Steak || Value == ERole::FishFilet || Value == ERole::Carrot ||
		Value == ERole::Pie || Value == ERole::StuddedTankard || IsBatch15Food(Value) || Value == ERole::ManaOil ||
		Value == ERole::HeavyGrinder || Value == ERole::MetalPress || Value == ERole::TallCoinStack ||
		Value == ERole::NannersBunch || Value == ERole::RabbitCarcass ||
		Value == ERole::FalatacotTomeRed || Value == ERole::FalatacotJournalGreen ||
		Value == ERole::AncientSkull || Value == ERole::WickerBasket ||
		Value == ERole::LockedTome || Value == ERole::Ribcage || Value == ERole::AncientBone ||
		Value == ERole::ZombieHead || Value == ERole::BurunIdol || Value == ERole::TotemTanae ||
		Value == ERole::GharuJug || Value == ERole::AleKeg || Value == ERole::DyePot ||
		Value == ERole::Shovel || Value == ERole::Chisel || Value == ERole::Skewer ||
		Value == ERole::Sausage || Value == ERole::SideOfBeef || Value == ERole::HotPepper ||
		Value == ERole::Pumpkin || Value == ERole::JackOLantern ||
		Value == ERole::PlainWoodenKeg || Value == ERole::LargeGoldenCoin;
}

inline double Noise(double Time, double Seed)
{
	const double Index = std::floor(Time);
	const double Fraction = Time - Index;
	const double Smooth = Fraction * Fraction * (3 - 2 * Fraction);
	const double A = std::sin(Index * 127.1 + Seed) * 43758.5453;
	const double B = std::sin((Index + 1) * 127.1 + Seed) * 43758.5453;
	return (A - std::floor(A)) * (1 - Smooth) + (B - std::floor(B)) * Smooth;
}

inline double Flicker(double Time)
{
	return .6 + .38 * Noise(Time * .8, 3) + .3 * Noise(Time * 4.7, 17) + .14 * Noise(Time * 11.3, 43);
}
}
