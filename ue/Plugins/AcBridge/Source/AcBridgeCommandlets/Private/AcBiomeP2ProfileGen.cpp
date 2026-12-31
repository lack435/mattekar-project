#include "AcBiomeP2ProfileGen.h"

#include "AcBiomeP2AssetGenShared.h"
#include "AcBiomeP2MeshGen.h"
#include "AcBiomeBarkMaterial.h"
#include "AcBiomeStoneMaterial.h"
#include "AcHoltburgHillBindings.h"
#include "MattekarDesertGround.h"
#include "Materials/MaterialInterface.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "UObject/Package.h"

namespace AcBiomeP2AssetGenPrivate
{
	// The short-grass variants (with short-grass-dense below) draw the coverage's variant stands
	// (AcBiomeCoverageVariants, ADR 0049 `coverage.<variant>_share`).
	void AddGroundcoverBindings(UAcBiomeProfileAsset& Profile,
		UStaticMesh* SpreadingMesh, UStaticMesh* BentMesh, UMaterialInterface* Material)
	{
		const TCHAR* Keys[] = {TEXT("species/short-grass-spreading"), TEXT("species/short-grass-bent")};
		UStaticMesh* Meshes[] = {SpreadingMesh, BentMesh};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Keys); ++Index)
		{
			Profile.MicroSpeciesKeys.AddUnique(Keys[Index]);
			Profile.AuthoredSpeciesBindings.RemoveAll([&](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
			{
				return Binding.SpeciesKey == Keys[Index];
			});
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = Keys[Index];
			Binding.bMeso = false;
			Binding.Mesh = Meshes[Index];
			Binding.Material = Material;
		}
	}

	bool AddHoltburgGroundCoverBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material)
	{
		const TCHAR* HoltburgAssetIds[] = {TEXT("holtburg-dry-grass"), TEXT("holtburg-creeping-weed"),
            TEXT("holtburg-fine-grass"), TEXT("holtburg-white-flowers"), TEXT("holtburg-hillside-scrub")};
		const TCHAR* MeshNames[] = {TEXT("SM_HoltburgDryGrass"), TEXT("SM_HoltburgCreepingWeed"),
            TEXT("SM_HoltburgFineGrass"), TEXT("SM_HoltburgWhiteFlowers"), TEXT("SM_HoltburgHillsideScrub")};
		const double Revisions[] = {2, 1, 3, 1, 1};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(HoltburgAssetIds); ++Index)
		{
			const FString AssetId(HoltburgAssetIds[Index]);
			const FString SpeciesKey = TEXT("species/") + AssetId;
			UStaticMesh* Mesh = BuildAuthoredMesh(MeshNames[Index], Material, TEXT("R3/HoltburgGroundCover"),
				*(AssetId + TEXT(".mesh.json")), *AssetId, Revisions[Index],
                FVector3f(1.0f), Index == 1); // Curved grass/straw use the preview's sRGB vertex bytes.
			if (!Mesh) { return false; }
			Profile.MicroSpeciesKeys.AddUnique(SpeciesKey);
			Profile.AuthoredSpeciesBindings.RemoveAll([&SpeciesKey](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
			{ return Binding.SpeciesKey == SpeciesKey; });
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = SpeciesKey;
			Binding.Mesh = Mesh;
			Binding.Material = Material;
			Binding.bMeso = false;
		}
		// Lawn clumps draw a region's share of the meadow grass tufts (ADR 0049,
		// AcBiomeLawnClumps): meshes the dressing loads by path, not species of their own.
		for (const TCHAR* Variant : {TEXT("a"), TEXT("b"), TEXT("c")})
		{
			const FString AssetId = FString(TEXT("holtburg-lawn-clump-")) + Variant;
			const FString MeshName = FString(TEXT("SM_HoltburgLawnClump")) + FString(Variant).ToUpper();
			if (!BuildAuthoredMesh(*MeshName, Material, TEXT("R3/HoltburgGroundCover"),
					*(AssetId + TEXT(".mesh.json")), *AssetId, 1, FVector3f(1.0f), false))
			{
				return false;
			}
		}
		return true;
	}

	bool AddSnowCornerBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material)
	{
		UMaterial* StoneMaterial = BuildAcBiomeTundraStoneMaterial();
		if (!StoneMaterial) { return false; }
		const TCHAR* SnowAssetIds[] = {TEXT("tundra-wind-grass"), TEXT("tundra-seed-sedge"),
			TEXT("tundra-dwarf-willow"), TEXT("tundra-juniper-mat"), TEXT("tundra-loose-gravel"), TEXT("tundra-conifer-litter"),
			TEXT("tundra-ribbon-grass"), TEXT("tundra-frost-reed"), TEXT("tundra-cushion-grass"),
			TEXT("tundra-embedded-slate"), TEXT("tundra-scree-cluster"), TEXT("herb-bistort"), TEXT("herb-eyebright"),
			TEXT("tundra-willow-thicket")};
		const TCHAR* MeshNames[] = {TEXT("SM_TundraWindGrass"), TEXT("SM_TundraSeedSedge"),
			TEXT("SM_TundraDwarfWillow"), TEXT("SM_TundraJuniperMat"), TEXT("SM_TundraLooseGravel"), TEXT("SM_TundraConiferLitter"),
			TEXT("SM_TundraRibbonGrass"), TEXT("SM_TundraFrostReed"), TEXT("SM_TundraCushionGrass"),
			TEXT("SM_TundraEmbeddedSlate"), TEXT("SM_TundraScreeCluster"), TEXT("SM_HerbBistort"), TEXT("SM_HerbEyebright"),
			TEXT("SM_TundraWillowThicket")};
		const TCHAR* SourceDirs[] = {TEXT("R3/SnowTundra"), TEXT("R3/SnowTundra"), TEXT("R3/SnowTundra"),
			TEXT("R3/SnowTundra"), TEXT("R3/SnowTundra"), TEXT("R3/SnowTundra"), TEXT("R3/SnowTundra"),
			TEXT("R3/SnowTundra"), TEXT("R3/SnowTundra"), TEXT("R3/SnowTundraScree"),
			TEXT("R3/SnowTundraScree"), TEXT("R3/SnowTundraBotanicals"), TEXT("R3/SnowTundraBotanicals"),
			TEXT("R3/SnowTundraShrub")};
		const double AuthoredRevisions[] = {7, 7, 7, 7, 7, 7, 7, 7, 7, 4, 4, 1, 1, 5};
		static_assert(UE_ARRAY_COUNT(AuthoredRevisions) == UE_ARRAY_COUNT(SnowAssetIds));
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(SnowAssetIds); ++Index)
		{
			const FString AssetId(SnowAssetIds[Index]);
			const FString SpeciesKey = TEXT("species/") + AssetId;
			const bool bStone = AssetId == TEXT("tundra-loose-gravel") ||
				AssetId == TEXT("tundra-embedded-slate") || AssetId == TEXT("tundra-scree-cluster");
			UMaterialInterface* SpeciesMaterial = bStone ? StoneMaterial : Material;
			UStaticMesh* Mesh = BuildAuthoredMesh(MeshNames[Index], SpeciesMaterial,
				SourceDirs[Index], *(AssetId + TEXT(".mesh.json")), *AssetId,
				AuthoredRevisions[Index]);
			if (!Mesh) { return false; }
			Profile.MicroSpeciesKeys.AddUnique(SpeciesKey);
			Profile.AuthoredSpeciesBindings.RemoveAll([&SpeciesKey](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
			{
				return Binding.SpeciesKey == SpeciesKey;
			});
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = SpeciesKey;
			Binding.Mesh = Mesh;
			Binding.Material = SpeciesMaterial;
			Binding.bMeso = false;
		}
		return true;
	}

	bool AddDesertCornerBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material)
	{
		const TCHAR* AssetIds[] = {TEXT("herb-damiana"), TEXT("herb-myrrh"),
			TEXT("desert-wind-grass"), TEXT("desert-mineral-fragments")};
		const TCHAR* MeshNames[] = {TEXT("SM_HerbDamiana"), TEXT("SM_HerbMyrrh"),
			TEXT("SM_DesertWindGrass"), TEXT("SM_DesertMineralFragments")};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(AssetIds); ++Index)
		{
			const FString AssetId(AssetIds[Index]);
			const FString SpeciesKey = TEXT("species/") + AssetId;
			const bool bImported = AssetId == TEXT("desert-wind-grass") || AssetId == TEXT("herb-myrrh") ||
				AssetId == TEXT("desert-mineral-fragments");
			UStaticMesh* Mesh = bImported
				? LoadObject<UStaticMesh>(nullptr, *FString::Printf(
					TEXT("/Game/Mattekar/Rendition/Biome/P2/%s.%s"), MeshNames[Index], MeshNames[Index]))
				: BuildAuthoredMesh(MeshNames[Index], Material, TEXT("R3/DesertCorner"),
					*(AssetId + TEXT(".mesh.json")), *AssetId, 1);
			if (!Mesh) { return false; }
			Profile.MicroSpeciesKeys.AddUnique(SpeciesKey);
			Profile.AuthoredSpeciesBindings.RemoveAll([&SpeciesKey](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
			{
				return Binding.SpeciesKey == SpeciesKey;
			});
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = SpeciesKey;
			Binding.Mesh = Mesh;
			Binding.Material = bImported ? Mesh->GetMaterial(0) : Material;
			Binding.bMeso = false;
		}
		return true;
	}

	bool AddDesertBroadStrokesBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material)
	{
		const TCHAR* BroadAssetIds[] = {TEXT("desert-spreading-grass"), TEXT("desert-seedhead-grass"), TEXT("herb-wormwood"), TEXT("desert-palm-frond-litter"), TEXT("desert-weathered-slab"), TEXT("desert-quartz-cluster"), TEXT("desert-dead-scrub")};
		const TCHAR* MeshNames[] = {TEXT("SM_DesertSpreadingGrass"), TEXT("SM_DesertSeedheadGrass"), TEXT("SM_HerbWormwood"), TEXT("SM_DesertPalmFrondLitter"), TEXT("SM_DesertWeatheredSlab"), TEXT("SM_DesertQuartzCluster"), TEXT("SM_DesertDeadScrub")};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(BroadAssetIds); ++Index)
		{
			const FString AssetId(BroadAssetIds[Index]);
			const FString SpeciesKey = TEXT("species/") + AssetId;
			const bool bImported = AssetId == TEXT("desert-dead-scrub") || AssetId == TEXT("desert-palm-frond-litter") ||
				AssetId == TEXT("desert-weathered-slab") || AssetId == TEXT("desert-quartz-cluster");
			UStaticMesh* Mesh = bImported
				? LoadObject<UStaticMesh>(nullptr, *FString::Printf(
					TEXT("/Game/Mattekar/Rendition/Biome/P2/%s.%s"), MeshNames[Index], MeshNames[Index]))
				: BuildAuthoredMesh(MeshNames[Index], Material, TEXT("R3/DesertBroadStrokes"),
					*(AssetId + TEXT(".mesh.json")), *AssetId, 1);
			if (!Mesh) { return false; }
			Profile.MicroSpeciesKeys.AddUnique(SpeciesKey);
			Profile.AuthoredSpeciesBindings.RemoveAll([&SpeciesKey](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
			{
				return Binding.SpeciesKey == SpeciesKey;
			});
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = SpeciesKey;
			Binding.Mesh = Mesh;
			Binding.Material = bImported ? Mesh->GetMaterial(0) : Material;
			Binding.bMeso = false;
		}
		return true;
	}

	bool AddDesertUnderstoryBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material)
	{
		const TCHAR* AssetIds[] = {TEXT("desert-saltbush"), TEXT("desert-spear-rosette"), TEXT("desert-wildflowers"), TEXT("desert-curled-leaf-litter"), TEXT("desert-root-fragments"), TEXT("desert-ironstone-chips")};
		const TCHAR* MeshNames[] = {TEXT("SM_DesertSaltbush"), TEXT("SM_DesertSpearRosette"), TEXT("SM_DesertWildflowers"), TEXT("SM_DesertCurledLeafLitter"), TEXT("SM_DesertRootFragments"), TEXT("SM_DesertIronstoneChips")};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(AssetIds); ++Index)
		{
			const FString AssetId(AssetIds[Index]);
			const FString SpeciesKey = TEXT("species/") + AssetId;
			const bool bImported = AssetId == TEXT("desert-ironstone-chips") || AssetId == TEXT("desert-wildflowers") ||
				AssetId == TEXT("desert-spear-rosette") || AssetId == TEXT("desert-curled-leaf-litter");
			UStaticMesh* Mesh = bImported
				? LoadObject<UStaticMesh>(nullptr, *FString::Printf(
					TEXT("/Game/Mattekar/Rendition/Biome/P2/%s.%s"), MeshNames[Index], MeshNames[Index]))
				: BuildAuthoredMesh(MeshNames[Index], Material, TEXT("R3/DesertUnderstory"), *(AssetId + TEXT(".mesh.json")), *AssetId, 1);
			if (!Mesh) { return false; }
			Profile.MicroSpeciesKeys.AddUnique(SpeciesKey);
			Profile.AuthoredSpeciesBindings.RemoveAll([&SpeciesKey](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
			{
				return Binding.SpeciesKey == SpeciesKey;
			});
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = SpeciesKey;
			Binding.Mesh = Mesh;
			Binding.Material = bImported ? Mesh->GetMaterial(0) : Material;
			Binding.bMeso = false;
		}
		return true;
	}

	bool AddSpellBotanicalBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material)
	{
		const TCHAR* Names[] = {TEXT("Yarrow"), TEXT("Comfrey"), TEXT("Mugwort"),
			TEXT("Ginseng"), TEXT("Shadowroot"), TEXT("Soulweed")};
		for (const TCHAR* Name : Names)
		{
			const FString AssetId = TEXT("herb-") + FString(Name).ToLower();
			const FString MeshName = TEXT("SM_Herb") + FString(Name);
			const FString SpeciesKey = TEXT("species/") + AssetId;
			UStaticMesh* Mesh = BuildAuthoredMesh(*MeshName, Material,
				TEXT("R2B/SpellBotanicals"), *(AssetId + TEXT(".mesh.json")), *AssetId, 1);
			if (!Mesh) { return false; }
			Profile.MicroSpeciesKeys.AddUnique(SpeciesKey);
			Profile.AuthoredSpeciesBindings.RemoveAll([&SpeciesKey](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
			{
				return Binding.SpeciesKey == SpeciesKey;
			});
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = SpeciesKey;
			Binding.Mesh = Mesh;
			Binding.Material = Material;
			Binding.bMeso = false;
		}
		return true;
	}

	bool AddCornerAccentBindings(UAcBiomeProfileAsset& Profile, UMaterialInterface* Material)
	{
		UMaterial* StoneMaterial = BuildAcBiomeStoneMaterial();
		if (!StoneMaterial) { return false; }
		UMaterial* BarkMaterial = BuildAcBiomeBarkMaterial();
		if (!BarkMaterial) { return false; }
		// The tall fern is authored World Art with its own surface and wind (#4234), imported by
		// ue/Tools/import_forest_tall_fern.py; bind the saved mesh and material, never rebuild them here.
		UStaticMesh* TallFern = LoadObject<UStaticMesh>(nullptr, TEXT(
			"/Game/Mattekar/Rendition/WorldArt/ForestTallFern/forest-tall-fern-v3/StaticMeshes/forest-tall-fern-v3.forest-tall-fern-v3"));
		UMaterialInterface* TallFernMaterial = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/M_ForestTallFern.M_ForestTallFern"));
		if (!TallFern || !TallFernMaterial)
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error,
				TEXT("The forest tall fern is not imported; run ue/Tools/import_forest_tall_fern.py in the editor first"));
			return false;
		}
		Profile.MicroSpeciesKeys.AddUnique(TEXT("species/forest-tall-fern"));
		Profile.AuthoredSpeciesBindings.RemoveAll([](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
		{
			return Binding.SpeciesKey == TEXT("species/forest-tall-fern");
		});
		FAcBiomeAuthoredSpeciesAssetBinding& TallFernBinding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
		TallFernBinding.SpeciesKey = TEXT("species/forest-tall-fern");
		TallFernBinding.Mesh = TallFern;
		TallFernBinding.Material = TallFernMaterial;
		TallFernBinding.bMeso = false;
		UStaticMesh* MossRock = BuildAuthoredMesh(TEXT("SM_ForestMossRock"), StoneMaterial,
			TEXT("R2B/CornerAccents"), TEXT("forest-moss-rock.mesh.json"), TEXT("forest-moss-rock"), 2);
		if (!MossRock) { return false; }
		Profile.MicroSpeciesKeys.AddUnique(TEXT("species/forest-moss-rock"));
		Profile.AuthoredSpeciesBindings.RemoveAll([](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
		{
			return Binding.SpeciesKey == TEXT("species/forest-moss-rock");
		});
		FAcBiomeAuthoredSpeciesAssetBinding& MossRockBinding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
		MossRockBinding.SpeciesKey = TEXT("species/forest-moss-rock");
		MossRockBinding.Mesh = MossRock;
		MossRockBinding.Material = StoneMaterial;
		MossRockBinding.bMeso = false;
		UStaticMesh* Mushrooms = BuildAuthoredMesh(TEXT("SM_ForestMushrooms"), Material,
			TEXT("R2B/CornerAccents"), TEXT("forest-mushrooms.mesh.json"), TEXT("forest-mushrooms"), 2);
		if (!Mushrooms) { return false; }
		Profile.MicroSpeciesKeys.AddUnique(TEXT("species/forest-mushrooms"));
		Profile.AuthoredSpeciesBindings.RemoveAll([](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
		{
			return Binding.SpeciesKey == TEXT("species/forest-mushrooms");
		});
		FAcBiomeAuthoredSpeciesAssetBinding& MushroomsBinding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
		MushroomsBinding.SpeciesKey = TEXT("species/forest-mushrooms");
		MushroomsBinding.Mesh = Mushrooms;
		MushroomsBinding.Material = Material;
		MushroomsBinding.bMeso = false;
		UStaticMesh* FallenTwigs = BuildAuthoredMesh(TEXT("SM_ForestFallenTwigs"), BarkMaterial,
			TEXT("R2B/CornerAccents"), TEXT("forest-fallen-twigs.mesh.json"), TEXT("forest-fallen-twigs"), 2);
		if (!FallenTwigs) { return false; }
		Profile.MicroSpeciesKeys.AddUnique(TEXT("species/forest-fallen-twigs"));
		Profile.AuthoredSpeciesBindings.RemoveAll([](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
		{
			return Binding.SpeciesKey == TEXT("species/forest-fallen-twigs");
		});
		FAcBiomeAuthoredSpeciesAssetBinding& FallenTwigsBinding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
		FallenTwigsBinding.SpeciesKey = TEXT("species/forest-fallen-twigs");
		FallenTwigsBinding.Mesh = FallenTwigs;
		FallenTwigsBinding.Material = BarkMaterial;
		FallenTwigsBinding.bMeso = false;
		UStaticMesh* DenseGrass = BuildAuthoredMesh(TEXT("SM_ForestDenseGrass"), Material,
			TEXT("R2B/CornerAccents"), TEXT("forest-dense-grass.mesh.json"), TEXT("forest-dense-grass"), 2);
		if (!DenseGrass) { return false; }
		Profile.MicroSpeciesKeys.AddUnique(TEXT("species/short-grass-dense"));
		Profile.AuthoredSpeciesBindings.RemoveAll([](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
		{
			return Binding.SpeciesKey == TEXT("species/short-grass-dense");
		});
		FAcBiomeAuthoredSpeciesAssetBinding& DenseGrassBinding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
		DenseGrassBinding.SpeciesKey = TEXT("species/short-grass-dense");
		DenseGrassBinding.Mesh = DenseGrass;
		DenseGrassBinding.Material = Material;
		DenseGrassBinding.bMeso = false;
		return true;
	}

	bool AddDesertGroundBindings(UAcBiomeProfileAsset& Profile)
	{
		bool bComplete = true;
		MattekarDesertGround::ForEachShape([&](const FString& Slug, const FString& MeshPath, const FString& Surface)
		{
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *MeshPath);
			UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, *Surface);
			if (!Mesh || !Material || Mesh->GetMaterial(0) != Material)
			{
				bComplete = false;
				return;
			}
			const FString Key = TEXT("species/") + Slug;
			Profile.MicroSpeciesKeys.AddUnique(Key);
			Profile.AuthoredSpeciesBindings.RemoveAll([&Key](const FAcBiomeAuthoredSpeciesAssetBinding& Existing)
			{
				return Existing.SpeciesKey == Key;
			});
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = Key;
			Binding.Mesh = Mesh;
			Binding.Material = Material;
			Binding.bMeso = false;
		});
		return bComplete;
	}

	bool AddVolcanicReliefBindings(UAcBiomeProfileAsset& Profile)
	{
		UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/VolcanicFractureRelief/MI_VolcanicFractureRelief.MI_VolcanicFractureRelief"));
		if (!Material) { return false; }
		const TCHAR* Slugs[] = {TEXT("shelf"), TEXT("crown"), TEXT("ribbon"), TEXT("split"), TEXT("flakes")};
		const TCHAR* Names[] = {TEXT("Shelf"), TEXT("Crown"), TEXT("Ribbon"), TEXT("Split"), TEXT("Flakes")};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Slugs); ++Index)
		{
			const FString AssetId = FString(TEXT("volcanic-fracture-")) + Slugs[Index];
			const FString SpeciesKey = TEXT("species/") + AssetId;
			const FString MeshName = FString(TEXT("SM_VolcanicFracture")) + Names[Index];
			UStaticMesh* Mesh = BuildAuthoredMesh(*MeshName, Material, TEXT("R3/VolcanicFractureRelief"),
				*(AssetId + TEXT(".mesh.json")), *AssetId, 1);
			if (!Mesh) { return false; }
			Profile.MicroSpeciesKeys.AddUnique(SpeciesKey);
			Profile.AuthoredSpeciesBindings.RemoveAll([&SpeciesKey](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
			{
				return Binding.SpeciesKey == SpeciesKey;
			});
			FAcBiomeAuthoredSpeciesAssetBinding& Binding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = SpeciesKey;
			Binding.Mesh = Mesh;
			Binding.Material = Material;
			Binding.bMeso = false;
			if (Index < 4)
			{
				// Import variants reuse the exact promoted source; ACBD stays uniformly scaled.
				const FString WallName = FString(TEXT("SM_VolcanicWall")) + Names[Index];
				UStaticMesh* WallMesh = BuildAuthoredMesh(*WallName, Material, TEXT("R3/VolcanicFractureRelief"),
					*(AssetId + TEXT(".mesh.json")), *AssetId, 1, FVector3f(4.0f, 3.2f, 0.85f));
				if (!WallMesh) { return false; }
				const FString WallKey = FString(TEXT("species/volcanic-wall-")) + Slugs[Index];
				Profile.MicroSpeciesKeys.AddUnique(WallKey);
				Profile.AuthoredSpeciesBindings.RemoveAll([&WallKey](const FAcBiomeAuthoredSpeciesAssetBinding& Existing)
				{
					return Existing.SpeciesKey == WallKey;
				});
				FAcBiomeAuthoredSpeciesAssetBinding& WallBinding = Profile.AuthoredSpeciesBindings.AddDefaulted_GetRef();
				WallBinding.SpeciesKey = WallKey;
				WallBinding.Mesh = WallMesh;
				WallBinding.Material = Material;
			}
		}
		// Strip retired terrain-fitted caldera ledge derivatives (#9829).
		const FString RetiredPrefix = FString(TEXT("species/")) + TEXT("volcanic-wall-outcrop-");
		Profile.MicroSpeciesKeys.RemoveAll([&RetiredPrefix](const FString& Key)
		{
			return Key.StartsWith(RetiredPrefix);
		});
		Profile.AuthoredSpeciesBindings.RemoveAll([&RetiredPrefix](const FAcBiomeAuthoredSpeciesAssetBinding& Binding)
		{
			return Binding.SpeciesKey.StartsWith(RetiredPrefix);
		});
		return true;
	}

	UAcBiomeProfileAsset* BuildProfile(
		UStaticMesh* MicroMesh, UStaticMesh* MesoMesh,
		UStaticMesh* MicroVariantMesh, UStaticMesh* MesoVariantMesh,
		UStaticMesh* ShortGrassMesh, UStaticMesh* SpreadingMesh, UStaticMesh* BentMesh,
		UStaticMesh* DesertMicroMesh, UStaticMesh* DesertMesoMesh,
		UStaticMesh* DesertShrubMesh, UStaticMesh* DesertSandstoneMesh,
		UStaticMesh* DesertStoryMesh,
		UMaterialInterface* Material)
	{
		const FString PackageName = FString(AssetRoot) + TEXT("/DA_TemperateRemastered");
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(
			nullptr, *(PackageName + TEXT(".DA_TemperateRemastered")));
		UPackage* Package = Profile ? Profile->GetPackage() : CreatePackage(*PackageName);
		if (Package == nullptr) { return nullptr; }
		const bool bCreated = Profile == nullptr;
		if (Profile == nullptr)
		{
			Profile = NewObject<UAcBiomeProfileAsset>(
				Package, TEXT("DA_TemperateRemastered"),
				RF_Public | RF_Standalone | RF_Transactional);
		}
		if (Profile == nullptr) { return nullptr; }
		Profile->ProfileKey = TEXT("profile/temperate");
		Profile->MicroSpeciesKeys = {
			TEXT("species/desert-pebble"),
			TEXT("species/desert-shrub"),
			TEXT("species/desert-story-scatter"),
			TEXT("species/grass-blade"),
			TEXT("species/grass-blade-b"),
			TEXT("species/obsidian-chip"),
			TEXT("species/sandstone-shard"),
			TEXT("species/snow-grass-tip"),
			TEXT("species/short-grass"),
			TEXT("species/terrain-outcrop-primary"),
			TEXT("species/terrain-outcrop-flank-a"),
			TEXT("species/terrain-outcrop-flank-b"),
			TEXT("species/terrain-outcrop-step"),
			TEXT("species/wet-litter"),
		};
		Profile->MicroMesh = MicroMesh;
		Profile->MicroMaterial = Material;
		Profile->MesoSpeciesKeys = {
			TEXT("species/dry-tuft"),
			TEXT("species/fern-clump"),
			TEXT("species/fern-clump-b"),
			TEXT("species/glassy-shard"),
			TEXT("species/hardy-shrub"),
			TEXT("species/reed-clump"),
		};
		// The fern clumps wear the forest fern's surface and wind (#4298 follow-up), as does every
		// Meso species drawn with them.
		UMaterialInterface* FernMaterial = LoadObject<UMaterialInterface>(nullptr, FernClumpMaterialPath);
		if (!FernMaterial) { return nullptr; }
		Profile->MesoMesh = MesoMesh;
		Profile->MesoMaterial = FernMaterial;
		Profile->AuthoredSpeciesBindings.Reset();
		auto AddBinding = [Profile, Material, DesertMicroMesh, DesertShrubMesh, DesertMesoMesh](
			const TCHAR* SpeciesKey, bool bMeso, UStaticMesh* Mesh)
		{
			FAcBiomeAuthoredSpeciesAssetBinding& Binding =
				Profile->AuthoredSpeciesBindings.AddDefaulted_GetRef();
			Binding.SpeciesKey = SpeciesKey;
			Binding.bMeso = bMeso;
			Binding.Mesh = Mesh;
			if (Mesh == DesertMicroMesh || Mesh == DesertShrubMesh || Mesh == DesertMesoMesh)
			{
				Binding.Material = Mesh->GetMaterial(0);
				return;
			}
			Binding.Material = FString(SpeciesKey).StartsWith(TEXT("species/terrain-outcrop-"))
				? LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeStone.M_BiomeStone")) : Material;
		};
		for (const FString& SpeciesKey : Profile->MicroSpeciesKeys)
		{
			UStaticMesh* SpeciesMesh = MicroMesh;
			if (SpeciesKey == TEXT("species/desert-pebble")) { SpeciesMesh = DesertMicroMesh; }
			else if (SpeciesKey == TEXT("species/desert-shrub")) { SpeciesMesh = DesertShrubMesh; }
			else if (SpeciesKey == TEXT("species/sandstone-shard")) { SpeciesMesh = DesertSandstoneMesh; }
			else if (SpeciesKey == TEXT("species/desert-story-scatter")) { SpeciesMesh = DesertStoryMesh; }
			else if (SpeciesKey == TEXT("species/grass-blade-b")) { SpeciesMesh = MicroVariantMesh; }
			else if (SpeciesKey == TEXT("species/short-grass")) { SpeciesMesh = ShortGrassMesh; }
			else if (SpeciesKey == TEXT("species/terrain-outcrop-primary"))
			{
				SpeciesMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropPrimary.SM_TerrainOutcropPrimary"));
				if (!SpeciesMesh) { return nullptr; }
			}
			else if (SpeciesKey == TEXT("species/terrain-outcrop-flank-a"))
			{
				SpeciesMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropFlankA.SM_TerrainOutcropFlankA"));
				if (!SpeciesMesh) { return nullptr; }
			}
			else if (SpeciesKey == TEXT("species/terrain-outcrop-flank-b"))
			{
				SpeciesMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropFlankB.SM_TerrainOutcropFlankB"));
				if (!SpeciesMesh) { return nullptr; }
			}
			else if (SpeciesKey == TEXT("species/terrain-outcrop-step"))
			{
				SpeciesMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropStep.SM_TerrainOutcropStep"));
				if (!SpeciesMesh) { return nullptr; }
			}
			AddBinding(*SpeciesKey, false, SpeciesMesh);
		}
		for (const FString& SpeciesKey : Profile->MesoSpeciesKeys)
		{
			const bool bDesert = SpeciesKey == TEXT("species/dry-tuft");
			AddBinding(*SpeciesKey, true, bDesert ? DesertMesoMesh :
				(SpeciesKey == TEXT("species/fern-clump-b") ? MesoVariantMesh : MesoMesh));
			if (!bDesert) { Profile->AuthoredSpeciesBindings.Last().Material = FernMaterial; }
		}
		AddGroundcoverBindings(*Profile, SpreadingMesh, BentMesh, Material);
		if (!AddCornerAccentBindings(*Profile, Material) ||
			!AddHoltburgGroundCoverBindings(*Profile, Material) ||
            !AddHoltburgHillBindings(*Profile, Material, AssetRoot) ||
			!AddSpellBotanicalBindings(*Profile, Material) ||
			!AddDesertCornerBindings(*Profile, Material) ||
			!AddDesertBroadStrokesBindings(*Profile, Material) ||
			!AddDesertUnderstoryBindings(*Profile, Material) ||
			!AddDesertGroundBindings(*Profile) ||
			!AddSnowCornerBindings(*Profile, Material) ||
			!AddVolcanicReliefBindings(*Profile)) { return nullptr; }
		Profile->LodPolicy = TEXT("p2-shipping");
		Profile->bCastShadow = true;
		Profile->PostEditChange();
		if (bCreated) { FAssetRegistryModule::AssetCreated(Profile); }
		return SaveAsset(*Package, *Profile) ? Profile : nullptr;
	}

	UAcBiomeProfileAsset* BuildClassicNone()
	{
		const FString PackageName = FString(AssetRoot) + TEXT("/DA_ClassicNone");
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(
			nullptr, *(PackageName + TEXT(".DA_ClassicNone")));
		UPackage* Package = Profile ? Profile->GetPackage() : CreatePackage(*PackageName);
		if (Package == nullptr) { return nullptr; }
		const bool bCreated = Profile == nullptr;
		if (Profile == nullptr)
		{
			Profile = NewObject<UAcBiomeProfileAsset>(
				Package, TEXT("DA_ClassicNone"), RF_Public | RF_Standalone | RF_Transactional);
		}
		if (Profile == nullptr) { return nullptr; }
		Profile->ProfileKey = TEXT("profile/classic-none");
		Profile->MicroSpeciesKeys.Reset();
		Profile->MesoSpeciesKeys.Reset();
		Profile->MicroMesh.Reset();
		Profile->MicroMaterial.Reset();
		Profile->MesoMesh.Reset();
		Profile->MesoMaterial.Reset();
		Profile->AuthoredSpeciesBindings.Reset();
		Profile->LodPolicy = TEXT("classic-none");
		Profile->bCastShadow = false;
		Profile->PostEditChange();
		if (bCreated) { FAssetRegistryModule::AssetCreated(Profile); }
		return SaveAsset(*Package, *Profile) ? Profile : nullptr;
	}
}
