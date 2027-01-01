#pragma once

#include "HAL/Platform.h"

/**
 * Every custom primitive data slot AcBridge writes, with what it holds and the material parameter that reads it.
 *
 * A slot has no owner of its own: the same number means different things on different materials, which is safe only
 * while no mesh is written by two systems. Three kinds of writer reach meshes they did not make:
 * - the actor-wide passes: FixtureGlow (every small mesh of a lamp), InteriorAmbient (every mesh in a building room
 *   and on a mirrored object) and TextureScroll (every static mesh of a sliding floor);
 * - WinterAffinity, on every snowy outdoor placement;
 * - the presentation owners, which copy all of a hidden source's slots onto the pieces drawn in its place.
 * A mesh attached to such an actor whose material reads one of those slots as something else must be marked with
 * AcOwnPrimitiveData (FixtureGlow and InteriorAmbient skip it), or take a free slot. The lamp glow once took the snow
 * off street lamps this way (#9562). Overlaps known to be harmless today are noted beside their slots.
 *
 * The material scripts in ue/Tools keep their own copy of the numbers. A slot saved in a material cannot move
 * without rebuilding that material.
 */
namespace AcPrimitiveDataSlots
{
	// ---- Slots the passes above write onto meshes they did not make ----

	/** A fixture's glow (FixtureEmissiveBoost in the runtime content masters, FixtureGlow in M_StreetLamps,
	 *  LampFixtureGlow in M_lamp_glass). Meshes tagged MattekarLampGlow drive slot 0 themselves and are skipped. */
	inline constexpr int32 FixtureGlow = 0;
	/** The ambient glow of a building room, or of a character at night (InteriorCellAmbient).
	 *  Overlaps BiomeWinterRole: a fern standing in a building room would turn brown in Winter. Harmless: retail stands
	 *  ferns only in sealed dungeon rooms, which take no ambient. Overlaps MineralBank: see there. */
	inline constexpr int32 InteriorAmbient = 1;
	/** Retail texture scrolling, UV repeats per second (TextureScrollU, TextureScrollV). Overlaps MineralVault: see there. */
	inline constexpr int32 TextureScrollU = 8;
	inline constexpr int32 TextureScrollV = 9;
	/** A placement's winter snow, 0-1 (WinterCapAffinity in the cap masters, WinterAffinity in the vegetation).
	 *  Overlaps WallSide and MineralVault: see there. */
	inline constexpr int32 WinterAffinity = 12;

	// ---- Slot 0 on a mesh whose own system drives it ----

	/** Authored lamp glass and flame, following their light (LampGlow). */
	inline constexpr int32 LampGlow = 0;
	/** Sho lantern glass and forge coal: 1 lit, 0 out (HeatEnabled). */
	inline constexpr int32 HeatEnabled = 0;
	/** M_WinterRoofSnow: how much of the snow slab shows (RoofSnowWeight). The slab is marked AcOwnPrimitiveData. */
	inline constexpr int32 RoofSnowWeight = 0;
	/** Dissolve of seasonal and town dressing (DressingFade, ShadeFade). */
	inline constexpr int32 DressingFade = 0;
	/** Winter fittings: where in its swing a hanging piece starts (WinterSwingPhase). */
	inline constexpr int32 WinterSwingPhase = 0;
	/** M_AppleBlossom: how far the tree is in bloom (BlossomWindow). */
	inline constexpr int32 BlossomWindow = 0;
	/** M_BarnStraw: 1-2 is bedding packed into a dungeon floor, 0 a barn's hay (ChamberStraw). */
	inline constexpr int32 ChamberStraw = 0;
	/** M_AcPortalRemasteredFlow: accent, settle and straighten in slots 0-2 (CollapseAccent and the like). */
	inline constexpr int32 PortalCollapse = 0;

	/** Winter lantern wick and glass: the lamp schedule and flicker (WinterLanternGlow). */
	inline constexpr int32 WinterLanternGlow = 1;
	/** M_EarthenPlaster, M_WaterWornLimestone: 1 on an upper storey turns off the bedding band (UpperStorey). */
	inline constexpr int32 UpperStorey = 2;

	// ---- Ground cover (M_BiomeFoliage, M_SpringFlowers; the ferns read the winter role) ----
	// Slot 2 is M_BiomeFoliage's winter sway radius, which AcVegetationWindDomain finds by parameter name.

	/** 1 on grass, 0 on herbs that share its material (BiomeGrassSurface). */
	inline constexpr int32 BiomeGrassSurface = 0;
	/** EAcBiomeWinterRole (BiomeWinterRole). Overlaps InteriorAmbient: see there. */
	inline constexpr int32 BiomeWinterRole = 1;
	/** 1 on the lawn clumps that carry flower heads (BiomeLawnFlowers). */
	inline constexpr int32 BiomeLawnFlowers = 3;
	/** 1 once settled Winter is baked into the instance transforms (BiomeWinterPoseBaked). */
	inline constexpr int32 BiomeWinterPoseBaked = 4;

	// ---- Particles and effect volumes; all marked AcOwnPrimitiveData or skipped by class ----

	/** A particle's opacity, also the haze lens's (ParticleOpacity, NativeOpacity). Runtime base materials keep 0 and 1
	 *  for FixtureGlow and InteriorAmbient. */
	inline constexpr int32 ParticleOpacity = 2;
	/** M_AcRemasteredGeyser: a wisp's stable seed (GeyserSeed). */
	inline constexpr int32 GeyserSeed = 3;
	/** The steam's base mist, or a burst puff's age (GeyserMist, BurstAge). */
	inline constexpr int32 GeyserPhase = 4;
	/** M_AcFireBurst: 1 for a dungeon vent's burst (BurstVent). */
	inline constexpr int32 BurstVent = 6;
	/** M_AcRemasteredHaze, beside ParticleOpacity (HazeSeed, HazeRadius). The tomb's haze lenses carry no
	 *  AcOwnPrimitiveData mark; harmless, as nothing reads slots 0 and 1 there. */
	inline constexpr int32 HazeSeed = 3;
	inline constexpr int32 HazeRadius = 4;
	/** M_AcGlowSphere. */
	inline constexpr int32 GlowSphereRed = 0;
	inline constexpr int32 GlowSphereGreen = 1;
	inline constexpr int32 GlowSphereBlue = 2;
	inline constexpr int32 GlowSphereRadius = 3;
	inline constexpr int32 GlowSphereSeed = 4;
	inline constexpr int32 GlowSphereDrift = 5;
	/** M_AcDarkVolume; the box corners take three slots each. */
	inline constexpr int32 DarkVolumeRadius = 0;
	inline constexpr int32 DarkVolumeBoxMin = 1;
	inline constexpr int32 DarkVolumeBoxMax = 4;
	inline constexpr int32 DarkVolumeOpacity = 7;

	// ---- Generated dungeon rock ----

	/** A quartz vein on a wall (bank) or ceiling (vault): the origin and spread in four slots, then the strike and
	 *  seed in three from MineralStrikeOffset (MineralOrigin, MineralStrike, VaultOrigin, VaultStrike).
	 *  Overlaps nearly every slot from 0 to 14. Harmless: InteriorAmbient, WinterAffinity and TextureScroll never reach a
	 *  sealed dungeon wall, FixtureGlow reaches only meshes on a fixture's own actor, and the shader ignores every
	 *  other slot while the seed is 0. */
	inline constexpr int32 MineralBank = 0;
	inline constexpr int32 MineralVault = 8;
	inline constexpr int32 MineralStrikeOffset = 4;

	// ---- Placements and props ----

	/** The placement's seed for its stone's variation (SandstonePlacementSeed). */
	inline constexpr int32 SandstoneSeed = 7;
	/** Vissidal stone on a shared mesh. Coral is the default, jade is 1, turquoise is 2. */
	inline constexpr int32 ReefPigment = 10;
	/** 1 lets the shared runtime master, which also draws props and characters, read instance float 2 as a scenery
	 *  flower's root cover (WinterGroundFlower). */
	inline constexpr int32 GroundFlower = 11;
	/** Hanging cloth: which way its room lies, +1 or -1 (WallSide). Overlaps WinterAffinity, which outdoor banners and
	 *  the scarlet hanging over a door receive. Harmless: the cloth reads only the sign, and the snow is never negative. */
	inline constexpr int32 WallSide = 12;
	/** Spring variant, wetland pigment or mound climate, on disjoint meshes (SpringPalette, BankPalette, GiantPalette,
	 *  MoundPalette, OliveFork, GoldenSwampTree). */
	inline constexpr int32 SpringPalette = 13;
	/** An outdoor crest banner's share of the sky light (OutdoorSkyShare). Slot 14 is also the broadleaf trees' winter
	 *  sway radius, which AcVegetationWindDomain finds by parameter name; no mesh reads both. */
	inline constexpr int32 OutdoorSkyShare = 14;
	/** A broadleaf that turns in Autumn (AutumnCrown). Slot 16 is those trees' WinterPoseBaked, found by name. */
	inline constexpr int32 AutumnCrown = 15;
	/** A water lily that fades in Autumn (LilyAutumn). Its own slot, so ponds never count as leaf-drift crowns. */
	inline constexpr int32 WaterLilyAutumn = 17;
	/** M_chest_stained_oak: 1 on the lid (IsLid). */
	inline constexpr int32 ChestLid = 18;
	/** A palette-tinted prop's hue shift (PaletteCosDelta, PaletteSinFactor). */
	inline constexpr int32 PaletteCosDelta = 19;
	inline constexpr int32 PaletteSinFactor = 20;
	// Slot 21 is M_SilkScreen's idle sway, which AcVegetationWindDomain finds by parameter name.
	/** The share of the sky light a painted snow cap adds for itself, on a mesh lit for its walls (WinterCapSkyFill). */
	inline constexpr int32 WinterCapSkyFill = 22;
	/** 1 lets a season retire the whole placement (SeasonVanishAllowed). */
	inline constexpr int32 SeasonVanishAllowed = 23;
	/** M_dock: bay, shore edge, trim and end in slots 24-27. */
	inline constexpr int32 DockBay = 24;
	/** The winter snow of a roof under its snow layer, which takes WinterAffinity off it: the painted cap keeps this much
	 *  on the pitches too steep for the layer (WinterCapSteepAffinity).
	 *  Its own slot: docks take a snow layer too, and read 24-27. */
	inline constexpr int32 WinterSteepAffinity = 28;
	/** M_WorkedOakLeaf: stable per-leaf board permutation key assigned at spawn from the stationary door actor and piece
	 *  index so paired leaves never mirror knots and wood grain never jumps while swinging (DoorLeafSeed). */
	inline constexpr int32 DoorLeafSeed = 29;
	/** How strongly the metal of a character's worn garments reflects varied surroundings (WornReflection). */
	inline constexpr int32 WornReflection = 30;
}
