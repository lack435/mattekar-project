#include "AcWorldEntryAssets.h"

#include "AcMapAtlas.h"
#include "AcSeasonAssets.h"

TArray<FSoftObjectPath> AcWorldEntryAssets::Gather()
{
	// Grouped by the owner that loads each one on its first in-world tick.
	static const TCHAR* const Paths[] =
	{
		// First in the queue, for opening character creation while the rest loads (AcCharacterPreviewStage loads it there).
		TEXT("/Game/Mattekar/UI/M_PreviewFigure.M_PreviewFigure"),
		TEXT("/Game/Mattekar/UI/M_UiSoftLight.M_UiSoftLight"),
		// UAcWeatherDomain: atmosphere, precipitation rig and horizon fill.
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcVolumetricCloud.M_AcVolumetricCloud"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcCloudShadows.M_AcCloudShadows"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcLightningBolt.M_AcLightningBolt"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcRainCurtain.M_AcRainCurtain"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcRainbow.M_AcRainbow"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcGroundWindWisp.M_AcGroundWindWisp"),
		TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"),
		TEXT("/Game/Mattekar/Weather/M_AcWeatherOccludedSprite.M_AcWeatherOccludedSprite"),
		TEXT("/Game/Mattekar/Weather/M_AcWeatherRainSprite.M_AcWeatherRainSprite"),
		TEXT("/Game/Mattekar/Weather/M_AcWeatherSnowSprite.M_AcWeatherSnowSprite"),
		TEXT("/Game/Mattekar/Weather/M_AcWeatherDustSprite.M_AcWeatherDustSprite"),
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherRain.NS_AcWeatherRain"),
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherSnow.NS_AcWeatherSnow"),
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherDust.NS_AcWeatherDust"),
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherAsh.NS_AcWeatherAsh"),
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherRainCollision.NS_AcWeatherRainCollision"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcHorizonFill.M_AcHorizonFill"),
		TEXT("/Game/Mattekar/Weather/NS_AcFireflies.NS_AcFireflies"),
		TEXT("/Game/Mattekar/Weather/NS_AcFireflyPulse.NS_AcFireflyPulse"),
		// UAcLightingController: moons, the Remastered sky and sun rays.
		TEXT("/Game/Mattekar/RuntimeContent/MPC_AcLighting.MPC_AcLighting"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoon.M_AcMoon"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonGlow.M_AcMoonGlow"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonHalo.M_AcMoonHalo"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonAtmosphere.M_AcMoonAtmosphere"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonRemastered.M_AcMoonRemastered"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcSkyStarsRemastered.M_AcSkyStarsRemastered"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcSkyDust.M_AcSkyDust"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcSkyMeteor.M_AcSkyMeteor"),
		TEXT("/Game/Mattekar/Rendition/Sky/Authored/remastered-sky-dust.remastered-sky-dust"),
		TEXT("/Game/Mattekar/Rendition/Sky/Authored/rezarel-remastered-disc-albedo.rezarel-remastered-disc-albedo"),
		TEXT("/Game/Mattekar/Rendition/Sky/Authored/rezarel-remastered-disc-surface.rezarel-remastered-disc-surface"),
		TEXT("/Game/Mattekar/Rendition/Sky/Authored/albarel-remastered-disc-albedo.albarel-remastered-disc-albedo"),
		TEXT("/Game/Mattekar/Rendition/Sky/Authored/albarel-remastered-disc-surface.albarel-remastered-disc-surface"),
		TEXT("/Game/Mattekar/Rendition/Sky/Authored/albarel-remastered-disc-storm.albarel-remastered-disc-storm"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcSunRays.M_AcSunRays"),
		// UAcEffectsDomain: ground-contact and wading particles, runtime particle masters.
		TEXT("/Game/Mattekar/Weather/NS_AcContactDust.NS_AcContactDust"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactAsh.NS_AcContactAsh"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactLeaves.NS_AcContactLeaves"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactWet.NS_AcContactWet"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactSnow.NS_AcContactSnow"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactMud.NS_AcContactMud"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactWater.NS_AcContactWater"),
		TEXT("/Game/Mattekar/Weather/NS_AcContactGrass.NS_AcContactGrass"),
		TEXT("/Game/Mattekar/Weather/NS_AcWadingSpray.NS_AcWadingSpray"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleClip.M_RuntimeParticleClip"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleClipAlpha.M_RuntimeParticleClipAlpha"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleClipAdditive.M_RuntimeParticleClipAdditive"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleClipFading.M_RuntimeParticleClipFading"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleOpaque.M_RuntimeParticleOpaque"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleMasked.M_RuntimeParticleMasked"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleTranslucent.M_RuntimeParticleTranslucent"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleAdditive.M_RuntimeParticleAdditive"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeParticleAdditiveLit.M_RuntimeParticleAdditiveLit"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/Haze/M_AcRemasteredHaze.M_AcRemasteredHaze"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/Fire/M_AcFireBurst.M_AcFireBurst"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/Glow/M_AcGlowSphere.M_AcGlowSphere"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/Glow/M_AcDarkVolume.M_AcDarkVolume"),
		TEXT("/Game/Mattekar/RuntimeContent/M_AcRemasteredGeyser.M_AcRemasteredGeyser"),
		TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbr.M_CreaturePilotPbr"),
		TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbrTranslucent.M_CreaturePilotPbrTranslucent"),
		TEXT("/Game/Mattekar/RuntimeContent/M_AcBodyDissolve.M_AcBodyDissolve"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurfaceDissolve.M_RuntimeContentSurfaceDissolve"),
		TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbrDissolve.M_CreaturePilotPbrDissolve"),
		// The twins an object fading in or out by view wears (UAcEffectsDomain::FindFrontSurfaceTwin, #9380).
		TEXT("/Game/Mattekar/RuntimeContent/M_AcBodyDissolveFront.M_AcBodyDissolveFront"),
		TEXT("/Game/Mattekar/RuntimeContent/M_RuntimeContentSurfaceDissolveFront.M_RuntimeContentSurfaceDissolveFront"),
		TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePilotPbrDissolveFront.M_CreaturePilotPbrDissolveFront"),
		// What hides the replaced parts of town fixtures and portals (AcBodyPipelines asks for their pipelines with the first body).
		TEXT("/Game/Mattekar/Rendition/Holtburg/Grocer/M_Hidden.M_Hidden"),
		TEXT("/Game/Mattekar/Rendition/Holtburg/LifeStone/M_HiddenSupports.M_HiddenSupports"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/WorldPortal/M_AcWorldPortalHidden.M_AcWorldPortalHidden"),
		// The rest of what AcBodyPipelines asks for with the first body: put on later, or by a spell.
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Windmill/M_Millstone.M_Millstone"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Windmill/SurfaceTiers/MI_Millstone_SurfaceOff.MI_Millstone_SurfaceOff"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Windmill/SurfaceTiers/MI_Millstone_SurfaceLow.MI_Millstone_SurfaceLow"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Windmill/SurfaceTiers/MI_Millstone_SurfaceHigh.MI_Millstone_SurfaceHigh"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Windmill/SurfaceTiers/MI_Millstone_SurfaceUltra.MI_Millstone_SurfaceUltra"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Spire/M_SanctuarySpireShafts.M_SanctuarySpireShafts"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/SpellAuras/M_AcSpellAttribdownSheen.M_AcSpellAttribdownSheen"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/SpellAuras/M_AcSpellAttribupSheen.M_AcSpellAttribupSheen"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/SpellAuras/M_AcSpellShielddownSheen.M_AcSpellShielddownSheen"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/SpellAuras/M_AcSpellShieldupSheen.M_AcSpellShieldupSheen"),
		TEXT("/Game/Mattekar/UI/M_PreviewHighlight.M_PreviewHighlight"),
		// UAcRynthWorldDomain.
		TEXT("/Game/Mattekar/RuntimeContent/M_RynthShape.M_RynthShape"),
		// UAcCreaturePilotComponent: what joins the parts of crystal and magma golems, and the flare a Virindi's crystal draws.
		TEXT("/Game/Mattekar/RuntimeContent/M_CreaturePrismRay.M_CreaturePrismRay"),
		TEXT("/Game/Mattekar/RuntimeContent/M_CreatureMagmaBridge.M_CreatureMagmaBridge"),
		TEXT("/Game/Mattekar/RuntimeContent/Effects/Creatures/NS_AcCreatureFlare.NS_AcCreatureFlare"),
		TEXT("/Game/Mattekar/UI/M_ItemEffectRim.M_ItemEffectRim"),
		// UAcWorldStreamer: volcanic ash clutter prototypes loaded on the first volcanic block.
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshScree0.SM_VolcanicAshScree0"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshScree1.SM_VolcanicAshScree1"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshScoria0.SM_VolcanicAshScoria0"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshScoria1.SM_VolcanicAshScoria1"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshCrust0.SM_VolcanicAshCrust0"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshCrust1.SM_VolcanicAshCrust1"),
		// The finishes silk webs and wall murals wear in a dungeon (IsDungeonFinishPending waits for any other, #9363).
		TEXT("/Game/Mattekar/Rendition/WorldArt/SilkWebs/M_SilkScreenDungeon.M_SilkScreenDungeon"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/SilkWebs/M_SilkPassageDungeon.M_SilkPassageDungeon"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/WallMurals/MI_dawnDungeon.MI_dawnDungeon"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/WallMurals/MI_guardiansDungeon.MI_guardiansDungeon"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/WallMurals/MI_knotDungeon.MI_knotDungeon"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/WallMurals/MI_treeDungeon.MI_treeDungeon"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/WallMurals/MI_twinsDungeon.MI_twinsDungeon"),
		// UAcWaterDomain and UAcFarTerrainDomain.
		TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcWaterSurface.M_AcWaterSurface"),
		TEXT("/Game/Mattekar/RuntimeContent/Water/MI_AcWaterSurface_Far.MI_AcWaterSurface_Far"),
		TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcBreakerSpray.M_AcBreakerSpray"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcFarTerrain.M_AcFarTerrain"),
		TEXT("/Game/Mattekar/Rendition/Sky/M_AcFarForestCards.M_AcFarForestCards"),
		// UAcBiomeDressingDomain: the foliage, fern and bark tier sets most outdoor blocks use.
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SurfaceTiers/MI_BiomeFoliage_SurfaceOff.MI_BiomeFoliage_SurfaceOff"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SurfaceTiers/MI_BiomeFoliage_SurfaceLow.MI_BiomeFoliage_SurfaceLow"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SurfaceTiers/MI_BiomeFoliage_SurfaceHigh.MI_BiomeFoliage_SurfaceHigh"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SurfaceTiers/MI_BiomeFoliage_SurfaceUltra.MI_BiomeFoliage_SurfaceUltra"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/SurfaceTiers/MI_ForestTallFern_SurfaceOff.MI_ForestTallFern_SurfaceOff"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/SurfaceTiers/MI_ForestTallFern_SurfaceLow.MI_ForestTallFern_SurfaceLow"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/SurfaceTiers/MI_ForestTallFern_SurfaceHigh.MI_ForestTallFern_SurfaceHigh"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/SurfaceTiers/MI_ForestTallFern_SurfaceUltra.MI_ForestTallFern_SurfaceUltra"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SurfaceTiers/MI_BiomeBark_SurfaceOff.MI_BiomeBark_SurfaceOff"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SurfaceTiers/MI_BiomeBark_SurfaceLow.MI_BiomeBark_SurfaceLow"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SurfaceTiers/MI_BiomeBark_SurfaceHigh.MI_BiomeBark_SurfaceHigh"),
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SurfaceTiers/MI_BiomeBark_SurfaceUltra.MI_BiomeBark_SurfaceUltra"),
		// What Winter's first in-world tick wears. The season domain's own preload also brings its trees, at
		// ordinary priority, and these waited behind them (#9380).
		AcSeasonAssets::WinterDriftMaterial,
		AcSeasonAssets::WinterWindowGlowMaterial,
		AcSeasonAssets::WinterScreenGlowMaterial,
		AcSeasonAssets::WinterBreathMaterial,
		AcSeasonAssets::WinterGradeMaterial,
		AcSeasonAssets::UngradedEffectsMaterial,
		// The HUD's menu-bar icons (menu bar, inventory, social, journal and target HUD).
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Character.T_MenuBar_Character"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Magic.T_MenuBar_Magic"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Inventory.T_MenuBar_Inventory"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Examine.T_MenuBar_Examine"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Chevron.T_MenuBar_Chevron"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Social.T_MenuBar_Social"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Journal.T_MenuBar_Journal"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_Map.T_MenuBar_Map"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_EditHud.T_MenuBar_EditHud"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_System.T_MenuBar_System"),
		TEXT("/Game/Mattekar/UI/MenuBarIcons/T_MenuBar_StancePeace.T_MenuBar_StancePeace"),
		// The Classic HUD's empty item slot (AcUiClassicArt).
		TEXT("/Game/Mattekar/UI/ClassicKit/T_ClassicKit_SlotWell.T_ClassicKit_SlotWell"),
		// The banner of the dungeon map's page (AcDungeonMapSurface); the rest of its art is the world map's, below.
		TEXT("/Game/Mattekar/UI/MapOrnaments/T_MapOrnament_BannerInk.T_MapOrnament_BannerInk"),
		TEXT("/Game/Mattekar/UI/MapOrnaments/T_MapOrnament_BannerFill.T_MapOrnament_BannerFill"),
	};
	TArray<FSoftObjectPath> Result;
	Result.Reserve(UE_ARRAY_COUNT(Paths));
	for (const TCHAR* Path : Paths)
	{
		Result.Emplace(Path);
	}
	// The world map's, for the first time it is opened.
	for (const TCHAR* Path : AcMapAtlas::GetArtPaths())
	{
		Result.Emplace(Path);
	}
	return Result;
}
