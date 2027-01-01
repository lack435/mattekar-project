#include "AcAuthoredPropCatalog.h"

#include "AcBridgeLog.h"
#include "AcCreaturePilotMaterial.h"
#include "AcOlthoiTunnel.h"
#include "AcShoBlackSwan.h"
#include "AcShoFletcher.h"
#include "AcShoGrocer.h"
#include "AcShoInn.h"
#include "AcShoJeweler.h"
#include "AcShoScribe.h"
#include "AcShoSmith.h"
#include "AcShoTower.h"
#include "AcShoTrader.h"
#include "CollisionQueryParams.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "UObject/ObjectKey.h"

static const TCHAR* TimberBridgeModule(AcAuthoredProp::ERole Role)
{
	using AcAuthoredProp::ERole;
	switch (Role)
	{
	case ERole::TimberBridgeStandalone: return TEXT("bridge_02000222");
	case ERole::TimberBridgeEnd: return TEXT("bridge_02000224");
	case ERole::TimberBridgeMiddle: return TEXT("bridge_02000225");
	case ERole::TimberBridgeLongMiddle: return TEXT("bridge_02000E56");
	case ERole::TimberBridgeLongEnd: return TEXT("bridge_02000E58");
	case ERole::TimberBridgeInfill: return TEXT("bridge_02000E5B");
	case ERole::TimberBridgeJunction: return TEXT("bridge_02001B32");
	default: return nullptr;
	}
}

static const TCHAR* SingleBakedPropPart(AcAuthoredProp::ERole Role)
{
	using AcAuthoredProp::ERole;
	switch (Role)
	{
	case ERole::FalatacotSarcophagus: return TEXT("falatacot_sarcophagus");
	case ERole::DungeonJamb: return TEXT("Jamb");
	case ERole::DungeonKnee: return TEXT("Knee");
	case ERole::DungeonCorner: return TEXT("Corner");
	case ERole::BoardedRamp: return TEXT("Ramp");
	case ERole::BoardedLanding: return TEXT("Landing");
	case ERole::RecluseSarcophagus: return TEXT("recluse_sarcophagus");
	case ERole::OfferingTable: return TEXT("offering_table");
	case ERole::FontGuardian: return TEXT("font_guardian");
	case ERole::FalatacotStatueBroken: return TEXT("falatacot_statue_broken");
	case ERole::FalatacotStatueWorn: return TEXT("falatacot_statue_worn");
	case ERole::EmpyreanTable: return TEXT("empyrean_table");
	case ERole::EmpyreanBed: return TEXT("empyrean_bed");
	case ERole::DarkEmpyreanTable: return TEXT("dark_empyrean_table");
	case ERole::DarkEmpyreanLectern: return TEXT("dark_empyrean_lectern");
	case ERole::DarkEmpyreanThrone: return TEXT("dark_empyrean_throne");
	case ERole::StonePedestal: return TEXT("stone_pedestal");
	case ERole::CreepyStatue: return TEXT("creepy_statue");
	case ERole::Wheelbarrow: return TEXT("wheelbarrow");
	case ERole::BrewVat: return TEXT("brew_vat");
	case ERole::Pillory: return TEXT("pillory");
	case ERole::IronMaiden: return TEXT("iron_maiden");
	case ERole::IronCage: return TEXT("iron_cage");
	case ERole::ArcheryTarget: return TEXT("archery_target");
	case ERole::TumerokChair: return TEXT("tumerok_chair");
	case ERole::SewerGrate: return TEXT("sewer_grate");
	case ERole::SewerPipeOutlet: return TEXT("sewer_pipe_outlet");
	case ERole::SewerWallGrate: return TEXT("sewer_wall_grate");
	case ERole::ViamontianChair: return TEXT("viamontian_chair");
	case ERole::DarkEmpyreanLowTable: return TEXT("dark_empyrean_low_table");
	case ERole::EmpyreanOrnateAltar: return TEXT("empyrean_ornate_altar");
	case ERole::EmpyreanSmallPedestal: return TEXT("empyrean_small_pedestal");
	// All three stone shells share one baked atlas and material part.
	case ERole::EmpyreanSquareFountain:
	case ERole::EmpyreanHexPool:
	case ERole::EmpyreanSquareBasin: return TEXT("empyrean_square_basin");
	case ERole::StoneCairn: return TEXT("stone_cairn");
	case ERole::FalatacotObelisk: return TEXT("falatacot_obelisk");
	case ERole::FalatacotBustMonolith: return TEXT("falatacot_bust_monolith");
	case ERole::FalatacotSoulTrap: return TEXT("falatacot_soul_trap");
	case ERole::Gravestone: return TEXT("gravestone");
	case ERole::TumerokHideRackDark: return TEXT("tumerok_hide_rack_dark");
	case ERole::TumerokHideRackTan: return TEXT("tumerok_hide_rack_tan");
	case ERole::HeavyGrinder: return TEXT("heavy_grinder");
	case ERole::MetalPress: return TEXT("metal_press");
	case ERole::TreasureHoard: return TEXT("treasure_hoard");
	case ERole::TallCoinStack: return TEXT("tall_coin_stack");
	case ERole::GardenDrudge: return TEXT("garden_drudge");
	case ERole::NannersBunch: return TEXT("nanners_bunch");
	case ERole::RabbitCarcass: return TEXT("rabbit_carcass");
	case ERole::LogStool: return TEXT("log_stool");
	case ERole::SandbagStack: return TEXT("sandbag_stack");
	case ERole::FurRug: return TEXT("fur_rug");
	case ERole::StoneBaseLectern: return TEXT("stone_base_lectern");
	case ERole::FalatacotTomeRed: return TEXT("falatacot_tome_red");
	case ERole::FalatacotJournalGreen: return TEXT("falatacot_journal_green");
	case ERole::WoodenPlankShelf: return TEXT("wooden_plank_shelf");
	case ERole::TreasureHoardWeapons: return TEXT("treasure_hoard_weapons");
	case ERole::SacrificialBones: return TEXT("sacrificial_bones");
	case ERole::AncientSkull: return TEXT("ancient_skull");
	case ERole::OlthoiJellyVat: return TEXT("olthoi_jelly_vat");
	case ERole::OlthoiIncubator: return TEXT("olthoi_incubator");
	case ERole::NestMound: return TEXT("nest_mound");
	case ERole::DarkEmpyreanStool: return TEXT("dark_empyrean_stool");
	case ERole::LogChair: return TEXT("log_chair");
	case ERole::WickerBasket: return TEXT("wicker_basket");
	case ERole::GravestoneCarved: return TEXT("gravestone_carved");
	case ERole::GravestoneArched: return TEXT("gravestone_arched");
	case ERole::GravestoneSquare: return TEXT("gravestone_square");
	case ERole::GravestoneTall: return TEXT("gravestone_tall");
	case ERole::GravestoneLeafArch: return TEXT("gravestone_leaf_arch");
	case ERole::GravestoneLeafSquare: return TEXT("gravestone_leaf_square");
	case ERole::TombCairnLarge: return TEXT("tomb_cairn_large");
	case ERole::TombCairnSmall: return TEXT("tomb_cairn_small");
	case ERole::RockPileLight: return TEXT("rock_pile_light");
	case ERole::DarkRockPile: return TEXT("dark_rock_pile");
	case ERole::CaveInBoulder: return TEXT("cave_in_boulder");
	case ERole::StackedCobblePile: return TEXT("stacked_cobble_pile");
	case ERole::BurialUrn: return TEXT("burial_urn");
	case ERole::ChoriziteOre: return TEXT("chorizite_ore");
	case ERole::LockedTome: return TEXT("locked_tome");
	case ERole::ArcanePedestal: return TEXT("arcane_pedestal");
	case ERole::Ribcage: return TEXT("ribcage");
	case ERole::AncientBone: return TEXT("ancient_bone");
	case ERole::ZombieHead: return TEXT("zombie_head");
	case ERole::KingVaricci: return TEXT("king_varicci");
	case ERole::BurunIdol: return TEXT("burun_idol");
	case ERole::TotemTanae: return TEXT("totem_tanae");
	case ERole::GharuJug: return TEXT("gharu_jug");
	case ERole::AleKeg: return TEXT("ale_keg");
	case ERole::DyePot: return TEXT("dye_pot");
	case ERole::Shovel: return TEXT("shovel");
	case ERole::Chisel: return TEXT("chisel");
	case ERole::Skewer: return TEXT("skewer");
	case ERole::Sausage: return TEXT("sausage");
	case ERole::SideOfBeef: return TEXT("side_of_beef");
	case ERole::HotPepper: return TEXT("hot_pepper");
	case ERole::Pumpkin: return TEXT("pumpkin");
	case ERole::JackOLantern: return TEXT("jack_o_lantern");
	case ERole::Snowman: return TEXT("snowman");
	case ERole::SandstoneSlab: return TEXT("sandstone_slab");
	case ERole::WailingStatue: return TEXT("wailing_statue");
	case ERole::GuardianSacrificialUrns: return TEXT("guardian_sacrificial_urns");
	case ERole::JudgmentStatue: return TEXT("judgment_statue");
	case ERole::StatueOfAurlanna: return TEXT("statue_of_aurlanna");
	case ERole::LairOfHolcha: return TEXT("lair_of_holcha");
	case ERole::ChorizitePillar: return TEXT("chorizite_pillar");
	case ERole::PillarOfTheHeart: return TEXT("pillar_of_the_heart");
	case ERole::DirectivesCache: return TEXT("directives_cache");
	case ERole::ColosseumVault: return TEXT("colosseum_vault");
	case ERole::TimberRoofedCrypt: return TEXT("timber_roofed_crypt");
	case ERole::CollegiumConveyance: return TEXT("collegium_conveyance");
	case ERole::DocumentsDesk: return TEXT("documents_desk");
	case ERole::IndecipherableLectern: return TEXT("indecipherable_lectern");
	case ERole::LivingTomeLectern: return TEXT("living_tome_lectern");
	case ERole::FletchingTable: return TEXT("fletching_table");
	case ERole::StonePedestalBrazier: return TEXT("stone_pedestal_brazier");
	case ERole::PlainWoodenKeg: return TEXT("plain_wooden_keg");
	case ERole::HolidayGiftBox: return TEXT("holiday_gift_box");
	case ERole::LargeGoldenCoin: return TEXT("large_golden_coin");
	case ERole::MossyHollowLogs: return TEXT("mossy_hollow_logs");
	case ERole::PileOfSticks: return TEXT("pile_of_sticks");
	case ERole::SteppingStoneMed: return TEXT("stepping_stone_med");
	case ERole::SteppingStoneSmall: return TEXT("stepping_stone_small");
	case ERole::DarkBasaltSlab: return TEXT("dark_basalt_slab");
	case ERole::UndeadSlab: return TEXT("undead_slab");
	case ERole::UndeadProne2: return TEXT("undead_prone_2");
	case ERole::UndeadSupine1: return TEXT("undead_supine_1");
	case ERole::UndeadSupine2: return TEXT("undead_supine_2");
	default: return nullptr;
	}
}

static FString PropName(AcAuthoredProp::ERole Role)
{
	using AcAuthoredProp::ERole;
	if (Role == ERole::EmpyreanSquareFountain)
	{
		return TEXT("empyrean_square_fountain");
	}
	if (Role == ERole::EmpyreanHexPool)
	{
		return TEXT("empyrean_hex_pool");
	}
	if (const TCHAR* SinglePart = SingleBakedPropPart(Role))
	{
		return SinglePart;
	}
	switch (Role)
	{
	case ERole::OlthoiAcidBasin: return TEXT("olthoi_acid_basin");
	case ERole::StewCauldronGreen:
	case ERole::StewCauldronBrown:
	case ERole::VioletStew:
	case ERole::AmberStew: return TEXT("camp_pot");
	case ERole::HallPost: return TEXT("timber_post");
	case ERole::BracedTimberStairs: return TEXT("braced_timber_stairs");
	case ERole::HallBrace: return TEXT("timber_brace");
	case ERole::HallCorner: return TEXT("timber_corner");
	case ERole::OlthoiAcidGeyser: return TEXT("olthoi_acid_geyser");
	case ERole::OlthoiDripstoneHanging: return TEXT("olthoi_dripstone_hanging");
	case ERole::OlthoiDripstoneStanding: return TEXT("olthoi_dripstone_standing");
	case ERole::OlthoiFlowstonePair: return TEXT("olthoi_flowstone_pair");
	case ERole::OlthoiCeilingFan: return TEXT("olthoi_ceiling_fan");
	case ERole::OlthoiHiveEgg: return TEXT("olthoi_hive_egg");
	case ERole::OlthoiGroundClaws: return TEXT("olthoi_ground_claws");
	case ERole::RoundTable: return TEXT("round_table");
	case ERole::Stool: return TEXT("stool");
	case ERole::RectangularTable: return TEXT("rectangular_table");
	case ERole::LargeTable: return TEXT("large_table");
	case ERole::EmpyreanTableBroken: return TEXT("empyrean_table_broken");
	case ERole::Bottle: return TEXT("bottle");
	case ERole::Grapes: return TEXT("grapes");
	case ERole::FlowerWreath: return TEXT("flower_wreath");
	case ERole::Fireplace: return TEXT("fireplace");
	case ERole::Connector: return TEXT("connector");
	case ERole::SmallTable: return TEXT("small_table");
	case ERole::TallBottle: return TEXT("tall_bottle");
	case ERole::Pitcher: return TEXT("pitcher");
	case ERole::Mug: return TEXT("mug");
	case ERole::StewBowl: return TEXT("stew_bowl");
	case ERole::CheeseWheel: return TEXT("cheese_wheel");
	case ERole::Candlestick: return TEXT("candlestick");
	case ERole::LooseLog: return TEXT("loose_log");
	case ERole::LogStack: return TEXT("log_stack");
	case ERole::FireRing: return TEXT("fire_ring");
	case ERole::CookingTripod: return TEXT("cooking_tripod");
	case ERole::OpenBarrel: return TEXT("open_barrel");
	case ERole::ClosedBarrel: return TEXT("closed_barrel");
	case ERole::TappedKeg: return TEXT("tapped_keg");
	case ERole::Chandelier: return TEXT("hex_chandelier");
	case ERole::CookingForge: return TEXT("cooking_forge");
	case ERole::Arrow: return TEXT("arrow");
	case ERole::Bookcase: return TEXT("bookcase");
	case ERole::Bread: return TEXT("bread");
	case ERole::Chair: return TEXT("chair");
	case ERole::ChestBody: return TEXT("chest_body");
	case ERole::RunedChestBody: return TEXT("runed_chest_body");
	case ERole::ChestLid: return TEXT("chest_lid");
	case ERole::ClosedBook: return TEXT("closed_book");
	case ERole::Crate: return TEXT("crate");
	case ERole::Desk: return TEXT("desk");
	case ERole::FloorFlask: return TEXT("floor_flask");
	case ERole::Knife: return TEXT("knife");
	case ERole::Paper: return TEXT("paper");
	case ERole::SmallBottle: return TEXT("small_bottle");
	case ERole::StackedCrates: return TEXT("stacked_crates");
	case ERole::Bed: return TEXT("bed");
	case ERole::Basin: return TEXT("basin");
	case ERole::Goblet: return TEXT("goblet");
	case ERole::TallVase: return TEXT("tall_vase");
	case ERole::TripleCrates: return TEXT("triple_crates");
	case ERole::WallLantern: return TEXT("wall_lantern");
	case ERole::Lettuce: return TEXT("lettuce");
	case ERole::MeatSlab: return TEXT("meat_slab");
	case ERole::RailingPost: return TEXT("railing_post");
	case ERole::RailingOpen: return TEXT("railing_open_rail");
	case ERole::RailingPanel: return TEXT("railing_end_panel");
	case ERole::OpenWell: return TEXT("open_well");
	case ERole::PewterCup: return TEXT("pewter_cup");
	case ERole::GreenBottle: return TEXT("green_bottle");
	case ERole::LockpickForge: return TEXT("lockpick_forge");
	case ERole::WaterTub: return TEXT("water_tub");
	case ERole::WallFountain: return TEXT("wall_fountain");
	case ERole::TownFountain: return TEXT("town_fountain");
	case ERole::FountainBasin: return TEXT("fountain_basin");
	case ERole::GardenFountain: return TEXT("garden_fountain");
	case ERole::ViamontianFountain: return TEXT("viamontian_fountain");
	case ERole::ViamontianStreetLamp: return TEXT("viamontian_street_lamp");
	case ERole::SalvagingForge: return TEXT("salvaging_forge");
	case ERole::AlchemyForge: return TEXT("alchemy_forge");
	case ERole::EstateSign: return TEXT("estate_sign");
	case ERole::RoadArrowSign: return TEXT("road_arrow_sign");
	case ERole::HelpMarker: return TEXT("help_marker");
	case ERole::CookingStove: return TEXT("cooking_stove");
	case ERole::RatStake: return TEXT("rat_stake");
	case ERole::BareCupSconce: return TEXT("cup_sconce");
	case ERole::SwampFireplace: return TEXT("swamp_fireplace");
	case ERole::Bonsai: return TEXT("bonsai");
	case ERole::StoneDais: return TEXT("stone_dais");
	case ERole::PewterPlate: return TEXT("pewter_plate");
	case ERole::Tankard: return TEXT("tankard");
	case ERole::Chalice: return TEXT("chalice");
	case ERole::Ewer: return TEXT("ewer");
	case ERole::Platter: return TEXT("platter");
	case ERole::OrnamentalBowl: return TEXT("ornamental_bowl");
	case ERole::Bench: return TEXT("bench");
	case ERole::Amphora: return TEXT("amphora");
	case ERole::Couch: return TEXT("couch");
	case ERole::Apple: return TEXT("apple");
	case ERole::OrangeMushroom: return TEXT("orange_mushroom");
	case ERole::BlueMushroom: return TEXT("blue_mushroom");
	case ERole::Skeleton: return TEXT("skeleton");
	case ERole::Sarcophagus: return TEXT("sarcophagus");
	case ERole::CoffinLid: return TEXT("coffin_lid");
	case ERole::StoneBench: return TEXT("stone_bench");
	case ERole::Throne: return TEXT("throne");
	case ERole::OrnateChair: return TEXT("ornate_chair");
	case ERole::Bedroll: return TEXT("bedroll");
	case ERole::PurpleMushrooms: return TEXT("purple_mushrooms");
	case ERole::GiantParasolMushroom: return TEXT("giant_umbrella_mushroom");
	case ERole::Scroll: return TEXT("scroll");
	case ERole::RolledScroll: return TEXT("rolled_scroll");
	case ERole::Sack: case ERole::CrimsonSack: case ERole::BlackSack: return TEXT("sack");
	case ERole::TiedSack: return TEXT("tied_sack");
	case ERole::Bucket: return TEXT("bucket");
	case ERole::OilLamp: return TEXT("oil_lamp");
	case ERole::PotionBottle: return TEXT("potion_bottle");
	case ERole::PurpleBook: return TEXT("purple_book");
	case ERole::GoldRing: return TEXT("gold_ring");
	case ERole::JewelRing: return TEXT("jewel_ring");
	case ERole::PlainRing: return TEXT("plain_ring");
	case ERole::Necklace: return TEXT("necklace");
	case ERole::RoastFowl: return TEXT("roast_turkey");
	case ERole::CakeSlice: return TEXT("cake_slice");
	case ERole::Ham: return TEXT("ham");
	case ERole::Fish: return TEXT("fish");
	case ERole::Anvil: return TEXT("anvil");
	case ERole::Bellows: return TEXT("bellows");
	case ERole::OpenBook: return TEXT("open_book");
	case ERole::SmithHammer: return TEXT("smith_hammer");
	case ERole::Lectern: return TEXT("lectern");
	case ERole::WallGauntlets: return TEXT("wall_gauntlets");
	case ERole::Decanter: return TEXT("decanter");
	case ERole::TreeStump: return TEXT("tree_stump");
	case ERole::SmallTreeStump: return TEXT("tree_stump_small");
	case ERole::PortalArch: return TEXT("portal_arch");
	case ERole::TravelPack: return TEXT("standing_case");
	case ERole::FloorCushion: return TEXT("floor_pillow");
	case ERole::SilkSpool: return TEXT("silk_spool");
	case ERole::GildedSkull: return TEXT("golden_skull");
	case ERole::ScrollCase: return TEXT("scroll_case");
	case ERole::LifeStoneProng: return TEXT("life_stone_prong");
	case ERole::BeerStein: return TEXT("beer_stein");
	case ERole::HoneyJar: return TEXT("honey_jar");
	case ERole::RennetJar: return TEXT("rennet_jar");
	case ERole::BakingPan: return TEXT("baking_pan");
	case ERole::Steak: return TEXT("steak");
	case ERole::FishFilet: return TEXT("fish_filet");
	case ERole::Carrot: return TEXT("carrot");
	case ERole::SmallTub: return TEXT("small_tub");
	case ERole::JojiiShrine: return TEXT("jojii_shrine");
	case ERole::DryingRack: return TEXT("drying_rack");
	case ERole::CultistAltar: return TEXT("cultist_altar");
	case ERole::Haystack: return TEXT("haystack");
	case ERole::Pie: return TEXT("pie");
	case ERole::LowTable: return TEXT("low_table");
	case ERole::LogTable: return TEXT("log_table");
	case ERole::GharundimUrn: return TEXT("gharundim_urn");
	case ERole::FatVase: return TEXT("fat_vase");
	case ERole::RobedStatue: return TEXT("robed_statue");
	case ERole::StoneVat: return TEXT("stone_vat");
	case ERole::WineRack: return TEXT("wine_rack");
	case ERole::Gatestone: return TEXT("gatestone");
	case ERole::SandstoneAltar: return TEXT("sandstone_lectern");
	case ERole::SandstoneThrone: return TEXT("sandstone_throne");
	case ERole::SandstoneVase: return TEXT("sandstone_stele");
	case ERole::StuddedTankard: return TEXT("tall_urn");
	case ERole::Mucor: return TEXT("mucor");
	case ERole::SilverGoblet: return TEXT("champagne");
	case ERole::MushroomSack: return TEXT("tiriun_cap");
	case ERole::Cookie: return TEXT("cookie");
	case ERole::Kebab: return TEXT("kebab");
	case ERole::Egg: return TEXT("egg");
	case ERole::GoldenEgg: return TEXT("golden_egg");
	case ERole::Pizza: return TEXT("pizza");
	case ERole::UmbrellaDrink: return TEXT("umbrella_drink");
	case ERole::FriedChicken: return TEXT("fried_chicken");
	case ERole::FriedRabbit: return TEXT("fried_rabbit");
	case ERole::Holtburger: return TEXT("holtburger");
	case ERole::Gingerbread: return TEXT("gingerbread");
	case ERole::FriedEgg: return TEXT("fried_egg");
	case ERole::VineLeafRoll: return TEXT("sushi");
	case ERole::Sandwich: return TEXT("sandwich");
	case ERole::AleBottle: return TEXT("ale_bottle");
	case ERole::TuskerSpitAle: return TEXT("ale_bottle_dark");
	case ERole::AngryAle: return TEXT("angry_ale");
	case ERole::ManaOil: return TEXT("mana_oil");
	case ERole::ThorstenArmor: return TEXT("thorsten_armor");
	case ERole::EvisceratorHead: return TEXT("eviscerator_head");
	case ERole::UrsuinRug: return TEXT("ursuin_rug");
	case ERole::GharundimRug: return TEXT("gharundim_rug");
	case ERole::PlankBench: return TEXT("plank_bench");
	case ERole::WeaponRack: return TEXT("weapon_rack");
	case ERole::FloralPedestal: return TEXT("floral_pedestal");
	case ERole::SandstoneTable: return TEXT("sandstone_table");
	case ERole::InlaidTable: return TEXT("inlaid_table");
	case ERole::LongInlaidTable: return TEXT("long_inlaid_table");
	case ERole::RoundInlaidTable: return TEXT("round_inlaid_table");
	case ERole::SandstoneBench: return TEXT("sandstone_bench");
	case ERole::SandstoneSofa: return TEXT("sandstone_sofa");
	case ERole::OctagonalPlanter: return TEXT("octagonal_planter");
	case ERole::MemorialTomb: return TEXT("memorial_tomb");
	case ERole::DisplayBattleAxe: return TEXT("display_battle_axe");
	case ERole::DisplayScimitar: return TEXT("display_scimitar");
	case ERole::DisplaySimi: return TEXT("display_simi");
	case ERole::DisplayLongSword: return TEXT("display_long_sword");
	case ERole::DisplayYari: return TEXT("display_yari");
	case ERole::DisplayDagger: return TEXT("display_dagger");
	// Retail's tall brazier is the coal brazier 1.37x larger: it draws the same meshes (PartMount scales them).
	case ERole::CoalBrazier: case ERole::TallBrazier: return TEXT("coal_brazier");
	case ERole::StoneSign: return TEXT("stone_sign");
	case ERole::BrokenMenhir: return TEXT("menhir_broken");
	case ERole::MenhirStump: return TEXT("menhir_stump");
	case ERole::Candelabra: return TEXT("candelabra");
	case ERole::BrokenTable: return TEXT("broken_table");
	case ERole::GateFrame: return TEXT("gate_frame");
	case ERole::FlatRock: return TEXT("flat_rock");
	case ERole::RockPile: return TEXT("rock_pile");
	case ERole::TikiTorch: return TEXT("tiki_torch");
	case ERole::BrokenCrate: return TEXT("broken_crate");
	case ERole::Wreckage: return TEXT("wreckage");
	case ERole::BronzeGear: return TEXT("bronze_gear");
	case ERole::GildedScrolls: return TEXT("gilded_scrolls");
	case ERole::PwyllsCrown: return TEXT("crown_aluvian");
	case ERole::KojisBeast: return TEXT("helm_sho_beast");
	case ERole::OlthoiHead: return TEXT("olthoi_head");
	case ERole::TumerokTorch: return TEXT("tumerok_torch");
	case ERole::OrbStaff: return TEXT("orb_staff");
	case ERole::MenhirChip: return TEXT("menhir_chip");
	case ERole::IronStove: return TEXT("iron_stove");
	case ERole::CandleTree: return TEXT("candle_tree");
	case ERole::BlueWallTorch: return TEXT("blue_wall_torch");
	case ERole::BracketCandle: return TEXT("bracket_candle");
	case ERole::CoalPedestal: return TEXT("coal_pedestal");
	case ERole::SquareCoalPit: return TEXT("square_coal_pit");
	case ERole::DrudgeBonfire: return TEXT("drudge_bonfire");
	case ERole::LargeStair: return TEXT("large_stair");
	case ERole::SmallStair: return TEXT("small_stair");
	case ERole::FishingRod: return TEXT("fishing_rod");
	case ERole::FishingFishRed: return TEXT("fishing_fish_red");
	case ERole::FishingFishGreen: return TEXT("fishing_fish_green");
	case ERole::FishingFishSilver: return TEXT("fishing_fish_silver");
	case ERole::FishingFishHorizontal: return TEXT("fishing_fish_horizontal");
	case ERole::FishingCatchBlue: return TEXT("fishing_catch_blue");
	case ERole::FishingCatchRed: return TEXT("fishing_catch_red");
	case ERole::FishingCatchGreen: return TEXT("fishing_catch_green");
	case ERole::FishingCatchSilver: return TEXT("fishing_catch_silver");
	case ERole::TealJar: return TEXT("teal_jar");
	case ERole::WorkBoots: return TEXT("work_boots");
	case ERole::WoodenStaff: return TEXT("wooden_staff");
	case ERole::HookedKnife: return TEXT("hooked_knife");
	case ERole::CarvingKnife: return TEXT("carving_knife");
	case ERole::RopeCoil: return TEXT("rope_coil");
	case ERole::PavilionPole: return TEXT("pavilion_pole");
	case ERole::PavilionLantern: return TEXT("pavilion_lantern");
	case ERole::PavilionArrowheads: return TEXT("pavilion_arrowheads");
	case ERole::PavilionArrow: return TEXT("pavilion_arrow");
	case ERole::PavilionFlask: return TEXT("pavilion_flask");
	case ERole::PavilionJar: return TEXT("pavilion_jar");
	case ERole::PavilionBottle: return TEXT("pavilion_bottle");
	case ERole::PavilionMortar: return TEXT("pavilion_mortar");
	case ERole::PavilionPot: return TEXT("pavilion_pot");
	case ERole::PavilionPan: return TEXT("pavilion_pan");
	case ERole::PavilionBasket: return TEXT("pavilion_basket");
	case ERole::PavilionLog: return TEXT("pavilion_log");
	case ERole::ShoForge: return TEXT("sho_forge");
	case ERole::ShoChimney: return TEXT("sho_chimney");
	case ERole::ShoShortStair: return TEXT("sho_short_stair");
	case ERole::ShoLongStair: return TEXT("sho_long_stair");
	case ERole::ShoLantern: case ERole::ShoLanternVariant: return TEXT("sho_wall_lantern");
	default: return FString();
	}
}

static bool HasFloorUnderStepsDeck(const UMeshComponent& Source)
{
	const UWorld* World = Source.GetWorld();
	if (!World)
	{
		return false;
	}
	// Trace straight down beneath both rear deck corners (+82 cm X, +/-78 cm Y) from mid-height (+45 cm)
	// to 22 cm below the stair base (0 cm). Grounded indoor/smithy platforms (e.g. Yaraq) have a floor near
	// Z = 0 under both corners; bridge spans over a drop (e.g. 0x934B) have open air below.
	static const FVector2D Corners[] = {FVector2D(82.0, -78.0), FVector2D(82.0, 78.0)};
	const FTransform& Transform = Source.GetComponentTransform();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(AuthoredPropStepsGround), true);
	Query.AddIgnoredComponent(&Source);
	for (const FVector2D& Corner : Corners)
	{
		const FVector Start = Transform.TransformPosition(FVector(Corner.X, Corner.Y, 45.0));
		const FVector End = Transform.TransformPosition(FVector(Corner.X, Corner.Y, -22.0));
		FHitResult Hit;
		const bool bHit =
			(World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Query) &&
				!Hit.bStartPenetrating && Hit.ImpactNormal.Z >= 0.65f) ||
			(World->LineTraceSingleByChannel(Hit, Start, End, ECC_Camera, Query) &&
				!Hit.bStartPenetrating && Hit.ImpactNormal.Z >= 0.65f);
		if (!bHit)
		{
			return false;
		}
	}
	return true;
}

static FString GharundimSmithStepsPart(const UMeshComponent& Source)
{
	const bool bGrounded = HasFloorUnderStepsDeck(Source);
	const bool bVariant1 = (AcAuthoredPropCatalog::PlacementVariation(Source) & 1u) != 0u;
	if (bGrounded)
	{
		return bVariant1 ? TEXT("body_grounded_v1") : TEXT("body_grounded");
	}
	return bVariant1 ? TEXT("body_v1") : TEXT("body");
}

namespace AcAuthoredPropCatalog
{
bool IsTimberBridge(AcAuthoredProp::ERole Role)
{
	return static_cast<bool>(TimberBridgeModule(Role));
}

uint32 PlacementVariation(const UMeshComponent& Source)
{
	// Movable items keep one model. Static stock varies by absolute position.
	if (Source.IsA<USkeletalMeshComponent>())
	{
		return 0;
	}
	const FVector Absolute = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
	return GetTypeHash(FIntVector(Absolute.GridSnap(1.0))) % 6;
}

static FString SinglePartAtPlacement(AcAuthoredProp::ERole Role, const TCHAR* Part, const UMeshComponent& Source)
{
	using AcAuthoredProp::ERole;
	if (AcAuthoredProp::IsLoadTimber(Role))
	{
		// A four-metre deck bay and a pair of jambs must not pick identical cuts down a run.
		const double Pitch = AcAuthoredProp::IsBoardedDeck(Role) ? 50.0 : 25.0;
		const FVector Place = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
		const int32 Station = FMath::RoundToInt(Place.X / Pitch) + FMath::RoundToInt(Place.Y / Pitch) +
			FMath::RoundToInt(Place.Z / Pitch);
		return FString::Printf(TEXT("%s%d"), Part, (Station % 3 + 3) % 3);
	}
	if (Role == ERole::GravestoneArched || Role == ERole::GravestoneSquare || Role == ERole::GravestoneTall)
	{
		const uint32 Variant = PlacementVariation(Source) % (Role == ERole::GravestoneTall ? 2u : 3u);
		if (Variant != 0)
		{
			return FString(Part) + (Variant == 1 ? TEXT("_b") : TEXT("_c"));
		}
	}
	return FString(Part);
}

static TArray<FString> BookcaseParts(uint32 Identity, const UMeshComponent& Source)
{
	if (Identity == 0x0200096C || Identity == 0x01001EE3 || Identity == 0x02001205 || Identity == 0x0100357A)
	{
		// Project absolute position onto both axes of the case. Advance the stack
		// even for a rotated bank, or a second row directly behind the first.
		const bool bHistory = Identity == 0x0200096C || Identity == 0x01001EE3;
		const FVector Position = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
		const FVector Local = Source.GetComponentQuat().UnrotateVector(Position);
		const int32 Column = FMath::RoundToInt((Local.X - Local.Y) / (bHistory ? 150.0 : 155.0));
		const int32 Floor = FMath::RoundToInt(Position.Z / 200.0);
		const int32 Layout = ((Column + Floor) % 5 + 5) % 5;
		const FString Prefix = bHistory ? TEXT("Library_History_") : TEXT("Library_Wave_");
		TArray<FString> Parts{Prefix + TEXT("Hewn"), Prefix + TEXT("Trim")};
		if (!bHistory)
		{
			Parts.Add(Prefix + TEXT("Stone"));
		}
		Parts.Add(Prefix + FString::FromInt(Layout));
		return Parts;
	}
	// The other upright uses four frame and shelf kits. Its fallen twins reuse frame 0.
	if (Identity == 0x02000183 || Identity == 0x010007B1)
	{
		// Advance by one per case width. Stagger successive two-high stacks so a
		// third tier does not repeat the first. Both passes need absolute positions
		// because the world origin can shift while the meshes load.
		const FVector Position = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
		const int32 Column = FMath::RoundToInt(Position.X / 164.) + FMath::RoundToInt(Position.Y / 164.);
		const int32 Row = FMath::RoundToInt(Position.Z / 200.);
		static constexpr int32 RowOffsets[] = {0, 2, 1, 3};
		const FString Prefix = FString::Printf(TEXT("Handmade_%d_"), (Column + RowOffsets[Row & 3]) & 3);
		return {Prefix + TEXT("Frame"), Prefix + TEXT("0"), Prefix + TEXT("1"), Prefix + TEXT("2"), Prefix + TEXT("3")};
	}
	if (Identity == 0x02000BAF)
	{
		// Two fallen layouts keyed by absolute position at the case's 192 cm fallen length
		// (divides a 192 m landblock evenly so paired cases in shared room 02C2 always differ).
		const FVector Position = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
		const int32 Tile = FMath::FloorToInt(Position.X / 192.) + FMath::FloorToInt(Position.Y / 192.);
		const int32 Row = FMath::RoundToInt(Position.Z / 200.);
		static constexpr int32 RowOffsets[] = {0, 2, 1, 3};
		return {TEXT("Handmade_0_Frame"), ((Tile + RowOffsets[Row & 3]) & 1) ? TEXT("Handmade_BAF_1") : TEXT("Handmade_BAF_0")};
	}
	if (Identity == 0x02000BB0)
	{
		return {TEXT("Handmade_0_Frame"), TEXT("Handmade_BB0")};
	}
	if (Identity == 0x02000BB1)
	{
		return {TEXT("Handmade_0_Frame"), TEXT("Handmade_BB1")};
	}
	return {TEXT("oak__0"), TEXT("shelf-pages__0"), TEXT("shelf-leather__0"), TEXT("shelf-leather__1"), TEXT("shelf-leather__2"), TEXT("shelf-leather__3"), TEXT("shelf-leather__4"), TEXT("shelf-leather__5"), TEXT("shelf-leather__6"), TEXT("shelf-leather__7"), TEXT("shelf-leather__8"), TEXT("shelf-leather__9")};
}

TArray<FString> PropParts(uint32 Identity, const UMeshComponent* RoomShell, const UMeshComponent& Source)
{
	using AcAuthoredProp::ERole;
	const ERole Role = AcAuthoredProp::Role(Identity);
	if (const TCHAR* SinglePart = SingleBakedPropPart(Role))
	{
		return {SinglePartAtPlacement(Role, SinglePart, Source)};
	}
	if (Role == ERole::FarmedSnowPine)
	{
		return {(PlacementVariation(Source) % 2) == 0 ? TEXT("woodsman-farmed-pine-a") : TEXT("woodsman-farmed-pine-b")};
	}
	if (Role == ERole::FloorGrating)
	{
		// Ten-metre panels alternate along the gallery. World rebasing must preserve their wear.
		const FVector Absolute = Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation);
		const int32 Station = FMath::RoundToInt(Absolute.X / 1000.) + FMath::RoundToInt(Absolute.Y / 1000.)
			+ FMath::RoundToInt(Absolute.Z / 1000.) + 1;
		return {FString::Printf(TEXT("GratingWear%d"), (Station % 3 + 3) % 3)};
	}
	if (TimberBridgeModule(Role))
	{
		return {TEXT("oak"), TEXT("iron"), TEXT("hemp"), TEXT("cut"), TEXT("tread")};
	}
	switch (Role)
	{
	case ERole::SettlementMarker: return {TEXT("Column"), TEXT("Figure")};
	case ERole::VioletStew: return {TEXT("fired_clay"), TEXT("crooked_ladle"), TEXT("violet_stew")};
	case ERole::StewCauldronGreen: return {TEXT("fired_clay"), TEXT("crooked_ladle"), TEXT("green_stew")};
	// The original role name predates identification of ADE's blue-green broth.
	case ERole::StewCauldronBrown: return {TEXT("fired_clay"), TEXT("crooked_ladle"), TEXT("teal_stew")};
	case ERole::AmberStew: return {TEXT("fired_clay"), TEXT("crooked_ladle"), TEXT("amber_stew")};
	case ERole::GauntletArena:
		return {TEXT("Flagstone"), TEXT("OpalShell"), TEXT("OpalCore"), TEXT("OpalPolish")};
	case ERole::CrystalRing:
		return {TEXT("Plate"), TEXT("Rim"), TEXT("RubyShell"), TEXT("RubyCore"), TEXT("RubyPolish"),
			TEXT("CobaltShell"), TEXT("CobaltCore"), TEXT("CobaltPolish"),
			TEXT("EmeraldShell"), TEXT("EmeraldCore"), TEXT("EmeraldPolish")};
	case ERole::DockRamp: return {TEXT("ramp")};
	case ERole::DockLanding: return {TEXT("landing")};
	case ERole::DockSection: return {TEXT("section")};
	case ERole::DockEnd: return {TEXT("end")};
	// One mesh each in the Drudge kit's one finish: timber and iron are told apart by vertex colour.
	case ERole::HallPost: return {TEXT("timber_post")};
	case ERole::BracedTimberStairs: return {TEXT("braced_timber_stairs")};
	case ERole::HallBrace: return {TEXT("timber_brace")};
	case ERole::HallCorner: return {TEXT("timber_corner")};
	case ERole::OlthoiAcidBasin: return {TEXT("structure"), TEXT("bowl"), TEXT("pool"), TEXT("bubbles"), TEXT("vapor"),
		TEXT("cradle"), TEXT("risers"), TEXT("network_left"), TEXT("network_right"), TEXT("roots")};
	case ERole::OlthoiAcidGeyser: return {TEXT("floor_body"), TEXT("floor_plates"), TEXT("ceiling_body"),
		TEXT("ceiling_plates"), TEXT("cuff"), TEXT("liquid")};
	case ERole::OlthoiDripstoneHanging: return {TEXT("hanging_body"), TEXT("hanging_rims"), TEXT("hanging_glow")};
	case ERole::OlthoiDripstoneStanding: return {TEXT("standing_body"), TEXT("standing_rims"), TEXT("standing_glow")};
	case ERole::OlthoiHiveEgg: return {TEXT("chitin"), TEXT("brood"), TEXT("lining"), TEXT("gel"), TEXT("mucus")};
	case ERole::OlthoiGroundClaws: return {TEXT("claws")};
	case ERole::OlthoiFlowstonePair: return {TEXT("hanging_calcite"), TEXT("hanging_resin"), TEXT("standing_calcite"),
		TEXT("standing_resin"), TEXT("hanging_bead")};
	case ERole::OlthoiCeilingFan:
		if (RoomShell && RoomShell->ComponentHasTag(AcOlthoiTunnel::SingleArmYTag))
		{
			return {TEXT("fan_arm_calcite"), TEXT("fan_arm_resin")};
		}
		return {TEXT("fan_junction_calcite"), TEXT("fan_junction_resin")};
	case ERole::FlamePillar:
	case ERole::DarkCrystalSpire: return {TEXT("Part00")};
	case ERole::SilkRise:
	case ERole::SilkRight:
	case ERole::SilkLeft:
	case ERole::SilkArch:
		return {TEXT("Part00"), TEXT("Part01"), TEXT("Part02"), TEXT("Part03")};
	case ERole::StandingLantern: return {TEXT("iron"), TEXT("glass"), TEXT("flame")};
	// The fire itself is the fire kit's (UAcFireComponent); these are the fixture and its fuel.
	case ERole::StoneBrazier: return {TEXT("stone"), TEXT("fuel"), TEXT("ember")};
	case ERole::FireRing: return {TEXT("stone"), TEXT("soot"), TEXT("char"), TEXT("ember")};
	// The curb, clay and coals in the hearth's finishes, the pot and loaf in their own baked one.
	case ERole::CookingStove: return {TEXT("stone"), TEXT("soot"), TEXT("char"), TEXT("ember"), TEXT("clay"), TEXT("pot")};
	// Poles and lashing, then what hangs (UpdateHangingKettle): rope and sling, rings, lip, kettle, stew.
	case ERole::CookingTripod:
		return {TEXT("oak"), TEXT("dark"), TEXT("dark__hang"), TEXT("iron"), TEXT("edge"), TEXT("kettle"), TEXT("stew")};
	case ERole::FortTorch: return {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")};
	// One baked piece; the lit stake's fire is the fire kit's (UAcFireplaceFireComponent).
	case ERole::RatStake: return {TEXT("stake")};
	// The torch kit without its flame, and the cup without a fire (#3852).
	case ERole::BareWallTorch: return {TEXT("wood"), TEXT("iron"), TEXT("twine")};
	case ERole::BareCupSconce: return {TEXT("sconce")};
	case ERole::FortBrazier: return {TEXT("iron"), TEXT("char"), TEXT("ember"), TEXT("flame")};
	case ERole::ShoInnStair:
	case ERole::ShoBlackSwanStair:
	case ERole::ShoGrocerStair:
	case ERole::ShoTowerInnerStair:
	case ERole::ShoTowerEntryStair:
	case ERole::ShoJewelerStair:
	case ERole::GharundimHangingLantern:
	case ERole::ShoForge: case ERole::ShoChimney: case ERole::ShoShortStair:
	case ERole::ShoLongStair: case ERole::ShoLantern: case ERole::ShoLanternVariant:
	case ERole::GharundimLamp: case ERole::GharundimSmithFurnace:
	case ERole::GharundimSmithTreads: return {TEXT("body")};
	case ERole::GharundimSmithSteps: return {GharundimSmithStepsPart(Source)};
	// Tableware from the Meshy batch (art-lab remastered-props batch-01-tableware): one baked part each, the same
	// model the matching portable item draws when held (AcItemReplacementComponent).
	case ERole::Bottle: return {TEXT("bottle")};
	case ERole::Mug: return {TEXT("mug")};
	case ERole::Goblet: return {TEXT("goblet")};
	case ERole::PewterCup: return {TEXT("cup")};
	case ERole::PewterPlate: return {TEXT("plate")};
	case ERole::FloorFlask: return {TEXT("flagon")};
	case ERole::TallBottle: return {TEXT("tall_bottle")};
	case ERole::SmallBottle: return {TEXT("small_bottle")};
	case ERole::GreenBottle: return {TEXT("green_bottle")};
	case ERole::Pitcher: return {TEXT("pitcher")};
	case ERole::StewBowl: return {TEXT("stew_bowl")};
	case ERole::Basin: return {TEXT("basin")};
	case ERole::Candlestick: return {TEXT("candlestick")};
	case ERole::CheeseWheel: return {TEXT("cheese_wheel")};
	case ERole::Bread: return {TEXT("bread")};
	case ERole::Grapes: return {TEXT("grapes")};
	case ERole::Knife: return {TEXT("knife")};
	case ERole::Tankard: return {TEXT("tankard")};
	case ERole::Chalice: return {TEXT("chalice")};
	case ERole::Ewer: return {TEXT("ewer")};
	case ERole::Platter: return {TEXT("platter")};
	case ERole::OrnamentalBowl: return {TEXT("ornamental_bowl")};
	// Store goods from the Meshy batch (art-lab remastered-props batch-02-store-goods), one baked part each.
	case ERole::ClosedBook: return {TEXT("closed_book")};
	case ERole::Paper: return {TEXT("paper")};
	case ERole::Crate: return {TEXT("crate")};
	case ERole::StackedCrates: return {TEXT("stacked_crates")};
	case ERole::TripleCrates: return {TEXT("triple_crates")};
	case ERole::ClosedBarrel: return {TEXT("closed_barrel")};
	case ERole::OpenBarrel: return {TEXT("open_barrel")};
	case ERole::TallVase: return {TEXT("tall_vase")};
	case ERole::MeatSlab: return {TEXT("meat_slab")};
	case ERole::PavilionFlask: return {TEXT("glass"), TEXT("metal")};
	case ERole::PavilionJar: return {TEXT("pavilion_jar")};
	case ERole::PavilionBottle: return {TEXT("pavilion_bottle")};
	case ERole::PavilionMortar: return {TEXT("pavilion_mortar")};
	case ERole::PavilionPot: return {TEXT("pavilion_pot")};
	case ERole::PavilionPan: return {TEXT("pavilion_pan")};
	case ERole::PavilionBasket: return {TEXT("pavilion_basket")};
	// Furniture from the Meshy batch (batch-03-furniture), one baked part each; the tables' tops stay at retail's.
	case ERole::Chair: return {TEXT("chair")};
	case ERole::Bookcase: return BookcaseParts(Identity, Source);
	case ERole::RoundTable: return {TEXT("round_table")};
	case ERole::RectangularTable: return {TEXT("rectangular_table")};
	case ERole::LargeTable: return {TEXT("large_table")};
	case ERole::SmallTable: return {TEXT("small_table")};
	case ERole::Bed: return {TEXT("bed")};
	case ERole::Stool: return {TEXT("stool")};
	case ERole::Desk: return {TEXT("desk")};
	// Batch-04 household goods, dungeon growths and remains, and the remaining cooperage and firewood.
	case ERole::Bench: return {TEXT("bench")};
	case ERole::Amphora: return {TEXT("amphora")};
	case ERole::Couch: return {TEXT("couch")};
	case ERole::Apple: return {TEXT("apple")};
	case ERole::OrangeMushroom: return {TEXT("orange_mushroom")};
	case ERole::BlueMushroom: return {TEXT("blue_mushroom")};
	case ERole::Skeleton: return {TEXT("skeleton")};
	// Batch-05 tombs, seats and cave fungi.
	case ERole::Sarcophagus: return {TEXT("sarcophagus")};
	case ERole::CoffinLid: return {TEXT("coffin_lid")};
	case ERole::StoneBench: return {TEXT("stone_bench")};
	case ERole::Throne: return {TEXT("throne")};
	case ERole::OrnateChair: return {TEXT("ornate_chair")};
	case ERole::Bedroll: return {TEXT("bedroll")};
	case ERole::PurpleMushrooms: return {TEXT("purple_mushrooms")};
	case ERole::GiantParasolMushroom: return {TEXT("giant_umbrella_mushroom")};
	// Batch-06 town market goods and fixtures. The tub and well are empty vessels: their water is the
	// contained-water kit's (UAcContainedWaterComponent, #4180).
	case ERole::Scroll: return {TEXT("scroll")};
	case ERole::RolledScroll: return {TEXT("rolled_scroll")};
	case ERole::Sack: case ERole::CrimsonSack: case ERole::BlackSack: return {TEXT("sack")};
	case ERole::TiedSack: return {TEXT("tied_sack")};
	case ERole::Bucket: return {TEXT("bucket")};
	case ERole::OilLamp: return {TEXT("oil_lamp")};
	case ERole::PotionBottle: return {TEXT("body")};
	case ERole::PurpleBook: return {TEXT("purple_book")};
	case ERole::GoldRing: return {TEXT("gold_ring")};
	case ERole::JewelRing: return {TEXT("jewel_ring")};
	case ERole::PlainRing: return {TEXT("plain_ring")};
	case ERole::Necklace: return {TEXT("necklace")};
	case ERole::RoastFowl: return {TEXT("roast_turkey")};
	case ERole::CakeSlice: return {TEXT("cake_slice")};
	case ERole::Ham: return {TEXT("ham")};
	case ERole::Fish: return {TEXT("fish")};
	// Batch-11 smithy and shop goods.
	case ERole::Anvil: return {TEXT("anvil")};
	case ERole::Bellows: return {TEXT("bellows")};
	case ERole::OpenBook: return {TEXT("open_book")};
	case ERole::SmithHammer: return {TEXT("smith_hammer")};
	case ERole::Lectern: return {TEXT("lectern")};
	case ERole::WallGauntlets: return {TEXT("wall_gauntlets")};
	case ERole::Decanter: return {TEXT("decanter")};
	case ERole::TreeStump: return {TEXT("tree_stump")};
	case ERole::SmallTreeStump: return {TEXT("tree_stump_small")};
	// Batch-12 town curios.
	case ERole::PortalArch: return {TEXT("portal_arch")};
	case ERole::TravelPack: return {TEXT("standing_case")};
	case ERole::FloorCushion: return {TEXT("floor_pillow")};
	case ERole::SilkSpool: return {TEXT("silk_spool")};
	case ERole::GildedSkull: return {TEXT("golden_skull")};
	case ERole::ScrollCase: return {TEXT("scroll_case")};
	case ERole::LifeStoneProng: return {TEXT("life_stone_prong")};
	// Batch-13 kitchen goods and town fixtures.
	case ERole::BeerStein: return {TEXT("beer_stein")};
	case ERole::HoneyJar: return {TEXT("honey_jar")};
	case ERole::RennetJar: return {TEXT("rennet_jar")};
	case ERole::BakingPan: return {TEXT("baking_pan")};
	case ERole::Steak: return {TEXT("steak")};
	case ERole::FishFilet: return {TEXT("fish_filet")};
	case ERole::Carrot: return {TEXT("carrot")};
	case ERole::SmallTub: return {TEXT("small_tub")};
	case ERole::JojiiShrine: return {TEXT("jojii_shrine")};
	// The rack, then the row of dried fish stitched from one Meshy fish onto retail's fish card.
	case ERole::DryingRack: return {TEXT("drying_rack"), TEXT("drying_fish")};
	case ERole::CultistAltar: return {TEXT("cultist_altar")};
	case ERole::Haystack: return {TEXT("haystack")};
	// Batch-14 ruins and curios.
	case ERole::Pie: return {TEXT("pie")};
	case ERole::LowTable: return {TEXT("low_table")};
	case ERole::LogTable: return {TEXT("log_table")};
	case ERole::GharundimUrn: return {TEXT("gharundim_urn")};
	case ERole::FatVase: return {TEXT("fat_vase")};
	case ERole::RobedStatue: return {TEXT("robed_statue")};
	case ERole::StoneVat: return {TEXT("stone_vat")};
	// The rack, then its bottles laid into retail's slots from one Meshy bottle of each colour.
	case ERole::WineRack: return {TEXT("wine_rack"), TEXT("wine_bottle"), TEXT("wine_bottle_purple")};
	case ERole::Gatestone: return {TEXT("gatestone")};
	case ERole::SandstoneAltar: return {TEXT("sandstone_lectern")};
	case ERole::SandstoneThrone: return {TEXT("sandstone_throne")};
	case ERole::SandstoneVase: return {TEXT("sandstone_stele")};
	case ERole::StuddedTankard: return {TEXT("tall_urn")};
	// Batch-15 food and drink.
	case ERole::Mucor: return {TEXT("mucor")};
	case ERole::SilverGoblet: return {TEXT("champagne")};
	case ERole::MushroomSack: return {TEXT("tiriun_cap")};
	case ERole::Cookie: return {TEXT("cookie")};
	case ERole::Kebab: return {TEXT("kebab")};
	case ERole::Egg: return {TEXT("egg")};
	case ERole::GoldenEgg: return {TEXT("golden_egg")};
	case ERole::Pizza: return {TEXT("pizza")};
	case ERole::UmbrellaDrink: return {TEXT("umbrella_drink")};
	case ERole::FriedChicken: return {TEXT("fried_chicken")};
	case ERole::FriedRabbit: return {TEXT("fried_rabbit")};
	case ERole::Holtburger: return {TEXT("holtburger")};
	case ERole::Gingerbread: return {TEXT("gingerbread")};
	case ERole::FriedEgg: return {TEXT("fried_egg")};
	case ERole::VineLeafRoll: return {TEXT("sushi")};
	case ERole::Sandwich: return {TEXT("sandwich")};
	case ERole::AleBottle: return {TEXT("ale_bottle")};
	case ERole::TuskerSpitAle: return {TEXT("ale_bottle_dark")};
	case ERole::AngryAle: return {TEXT("angry_ale")};
	case ERole::ManaOil: return {TEXT("mana_oil")};
	case ERole::ThorstenArmor: return {TEXT("thorsten_armor")};
	case ERole::EvisceratorHead: return {TEXT("eviscerator_head")};
	case ERole::UrsuinRug: return {TEXT("ursuin_rug")};
	case ERole::GharundimRug: return {TEXT("gharundim_rug")};
	case ERole::PlankBench: return {TEXT("plank_bench")};
	// The empty rack, then the accepted weapon items placed where retail's weapons stand (rack_weapons.py).
	case ERole::WeaponRack: return {TEXT("weapon_rack"), TEXT("weapon_rack_spears"), TEXT("weapon_rack_sword"),
		TEXT("weapon_rack_scimitars")};
	case ERole::FloralPedestal: return {TEXT("floral_pedestal")};
	case ERole::SandstoneTable: return {TEXT("sandstone_table")};
	case ERole::InlaidTable: return {TEXT("inlaid_table")};
	case ERole::LongInlaidTable: return {TEXT("long_inlaid_table")};
	case ERole::RoundInlaidTable: return {TEXT("round_inlaid_table")};
	case ERole::SandstoneBench: return {TEXT("sandstone_bench")};
	case ERole::SandstoneSofa: return {TEXT("sandstone_sofa")};
	case ERole::OctagonalPlanter: return {TEXT("octagonal_planter")};
	case ERole::MemorialTomb: return {TEXT("memorial_tomb")};
	case ERole::DisplayBattleAxe: return {TEXT("display_battle_axe")};
	case ERole::DisplayScimitar: return {TEXT("display_scimitar")};
	case ERole::DisplaySimi: return {TEXT("display_simi")};
	case ERole::DisplayLongSword: return {TEXT("display_long_sword")};
	case ERole::DisplayYari: return {TEXT("display_yari")};
	case ERole::DisplayDagger: return {TEXT("display_dagger")};
	// The iron, the coals' ember paint split off to glow (split_embers.py; the baked material's '_embers'), and the
	// ceiling mount modelled in Blender where Meshy's sat crooked (brazier_mount.py).
	case ERole::CoalBrazier: case ERole::TallBrazier:
		return {TEXT("coal_brazier"), TEXT("coal_brazier_embers"), TEXT("coal_brazier_mount")};
	case ERole::StoneSign: return {TEXT("stone_sign")};
	case ERole::BrokenMenhir: return {TEXT("menhir_broken")};
	case ERole::MenhirStump: return {TEXT("menhir_stump")};
	case ERole::Candelabra: return {TEXT("candelabra")};
	case ERole::BrokenTable: return {TEXT("broken_table")};
	case ERole::EmpyreanTableBroken: return {TEXT("skin"), TEXT("core")};
	case ERole::GateFrame: return {TEXT("gate_frame")};
	case ERole::FlatRock: return {TEXT("flat_rock")};
	case ERole::RockPile: return {TEXT("rock_pile")};
	case ERole::TikiTorch: return {TEXT("tiki_torch")};
	case ERole::BrokenCrate: return {TEXT("broken_crate")};
	case ERole::Wreckage: return {TEXT("wreckage")};
	case ERole::BronzeGear: return {TEXT("bronze_gear")};
	case ERole::GildedScrolls: return {TEXT("gilded_scrolls")};
	case ERole::PwyllsCrown: return {TEXT("crown_aluvian")};
	case ERole::KojisBeast: return {TEXT("helm_sho_beast")};
	case ERole::OlthoiHead: return {TEXT("olthoi_head")};
	case ERole::TumerokTorch: return {TEXT("tumerok_torch")};
	case ERole::OrbStaff: return {TEXT("orb_staff")};
	case ERole::MenhirChip: return {TEXT("menhir_chip")};
	// The iron drum, and the coal bed in its firebox split off to glow (stove_embers.py; the baked material's '_embers').
	case ERole::IronStove: return {TEXT("iron_stove"), TEXT("iron_stove_embers")};
	case ERole::CandleTree: return {TEXT("candle_tree")};
	case ERole::BlueWallTorch: return {TEXT("blue_wall_torch")};
	case ERole::BracketCandle: return {TEXT("bracket_candle")};
	// The stone and iron, and the coal bed split off to glow and breathe (stove_embers.py; the baked material's '_embers').
	case ERole::CoalPedestal: return {TEXT("coal_pedestal"), TEXT("coal_pedestal_embers")};
	// The pedestal's bowl and coal bed cut off its post (coal_pit_from_pedestal.py): '__pit' parts wear the
	// pedestal's own materials and maps, so its coals breathe too.
	case ERole::SquareCoalPit: return {TEXT("coal_pedestal__pit"), TEXT("coal_pedestal_embers__pit")};
	case ERole::DrudgeBonfire: return {TEXT("drudge_bonfire")};
	case ERole::WaterTub: return {TEXT("water_tub")};
	case ERole::OpenWell: return {TEXT("open_well")};
	// The basin is first: its water stands in the first part's frame. The face is the block up the wall.
	case ERole::WallFountain: return {TEXT("wall_fountain_basin"), TEXT("wall_fountain_face")};
	case ERole::TownFountain: return {TEXT("town_fountain")};
	case ERole::FountainBasin: return {TEXT("fountain_basin")};
	case ERole::GardenFountain: return {TEXT("garden_fountain")};
	// The basin ring is first (the water stands in its frame); the column of heads stands in its pool.
	case ERole::ViamontianFountain: return {TEXT("viamontian_fountain_basin"), TEXT("viamontian_fountain_column")};
	case ERole::ViamontianStreetLamp: return {TEXT("pole"), TEXT("lantern")};
	case ERole::LooseLog: return {TEXT("loose_log")};
	case ERole::LogStack: return {TEXT("log_stack")};
	case ERole::TappedKeg: return {TEXT("tapped_keg")};
	case ERole::EstateSign: return {TEXT("oak"), TEXT("iron"), TEXT("paint")};
	case ERole::RoadArrowSign: return {TEXT("body")};
	case ERole::BlightStandard:
	case ERole::HandStandard:
	case ERole::WebStandard:
	case ERole::BloodStandard:
	case ERole::HelpMarker: return {TEXT("Part00")};
	case ERole::SwampFireplace: return {TEXT("mortar"), TEXT("hearth"), TEXT("stone"), TEXT("hood"),
		TEXT("soot"), TEXT("ash"), TEXT("char"), TEXT("ember"), TEXT("moss")};
	case ERole::Bonsai: return {TEXT("bark"), TEXT("ceramic"), TEXT("soil"), TEXT("moss"), TEXT("leaf")};
	case ERole::StoneDais: return {TEXT("stone")};
	case ERole::TealJar: return {TEXT("glass"), TEXT("body")};
	case ERole::FlowerWreath:
	case ERole::WorkBoots: case ERole::WoodenStaff:
	case ERole::PavilionPole: case ERole::PavilionLantern:
	case ERole::PavilionArrowheads: case ERole::PavilionArrow: case ERole::PavilionLog:
	case ERole::HookedKnife: case ERole::CarvingKnife: case ERole::RopeCoil:
		return {TEXT("body")};
	case ERole::FishingRod: case ERole::FishingFishRed: case ERole::FishingFishGreen:
	case ERole::FishingFishSilver: case ERole::FishingFishHorizontal: case ERole::FishingCatchBlue:
	case ERole::FishingCatchRed: case ERole::FishingCatchGreen: case ERole::FishingCatchSilver:
		return {TEXT("body")};
	case ERole::Fireplace: return {TEXT("mortar"), TEXT("hearth"), TEXT("stone"), TEXT("wood"),
		TEXT("soot"), TEXT("ash"), TEXT("char"), TEXT("ember")};
	case ERole::Connector: return {TEXT("mortar"), TEXT("stone")};
	// The ceiling plate is its own payload (#4281): it stays put while the rest swings, and rises with a longer
	// chain. AcAuthoredPropChandelier.cpp reads the plate as the parts from AcChandelierPlateFirstPart.
	case ERole::Chandelier: return {TEXT("iron"), TEXT("edge"), TEXT("chain"), TEXT("wood"),
		TEXT("fuel"), TEXT("brace"), TEXT("fitting"), TEXT("plate-iron"), TEXT("plate-edge"), TEXT("plate-fitting")};
	case ERole::CookingForge: return {TEXT("mortar"), TEXT("arch"), TEXT("stone"), TEXT("wood"),
		TEXT("soot"), TEXT("clay"), TEXT("coal"), TEXT("iron"), TEXT("brace"), TEXT("fitting")};
	case ERole::Arrow: return {TEXT("crate-oak__0"), TEXT("steel__0"), TEXT("cord__0"), TEXT("feather__0"), TEXT("dark__0")};
	case ERole::ChestBody: case ERole::RunedChestBody: case ERole::ChestLid: return {TEXT("forged")};
	case ERole::WallLantern: return {TEXT("iron"), TEXT("edge"), TEXT("glass"), TEXT("fuel"), TEXT("flame")};
	case ERole::Lettuce: return {TEXT("leaf"), TEXT("stem")};
	case ERole::RailingPost: case ERole::RailingOpen: case ERole::RailingPanel:
		return {TEXT("oak"), TEXT("iron"), TEXT("fitting")};
	case ERole::LockpickForge: return {TEXT("mortar"), TEXT("stone"), TEXT("iron"), TEXT("soot"), TEXT("arch")};
	case ERole::SalvagingForge: return {TEXT("mortar"), TEXT("stone"), TEXT("iron"), TEXT("arch"),
		TEXT("soot"), TEXT("crucible"), TEXT("brace"), TEXT("fitting"), TEXT("coal")};
	case ERole::AlchemyForge: return {TEXT("mortar"), TEXT("stone"), TEXT("wood"), TEXT("iron"),
		TEXT("arch"), TEXT("crucible"), TEXT("brace"), TEXT("fitting"), TEXT("liquid")};
	default: return {TEXT("oak")};
	}
}

FTransform OrientPart(AcAuthoredProp::ERole Role, const FString& Part, const FTransform& Mount)
{
	// Quarter turns show different fire marks without inflating the settle box into nearby torches.
	// Keep the ladle near its original bearing.
	using AcAuthoredProp::ERole;
	double Yaw = 0.0;
	switch (Role)
	{
	case ERole::VioletStew:
		Yaw = Part == TEXT("fired_clay") ? 90.0 : -12.0;
		break;
	case ERole::StewCauldronGreen:
		Yaw = Part == TEXT("fired_clay") ? 180.0 : 16.0;
		break;
	case ERole::StewCauldronBrown:
		Yaw = Part == TEXT("fired_clay") ? 0.0 : -3.0;
		break;
	case ERole::AmberStew:
		Yaw = Part == TEXT("fired_clay") ? -90.0 : 8.0;
		break;
	default:
		return Mount;
	}
	return FTransform(FRotator(0.0, Yaw, 0.0)) * Mount;
}

FString PropAsset(AcAuthoredProp::ERole Role, const FString& Part)
{
	if (Role == AcAuthoredProp::ERole::Bookcase && Part.StartsWith(TEXT("Library_")))
	{
		return TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/LibraryCases/SM_") + Part;
	}
	if (Role == AcAuthoredProp::ERole::Bookcase && Part.StartsWith(TEXT("Handmade_")))
	{
		return TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/Bookcase4174/SM_") + Part;
	}
	if (Role == AcAuthoredProp::ERole::MenhirStump)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/DarkCrags/cleft-menhir/StaticMeshes/cleft-menhir");
	}
	if (Role == AcAuthoredProp::ERole::FarmedSnowPine)
	{
		return FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/FarmedPines/%s/StaticMeshes/%s"), *Part, *Part);
	}
	if (Role == AcAuthoredProp::ERole::GauntletArena || Role == AcAuthoredProp::ERole::CrystalRing)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/CrystalPlatforms/SM_") + Part;
	}
	if (AcAuthoredProp::IsPlankDock(Role))
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Docks/SM_dock_") + Part;
	}
	if (const TCHAR* Module = TimberBridgeModule(Role))
	{
		return FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TimberBridge/SM_%s_%s"), Module, *Part);
	}
	if (Role == AcAuthoredProp::ERole::FloorGrating)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/IronGrating/SM_") + Part;
	}
	if (Role == AcAuthoredProp::ERole::OlthoiAcidGeyser)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidGeyser/SM_") + Part;
	}
	if (Role == AcAuthoredProp::ERole::OlthoiAcidBasin)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/SM_") + Part;
	}
	if (AcAuthoredProp::IsLoadTimber(Role))
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/LoadTimber/SM_") + Part;
	}
	if (Role == AcAuthoredProp::ERole::HallPost || Role == AcAuthoredProp::ERole::HallBrace ||
		Role == AcAuthoredProp::ERole::HallCorner || Role == AcAuthoredProp::ERole::BracedTimberStairs)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/SM_") + Part;
	}
	if (AcAuthoredProp::IsOlthoiRoomFixture(Role))
	{
		if (Role == AcAuthoredProp::ERole::OlthoiGroundClaws)
		{
			return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGroundClaws/SM_") + Part;
		}
		if (Role == AcAuthoredProp::ERole::OlthoiHiveEgg)
		{
			return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveEgg/SM_") + Part;
		}
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveDripstone/SM_") + Part;
	}
	if (AcAuthoredProp::IsGreatStandard(Role))
	{
		const TCHAR* Name = Role == AcAuthoredProp::ERole::BlightStandard ? TEXT("blight-standard") :
			Role == AcAuthoredProp::ERole::HandStandard ? TEXT("great-hand") :
			Role == AcAuthoredProp::ERole::WebStandard ? TEXT("great-web") : TEXT("great-flame");
		return FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/TornHangings/%s/StaticMeshes/%s"), Name, Name);
	}
	if (Role == AcAuthoredProp::ERole::HelpMarker)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/HelpMarker/SM_HelpMarker");
	}
	if (Role == AcAuthoredProp::ERole::RoadArrowSign)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/RoadArrowSign/SM_RoadArrowSign");
	}
	if (Role == AcAuthoredProp::ERole::StoneBrazier)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StoneBrazier/SM_") + Part;
	}
	if (Role == AcAuthoredProp::ERole::StandingLantern)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/StandingLantern/SM_") + Part;
	}
	if (Role == AcAuthoredProp::ERole::FlamePillar)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/FlamePillar/SM_FlamePillar");
	}
	if (Role == AcAuthoredProp::ERole::DarkCrystalSpire)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicCrystallinePillars/volcanic_glass_obelisk");
	}
	if (AcAuthoredProp::IsAnimatedSilk(Role))
	{
		using AcAuthoredProp::ERole;
		const TCHAR* Shape = Role == ERole::SilkRise ? TEXT("rise") : Role == ERole::SilkRight ? TEXT("right") :
			Role == ERole::SilkLeft ? TEXT("left") : TEXT("arch");
		const FString Name = FString::Printf(TEXT("silk-%s-%s"), Shape, *Part);
		return TEXT("/Game/Mattekar/Rendition/WorldArt/SilkWebs/") + Name + TEXT("/StaticMeshes/") + Name;
	}
	if (Role == AcAuthoredProp::ERole::SettlementMarker)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/SettlementPortalMarker/SM_") + Part;
	}
	const TCHAR* ShoIdentity = nullptr;
	switch (Role)
	{
	case AcAuthoredProp::ERole::ShoInnStair: return FString(AcShoInn::AssetRoot) + TEXT("SM_stair_020002FE");
	case AcAuthoredProp::ERole::ShoJewelerStair: return FString(AcShoJeweler::AssetRoot) + TEXT("SM_stair_02000291");
	case AcAuthoredProp::ERole::ShoBlackSwanStair: return FString(AcShoBlackSwan::AssetRoot) + TEXT("SM_stair_02000303");
	case AcAuthoredProp::ERole::ShoGrocerStair: return FString(AcShoGrocer::AssetRoot) + TEXT("SM_stair_0200030C");
	case AcAuthoredProp::ERole::ShoTowerInnerStair: return FString(AcShoTower::AssetRoot) + TEXT("SM_stair_020002F7");
	case AcAuthoredProp::ERole::ShoTowerEntryStair: return FString(AcShoTower::AssetRoot) + TEXT("SM_stair_020002F8");
	case AcAuthoredProp::ERole::ShoScribeEntryStair: return FString(AcShoScribe::AssetRoot) + TEXT("SM_fixture_02000300");
	case AcAuthoredProp::ERole::ShoScribeInnerStair: return FString(AcShoScribe::AssetRoot) + TEXT("SM_fixture_02000301");
	case AcAuthoredProp::ERole::ShoTraderStair316: return FString(AcShoTrader::AssetRoot) + TEXT("SM_fixture_02000316");
	case AcAuthoredProp::ERole::ShoTraderStair317: return FString(AcShoTrader::AssetRoot) + TEXT("SM_fixture_02000317");
	case AcAuthoredProp::ERole::ShoTraderStair318: return FString(AcShoTrader::AssetRoot) + TEXT("SM_fixture_02000318");
	case AcAuthoredProp::ERole::ShoFletcherStairAC5: return FString(AcShoFletcher::AssetRoot) + TEXT("SM_fixture_01000AC5");
	case AcAuthoredProp::ERole::ShoFletcherStairAC6: return FString(AcShoFletcher::AssetRoot) + TEXT("SM_fixture_01000AC6");
	case AcAuthoredProp::ERole::ShoFletcherStairAC7: return FString(AcShoFletcher::AssetRoot) + TEXT("SM_fixture_01000AC7");
	case AcAuthoredProp::ERole::ShoFletcherStairACA: return FString(AcShoFletcher::AssetRoot) + TEXT("SM_fixture_01000ACA");
	case AcAuthoredProp::ERole::ShoFletcherStairACB: return FString(AcShoFletcher::AssetRoot) + TEXT("SM_fixture_01000ACB");
	case AcAuthoredProp::ERole::ShoFletcherStairACC: return FString(AcShoFletcher::AssetRoot) + TEXT("SM_fixture_01000ACC");
	case AcAuthoredProp::ERole::ShoFletcherStairACD: return FString(AcShoFletcher::AssetRoot) + TEXT("SM_fixture_01000ACD");
	default: break;
	}
	switch (Role)
	{
	case AcAuthoredProp::ERole::ShoForge: ShoIdentity = TEXT("010009CD"); break;
	case AcAuthoredProp::ERole::ShoChimney: ShoIdentity = TEXT("010009CE"); break;
	case AcAuthoredProp::ERole::ShoShortStair: ShoIdentity = TEXT("020002EF"); break;
	case AcAuthoredProp::ERole::ShoLongStair: ShoIdentity = TEXT("020002F0"); break;
	case AcAuthoredProp::ERole::ShoLantern: case AcAuthoredProp::ERole::ShoLanternVariant:
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Lighting/SM_wall_lantern");
	default: break;
	}
	if (ShoIdentity)
	{
		return FString(AcShoSmith::InteriorRoot) + TEXT("SM_fixture_") + ShoIdentity;
	}
	if (Role == AcAuthoredProp::ERole::GharundimHangingLantern)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/HangingLantern/SM_HangingLantern");
	}
	if (Role == AcAuthoredProp::ERole::GharundimSmithSteps)
	{
		if (Part == TEXT("body_grounded_v1"))
		{
			return TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/SM_VendorSteps_Grounded_V1");
		}
		if (Part == TEXT("body_grounded"))
		{
			return TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/SM_VendorSteps_Grounded");
		}
		return Part == TEXT("body_v1")
			? TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/SM_VendorSteps_V1")
			: TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/SM_VendorSteps");
	}
	// The vendor steps' two-tread cut (no deck), from the same recipe: its parts share the steps' Setup frame.
	if (Role == AcAuthoredProp::ERole::GharundimSmithTreads)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/SM_VendorTreads");
	}
	if (Role == AcAuthoredProp::ERole::GharundimSmithFurnace)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/SM_Furnace");
	}
	if (Role == AcAuthoredProp::ERole::ViamontianStreetLamp)
	{
		const FString Name = TEXT("viamontian-lamp-") + Part;
		return TEXT("/Game/Mattekar/Rendition/WorldArt/StreetLamps/") + Name + TEXT("/StaticMeshes/") + Name;
	}
	if (Role == AcAuthoredProp::ERole::GharundimLamp)
	{
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/SM_LampPost");
	}
	if (Role == AcAuthoredProp::ERole::FortTorch || Role == AcAuthoredProp::ERole::BareWallTorch)
	{
		return FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Part;
	}
	if (Role == AcAuthoredProp::ERole::FortBrazier)
	{
		return FString(TEXT("/Game/Mattekar/Rendition/WorldArt/SharedFortifications/SM_brazier_")) + Part;
	}
	if (Role == AcAuthoredProp::ERole::FletchingForge)
	{
		return TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/SM_fletching_forge");
	}
	return FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_")) +
		PropName(Role) + TEXT("_") + Part.Replace(TEXT("-"), TEXT("_"));
}

FString LightProfilePath(AcAuthoredProp::ERole Role)
{
	switch (Role)
	{
	case AcAuthoredProp::ERole::WallLantern:
		return TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/LP_WallLantern");
	case AcAuthoredProp::ERole::GharundimLamp:
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/LP_LampPost");
	case AcAuthoredProp::ERole::GharundimHangingLantern:
		return TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/HangingLantern/LP_HangingLantern");
	default:
		return FString();
	}
}

FString RoleMaterialOverridePath(AcAuthoredProp::ERole Role)
{
	switch (Role)
	{
	case AcAuthoredProp::ERole::CrimsonSack:
		return TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_baked_crimson_sack");
	case AcAuthoredProp::ERole::BlackSack:
		return TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/M_baked_black_sack");
	default:
		return FString();
	}
}

FCreaturePayloadMaterialSpec CreaturePayloadMaterial(AcAuthoredProp::ERole Role)
{
	if (AcAuthoredProp::IsUndeadCorpse(Role))
	{
		return {
			TEXT("undead"),
			true,
			FLinearColor(0.3095f, 0.5850f, 0.0062f, 0.0076f),
			FLinearColor(0.4632f, 0.2200f, 0.0082f, 0.0070f),
			TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_undead_corpse_BaseColor.T_undead_corpse_BaseColor"),
			TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_undead_corpse_Normal.T_undead_corpse_Normal")
		};
	}
	return {};
}

UMaterialInterface* ResolveCreaturePropMaterial(UWorld* World, AcAuthoredProp::ERole Role)
{
	const FCreaturePayloadMaterialSpec Spec = CreaturePayloadMaterial(Role);
	if (!World || !Spec.Directory || !Spec.Directory[0])
	{
		return nullptr;
	}
	static TMap<FObjectKey, TMap<FName, TWeakObjectPtr<UMaterialInstanceDynamic>>> Cache;
	const FObjectKey WorldKey(World);
	const FName DirKey(Spec.Directory);
	TMap<FName, TWeakObjectPtr<UMaterialInstanceDynamic>>& ByDir = Cache.FindOrAdd(WorldKey);
	if (const TWeakObjectPtr<UMaterialInstanceDynamic>* Existing = ByDir.Find(DirKey))
	{
		if (UMaterialInstanceDynamic* Alive = Existing->Get())
		{
			return Alive;
		}
	}
	for (auto It = Cache.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.RemoveCurrent();
		}
	}
	const FString PayloadDir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("Mattekar/CreaturePayloads"), Spec.Directory);
	FString Error;
	UMaterialInstanceDynamic* Material = AcLoadCreaturePilotMaterial(PayloadDir, Error);
	if (!Material)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("Missing shared creature prop material %s (%s); retaining source visuals"),
			*PayloadDir, *Error);
		return nullptr;
	}
	if (Spec.BaseColorOverridePath && Spec.BaseColorOverridePath[0])
	{
		if (UTexture2D* BaseOverride = LoadObject<UTexture2D>(nullptr, Spec.BaseColorOverridePath))
		{
			Material->SetTextureParameterValue(TEXT("BaseColor"), BaseOverride);
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("Missing corpse BaseColor override %s; keeping living creature map"),
				Spec.BaseColorOverridePath);
		}
	}
	if (Spec.NormalMapOverridePath && Spec.NormalMapOverridePath[0])
	{
		if (UTexture2D* NormalOverride = LoadObject<UTexture2D>(nullptr, Spec.NormalMapOverridePath))
		{
			Material->SetTextureParameterValue(TEXT("NormalMap"), NormalOverride);
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("Missing corpse NormalMap override %s; keeping living creature map"),
				Spec.NormalMapOverridePath);
		}
	}
	if (Spec.bDarkenEyes)
	{
		Material->SetScalarParameterValue(TEXT("DeadEyeDarken"), 1.0f);
		Material->SetVectorParameterValue(TEXT("DeadEyeRect1"), Spec.EyeRect1);
		Material->SetVectorParameterValue(TEXT("DeadEyeRect2"), Spec.EyeRect2);
	}
	Cache.FindOrAdd(WorldKey).Add(DirKey, Material);
	return Material;
}

FString RoadSignMaterialPath(uint32 WeenieClassId)
{
	return FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/RoadArrowSign/MI_Sign_%u"), WeenieClassId);
}
}
