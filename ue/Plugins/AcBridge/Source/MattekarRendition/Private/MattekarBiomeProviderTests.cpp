#include "MattekarRenditionSubsystem.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	FMattekarRenditionRequestVector BiomeRequest(EMattekarRenditionChoiceV1 Choice)
	{
		FMattekarRenditionRequestVector Request =
			FMattekarRenditionRequestVector::Uniform(EMattekarRenditionChoiceV1::Classic);
		Request.Set(EMattekarRenditionFamily::Environment, Choice);
		return Request;
	}

	TArray<uint8> EnvironmentTarget(const FString& Slug)
	{
		TArray<uint8> Key;
		Key.SetNumZeroed(12 + Slug.Len());
		Key[0] = 1;
		Key[2] = 5;
		Key[3] = 10;
		Key[4] = 1;
		Key[10] = static_cast<uint8>(Slug.Len() & 0xff);
		Key[11] = static_cast<uint8>((Slug.Len() >> 8) & 0xff);
		for (int32 Index = 0; Index < Slug.Len(); ++Index)
		{
			Key[12 + Index] = static_cast<uint8>(Slug[Index]);
		}
		return Key;
	}

	void AddBiomeObject(
		FMattekarRenditionProviderRecord& Provider, const TArray<uint8>& TargetKey,
		const TCHAR* Contract, const TCHAR* ExpectedClass, const TCHAR* Path,
		int32 SemanticSeed)
	{
		FMattekarRenditionProviderObject& Object = Provider.BundleObjects.AddDefaulted_GetRef();
		Object.TargetKey = TargetKey;
		Object.ExpectedClass = ExpectedClass;
		Object.ObjectPaths.Add(Path);
		Object.SemanticCoreId = {
			static_cast<uint8>(SemanticSeed), static_cast<uint8>(SemanticSeed + 1)};
		Object.ProvidesContract = Contract;
		Object.ProvidesContractRevision = 1;
		Object.Relation = 2;
		Object.Family = EMattekarRenditionFamily::Environment;
		Object.Rendition = EMattekarRenditionChoiceV1::Restored;
		Object.bRequired = true;
	}

	// The canonical ac.portal Setup key (DID32 identity, no qualifier): the payload key of a
	// Restored runtime species.
	TArray<uint8> SetupPayloadKey(uint32 SetupDid)
	{
		TArray<uint8> Key;
		Key.SetNumZeroed(14);
		Key[0] = 1;
		for (int32 Byte = 0; Byte < 4; ++Byte)
		{
			Key[10 + Byte] = static_cast<uint8>((SetupDid >> (8 * Byte)) & 0xff);
		}
		return Key;
	}

	// The Local Restored placement set (BiomePlacementSetV1 revision 2, issue #1682): a parent
	// plus ten species, each the retail Setup its payload key names; paths are nominal.
	FMattekarRenditionProviderRecord MakeBiomeProvider()
	{
		FMattekarRenditionProviderRecord Provider;
		Provider.TargetKey = EnvironmentTarget(TEXT("biome-dressing"));
		Provider.ProvidesContract = TEXT("BiomePlacementSetV1");
		Provider.ProvidesContractRevision = 2;
		Provider.Relation = 2;
		Provider.PackId = TEXT("biome-provider-test");
		Provider.ProviderCandidateId = TEXT("biome-restored-local");
		Provider.Recipe = TEXT("biome-provider-test-v1");
		Provider.RecipeRevision = 1;
		Provider.BundleFamilyMask =
			1u << static_cast<uint8>(EMattekarRenditionFamily::Environment);
		Provider.Role = EMattekarRenditionPackRole::Local;
		Provider.Family = EMattekarRenditionFamily::Environment;
		Provider.Rendition = EMattekarRenditionChoiceV1::Restored;
		Provider.AuthorityPriority = 0;
		FMattekarRenditionCompatibilityTuple Exact;
		Exact.Requested = BiomeRequest(EMattekarRenditionChoiceV1::Restored);
		Exact.Effective = Exact.Requested;
		Provider.Compatibility.Add(Exact);
		AddBiomeObject(Provider, Provider.TargetKey, TEXT("BiomePlacementSetV1"),
			TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/AcAssets/RuntimeSetupMeshes/BiomePlacementSet.BiomePlacementSet"), 1);
		Provider.BundleObjects[0].PayloadKey = EnvironmentTarget(TEXT("placement-payload"));
		for (int32 Index = 0; Index < 10; ++Index)
		{
			const FString Slug = FString::Printf(TEXT("species-%02d"), Index);
			const uint32 SetupDid = 0x02000100 + Index;
			AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-species-") + Slug),
				TEXT("BiomeSpeciesMeshV1"), TEXT("/Script/Engine.StaticMesh"),
				*FString::Printf(
					TEXT("/Game/AcAssets/RuntimeSetupMeshes/Setup_%08X.Setup_%08X"), SetupDid, SetupDid),
					10 + Index);
			Provider.BundleObjects[Provider.BundleObjects.Num() - 1].PayloadKey =
				SetupPayloadKey(SetupDid);
		}
		for (FMattekarRenditionProviderObject& Object : Provider.BundleObjects)
		{
			Object.ProvidesContractRevision = 2;
		}
		return Provider;
	}

	FMattekarRenditionProviderRecord MakeClassicNoneProvider()
	{
		FMattekarRenditionProviderRecord Provider = MakeBiomeProvider();
		Provider.ProvidesContract = TEXT("BiomeClassicNoneV1");
		Provider.ProvidesContractRevision = 1;
		Provider.PackId = TEXT("biome-base-test");
		Provider.ProviderCandidateId = TEXT("biome-classic-none-base");
		Provider.Role = EMattekarRenditionPackRole::Base;
		Provider.Rendition = EMattekarRenditionChoiceV1::Classic;
		Provider.Compatibility.Reset();
		FMattekarRenditionCompatibilityTuple Exact;
		Exact.Requested = BiomeRequest(EMattekarRenditionChoiceV1::Classic);
		Exact.Effective = Exact.Requested;
		Provider.Compatibility.Add(Exact);
		Provider.BundleObjects.RemoveAt(0, Provider.BundleObjects.Num());
		AddBiomeObject(Provider, Provider.TargetKey, TEXT("BiomeClassicNoneV1"),
			TEXT("/Script/AcBridge.AcBiomeProfileAsset"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_ClassicNone.DA_ClassicNone"), 60);
		Provider.BundleObjects[0].Rendition = EMattekarRenditionChoiceV1::Classic;
		return Provider;
	}

	FMattekarRenditionProviderRecord MakeRemasteredProvider()
	{
		FMattekarRenditionProviderRecord Provider = MakeBiomeProvider();
		Provider.ProvidesContract = TEXT("BiomeRemasteredProfileV1");
		Provider.ProvidesContractRevision = 1;
		Provider.PackId = TEXT("biome-base-test");
		Provider.ProviderCandidateId = TEXT("biome-remastered-base");
		Provider.Role = EMattekarRenditionPackRole::Base;
		Provider.Rendition = EMattekarRenditionChoiceV1::Remastered;
		Provider.Compatibility.Reset();
		FMattekarRenditionCompatibilityTuple Exact;
		Exact.Requested = BiomeRequest(EMattekarRenditionChoiceV1::Remastered);
		Exact.Effective = Exact.Requested;
		Provider.Compatibility.Add(Exact);
		Provider.BundleObjects.RemoveAt(0, Provider.BundleObjects.Num());
		AddBiomeObject(Provider, Provider.TargetKey, TEXT("BiomeRemasteredProfileV1"),
			TEXT("/Script/AcBridge.AcBiomeProfileAsset"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered.DA_TemperateRemastered"), 70);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-micro-mesh")),
			TEXT("BiomeMicroMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMicroComposite.SM_ForestMicroComposite"), 72);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-micro-material")),
			TEXT("BiomeMicroMaterialV1"), TEXT("/Script/Engine.MaterialInterface"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage.M_BiomeFoliage"), 74);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-meso-mesh")),
			TEXT("BiomeMesoMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-v2/StaticMeshes/forest-fern-clump-v2.forest-fern-clump-v2"), 76);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-meso-material")),
			TEXT("BiomeMesoMaterialV1"), TEXT("/Script/Engine.MaterialInterface"),
			TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/M_ForestTallFern.M_ForestTallFern"), 78);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-micro-mesh-b")),
			TEXT("BiomeMicroMeshVariantV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMicroCompositeB.SM_ForestMicroCompositeB"), 79);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-meso-mesh-b")),
			TEXT("BiomeMesoMeshVariantV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-b-v2/StaticMeshes/forest-fern-clump-b-v2.forest-fern-clump-b-v2"), 80);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-pcg-short-grass")),
			TEXT("BiomePcgShortGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestShortGrass.SM_ForestShortGrass"), 81);
		AddBiomeObject(Provider,
			EnvironmentTarget(TEXT("biome-remastered-desert-micro-mesh")),
			TEXT("BiomeDesertMicroMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertMicroComposite.SM_DesertMicroComposite"),
			80);
		AddBiomeObject(Provider,
			EnvironmentTarget(TEXT("biome-remastered-desert-meso-mesh")),
			TEXT("BiomeDesertMesoMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryTuftClump.SM_DesertDryTuftClump"),
			82);
		AddBiomeObject(Provider,
			EnvironmentTarget(TEXT("biome-remastered-desert-shrub-mesh")),
			TEXT("BiomeDesertShrubMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryShrubCluster.SM_DesertDryShrubCluster"),
			84);
		AddBiomeObject(Provider,
			EnvironmentTarget(TEXT("biome-remastered-desert-sandstone-mesh")),
			TEXT("BiomeDesertSandstoneMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSandstoneShards.SM_DesertSandstoneShards"),
			86);
		AddBiomeObject(Provider,
			EnvironmentTarget(TEXT("biome-remastered-desert-story-mesh")),
			TEXT("BiomeDesertStoryMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertStoryScatter.SM_DesertStoryScatter"),
			88);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-spreading-grass")),
			TEXT("BiomeSpreadingGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestSpreadingGrass.SM_ForestSpreadingGrass"), 90);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-bent-grass")),
			TEXT("BiomeBentGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestBentGrass.SM_ForestBentGrass"), 92);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-forest-tall-fern")),
			TEXT("BiomeForestTallFernMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/forest-tall-fern-v3/StaticMeshes/forest-tall-fern-v3.forest-tall-fern-v3"), 94);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-forest-moss-rock")),
			TEXT("BiomeForestMossRockMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMossRock.SM_ForestMossRock"), 96);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-forest-mushrooms")),
			TEXT("BiomeForestMushroomsMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMushrooms.SM_ForestMushrooms"), 98);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-forest-fallen-twigs")),
			TEXT("BiomeForestFallenTwigsMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestFallenTwigs.SM_ForestFallenTwigs"), 100);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-stone-material")),
			TEXT("BiomeStoneMaterialV1"), TEXT("/Script/Engine.MaterialInterface"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeStone.M_BiomeStone"), 102);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-tundra-stone-material")),
			TEXT("BiomeTundraStoneMaterialV1"), TEXT("/Script/Engine.MaterialInterface"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeTundraStone.M_BiomeTundraStone"), 103);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-dense-grass")),
			TEXT("BiomeDenseGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestDenseGrass.SM_ForestDenseGrass"), 104);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-bark-material")),
			TEXT("BiomeBarkMaterialV1"), TEXT("/Script/Engine.MaterialInterface"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeBark.M_BiomeBark"), 106);
		int32 BotanicalIdentity = 108;
		for (const TCHAR* Name : {TEXT("Yarrow"), TEXT("Comfrey"), TEXT("Mugwort"),
			TEXT("Ginseng"), TEXT("Shadowroot"), TEXT("Soulweed"), TEXT("Damiana"), TEXT("Myrrh")})
		{
			const FString Slug = TEXT("biome-remastered-herb-") + FString(Name).ToLower();
			const FString Contract = FString::Printf(TEXT("BiomeHerb%sMeshV1"), Name);
			const FString Path = FString::Printf(
				TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_Herb%s.SM_Herb%s"), Name, Name);
			AddBiomeObject(Provider, EnvironmentTarget(*Slug), *Contract,
				TEXT("/Script/Engine.StaticMesh"), *Path, BotanicalIdentity);
			BotanicalIdentity += 2;
		}
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-wind-grass")),
			TEXT("BiomeDesertWindGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWindGrass.SM_DesertWindGrass"), 124);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-mineral-fragments")),
			TEXT("BiomeDesertMineralFragmentsMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertMineralFragments.SM_DesertMineralFragments"), 126);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-spreading-grass")),
			TEXT("BiomeDesertSpreadingGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSpreadingGrass.SM_DesertSpreadingGrass"), 128);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-seedhead-grass")),
			TEXT("BiomeDesertSeedheadGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSeedheadGrass.SM_DesertSeedheadGrass"), 130);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-herb-wormwood")),
			TEXT("BiomeHerbWormwoodMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HerbWormwood.SM_HerbWormwood"), 132);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-palm-frond-litter")),
			TEXT("BiomeDesertPalmFrondLitterMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertPalmFrondLitter.SM_DesertPalmFrondLitter"), 134);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-weathered-slab")),
			TEXT("BiomeDesertWeatheredSlabMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWeatheredSlab.SM_DesertWeatheredSlab"), 136);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-quartz-cluster")),
			TEXT("BiomeDesertQuartzClusterMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertQuartzCluster.SM_DesertQuartzCluster"), 138);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-dead-scrub")),
			TEXT("BiomeDesertDeadScrubMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDeadScrub.SM_DesertDeadScrub"), 140);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-saltbush")),
			TEXT("BiomeDesertSaltbushMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSaltbush.SM_DesertSaltbush"), 142);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-spear-rosette")),
			TEXT("BiomeDesertSpearRosetteMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSpearRosette.SM_DesertSpearRosette"), 144);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-wildflowers")),
			TEXT("BiomeDesertWildflowersMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWildflowers.SM_DesertWildflowers"), 146);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-curled-leaf-litter")),
			TEXT("BiomeDesertCurledLeafLitterMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertCurledLeafLitter.SM_DesertCurledLeafLitter"), 148);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-root-fragments")),
			TEXT("BiomeDesertRootFragmentsMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertRootFragments.SM_DesertRootFragments"), 150);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-desert-ironstone-chips")),
			TEXT("BiomeDesertIronstoneChipsMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertIronstoneChips.SM_DesertIronstoneChips"), 152);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-holtburg-dry-grass")),
			TEXT("BiomeHoltburgDryGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgDryGrass.SM_HoltburgDryGrass"), 220);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-holtburg-creeping-weed")),
			TEXT("BiomeHoltburgCreepingWeedMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgCreepingWeed.SM_HoltburgCreepingWeed"), 222);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-holtburg-fine-grass")),
			TEXT("BiomeHoltburgFineGrassMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgFineGrass.SM_HoltburgFineGrass"), 230);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-holtburg-white-flowers")),
			TEXT("BiomeHoltburgWhiteFlowersMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgWhiteFlowers.SM_HoltburgWhiteFlowers"), 232);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-holtburg-hillside-scrub")),
			TEXT("BiomeHoltburgHillsideScrubMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgHillsideScrub.SM_HoltburgHillsideScrub"), 234);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-terrain-outcrop-primary")),
			TEXT("BiomeTerrainOutcropPrimaryMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropPrimary.SM_TerrainOutcropPrimary"), 224);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-terrain-outcrop-flank-a")),
			TEXT("BiomeTerrainOutcropFlankAMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropFlankA.SM_TerrainOutcropFlankA"), 226);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-terrain-outcrop-flank-b")),
			TEXT("BiomeTerrainOutcropFlankBMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropFlankB.SM_TerrainOutcropFlankB"), 228);
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-terrain-outcrop-step")),
			TEXT("BiomeTerrainOutcropStepMeshV1"), TEXT("/Script/Engine.StaticMesh"),
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropStep.SM_TerrainOutcropStep"), 236);
		const TCHAR* SnowIds[] = {TEXT("tundra-wind-grass"), TEXT("tundra-seed-sedge"), TEXT("tundra-dwarf-willow"),
			TEXT("tundra-juniper-mat"), TEXT("tundra-loose-gravel"), TEXT("tundra-conifer-litter"),
			TEXT("tundra-ribbon-grass"), TEXT("tundra-frost-reed"), TEXT("tundra-cushion-grass"),
			TEXT("tundra-embedded-slate"), TEXT("tundra-scree-cluster"), TEXT("herb-bistort"), TEXT("herb-eyebright"),
			TEXT("tundra-willow-thicket")};
		const TCHAR* SnowNames[] = {TEXT("TundraWindGrass"), TEXT("TundraSeedSedge"), TEXT("TundraDwarfWillow"),
			TEXT("TundraJuniperMat"), TEXT("TundraLooseGravel"), TEXT("TundraConiferLitter"),
			TEXT("TundraRibbonGrass"), TEXT("TundraFrostReed"), TEXT("TundraCushionGrass"),
			TEXT("TundraEmbeddedSlate"), TEXT("TundraScreeCluster"), TEXT("HerbBistort"), TEXT("HerbEyebright"),
			TEXT("TundraWillowThicket")};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(SnowIds); ++Index)
		{
			const FString Contract = FString::Printf(TEXT("Biome%sMeshV1"), SnowNames[Index]);
			const FString Path = FString::Printf(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_%s.SM_%s"), SnowNames[Index], SnowNames[Index]);
			AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-") + FString(SnowIds[Index])),
				*Contract, TEXT("/Script/Engine.StaticMesh"), *Path, 154 + Index * 2);
		}
		// Keep the fixture complete as the production bundle adds authored families.
		for (const TCHAR* Name : {TEXT("Shelf"), TEXT("Crown"), TEXT("Ribbon"), TEXT("Split"), TEXT("Flakes")})
		{
			for (const TCHAR* Family : {TEXT("Fracture"), TEXT("Wall")})
			{
				if (FString(Family) == TEXT("Wall") && FString(Name) == TEXT("Flakes")) { continue; }
				const FString Slug = FString::Printf(TEXT("biome-remastered-volcanic-%s-%s"), *FString(Family).ToLower(), *FString(Name).ToLower());
				const FString Contract = FString::Printf(TEXT("BiomeVolcanic%s%sMeshV1"), Family, Name);
				const FString Mesh = FString::Printf(TEXT("SM_Volcanic%s%s"), Family, Name);
				const FString Path = FString::Printf(TEXT("/Game/Mattekar/Rendition/Biome/P2/%s.%s"), *Mesh, *Mesh);
				AddBiomeObject(Provider, EnvironmentTarget(Slug), *Contract, TEXT("/Script/Engine.StaticMesh"), *Path, 224);
			}
		}
		AddBiomeObject(Provider, EnvironmentTarget(TEXT("biome-remastered-volcanic-relief-material")),
			TEXT("BiomeVolcanicReliefMaterialV1"), TEXT("/Script/Engine.MaterialInterface"),
			TEXT("/Game/Mattekar/RuntimeContent/VolcanicFractureRelief/MI_VolcanicFractureRelief.MI_VolcanicFractureRelief"), 226);
		for (FMattekarRenditionProviderObject& Object : Provider.BundleObjects)
		{
			Object.Rendition = EMattekarRenditionChoiceV1::Remastered;
		}
		return Provider;
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarBiomeProviderPlanTest,
	"Mattekar.Rendition.BiomeProviderPlan",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarBiomeProviderPlanTest::RunTest(const FString&)
{
	const FMattekarRenditionProviderRecord Provider = MakeBiomeProvider();
	const FMattekarRenditionProviderRecord ClassicProvider = MakeClassicNoneProvider();
	const FMattekarRenditionProviderRecord RemasteredProvider = MakeRemasteredProvider();
	const FMattekarRenditionProviderRecord Providers[] = {
		Provider, ClassicProvider, RemasteredProvider};
	TMap<FString, TArray<FMattekarRenditionProviderRecord>> Index;
	FString Error;
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(Providers), Index, Error);
	TestEqual(TEXT("one exact biome profile target is indexed"), Index.Num(), 1);
	TestTrue(TEXT("complete biome bundle has no quarantine diagnostic"), Error.IsEmpty());

	FMattekarBiomePresentationResolution Resolution;
	TestTrue(TEXT("Restored request resolves the complete Local placement/species bundle"),
		FMattekarRenditionProviderPlan::ResolveBiomePresentation(
			Index, 31, Provider.TargetKey, BiomeRequest(EMattekarRenditionChoiceV1::Restored),
			Resolution));
	TestEqual(TEXT("candidate identity projects"), Resolution.ProviderCandidateId,
		FString(TEXT("biome-restored-local")));
	TestEqual(TEXT("all ten accepted source species project"), Resolution.Species.Num(), 10);
	TestEqual(TEXT("species projection is canonical and sorted"),
		Resolution.Species[0].SpeciesKey, FString(TEXT("species/species-00")));
	TestTrue(TEXT("each Restored species projects its retail Setup, not a cooked mesh path"),
		Resolution.Species.Num() == 10 && Resolution.Species[0].SetupId == 0x02000100u &&
		Resolution.Species[9].SetupId == 0x02000109u &&
		Resolution.Species[0].MeshPath.IsEmpty() && Resolution.ProfileDefinitionPath.IsEmpty());
	auto Quarantined = [&Index, &Error](const FMattekarRenditionProviderRecord& Candidate)
	{
		FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
			MakeArrayView(&Candidate, 1), Index, Error);
		return Index.IsEmpty();
	};
	FMattekarRenditionProviderRecord CookedRevision = Provider;
	CookedRevision.ProvidesContractRevision = 1;
	for (FMattekarRenditionProviderObject& Object : CookedRevision.BundleObjects)
	{
		Object.ProvidesContractRevision = 1;
	}
	TestTrue(TEXT("a revision 1 (cooked Setup mesh) placement set is quarantined"),
		Quarantined(CookedRevision));
	FMattekarRenditionProviderRecord NotASetup = Provider;
	NotASetup.BundleObjects[1].PayloadKey = EnvironmentTarget(TEXT("species-payload"));
	TestTrue(TEXT("a species whose payload is not a retail Setup is quarantined"),
		Quarantined(NotASetup));
	FMattekarRenditionProviderRecord NotASetupDid = Provider;
	NotASetupDid.BundleObjects[1].PayloadKey = SetupPayloadKey(0x01000100);
	TestTrue(TEXT("a species payload outside the Setup DID range is quarantined"),
		Quarantined(NotASetupDid));
	FMattekarRenditionProviderRecord SharedSetup = Provider;
	SharedSetup.BundleObjects[2].PayloadKey = SharedSetup.BundleObjects[1].PayloadKey;
	TestTrue(TEXT("two species sharing one Setup are quarantined"), Quarantined(SharedSetup));
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(Providers), Index, Error);
	TestTrue(TEXT("Remastered request resolves the dedicated Base authored multi-family bundle"),
		FMattekarRenditionProviderPlan::ResolveBiomePresentation(
			Index, 32, Provider.TargetKey, BiomeRequest(EMattekarRenditionChoiceV1::Remastered),
			Resolution));
	TestEqual(TEXT("Remastered profile projects"), Resolution.ProfileDefinitionPath,
		FString(TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered.DA_TemperateRemastered")));
	TestEqual(TEXT("Remastered Micro proxy projects"), Resolution.MicroMeshPath,
		FString(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMicroComposite.SM_ForestMicroComposite")));
	TestEqual(TEXT("Remastered Meso proxy projects"), Resolution.MesoMeshPath,
		FString(TEXT("/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-v2/StaticMeshes/forest-fern-clump-v2.forest-fern-clump-v2")));
	TestEqual(TEXT("Remastered Meso material is the forest fern's"), Resolution.MesoMaterialPath,
		FString(TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/M_ForestTallFern.M_ForestTallFern")));
	for (const TCHAR* Key : {TEXT("species/fern-clump"), TEXT("species/fern-clump-b"),
		TEXT("species/holtburg-hill-fern"), TEXT("species/reed-clump")})
	{
		const FMattekarBiomeSpeciesResolution* Fern = Resolution.Species.FindByPredicate(
			[Key](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == Key; });
		TestTrue(FString::Printf(TEXT("%s resolves its surface"), Key), Fern && Fern->MaterialPath.EndsWith(
			TEXT("M_ForestTallFern.M_ForestTallFern")));
	}
	for (const FString& Key : {FString(TEXT("species/dry-tuft")), FString(TEXT("species/desert-wind-grass")),
		FString(TEXT("species/desert-shrub")), FString(TEXT("species/desert-dead-scrub"))})
	{
		const FMattekarBiomeSpeciesResolution* Plant = Resolution.Species.FindByPredicate(
			[&Key](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == Key; });
		const bool bBlades = Key == TEXT("species/dry-tuft") || Key == TEXT("species/desert-wind-grass");
		TestTrue(Key + TEXT(" keeps its plant surface"), Plant && Plant->MaterialPath.EndsWith(
			bBlades ? TEXT("M_DesertBlades.M_DesertBlades") : TEXT("M_DesertTwigs.M_DesertTwigs")));
		TestTrue(Key + TEXT(" supplies two distinct alternate shapes"), Plant && Plant->AlternateMeshPaths.Num() == 2 &&
			Plant->AlternateMeshPaths[0] != Plant->AlternateMeshPaths[1] && !Plant->AlternateMeshPaths.Contains(Plant->MeshPath));
	}
	const TPair<FString, FString> DesertGroups[] = {
		{TEXT("species/desert-wildflowers"), TEXT("M_DesertWildflowers")},
		{TEXT("species/desert-spear-rosette"), TEXT("M_DesertSpearRosette")},
		{TEXT("species/herb-myrrh"), TEXT("M_DesertMyrrh")},
		{TEXT("species/desert-curled-leaf-litter"), TEXT("M_DesertLitter")},
		{TEXT("species/desert-palm-frond-litter"), TEXT("M_DesertLitter")},
		{TEXT("species/desert-ironstone-chips"), TEXT("M_DesertFragments")},
		{TEXT("species/desert-mineral-fragments"), TEXT("M_DesertFragments")},
		{TEXT("species/desert-weathered-slab"), TEXT("M_DesertBeds")},
		{TEXT("species/desert-quartz-cluster"), TEXT("M_DesertQuartz")},
	};
	for (const TPair<FString, FString>& Group : DesertGroups)
	{
		const FMattekarBiomeSpeciesResolution* Row = Resolution.Species.FindByPredicate(
			[&Group](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == Group.Key; });
		TestTrue(Group.Key + TEXT(" resolves its imported surface"), Row &&
			Row->MaterialPath.EndsWith(Group.Value + TEXT(".") + Group.Value));
		TestTrue(Group.Key + TEXT(" supplies two alternate shapes"), Row && Row->AlternateMeshPaths.Num() == 2 &&
			Row->AlternateMeshPaths[0] != Row->AlternateMeshPaths[1] && !Row->AlternateMeshPaths.Contains(Row->MeshPath));
	}
	TestTrue(TEXT("authored species project"), !Resolution.Species.IsEmpty());
	const TPair<const TCHAR*, const TCHAR*> OutcropMembers[] = {
		{TEXT("species/terrain-outcrop-primary"), TEXT("SM_TerrainOutcropPrimary.SM_TerrainOutcropPrimary")},
		{TEXT("species/terrain-outcrop-flank-a"), TEXT("SM_TerrainOutcropFlankA.SM_TerrainOutcropFlankA")},
		{TEXT("species/terrain-outcrop-flank-b"), TEXT("SM_TerrainOutcropFlankB.SM_TerrainOutcropFlankB")},
		{TEXT("species/terrain-outcrop-step"), TEXT("SM_TerrainOutcropStep.SM_TerrainOutcropStep")},
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Member : OutcropMembers)
	{
		const FMattekarBiomeSpeciesResolution* Outcrop = Resolution.Species.FindByPredicate(
			[&Member](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == Member.Key; });
		TestTrue(FString::Printf(TEXT("hillside outcrop %s resolves its mesh and stone fallback"), Member.Key),
			Outcrop && Outcrop->MeshPath.EndsWith(Member.Value) &&
			Outcrop->MaterialPath.EndsWith(TEXT("M_BiomeStone.M_BiomeStone")));
	}
	for (const TCHAR* Key : {TEXT("species/holtburg-dry-grass"), TEXT("species/holtburg-creeping-weed")})
	{
		const FMattekarBiomeSpeciesResolution* Cover = Resolution.Species.FindByPredicate(
			[Key](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == Key; });
		const TCHAR* MeshName = FString(Key).EndsWith(TEXT("dry-grass")) ? TEXT("HoltburgDryGrass") : TEXT("HoltburgCreepingWeed");
		TestTrue(TEXT("Holtburg cover resolves its exact mesh and foliage material"), Cover &&
			Cover->MeshPath.EndsWith(FString::Printf(TEXT("SM_%s.SM_%s"), MeshName, MeshName)) &&
			Cover->MaterialPath.EndsWith(TEXT("M_BiomeFoliage.M_BiomeFoliage")));
	}
	const FMattekarBiomeSpeciesResolution* Gravel = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == TEXT("species/tundra-loose-gravel"); });
	TestTrue(TEXT("snow gravel uses its exact mesh, not the forest fallback"), Gravel &&
		Gravel->MeshPath == TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraLooseGravel.SM_TundraLooseGravel"));
	const TCHAR* UnderstoryIds[] = {TEXT("desert-saltbush"), TEXT("desert-spear-rosette"), TEXT("desert-wildflowers"), TEXT("desert-curled-leaf-litter"), TEXT("desert-root-fragments"), TEXT("desert-ironstone-chips")};
	const TCHAR* UnderstoryNames[] = {TEXT("DesertSaltbush"), TEXT("DesertSpearRosette"), TEXT("DesertWildflowers"), TEXT("DesertCurledLeafLitter"), TEXT("DesertRootFragments"), TEXT("DesertIronstoneChips")};
	for (int32 AssetIndex = 0; AssetIndex < UE_ARRAY_COUNT(UnderstoryIds); ++AssetIndex)
	{
		const FString Key = TEXT("species/") + FString(UnderstoryIds[AssetIndex]);
		const FMattekarBiomeSpeciesResolution* Accent = Resolution.Species.FindByPredicate(
			[&Key](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == Key; });
		TestTrue(TEXT("understory projects its exact authored mesh"), Accent &&
			Accent->MeshPath.EndsWith(FString::Printf(TEXT("SM_%s.SM_%s"), UnderstoryNames[AssetIndex], UnderstoryNames[AssetIndex])));
	}
	int32 IronstoneUnderstoryIndex = INDEX_NONE;
	for (int32 ObjectIndex = 0; ObjectIndex < RemasteredProvider.BundleObjects.Num(); ++ObjectIndex)
	{
		if (RemasteredProvider.BundleObjects[ObjectIndex].ProvidesContract ==
			TEXT("BiomeDesertIronstoneChipsMeshV1"))
		{
			IronstoneUnderstoryIndex = ObjectIndex;
			break;
		}
	}
	TestTrue(TEXT("ironstone understory fixture exists"), IronstoneUnderstoryIndex != INDEX_NONE);
	if (IronstoneUnderstoryIndex != INDEX_NONE)
	{
		FMattekarRenditionProviderRecord MissingUnderstory = RemasteredProvider;
		MissingUnderstory.BundleObjects.RemoveAt(IronstoneUnderstoryIndex);
		FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(MakeArrayView(&MissingUnderstory, 1), Index, Error);
		TestTrue(TEXT("missing required understory asset fails closed"), Index.IsEmpty());

		FMattekarRenditionProviderRecord SwappedUnderstory = RemasteredProvider;
		SwappedUnderstory.BundleObjects[IronstoneUnderstoryIndex].ObjectPaths[0] =
			TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSaltbush.SM_DesertSaltbush");
		FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(MakeArrayView(&SwappedUnderstory, 1), Index, Error);
		TestTrue(TEXT("swapped understory mesh fails closed"), Index.IsEmpty());
	}
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(MakeArrayView(Providers), Index, Error);
	for (const TCHAR* Name : {TEXT("Damiana"), TEXT("Myrrh"), TEXT("Wormwood")})
	{
		const FString Key = TEXT("species/herb-") + FString(Name).ToLower();
		const FMattekarBiomeSpeciesResolution* Herb = Resolution.Species.FindByPredicate(
			[&Key](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == Key; });
		TestTrue(TEXT("desert botanical projects its exact authored identity"), Herb &&
			Herb->MeshPath.EndsWith(FString::Printf(TEXT("SM_Herb%s.SM_Herb%s"), Name, Name)));
	}
	const FMattekarBiomeSpeciesResolution* Ginseng = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == TEXT("species/herb-ginseng"); });
	TestTrue(TEXT("botanical uses its exact mesh and foliage material"), Ginseng &&
		Ginseng->MeshPath.EndsWith(TEXT("SM_HerbGinseng.SM_HerbGinseng")) &&
		Ginseng->MaterialPath.EndsWith(TEXT("M_BiomeFoliage.M_BiomeFoliage")));
	FMattekarRenditionProviderRecord WrongHerb = RemasteredProvider;
	for (FMattekarRenditionProviderObject& Object : WrongHerb.BundleObjects)
	{
		if (Object.ProvidesContract == TEXT("BiomeHerbGinsengMeshV1"))
		{
			Object.ObjectPaths[0] = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HerbYarrow.SM_HerbYarrow");
		}
	}
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(MakeArrayView(&WrongHerb, 1), Index, Error);
	TestTrue(TEXT("swapped botanical identity is rejected"), Index.IsEmpty());
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(MakeArrayView(Providers), Index, Error);
	const FMattekarBiomeSpeciesResolution* Stone = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == TEXT("species/forest-moss-rock"); });
	TestTrue(TEXT("fieldstone uses dedicated stone material"), Stone &&
		Stone->MaterialPath.EndsWith(TEXT("M_BiomeStone.M_BiomeStone")));
	const FMattekarBiomeSpeciesResolution* GravelMaterial = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == TEXT("species/tundra-loose-gravel"); });
	TestTrue(TEXT("tundra gravel uses textured stone rather than flat foliage material"), GravelMaterial &&
		GravelMaterial->MaterialPath.EndsWith(TEXT("M_BiomeTundraStone.M_BiomeTundraStone")));
	const FMattekarBiomeSpeciesResolution* Twigs = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == TEXT("species/forest-fallen-twigs"); });
	TestTrue(TEXT("fallen twigs use dedicated bark material"), Twigs &&
		Twigs->MaterialPath.EndsWith(TEXT("M_BiomeBark.M_BiomeBark")));
	const FMattekarBiomeSpeciesResolution* Dense = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species) { return Species.SpeciesKey == TEXT("species/short-grass-dense"); });
	TestTrue(TEXT("dense stand uses dedicated mesh and existing grass material"), Dense &&
		Dense->MeshPath.EndsWith(TEXT("SM_ForestDenseGrass.SM_ForestDenseGrass")) &&
		Dense->MaterialPath.EndsWith(TEXT("M_BiomeFoliage.M_BiomeFoliage")));
	for (const TCHAR* Suffix : {TEXT("spreading"), TEXT("bent")})
	{
		const FMattekarBiomeSpeciesResolution* Grass = Resolution.Species.FindByPredicate(
			[Suffix](const FMattekarBiomeSpeciesResolution& Species)
			{
				return Species.SpeciesKey == FString(TEXT("species/short-grass-")) + Suffix;
			});
		TestTrue(TEXT("corner grass variant has its dedicated authored mesh"), Grass &&
			Grass->MeshPath.Contains(FString(Suffix) == TEXT("spreading")
				? TEXT("SM_ForestSpreadingGrass.") : TEXT("SM_ForestBentGrass.")));
	}
	const FMattekarBiomeSpeciesResolution* ForestMicroB = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species)
		{
			return Species.SpeciesKey == TEXT("species/grass-blade-b");
		});
	const FMattekarBiomeSpeciesResolution* ForestMesoB = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species)
		{
			return Species.SpeciesKey == TEXT("species/fern-clump-b");
		});
	const FMattekarBiomeSpeciesResolution* ShortGrass = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species)
		{
			return Species.SpeciesKey == TEXT("species/short-grass");
		});
	TestTrue(TEXT("temperate Micro alternate has dedicated authored mesh"),
		ForestMicroB != nullptr && ForestMicroB->MeshPath.EndsWith(
			TEXT("SM_ForestMicroCompositeB.SM_ForestMicroCompositeB")));
	TestTrue(TEXT("temperate Meso alternate has dedicated authored mesh"),
		ForestMesoB != nullptr && ForestMesoB->MeshPath.EndsWith(
			TEXT("forest-fern-clump-b-v2.forest-fern-clump-b-v2")));
	TestTrue(TEXT("temperate compact coverage has dedicated authored mesh"),
		ShortGrass != nullptr && ShortGrass->MeshPath.EndsWith(
			TEXT("SM_ForestShortGrass.SM_ForestShortGrass")));
	const FMattekarBiomeSpeciesResolution* DesertMicro = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species)
		{
			return Species.SpeciesKey == TEXT("species/desert-pebble");
		});
	const FMattekarBiomeSpeciesResolution* DesertMeso = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species)
		{
			return Species.SpeciesKey == TEXT("species/dry-tuft");
		});
	const FMattekarBiomeSpeciesResolution* DesertShrub = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species)
		{
			return Species.SpeciesKey == TEXT("species/desert-shrub");
		});
	const FMattekarBiomeSpeciesResolution* DesertSandstone = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species)
		{
			return Species.SpeciesKey == TEXT("species/sandstone-shard");
		});
	const FMattekarBiomeSpeciesResolution* DesertStory = Resolution.Species.FindByPredicate(
		[](const FMattekarBiomeSpeciesResolution& Species)
		{
			return Species.SpeciesKey == TEXT("species/desert-story-scatter");
		});
	TestTrue(TEXT("desert Micro species has dedicated authored mesh"),
		DesertMicro != nullptr && DesertMicro->MeshPath.EndsWith(
			TEXT("SM_DesertMicroComposite.SM_DesertMicroComposite")));
	TestTrue(TEXT("desert Meso species has dedicated authored mesh"),
		DesertMeso != nullptr && DesertMeso->MeshPath.EndsWith(
			TEXT("SM_DesertDryTuftClump.SM_DesertDryTuftClump")));
	TestTrue(TEXT("desert shrub species has dedicated authored mesh"),
		DesertShrub != nullptr && DesertShrub->MeshPath.EndsWith(
			TEXT("SM_DesertDryShrubCluster.SM_DesertDryShrubCluster")));
	TestTrue(TEXT("desert sandstone species has dedicated authored mesh"),
		DesertSandstone != nullptr && DesertSandstone->MeshPath.EndsWith(
			TEXT("SM_DesertSandstoneShards.SM_DesertSandstoneShards")));
	TestTrue(TEXT("desert story species has dedicated authored mesh"),
		DesertStory != nullptr && DesertStory->MeshPath.EndsWith(
			TEXT("SM_DesertStoryScatter.SM_DesertStoryScatter")));
	TestTrue(TEXT("Classic resolves the explicit Base no-added-dressing profile"),
		FMattekarRenditionProviderPlan::ResolveBiomePresentation(
			Index, 33, Provider.TargetKey, BiomeRequest(EMattekarRenditionChoiceV1::Classic),
			Resolution));
	TestEqual(TEXT("Classic provider is Base-authorized"), Resolution.ProviderRole,
		EMattekarRenditionPackRole::Base);
	TestEqual(TEXT("Classic-none profile projects into the runtime resolution"),
		Resolution.ProfileDefinitionPath,
		FString(TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_ClassicNone.DA_ClassicNone")));
	FMattekarRenditionProviderRecord WrongClassicPath = ClassicProvider;
	WrongClassicPath.BundleObjects[0].ObjectPaths[0] =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_Other.DA_Other");
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongClassicPath, 1), Index, Error);
	TestTrue(TEXT("Base Classic-none requires the exact authoritative profile path"),
		Index.IsEmpty());
	FMattekarRenditionProviderRecord WrongRemasteredPath = RemasteredProvider;
	WrongRemasteredPath.BundleObjects[1].ObjectPaths[0] =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_Other.SM_Other");
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongRemasteredPath, 1), Index, Error);
	TestTrue(TEXT("Base Remastered requires the exact authored proxy paths"),
		Index.IsEmpty());
	FMattekarRenditionProviderRecord WrongRemasteredTarget = RemasteredProvider;
	WrongRemasteredTarget.BundleObjects[1].TargetKey =
		EnvironmentTarget(TEXT("biome-remastered-unrelated"));
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongRemasteredTarget, 1), Index, Error);
	TestTrue(TEXT("Base Remastered requires the exact child semantic targets"),
		Index.IsEmpty());

	FMattekarRenditionProviderRecord Incomplete = Provider;
	FMattekarRenditionProviderRecord MissingGroundcover = RemasteredProvider;
	MissingGroundcover.BundleObjects.RemoveAt(MissingGroundcover.BundleObjects.Num() - 1);
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&MissingGroundcover, 1), Index, Error);
	TestTrue(TEXT("missing groundcover mesh quarantines the authored bundle"), Index.IsEmpty());
	FMattekarRenditionProviderRecord WrongGroundcover = RemasteredProvider;
	WrongGroundcover.BundleObjects[WrongGroundcover.BundleObjects.Num() - 1].ObjectPaths[0] =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestShortGrass.SM_ForestShortGrass");
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongGroundcover, 1), Index, Error);
	TestTrue(TEXT("groundcover variants cannot alias the upright grass mesh"), Index.IsEmpty());
	// The binding manifest owns omissions; the catalog may contain a smaller mesh subset.
	Incomplete.BundleObjects.RemoveAt(4, Incomplete.BundleObjects.Num() - 4);
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&Incomplete, 1), Index, Error);
	TestTrue(TEXT("a three-species Local subset resolves"),
		FMattekarRenditionProviderPlan::ResolveBiomePresentation(
			Index, 31, Provider.TargetKey, BiomeRequest(EMattekarRenditionChoiceV1::Restored),
			Resolution));
	TestEqual(TEXT("only the subset species project"), Resolution.Species.Num(), 3);
	Incomplete.BundleObjects.RemoveAt(1, Incomplete.BundleObjects.Num() - 1);
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&Incomplete, 1), Index, Error);
	TestTrue(TEXT("biome bundle without any species is quarantined"), Index.IsEmpty());
	TestTrue(TEXT("empty biome bundle reports a diagnostic"), !Error.IsEmpty());
	FMattekarRenditionProviderRecord WrongRole = Provider;
	WrongRole.Role = EMattekarRenditionPackRole::Base;
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongRole, 1), Index, Error);
	TestTrue(TEXT("Base role cannot impersonate the accepted Local biome provider"),
		Index.IsEmpty());
	FMattekarRenditionProviderRecord WrongPath = Provider;
	WrongPath.BundleObjects[1].ObjectPaths[0] = TEXT("/Game/Unowned/SM_X.SM_X");
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongPath, 1), Index, Error);
	TestTrue(TEXT("biome provider cannot escape the imported AcAssets namespace"),
		Index.IsEmpty());
	TestTrue(TEXT("wrong-path biome bundle reports a diagnostic"),
		!Error.IsEmpty());
	FMattekarRenditionProviderRecord WrongParentClass = Provider;
	WrongParentClass.BundleObjects[0].ExpectedClass = TEXT("/Script/CoreUObject.Object");
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongParentClass, 1), Index, Error);
	TestTrue(TEXT("placement-set parent must retain its production StaticMesh class"),
		Index.IsEmpty());
	FMattekarRenditionProviderRecord ExtraRequired = Provider;
	AddBiomeObject(ExtraRequired, EnvironmentTarget(TEXT("biome-extra")),
		TEXT("UnexpectedRequiredContractV1"), TEXT("/Script/Engine.StaticMesh"),
		TEXT("/Game/AcAssets/Biome/SM_Extra.SM_Extra"), 50);
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&ExtraRequired, 1), Index, Error);
	TestTrue(TEXT("exact biome bundle rejects an extra required catalog object"),
		Index.IsEmpty());
	FMattekarRenditionProviderRecord WrongObjectFamily = Provider;
	WrongObjectFamily.BundleObjects[1].Family = EMattekarRenditionFamily::Water;
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongObjectFamily, 1), Index, Error);
	TestTrue(TEXT("biome bundle rejects a transitive object from another family"),
		Index.IsEmpty());
	FMattekarRenditionProviderRecord WrongObjectRendition = Provider;
	WrongObjectRendition.BundleObjects[1].Rendition = EMattekarRenditionChoiceV1::Classic;
	FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
		MakeArrayView(&WrongObjectRendition, 1), Index, Error);
	TestTrue(TEXT("biome bundle rejects a transitive object from another rendition"),
		Index.IsEmpty());
	return true;
}

#endif
