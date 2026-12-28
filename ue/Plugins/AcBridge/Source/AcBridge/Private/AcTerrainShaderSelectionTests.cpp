#include "AcAssetLibrary.h"
#include "AcBarrenMountainStream.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerVolcanicGround.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTerrainShaderSelectionTest,
	"AcBridge.Terrain.RegionShaderSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTerrainShaderSelectionTest::RunTest(const FString& Parameters)
{
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	UMaterial* Full = NewObject<UMaterial>(Assets);
	UMaterial* FullQuality = NewObject<UMaterial>(Assets);
	UMaterial* Regional = NewObject<UMaterial>(Assets);
	UMaterial* Common = NewObject<UMaterial>(Assets);
	UMaterial* Other = NewObject<UMaterial>(Assets);
	Assets->SplatMaterial = Full;
	Assets->bSurfaceShaderTierReady = true;
	Assets->SurfaceShaderTier = 2;
	Assets->SurfaceShaderFamilyByBase.Add(Full, 0);
	Assets->SurfaceShaderVariants.SetNum(4);
	Assets->SurfaceShaderVariants[2] = FullQuality;
	Assets->NonVolcanicTerrainVariants.SetNum(4);
	Assets->NonVolcanicTerrainVariants[2] = Regional;
	Assets->CommonTerrainVariants.SetNum(4);
	Assets->CommonTerrainVariants[2] = Common;
	TestEqual(TEXT("ordinary ground selects the common shader"),
		Assets->ResolveSurfaceShaderVariant(Full, false, false), static_cast<UMaterialInterface*>(Common));
	TestEqual(TEXT("ground near obsidian plains keeps the obsidian layer"),
		Assets->ResolveSurfaceShaderVariant(Full, false, true), static_cast<UMaterialInterface*>(Regional));
	TestEqual(TEXT("volcanic region retains the full shader"),
		Assets->ResolveSurfaceShaderVariant(Full, true, false), static_cast<UMaterialInterface*>(FullQuality));
	Assets->CommonTerrainVariants.Reset();
	TestEqual(TEXT("missing common variant falls back to non-volcanic"),
		Assets->ResolveSurfaceShaderVariant(Full, false, false), static_cast<UMaterialInterface*>(Regional));
	TestEqual(TEXT("outside island selects the regional shader"),
		Assets->ResolveSurfaceShaderVariant(Full, false), static_cast<UMaterialInterface*>(Regional));
	TestEqual(TEXT("island retains the full volcanic shader"),
		Assets->ResolveSurfaceShaderVariant(Full, true), static_cast<UMaterialInterface*>(FullQuality));
	TestEqual(TEXT("unrelated materials retain their source"),
		Assets->ResolveSurfaceShaderVariant(Other, false), static_cast<UMaterialInterface*>(Other));
	Assets->NonVolcanicTerrainVariants.Reset();
	TestEqual(TEXT("missing both regional variants falls back to full"),
		Assets->ResolveSurfaceShaderVariant(Full, false, false), static_cast<UMaterialInterface*>(FullQuality));
	TestEqual(TEXT("missing specialization falls back to the full shader"),
		Assets->ResolveSurfaceShaderVariant(Full, false), static_cast<UMaterialInterface*>(FullQuality));
	Assets->bSurfaceShaderTierReady = false;
	TestEqual(TEXT("unavailable tiers retain the source"),
		Assets->ResolveSurfaceShaderVariant(Full, false), static_cast<UMaterialInterface*>(Full));

	// Shared Aluvian town-interior material triggers (#9798).
	TestTrue(TEXT("Holtburg uses town interior material"),
		AcTownDecorationAssets::UsesTownInteriorMaterial(AcTownDecorationAssets::ESet::Holtburg));
	TestTrue(TEXT("shared Aluvian buildings use town interior material"),
		AcTownDecorationAssets::UsesTownInteriorMaterial(AcTownDecorationAssets::ESet::SharedBuildings));
	TestTrue(TEXT("Aluvian mage towers use town interior material"),
		AcTownDecorationAssets::UsesTownInteriorMaterial(AcTownDecorationAssets::ESet::Mage));
	TestFalse(TEXT("Gharu'ndim bazaar does not use Aluvian town interior material"),
		AcTownDecorationAssets::UsesTownInteriorMaterial(AcTownDecorationAssets::ESet::GharundimBazaar));
	TestFalse(TEXT("Sho smith does not use Aluvian town interior material"),
		AcTownDecorationAssets::UsesTownInteriorMaterial(AcTownDecorationAssets::ESet::ShoSmith));
	TestFalse(TEXT("tavern does not use shared M_Interior master"),
		AcTownDecorationAssets::UsesTownInteriorMaterial(AcTownDecorationAssets::ESet::Tavern));

	// Barren-mountain / tundra overlap routing (#9943): blocks without obsidian terrain type 6
	// use the Ob=0 Tundra variant, while any block with type 6 (on any map) stays on Ob=1 NoVolcanic.
	{
		const uint32 TundraOverlapWord = 0xA924u;
		const TArray<uint8> SnowRockOnly = {0u, 13u, 15u};
		const TArray<uint8> WithObsidianType = {0u, 6u, 15u};
		TestFalse(TEXT("tundra-mountain overlap block without type 6 does not require obsidian"),
			AcWorldStreamerPrivate::ShowsObsidianGround(TundraOverlapWord, SnowRockOnly));
		TestTrue(TEXT("tundra-mountain overlap block with terrain type 6 requires obsidian on any map"),
			AcWorldStreamerPrivate::ShowsObsidianGround(TundraOverlapWord, WithObsidianType));

		const FSoftObjectPath CommonNative(
			TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_Common_Ultra.MI_AcSurfaceTerrain_Common_Ultra"));
		const FSoftObjectPath NoVolcanicNative(
			TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_NoVolcanic_Ultra.MI_AcSurfaceTerrain_NoVolcanic_Ultra"));
		const FSoftObjectPath VolcanicNative(
			TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/MI_AcSurfaceTerrain_Ultra.MI_AcSurfaceTerrain_Ultra"));
		TestEqual(TEXT("Common mountain block without tundra uses Common variant"),
			FAcBarrenMountainStream::ResolveGroundVariant(CommonNative, false).GetAssetName(),
			FString(TEXT("MI_BarrenMountains_Common_Ultra")));
		TestEqual(TEXT("Common mountain block under tundra uses Ob=0 Tundra variant"),
			FAcBarrenMountainStream::ResolveGroundVariant(CommonNative, true).GetAssetName(),
			FString(TEXT("MI_BarrenMountains_Tundra_Ultra")));
		TestEqual(TEXT("NoVolcanic mountain block under tundra never drops obsidian"),
			FAcBarrenMountainStream::ResolveGroundVariant(NoVolcanicNative, true).GetAssetName(),
			FString(TEXT("MI_BarrenMountains_NoVolcanic_Ultra")));
		TestEqual(TEXT("Volcanic mountain block without tundra keeps Volcanic variant"),
			FAcBarrenMountainStream::ResolveGroundVariant(VolcanicNative, false).GetAssetName(),
			FString(TEXT("MI_BarrenMountains_Volcanic_Ultra")));
		TestFalse(TEXT("Volcanic mountain block under tundra leaves tundra to handle it"),
			FAcBarrenMountainStream::ResolveGroundVariant(VolcanicNative, true).IsValid());
	}
	return true;
}
#endif
