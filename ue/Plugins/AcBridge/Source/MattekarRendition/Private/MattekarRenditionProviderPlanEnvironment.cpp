// FMattekarRenditionProviderPlan environment (water + biome) domain.
// Water and biome presentation index/resolve methods and their bundle-projection helpers.
// Split from the original MattekarRenditionProviderPlan.cpp.

#include "MattekarRenditionSubsystem.h"
#include "MattekarContentBootstrap.h"
#include "MattekarDesertGround.h"

#include "Algo/Sort.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RenderUtils.h"
#include "SceneManagement.h"
#include "MattekarRenditionSubsystemInternal.h"
#include "MattekarRenditionProviderPlanInternal.h"

static const TCHAR* VolcanicMeshPath(const FString& Slug)
{
	if (Slug == TEXT("terrain-outcrop-primary")) { return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropPrimary.SM_TerrainOutcropPrimary"); }
	if (Slug == TEXT("terrain-outcrop-flank-a")) { return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropFlankA.SM_TerrainOutcropFlankA"); }
	if (Slug == TEXT("terrain-outcrop-flank-b")) { return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropFlankB.SM_TerrainOutcropFlankB"); }
	if (Slug == TEXT("terrain-outcrop-step")) { return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TerrainOutcropStep.SM_TerrainOutcropStep"); }
	const TCHAR* MeshPath = nullptr;
	if (Slug == TEXT("volcanic-wall-shelf")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicWallShelf.SM_VolcanicWallShelf"); }
	if (Slug == TEXT("volcanic-wall-crown")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicWallCrown.SM_VolcanicWallCrown"); }
	if (Slug == TEXT("volcanic-wall-ribbon")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicWallRibbon.SM_VolcanicWallRibbon"); }
	if (Slug == TEXT("volcanic-wall-split")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicWallSplit.SM_VolcanicWallSplit"); }
	if (Slug == TEXT("volcanic-fracture-shelf")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicFractureShelf.SM_VolcanicFractureShelf"); }
	if (Slug == TEXT("volcanic-fracture-crown")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicFractureCrown.SM_VolcanicFractureCrown"); }
	if (Slug == TEXT("volcanic-fracture-ribbon")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicFractureRibbon.SM_VolcanicFractureRibbon"); }
	if (Slug == TEXT("volcanic-fracture-split")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicFractureSplit.SM_VolcanicFractureSplit"); }
	if (Slug == TEXT("volcanic-fracture-flakes")) { MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicFractureFlakes.SM_VolcanicFractureFlakes"); }
	return MeshPath;
}

namespace
{
	bool ProjectWaterBundle(
		const FMattekarRenditionProviderRecord& Provider,
		FString& OutRouteDefinitionPath,
		FString& OutRouteMaterialPath,
		FString& OutSurfaceResponseMaterialPath)
	{
		OutRouteDefinitionPath.Reset();
		OutRouteMaterialPath.Reset();
		OutSurfaceResponseMaterialPath.Reset();
		int32 RouteDefinitionCount = 0;
		int32 RouteMaterialCount = 0;
		int32 SurfaceResponseCount = 0;
		for (const FMattekarRenditionProviderObject& Object : Provider.BundleObjects)
		{
			if (!Object.bRequired || Object.Relation != 2 || Object.ObjectPaths.Num() != 1)
			{
				continue;
			}
			if (Object.ProvidesContract == TEXT("WaterRouteDefinitionV1") &&
				Object.ProvidesContractRevision == 1 &&
				Object.ExpectedClass == TEXT("/Script/Engine.DataAsset"))
			{
				OutRouteDefinitionPath = Object.ObjectPaths[0];
				++RouteDefinitionCount;
			}
			else if (Object.ProvidesContract == TEXT("WaterSurfaceMaterialV1") &&
				Object.ProvidesContractRevision == 1 &&
				Object.ExpectedClass == TEXT("/Script/Engine.MaterialInterface"))
			{
				OutRouteMaterialPath = Object.ObjectPaths[0];
				++RouteMaterialCount;
			}
			else if (Object.ProvidesContract == TEXT("WaterSurfaceResponseV1") &&
				Object.ProvidesContractRevision == 1 &&
				Object.ExpectedClass == TEXT("/Script/Engine.MaterialInterface"))
			{
				OutSurfaceResponseMaterialPath = Object.ObjectPaths[0];
				++SurfaceResponseCount;
			}
		}
		return RouteDefinitionCount == 1 && RouteMaterialCount == 1 &&
			SurfaceResponseCount == 1 && !OutRouteDefinitionPath.IsEmpty() &&
			!OutRouteMaterialPath.IsEmpty() && !OutSurfaceResponseMaterialPath.IsEmpty();
	}

	bool ProjectEnvironmentSlug(TArrayView<const uint8> Key, FString& OutSlug)
	{
		OutSlug.Reset();
		if (Key.Num() < 12 || Key[0] != 1 || Key[2] != 5 || Key[3] != 10 || Key[4] != 1)
		{
			return false;
		}
		const uint16 Length = static_cast<uint16>(Key[10]) |
			(static_cast<uint16>(Key[11]) << 8);
		if (Length == 0 || Key.Num() != 12 + Length)
		{
			return false;
		}
		OutSlug.Reserve(Length);
		for (uint16 Index = 0; Index < Length; ++Index)
		{
			const uint8 Character = Key[12 + Index];
			if (Character < 0x21 || Character > 0x7e)
			{
				OutSlug.Reset();
				return false;
			}
			OutSlug.AppendChar(static_cast<TCHAR>(Character));
		}
		return true;
	}

	bool ValidateTundraBiomeObject(const FMattekarRenditionProviderObject& Object, const FString& Path)
	{
		const TCHAR* AssetIds[] = {TEXT("tundra-wind-grass"), TEXT("tundra-seed-sedge"),
			TEXT("tundra-dwarf-willow"), TEXT("tundra-juniper-mat"), TEXT("tundra-loose-gravel"), TEXT("tundra-conifer-litter"),
			TEXT("tundra-ribbon-grass"), TEXT("tundra-frost-reed"), TEXT("tundra-cushion-grass"),
		TEXT("tundra-embedded-slate"), TEXT("tundra-scree-cluster"), TEXT("tundra-willow-thicket")};
		const TCHAR* Names[] = {TEXT("TundraWindGrass"), TEXT("TundraSeedSedge"),
			TEXT("TundraDwarfWillow"), TEXT("TundraJuniperMat"), TEXT("TundraLooseGravel"), TEXT("TundraConiferLitter"),
			TEXT("TundraRibbonGrass"), TEXT("TundraFrostReed"), TEXT("TundraCushionGrass"),
		TEXT("TundraEmbeddedSlate"), TEXT("TundraScreeCluster"), TEXT("TundraWillowThicket")};
		FString Slug;
		if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
			!ProjectEnvironmentSlug(Object.TargetKey, Slug)) { return false; }
		bool bKnownAccent = false;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(AssetIds); ++Index)
		{
			const FString ExpectedContract = FString::Printf(TEXT("Biome%sMeshV1"), Names[Index]);
			const FString ExpectedPath = FString::Printf(
				TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_%s.SM_%s"), Names[Index], Names[Index]);
			bKnownAccent |= Slug == TEXT("biome-remastered-") + FString(AssetIds[Index]) &&
				Path == ExpectedPath && Object.ProvidesContract == ExpectedContract;
		}
		if (!bKnownAccent) { return false; }
		return true;
	}

	bool ValidateVolcanicBiomeObject(const FMattekarRenditionProviderObject& Object, const FString& Path)
	{
	if (Object.ProvidesContract == TEXT("BiomeVolcanicReliefMaterialV1"))
	{
		FString Slug;
		if (Object.ExpectedClass != TEXT("/Script/Engine.MaterialInterface") ||
			!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
			Slug != TEXT("biome-remastered-volcanic-relief-material") ||
			Path != TEXT("/Game/Mattekar/RuntimeContent/VolcanicFractureRelief/MI_VolcanicFractureRelief.MI_VolcanicFractureRelief")) { return false; }
	}
	else if (Object.ProvidesContract.StartsWith(TEXT("BiomeVolcanicWall"), ESearchCase::CaseSensitive))
	{
		FString Slug;
		if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
			!ProjectEnvironmentSlug(Object.TargetKey, Slug)) { return false; }
		bool bKnownWall = false;
		for (const TCHAR* Name : {TEXT("Shelf"), TEXT("Crown"), TEXT("Ribbon"), TEXT("Split")})
		{
			bKnownWall |= Slug == TEXT("biome-remastered-volcanic-wall-") + FString(Name).ToLower() &&
				Path == FString::Printf(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicWall%s.SM_VolcanicWall%s"), Name, Name) &&
				Object.ProvidesContract == FString::Printf(TEXT("BiomeVolcanicWall%sMeshV1"), Name);
		}
		if (!bKnownWall) { return false; }
	}
	else if (Object.ProvidesContract.StartsWith(TEXT("BiomeVolcanicFracture"), ESearchCase::CaseSensitive))
	{
		FString Slug;
		if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
			!ProjectEnvironmentSlug(Object.TargetKey, Slug)) { return false; }
		bool bKnownRelief = false;
		for (const TCHAR* Name : {TEXT("Shelf"), TEXT("Crown"), TEXT("Ribbon"), TEXT("Split"), TEXT("Flakes")})
		{
			bKnownRelief |= Slug == TEXT("biome-remastered-volcanic-fracture-") + FString(Name).ToLower() &&
				Path == FString::Printf(TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_VolcanicFracture%s.SM_VolcanicFracture%s"), Name, Name) &&
				Object.ProvidesContract == FString::Printf(TEXT("BiomeVolcanicFracture%sMeshV1"), Name);
		}
		if (!bKnownRelief) { return false; }
	}
		else { return false; }
		return true;
	}

	bool ProjectClassicBiomeBundle(const FMattekarRenditionProviderRecord& Provider,
		FMattekarBiomePresentationResolution& OutProjection)
	{
		constexpr const TCHAR* ClassicNoneProfilePath =
			TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_ClassicNone.DA_ClassicNone");
		if (Provider.Role != EMattekarRenditionPackRole::Base ||
			Provider.Family != EMattekarRenditionFamily::Environment ||
			Provider.Rendition != EMattekarRenditionChoiceV1::Classic ||
			Provider.BundleObjects.Num() != 1)
		{
			return false;
		}
		const FMattekarRenditionProviderObject& Object = Provider.BundleObjects[0];
		if (!Object.bRequired || Object.Relation != 2 ||
			Object.Family != EMattekarRenditionFamily::Environment ||
			Object.Rendition != EMattekarRenditionChoiceV1::Classic ||
			Object.ProvidesContract != TEXT("BiomeClassicNoneV1") ||
			Object.ProvidesContractRevision != 1 ||
			Object.ExpectedClass != TEXT("/Script/AcBridge.AcBiomeProfileAsset") ||
			Object.TargetKey != Provider.TargetKey || Object.ObjectPaths.Num() != 1 ||
			Object.ObjectPaths[0] != ClassicNoneProfilePath)
		{
			return false;
		}
		OutProjection.ProfileDefinitionPath = Object.ObjectPaths[0];
		return true;
	}

	const TCHAR* HoltburgPlantMeshPath(const FString& Slug)
	{
		if (Slug == TEXT("holtburg-dry-grass"))
		{ return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgDryGrass.SM_HoltburgDryGrass"); }
		if (Slug == TEXT("holtburg-creeping-weed"))
		{ return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgCreepingWeed.SM_HoltburgCreepingWeed"); }
		if (Slug == TEXT("holtburg-fine-grass"))
		{ return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgFineGrass.SM_HoltburgFineGrass"); }
		if (Slug == TEXT("holtburg-hill-grass"))
		{ return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgFineGrass.SM_HoltburgFineGrass"); }
		if (Slug == TEXT("holtburg-white-flowers"))
		{ return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgWhiteFlowers.SM_HoltburgWhiteFlowers"); }
		if (Slug == TEXT("holtburg-hillside-scrub"))
		{ return TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgHillsideScrub.SM_HoltburgHillsideScrub"); }
		if (Slug == TEXT("holtburg-hill-fern"))
		{ return TEXT("/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-v2/StaticMeshes/forest-fern-clump-v2.forest-fern-clump-v2"); }
		return nullptr;
	}

	bool ValidateHillsideOutcropObject(const FMattekarRenditionProviderObject& Object, const FString& Path)
	{
		if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh")) { return false; }
		FString Slug;
		if (!ProjectEnvironmentSlug(Object.TargetKey, Slug)) { return false; }
		const TPair<const TCHAR*, const TCHAR*> Members[] = {
			{TEXT("terrain-outcrop-primary"), TEXT("TerrainOutcropPrimary")},
			{TEXT("terrain-outcrop-flank-a"), TEXT("TerrainOutcropFlankA")},
			{TEXT("terrain-outcrop-flank-b"), TEXT("TerrainOutcropFlankB")},
			{TEXT("terrain-outcrop-step"), TEXT("TerrainOutcropStep")},
		};
		for (const TPair<const TCHAR*, const TCHAR*>& Member : Members)
		{
			const FString ExpectedContract = FString::Printf(TEXT("Biome%sMeshV1"), Member.Value);
			const FString ExpectedSlug = FString(TEXT("biome-remastered-")) + Member.Key;
			const FString ExpectedPath = FString::Printf(
				TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_%s.SM_%s"), Member.Value, Member.Value);
			if (Object.ProvidesContract == ExpectedContract)
			{
				return Slug == ExpectedSlug && Path == ExpectedPath;
			}
		}
		return false;
	}

	bool ValidateHoltburgBiomeObject(const FMattekarRenditionProviderObject& Object, const FString& Path)
	{
		if (Object.ProvidesContract == TEXT("BiomeHoltburgDryGrassMeshV1"))
		{
			FString Slug;
			if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
				!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
				Slug != TEXT("biome-remastered-holtburg-dry-grass") ||
				Path != TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgDryGrass.SM_HoltburgDryGrass")) { return false; }
		}
		else if (Object.ProvidesContract == TEXT("BiomeHoltburgCreepingWeedMeshV1"))
		{
			FString Slug;
			if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
				!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
				Slug != TEXT("biome-remastered-holtburg-creeping-weed") ||
				Path != TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgCreepingWeed.SM_HoltburgCreepingWeed")) { return false; }
		}		else if (Object.ProvidesContract == TEXT("BiomeHoltburgFineGrassMeshV1"))
		{
			FString Slug;
			if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
				!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
				Slug != TEXT("biome-remastered-holtburg-fine-grass") ||
				Path != TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgFineGrass.SM_HoltburgFineGrass")) { return false; }
		}		else if (Object.ProvidesContract == TEXT("BiomeHoltburgWhiteFlowersMeshV1"))
		{
			FString Slug;
			if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
				!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
				Slug != TEXT("biome-remastered-holtburg-white-flowers") ||
				Path != TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgWhiteFlowers.SM_HoltburgWhiteFlowers")) { return false; }
		}		else if (Object.ProvidesContract == TEXT("BiomeHoltburgHillsideScrubMeshV1"))
		{
			FString Slug;
			if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
				!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
				Slug != TEXT("biome-remastered-holtburg-hillside-scrub") ||
				Path != TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_HoltburgHillsideScrub.SM_HoltburgHillsideScrub")) { return false; }
		}
		else { return false; }
		return true;
	}

	bool IsRemasteredBiomeProvider(const FMattekarRenditionProviderRecord& Provider)
	{
		return Provider.Role == EMattekarRenditionPackRole::Base &&
			Provider.Family == EMattekarRenditionFamily::Environment &&
			Provider.Rendition == EMattekarRenditionChoiceV1::Remastered &&
			Provider.BundleObjects.Num() == 79;
	}

	// P2 remastered-biome asset paths, shared by the object validator and the species
	// projector below (they were function-local constants of the former ProjectBiomeBundle).
	constexpr const TCHAR* RemasteredProfilePath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered.DA_TemperateRemastered");
	constexpr const TCHAR* RemasteredMicroMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMicroComposite.SM_ForestMicroComposite");
	// The fern clumps are authored World Art on the forest fern's construction, wearing its surface
	// and wind (#4298 follow-up); every Meso species but the desert tuft draws them.
	constexpr const TCHAR* RemasteredMesoMeshPath =
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-v2/StaticMeshes/forest-fern-clump-v2.forest-fern-clump-v2");
	constexpr const TCHAR* RemasteredMicroVariantMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMicroCompositeB.SM_ForestMicroCompositeB");
	constexpr const TCHAR* RemasteredMesoVariantMeshPath =
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-b-v2/StaticMeshes/forest-fern-clump-b-v2.forest-fern-clump-b-v2");
	constexpr const TCHAR* RemasteredShortGrassMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestShortGrass.SM_ForestShortGrass");
	constexpr const TCHAR* SpreadingGrassMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestSpreadingGrass.SM_ForestSpreadingGrass");
	constexpr const TCHAR* BentGrassMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestBentGrass.SM_ForestBentGrass");
	constexpr const TCHAR* DenseGrassMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestDenseGrass.SM_ForestDenseGrass");
	constexpr const TCHAR* StoneMaterialPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeStone.M_BiomeStone");
	constexpr const TCHAR* TundraStoneMaterialPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeTundraStone.M_BiomeTundraStone");
	constexpr const TCHAR* BarkMaterialPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeBark.M_BiomeBark");
	// The tall fern is an authored World Art mesh with its own surface and wind (#4234).
	constexpr const TCHAR* TallFernMeshPath =
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/forest-tall-fern-v3/StaticMeshes/forest-tall-fern-v3.forest-tall-fern-v3");
	constexpr const TCHAR* TallFernMaterialPath =
		TEXT("/Game/Mattekar/Rendition/WorldArt/ForestTallFern/M_ForestTallFern.M_ForestTallFern");
	constexpr const TCHAR* MossRockMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMossRock.SM_ForestMossRock");
	constexpr const TCHAR* MushroomsMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestMushrooms.SM_ForestMushrooms");
	constexpr const TCHAR* FallenTwigsMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_ForestFallenTwigs.SM_ForestFallenTwigs");
	constexpr const TCHAR* DesertMicroMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertMicroComposite.SM_DesertMicroComposite");
	constexpr const TCHAR* DesertMesoMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryTuftClump.SM_DesertDryTuftClump");
	constexpr const TCHAR* DesertShrubMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryShrubCluster.SM_DesertDryShrubCluster");
	constexpr const TCHAR* DesertSandstoneMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSandstoneShards.SM_DesertSandstoneShards");
	constexpr const TCHAR* DesertStoryMeshPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertStoryScatter.SM_DesertStoryScatter");
	constexpr const TCHAR* RemasteredMaterialPath =
		TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage.M_BiomeFoliage");

	// Validate every object in a BiomeRemasteredProfileV1 bundle against its contract,
	// recording the profile/mesh/material paths onto OutProjection as they are matched.
	bool ValidateRemasteredBundleObjects(
		const FMattekarRenditionProviderRecord& Provider,
		FMattekarBiomePresentationResolution& OutProjection)
	{
		TSet<FString> SeenContracts;
		for (const FMattekarRenditionProviderObject& Object : Provider.BundleObjects)
		{
			if (!Object.bRequired || Object.Relation != 2 ||
				Object.Family != EMattekarRenditionFamily::Environment ||
				Object.Rendition != EMattekarRenditionChoiceV1::Remastered ||
				Object.ProvidesContractRevision != 1 || Object.ObjectPaths.Num() != 1 ||
				SeenContracts.Contains(Object.ProvidesContract))
			{
				return false;
			}
			SeenContracts.Add(Object.ProvidesContract);
			const FString& Path = Object.ObjectPaths[0];
			if (Object.ProvidesContract == TEXT("BiomeRemasteredProfileV1"))
			{
				if (Object.TargetKey != Provider.TargetKey ||
					Object.ExpectedClass != TEXT("/Script/AcBridge.AcBiomeProfileAsset") ||
					Path != RemasteredProfilePath)
				{
					return false;
				}
				OutProjection.ProfileDefinitionPath = Path;
			}
			else if (Object.ProvidesContract.StartsWith(TEXT("BiomeHoltburg"), ESearchCase::CaseSensitive))
			{
				if (!ValidateHoltburgBiomeObject(Object, Path)) { return false; }
			}
			else if (Object.ProvidesContract.StartsWith(TEXT("BiomeTerrainOutcrop"), ESearchCase::CaseSensitive))
			{
				if (!ValidateHillsideOutcropObject(Object, Path)) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeMicroMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-micro-mesh") ||
					Path != RemasteredMicroMeshPath) { return false; }
				OutProjection.MicroMeshPath = Path;
			}
			else if (Object.ProvidesContract == TEXT("BiomeMicroMaterialV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.MaterialInterface") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-micro-material") ||
					Path != RemasteredMaterialPath) { return false; }
				OutProjection.MicroMaterialPath = Path;
			}
			else if (Object.ProvidesContract == TEXT("BiomeMesoMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-meso-mesh") ||
					Path != RemasteredMesoMeshPath) { return false; }
				OutProjection.MesoMeshPath = Path;
			}
			else if (Object.ProvidesContract == TEXT("BiomeMicroMeshVariantV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-micro-mesh-b") ||
					Path != RemasteredMicroVariantMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeMesoMeshVariantV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-meso-mesh-b") ||
					Path != RemasteredMesoVariantMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomePcgShortGrassMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-pcg-short-grass") ||
					Path != RemasteredShortGrassMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeSpreadingGrassMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-spreading-grass") ||
					Path != SpreadingGrassMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeBentGrassMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-bent-grass") ||
					Path != BentGrassMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeDenseGrassMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-dense-grass") ||
					Path != DenseGrassMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeStoneMaterialV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.MaterialInterface") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-stone-material") ||
					Path != StoneMaterialPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeBarkMaterialV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.MaterialInterface") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-bark-material") ||
					Path != BarkMaterialPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeTundraStoneMaterialV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.MaterialInterface") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-tundra-stone-material") ||
					Path != TundraStoneMaterialPath) { return false; }
			}
			else if (Object.ProvidesContract.StartsWith(TEXT("BiomeHerb"), ESearchCase::CaseSensitive))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug)) { return false; }
				bool bKnownBotanical = false;
				const TCHAR* Names[] = {TEXT("Yarrow"), TEXT("Comfrey"), TEXT("Mugwort"),
					TEXT("Ginseng"), TEXT("Shadowroot"), TEXT("Soulweed"), TEXT("Damiana"), TEXT("Myrrh"),
					TEXT("Wormwood"), TEXT("Bistort"), TEXT("Eyebright")};
				for (const TCHAR* Name : Names)
				{
					const FString ExpectedSlug = TEXT("biome-remastered-herb-") + FString(Name).ToLower();
					const FString ExpectedPath = FString::Printf(
						TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_Herb%s.SM_Herb%s"), Name, Name);
					const FString ExpectedContract = FString::Printf(TEXT("BiomeHerb%sMeshV1"), Name);
					bKnownBotanical |= Slug == ExpectedSlug && Path == ExpectedPath &&
						Object.ProvidesContract == ExpectedContract;
				}
				if (!bKnownBotanical) { return false; }
			}
			else if (Object.ProvidesContract.StartsWith(TEXT("BiomeTundra"), ESearchCase::CaseSensitive))
			{
				if (!ValidateTundraBiomeObject(Object, Path)) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeDesertSpreadingGrassMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertSaltbushMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertSpearRosetteMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertWildflowersMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertCurledLeafLitterMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertRootFragmentsMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertIronstoneChipsMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertSeedheadGrassMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertPalmFrondLitterMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertWeatheredSlabMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertQuartzClusterMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertDeadScrubMeshV1"))
			{
				const TCHAR* AssetIds[] = {TEXT("desert-spreading-grass"), TEXT("desert-seedhead-grass"), TEXT("desert-palm-frond-litter"), TEXT("desert-weathered-slab"), TEXT("desert-quartz-cluster"), TEXT("desert-dead-scrub"),
					TEXT("desert-saltbush"), TEXT("desert-spear-rosette"), TEXT("desert-wildflowers"), TEXT("desert-curled-leaf-litter"), TEXT("desert-root-fragments"), TEXT("desert-ironstone-chips")};
				const TCHAR* Names[] = {TEXT("DesertSpreadingGrass"), TEXT("DesertSeedheadGrass"), TEXT("DesertPalmFrondLitter"), TEXT("DesertWeatheredSlab"), TEXT("DesertQuartzCluster"), TEXT("DesertDeadScrub"),
					TEXT("DesertSaltbush"), TEXT("DesertSpearRosette"), TEXT("DesertWildflowers"), TEXT("DesertCurledLeafLitter"), TEXT("DesertRootFragments"), TEXT("DesertIronstoneChips")};
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug)) { return false; }
				bool bKnownAccent = false;
				for (int32 Index = 0; Index < UE_ARRAY_COUNT(AssetIds); ++Index)
				{
					const FString ExpectedContract = FString::Printf(TEXT("Biome%sMeshV1"), Names[Index]);
					const FString ExpectedPath = FString::Printf(
						TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_%s.SM_%s"), Names[Index], Names[Index]);
					bKnownAccent |= Slug == TEXT("biome-remastered-") + FString(AssetIds[Index]) &&
						Path == ExpectedPath && Object.ProvidesContract == ExpectedContract;
				}
				if (!bKnownAccent) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeDesertWindGrassMeshV1") ||
				Object.ProvidesContract == TEXT("BiomeDesertMineralFragmentsMeshV1"))
			{
				const bool bGrass = Object.ProvidesContract == TEXT("BiomeDesertWindGrassMeshV1");
				const FString ExpectedSlug = bGrass ? TEXT("biome-remastered-desert-wind-grass") :
					TEXT("biome-remastered-desert-mineral-fragments");
				const FString ExpectedPath = bGrass ?
					TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWindGrass.SM_DesertWindGrass") :
					TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertMineralFragments.SM_DesertMineralFragments");
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != ExpectedSlug || Path != ExpectedPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeForestTallFernMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-forest-tall-fern") ||
					Path != TallFernMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeForestMossRockMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-forest-moss-rock") ||
					Path != MossRockMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeForestMushroomsMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-forest-mushrooms") ||
					Path != MushroomsMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeForestFallenTwigsMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-forest-fallen-twigs") ||
					Path != FallenTwigsMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeMesoMaterialV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.MaterialInterface") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-meso-material") ||
					Path != TallFernMaterialPath) { return false; }
				OutProjection.MesoMaterialPath = Path;
			}
			else if (Object.ProvidesContract == TEXT("BiomeDesertMicroMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-desert-micro-mesh") ||
					Path != DesertMicroMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeDesertMesoMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-desert-meso-mesh") ||
					Path != DesertMesoMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeDesertShrubMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-desert-shrub-mesh") ||
					Path != DesertShrubMeshPath) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeDesertSandstoneMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-desert-sandstone-mesh") ||
					Path != DesertSandstoneMeshPath) { return false; }
			}
			else if (Object.ProvidesContract.StartsWith(TEXT("BiomeVolcanic"), ESearchCase::CaseSensitive))
			{
				if (!ValidateVolcanicBiomeObject(Object, Path)) { return false; }
			}
			else if (Object.ProvidesContract == TEXT("BiomeDesertStoryMeshV1"))
			{
				FString Slug;
				if (Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
					!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
					Slug != TEXT("biome-remastered-desert-story-mesh") ||
					Path != DesertStoryMeshPath) { return false; }
			}
			else
			{
				return false;
			}
		}
		return true;
	}

	// Project the fixed remastered species set (micro/meso/herb/placement families) onto
	// OutProjection.Species, sorted by species key.
	bool ProjectRemasteredSpecies(
		const FMattekarRenditionProviderRecord& Provider,
		FMattekarBiomePresentationResolution& OutProjection)
	{
		// Cardinality is checked above; each member was required and unique.
		const FString MicroSpecies[] = {
			TEXT("volcanic-wall-shelf"), TEXT("volcanic-wall-crown"),
			TEXT("volcanic-wall-ribbon"), TEXT("volcanic-wall-split"),
			TEXT("volcanic-fracture-shelf"), TEXT("volcanic-fracture-crown"),
			TEXT("volcanic-fracture-ribbon"), TEXT("volcanic-fracture-split"), TEXT("volcanic-fracture-flakes"),
			TEXT("desert-pebble"), TEXT("desert-shrub"),
			TEXT("desert-story-scatter"), TEXT("grass-blade"), TEXT("grass-blade-b"),
			TEXT("obsidian-chip"), TEXT("sandstone-shard"),
			TEXT("snow-grass-tip"), TEXT("wet-litter"),
			// The coverage's plain short grass and its variant stands (AcBiomeCoverageVariants).
			TEXT("short-grass"), TEXT("short-grass-spreading"), TEXT("short-grass-bent"),
			TEXT("short-grass-dense"), TEXT("holtburg-dry-grass"), TEXT("holtburg-creeping-weed"),
                TEXT("holtburg-fine-grass"), TEXT("holtburg-hill-grass"), TEXT("holtburg-white-flowers"), TEXT("holtburg-hillside-scrub"), TEXT("holtburg-hill-fern"),
			TEXT("terrain-outcrop-primary"), TEXT("terrain-outcrop-flank-a"),
			TEXT("terrain-outcrop-flank-b"), TEXT("terrain-outcrop-step"),
			TEXT("tundra-wind-grass"), TEXT("tundra-seed-sedge"), TEXT("tundra-dwarf-willow"),
			TEXT("tundra-juniper-mat"), TEXT("tundra-loose-gravel"), TEXT("tundra-conifer-litter"),
			TEXT("tundra-ribbon-grass"), TEXT("tundra-frost-reed"), TEXT("tundra-cushion-grass"),
			TEXT("tundra-embedded-slate"), TEXT("tundra-scree-cluster"), TEXT("tundra-willow-thicket"),
			TEXT("forest-tall-fern"), TEXT("forest-moss-rock"),
			TEXT("forest-mushrooms"), TEXT("forest-fallen-twigs"),
			TEXT("desert-wind-grass"), TEXT("desert-mineral-fragments"),
			TEXT("desert-spreading-grass"), TEXT("desert-seedhead-grass"), TEXT("desert-palm-frond-litter"), TEXT("desert-weathered-slab"), TEXT("desert-quartz-cluster"), TEXT("desert-dead-scrub"),
			TEXT("desert-saltbush"), TEXT("desert-spear-rosette"), TEXT("desert-wildflowers"), TEXT("desert-curled-leaf-litter"), TEXT("desert-root-fragments"), TEXT("desert-ironstone-chips"),
		};
		const FString MesoSpecies[] = {
			TEXT("dry-tuft"), TEXT("fern-clump"), TEXT("fern-clump-b"), TEXT("glassy-shard"),
			TEXT("hardy-shrub"), TEXT("reed-clump"),
		};
		auto AddSpecies = [&OutProjection, &Provider](
			const FString& Slug, const TCHAR* MeshPath)
		{
			FMattekarBiomeSpeciesResolution& Species =
				OutProjection.Species.AddDefaulted_GetRef();
			Species.SpeciesKey = TEXT("species/") + Slug;
			Species.MeshPath = MeshPath;
			Species.MaterialPath = Slug == TEXT("forest-moss-rock") || Slug.StartsWith(TEXT("terrain-outcrop-"))
				? StoneMaterialPath : ((Slug == TEXT("tundra-loose-gravel") ||
					Slug == TEXT("tundra-embedded-slate") || Slug == TEXT("tundra-scree-cluster"))
					? TundraStoneMaterialPath : RemasteredMaterialPath);
			if (Slug == TEXT("forest-fallen-twigs")) { Species.MaterialPath = BarkMaterialPath; }
			if (Slug == TEXT("forest-tall-fern") || FCString::Strcmp(MeshPath, RemasteredMesoMeshPath) == 0 ||
				FCString::Strcmp(MeshPath, RemasteredMesoVariantMeshPath) == 0)
			{
				Species.MaterialPath = TallFernMaterialPath;
			}
			if (Slug == TEXT("desert-pebble") || Slug == TEXT("sandstone-shard"))
			{
				Species.MaterialPath = TEXT("/Game/Mattekar/Rendition/WorldArt/DesertCoast/Shared/M_DesertDebris.M_DesertDebris");
			}
			const bool bBlades = Slug == TEXT("desert-wind-grass") || Slug == TEXT("dry-tuft");
			const bool bDesertPlant = bBlades || Slug == TEXT("desert-shrub") || Slug == TEXT("desert-dead-scrub");
			if (bDesertPlant)
			{
				Species.MaterialPath = bBlades
					? TEXT("/Game/Mattekar/Rendition/WorldArt/DesertPlants/M_DesertBlades.M_DesertBlades")
					: TEXT("/Game/Mattekar/Rendition/WorldArt/DesertPlants/M_DesertTwigs.M_DesertTwigs");
			}
			const bool bFragments = Slug == TEXT("desert-mineral-fragments") || Slug == TEXT("desert-ironstone-chips");
			const bool bQuartz = Slug == TEXT("desert-quartz-cluster");
			const bool bDesertStone = bFragments || bQuartz || Slug == TEXT("desert-weathered-slab");
			if (bDesertStone)
			{
				Species.MaterialPath = bFragments
					? TEXT("/Game/Mattekar/Rendition/WorldArt/DesertStones/M_DesertFragments.M_DesertFragments")
					: bQuartz
						? TEXT("/Game/Mattekar/Rendition/WorldArt/DesertStones/M_DesertQuartz.M_DesertQuartz")
						: TEXT("/Game/Mattekar/Rendition/WorldArt/DesertStones/M_DesertBeds.M_DesertBeds");
			}
			const bool bLitter = Slug == TEXT("desert-palm-frond-litter") || Slug == TEXT("desert-curled-leaf-litter");
			const bool bWildflowers = Slug == TEXT("desert-wildflowers");
			const bool bMyrrh = Slug == TEXT("herb-myrrh");
			const bool bHerb = bLitter || bWildflowers || bMyrrh || Slug == TEXT("desert-spear-rosette");
			if (bHerb)
			{
				const TCHAR* Surface = bLitter ? TEXT("M_DesertLitter") : bWildflowers ? TEXT("M_DesertWildflowers") :
					bMyrrh ? TEXT("M_DesertMyrrh") : TEXT("M_DesertSpearRosette");
				Species.MaterialPath = FString::Printf(TEXT("/Game/Mattekar/Rendition/WorldArt/DesertHerbs/%s.%s"),
					Surface, Surface);
			}
			if (bDesertPlant || bDesertStone || bHerb)
			{
				// The original asset remains the primary shape for the catalog contract.
				Species.AlternateMeshPaths.Add(Species.MeshPath.Replace(TEXT("."), TEXT("_B.")) + TEXT("_B"));
				Species.AlternateMeshPaths.Add(Species.MeshPath.Replace(TEXT("."), TEXT("_C.")) + TEXT("_C"));
			}
			if (Slug.StartsWith(TEXT("volcanic-fracture-")) || Slug.StartsWith(TEXT("volcanic-wall-")))
			{
				Species.MaterialPath = TEXT("/Game/Mattekar/RuntimeContent/VolcanicFractureRelief/MI_VolcanicFractureRelief.MI_VolcanicFractureRelief");
			}
			Species.CandidateIdentity = Provider.ProviderCandidateId + TEXT(":") + Slug;
		};
		for (const FString& Slug : MicroSpecies)
		{
			const TCHAR* MeshPath = RemasteredMicroMeshPath;
			if (const TCHAR* WallPath = VolcanicMeshPath(Slug)) { MeshPath = WallPath; }
			if (Slug == TEXT("desert-pebble")) { MeshPath = DesertMicroMeshPath; }
			else if (Slug == TEXT("desert-shrub")) { MeshPath = DesertShrubMeshPath; }
			else if (Slug == TEXT("sandstone-shard")) { MeshPath = DesertSandstoneMeshPath; }
			else if (Slug == TEXT("desert-story-scatter")) { MeshPath = DesertStoryMeshPath; }
			else if (Slug == TEXT("grass-blade-b")) { MeshPath = RemasteredMicroVariantMeshPath; }
			else if (Slug == TEXT("short-grass")) { MeshPath = RemasteredShortGrassMeshPath; }
			else if (Slug == TEXT("short-grass-spreading")) { MeshPath = SpreadingGrassMeshPath; }
			else if (Slug == TEXT("short-grass-bent")) { MeshPath = BentGrassMeshPath; }
			else if (Slug == TEXT("short-grass-dense")) { MeshPath = DenseGrassMeshPath; }
			else if (Slug == TEXT("forest-tall-fern")) { MeshPath = TallFernMeshPath; }
			else if (Slug == TEXT("forest-moss-rock")) { MeshPath = MossRockMeshPath; }
			else if (Slug == TEXT("forest-mushrooms")) { MeshPath = MushroomsMeshPath; }
			else if (Slug == TEXT("forest-fallen-twigs")) { MeshPath = FallenTwigsMeshPath; }
			else if (Slug == TEXT("desert-wind-grass"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWindGrass.SM_DesertWindGrass");
			}
			else if (Slug == TEXT("desert-mineral-fragments"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertMineralFragments.SM_DesertMineralFragments");
			}
			else if (Slug == TEXT("desert-spreading-grass"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSpreadingGrass.SM_DesertSpreadingGrass");
			}
			else if (Slug == TEXT("desert-seedhead-grass"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSeedheadGrass.SM_DesertSeedheadGrass");
			}
			else if (Slug == TEXT("desert-palm-frond-litter"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertPalmFrondLitter.SM_DesertPalmFrondLitter");
			}
			else if (Slug == TEXT("desert-weathered-slab"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWeatheredSlab.SM_DesertWeatheredSlab");
			}
			else if (Slug == TEXT("desert-quartz-cluster"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertQuartzCluster.SM_DesertQuartzCluster");
			}
			else if (Slug == TEXT("desert-dead-scrub"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDeadScrub.SM_DesertDeadScrub");
			}
			else if (Slug == TEXT("desert-saltbush"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSaltbush.SM_DesertSaltbush");
			}
			else if (Slug == TEXT("desert-spear-rosette"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertSpearRosette.SM_DesertSpearRosette");
			}
			else if (Slug == TEXT("desert-wildflowers"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertWildflowers.SM_DesertWildflowers");
			}
			else if (Slug == TEXT("desert-curled-leaf-litter"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertCurledLeafLitter.SM_DesertCurledLeafLitter");
			}
			else if (Slug == TEXT("desert-root-fragments"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertRootFragments.SM_DesertRootFragments");
			}
			else if (Slug == TEXT("desert-ironstone-chips"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertIronstoneChips.SM_DesertIronstoneChips");
			}
			else if (Slug == TEXT("tundra-wind-grass"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraWindGrass.SM_TundraWindGrass");
			}
			else if (Slug == TEXT("tundra-seed-sedge"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraSeedSedge.SM_TundraSeedSedge");
			}
			else if (Slug == TEXT("tundra-dwarf-willow"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraDwarfWillow.SM_TundraDwarfWillow");
			}
			else if (Slug == TEXT("tundra-juniper-mat"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraJuniperMat.SM_TundraJuniperMat");
			}
			else if (Slug == TEXT("tundra-loose-gravel"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraLooseGravel.SM_TundraLooseGravel");
			}
			else if (Slug == TEXT("tundra-conifer-litter"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraConiferLitter.SM_TundraConiferLitter");
			}
			else if (Slug == TEXT("tundra-ribbon-grass"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraRibbonGrass.SM_TundraRibbonGrass");
			}
			else if (Slug == TEXT("tundra-frost-reed"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraFrostReed.SM_TundraFrostReed");
			}
			else if (Slug == TEXT("tundra-cushion-grass"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraCushionGrass.SM_TundraCushionGrass");
			}
			else if (Slug == TEXT("tundra-embedded-slate"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraEmbeddedSlate.SM_TundraEmbeddedSlate");
			}
			else if (Slug == TEXT("tundra-scree-cluster"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraScreeCluster.SM_TundraScreeCluster");
			}
			else if (Slug == TEXT("tundra-willow-thicket"))
			{
				MeshPath = TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_TundraWillowThicket.SM_TundraWillowThicket");
			}
			if (const TCHAR* HoltburgPath = HoltburgPlantMeshPath(Slug)) { MeshPath = HoltburgPath; }
			AddSpecies(Slug, MeshPath);
		}
		for (const TCHAR* Name : {TEXT("Yarrow"), TEXT("Comfrey"), TEXT("Mugwort"),
			TEXT("Ginseng"), TEXT("Shadowroot"), TEXT("Soulweed"), TEXT("Damiana"), TEXT("Myrrh"),
			TEXT("Wormwood"), TEXT("Bistort"), TEXT("Eyebright")})
		{
			const FString MeshPath = FString::Printf(
				TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_Herb%s.SM_Herb%s"), Name, Name);
			AddSpecies(TEXT("herb-") + FString(Name).ToLower(), *MeshPath);
		}
		MattekarDesertGround::ForEachShape([&](const FString& Slug, const FString& Mesh, const FString& Surface)
		{
			AddSpecies(Slug, *Mesh);
			OutProjection.Species.Last().MaterialPath = Surface;
		});
		for (const FString& Slug : MesoSpecies)
		{
			AddSpecies(Slug, Slug == TEXT("dry-tuft")
				? DesertMesoMeshPath : (Slug == TEXT("fern-clump-b")
					? RemasteredMesoVariantMeshPath : RemasteredMesoMeshPath));
		}
		OutProjection.Species.Sort([](
			const FMattekarBiomeSpeciesResolution& Left,
			const FMattekarBiomeSpeciesResolution& Right)
		{
			return Left.SpeciesKey < Right.SpeciesKey;
		});
		return true;
	}

	bool ProjectRemasteredBiomeBundle(
		const FMattekarRenditionProviderRecord& Provider,
		FMattekarBiomePresentationResolution& OutProjection)
	{
		if (!IsRemasteredBiomeProvider(Provider))
		{
			return false;
		}
		if (!ValidateRemasteredBundleObjects(Provider, OutProjection))
		{
			return false;
		}
		return ProjectRemasteredSpecies(Provider, OutProjection);
	}

	// BiomePlacementSetV1 revision 2: the Local Restored placement set -- a parent plus a
	// non-empty subset of production species; the Local bindings declare the omitted species.
	// Each mesh payload key is the retail Setup the Local bound-mesh corpus builds at runtime.
	// Object paths are nominal /Game/AcAssets identities; no cooked package exists, so the
	// projection yields Setup ids, never mesh paths.
	bool ProjectPlacementSetBundle(
		const FMattekarRenditionProviderRecord& Provider,
		FMattekarBiomePresentationResolution& OutProjection)
	{
		if (Provider.Role != EMattekarRenditionPackRole::Local ||
			Provider.Rendition != EMattekarRenditionChoiceV1::Restored ||
			Provider.ProvidesContractRevision != 2 ||
			Provider.BundleObjects.Num() < 2)
		{
			return false;
		}
		int32 PlacementSetCount = 0;
		TSet<FString> SeenSpecies;
		TSet<uint32> SeenSetups;
		for (const FMattekarRenditionProviderObject& Object : Provider.BundleObjects)
		{
			if (!Object.bRequired || Object.Relation != 2 ||
				Object.Family != EMattekarRenditionFamily::Environment ||
				Object.Rendition != EMattekarRenditionChoiceV1::Restored ||
				Object.ProvidesContractRevision != 2 || Object.ObjectPaths.Num() != 1 ||
				Object.ExpectedClass != TEXT("/Script/Engine.StaticMesh") ||
				!Object.ObjectPaths[0].StartsWith(
					TEXT("/Game/AcAssets/"), ESearchCase::CaseSensitive))
			{
				return false;
			}
			if (Object.ProvidesContract == TEXT("BiomePlacementSetV1"))
			{
				if (Object.TargetKey != Provider.TargetKey)
				{
					return false;
				}
				++PlacementSetCount;
				continue;
			}
			uint32 SetupId = 0;
			TOptional<uint32> PlacementVariant;
			FString Slug;
			if (Object.ProvidesContract != TEXT("BiomeSpeciesMeshV1") ||
				!MattekarRenditionSubsystemInternal::ParseAcPortalSetupKeyImpl(
					Object.PayloadKey, SetupId, PlacementVariant) ||
				PlacementVariant.IsSet() || (SetupId >> 24) != 0x02u ||
				!ProjectEnvironmentSlug(Object.TargetKey, Slug) ||
				!Slug.RemoveFromStart(TEXT("biome-species-")) || Slug.IsEmpty())
			{
				return false;
			}
			const FString SpeciesKey = TEXT("species/") + Slug;
			if (SeenSpecies.Contains(SpeciesKey) || SeenSetups.Contains(SetupId) ||
				Object.SemanticCoreId.IsEmpty())
			{
				return false;
			}
			SeenSpecies.Add(SpeciesKey);
			SeenSetups.Add(SetupId);
			FMattekarBiomeSpeciesResolution& Species =
				OutProjection.Species.AddDefaulted_GetRef();
			Species.SpeciesKey = SpeciesKey;
			Species.SetupId = SetupId;
			Species.CandidateIdentity = Provider.ProviderCandidateId + TEXT(":") +
				BytesToHex(Object.SemanticCoreId.GetData(), Object.SemanticCoreId.Num());
		}
		OutProjection.Species.Sort([](
			const FMattekarBiomeSpeciesResolution& Left,
			const FMattekarBiomeSpeciesResolution& Right)
		{
			return Left.SpeciesKey < Right.SpeciesKey;
		});
		return PlacementSetCount == 1 && !OutProjection.Species.IsEmpty();
	}

	bool ProjectBiomeBundle(
		const FMattekarRenditionProviderRecord& Provider,
		FMattekarBiomePresentationResolution& OutProjection)
	{
		OutProjection = {};
		if (Provider.ProvidesContract == TEXT("BiomeClassicNoneV1"))
		{
			return Provider.ProvidesContractRevision == 1 &&
				ProjectClassicBiomeBundle(Provider, OutProjection);
		}
		if (Provider.ProvidesContract == TEXT("BiomeRemasteredProfileV1"))
		{
			return Provider.ProvidesContractRevision == 1 &&
				ProjectRemasteredBiomeBundle(Provider, OutProjection);
		}
		if (Provider.ProvidesContract == TEXT("BiomePlacementSetV1"))
		{
			return ProjectPlacementSetBundle(Provider, OutProjection);
		}
		return false;
	}
}

void FMattekarRenditionProviderPlan::BuildWaterPresentationIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<FString, TArray<FMattekarRenditionProviderRecord>>& OutIndex,
	FString& OutError)
{
	OutIndex.Reset();
	OutError.Reset();
	TSet<FString> SeenCandidates;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		if (Provider.Family != EMattekarRenditionFamily::Water)
		{
			continue;
		}
		if (Provider.ProvidesContract != TEXT("WaterPresentationBundleV1"))
		{
			continue;
		}
		FString RouteDefinitionPath;
		FString RouteMaterialPath;
		FString SurfaceResponseMaterialPath;
		const FString Target = MattekarRenditionProviderPlanPrivate::WaterTargetIndexKey(Provider.TargetKey);
		const bool bValid = !Target.IsEmpty() &&
			Provider.Rendition != EMattekarRenditionChoiceV1::Classic &&
			Provider.ProvidesContractRevision == 1 && Provider.Relation == 2 &&
			MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) >= 0 &&
			(Provider.BundleFamilyMask &
				(1u << static_cast<uint8>(EMattekarRenditionFamily::Water))) != 0 &&
			!Provider.ProviderCandidateId.IsEmpty() && !Provider.Compatibility.IsEmpty() &&
			ProjectWaterBundle(
				Provider, RouteDefinitionPath, RouteMaterialPath, SurfaceResponseMaterialPath) &&
			!SeenCandidates.Contains(Provider.ProviderCandidateId);
		if (!bValid)
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += FString::Printf(
				TEXT("quarantined water presentation bundle candidate='%s' pack='%s': %s"),
				*Provider.ProviderCandidateId, *Provider.PackId,
				SeenCandidates.Contains(Provider.ProviderCandidateId)
					? TEXT("duplicate candidate identity")
					: TEXT("incomplete dedicated bundle"));
			continue;
		}
		SeenCandidates.Add(Provider.ProviderCandidateId);
		OutIndex.FindOrAdd(Target).Add(Provider);
	}
}

bool FMattekarRenditionProviderPlan::ResolveWaterPresentation(
	const TMap<FString, TArray<FMattekarRenditionProviderRecord>>& ProviderIndex,
	uint64 CatalogEpoch,
	TArrayView<const uint8> TargetKey,
	const FMattekarRenditionRequestVector& Requested,
	FMattekarWaterPresentationResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds)
{
	OutResolution = {};
	const TArray<FMattekarRenditionProviderRecord>* Candidates =
		ProviderIndex.Find(MattekarRenditionProviderPlanPrivate::WaterTargetIndexKey(TargetKey));
	if (CatalogEpoch == 0 || TargetKey.IsEmpty() || Candidates == nullptr || !Requested.IsValid())
	{
		return false;
	}
	const FMattekarRenditionProviderRecord* Selected = nullptr;
	FMattekarRenditionRequestVector SelectedEffective;
	int32 WinningScore = MIN_int32;
	int32 WinningCount = 0;
	for (const FMattekarRenditionProviderRecord& Candidate : *Candidates)
	{
		if (ExcludedCandidateIds &&
			ExcludedCandidateIds->Contains(Candidate.ProviderCandidateId))
		{
			continue;
		}
		FMattekarRenditionRequestVector Effective;
		if (!MattekarRenditionProviderPlanPrivate::MatchesCompatibility(Candidate, Requested, Effective) ||
			Effective.Get(EMattekarRenditionFamily::Water) != Candidate.Rendition)
		{
			continue;
		}
		const int32 Score = MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(Candidate) * 100 +
			static_cast<uint8>(Candidate.Rendition);
		if (Score > WinningScore)
		{
			WinningScore = Score;
			WinningCount = 1;
			Selected = &Candidate;
			SelectedEffective = Effective;
		}
		else if (Score == WinningScore)
		{
			++WinningCount;
		}
	}
	if (Selected == nullptr || WinningCount != 1)
	{
		return false;
	}
	FString RouteDefinitionPath;
	FString RouteMaterialPath;
	FString SurfaceResponseMaterialPath;
	if (!ProjectWaterBundle(
			*Selected, RouteDefinitionPath, RouteMaterialPath, SurfaceResponseMaterialPath))
	{
		return false;
	}
	OutResolution.TargetKey = Selected->TargetKey;
	OutResolution.ProviderCandidateId = Selected->ProviderCandidateId;
	OutResolution.PackId = Selected->PackId;
	OutResolution.Recipe = Selected->Recipe;
	OutResolution.RecipeRevision = Selected->RecipeRevision;
	OutResolution.CatalogEpoch = CatalogEpoch;
	OutResolution.Requested = Requested;
	OutResolution.Effective = SelectedEffective;
	OutResolution.RouteDefinitionPath = MoveTemp(RouteDefinitionPath);
	OutResolution.RouteMaterialPath = MoveTemp(RouteMaterialPath);
	OutResolution.SurfaceResponseMaterialPath = MoveTemp(SurfaceResponseMaterialPath);
	OutResolution.RepresentationCandidates = Selected->Representations;
	OutResolution.ProviderRole = Selected->Role;
	OutResolution.Family = Selected->Family;
	OutResolution.EffectiveRendition = Selected->Rendition;
	return true;
}

void FMattekarRenditionProviderPlan::BuildBiomePresentationIndex(
	TConstArrayView<FMattekarRenditionProviderRecord> Providers,
	TMap<FString, TArray<FMattekarRenditionProviderRecord>>& OutIndex,
	FString& OutError)
{
	OutIndex.Reset();
	OutError.Reset();
	TSet<FString> SeenCandidates;
	for (const FMattekarRenditionProviderRecord& Provider : Providers)
	{
		if (Provider.Family != EMattekarRenditionFamily::Environment ||
			(Provider.ProvidesContract != TEXT("BiomeClassicNoneV1") &&
				Provider.ProvidesContract != TEXT("BiomeRemasteredProfileV1") &&
				Provider.ProvidesContract != TEXT("BiomePlacementSetV1")))
		{
			continue;
		}
		FMattekarBiomePresentationResolution Projection;
		const FString Target = MattekarRenditionProviderPlanPrivate::WaterTargetIndexKey(Provider.TargetKey);
		// ProjectBiomeBundle checks each contract's provides revision.
		const bool bValid = !Target.IsEmpty() && Provider.Relation == 2 &&
			MattekarRenditionProviderPlanPrivate::ProviderRolePriority(Provider.Role) >= 0 &&
			(Provider.BundleFamilyMask &
				(1u << static_cast<uint8>(EMattekarRenditionFamily::Environment))) != 0 &&
			!Provider.ProviderCandidateId.IsEmpty() && !Provider.Compatibility.IsEmpty() &&
			ProjectBiomeBundle(Provider, Projection) &&
			!SeenCandidates.Contains(Provider.ProviderCandidateId);
		if (!bValid)
		{
			if (!OutError.IsEmpty()) { OutError += TEXT("; "); }
			OutError += FString::Printf(
				TEXT("quarantined biome presentation bundle candidate='%s' pack='%s': %s"),
				*Provider.ProviderCandidateId, *Provider.PackId,
				SeenCandidates.Contains(Provider.ProviderCandidateId)
					? TEXT("duplicate candidate identity")
					: TEXT("invalid Base Classic/Remastered or Local Restored biome bundle"));
			continue;
		}
		SeenCandidates.Add(Provider.ProviderCandidateId);
		OutIndex.FindOrAdd(Target).Add(Provider);
	}
}

bool FMattekarRenditionProviderPlan::ResolveBiomePresentation(
	const TMap<FString, TArray<FMattekarRenditionProviderRecord>>& ProviderIndex,
	uint64 CatalogEpoch,
	TArrayView<const uint8> TargetKey,
	const FMattekarRenditionRequestVector& Requested,
	FMattekarBiomePresentationResolution& OutResolution,
	const TSet<FString>* ExcludedCandidateIds)
{
	OutResolution = {};
	const TArray<FMattekarRenditionProviderRecord>* Candidates =
		ProviderIndex.Find(MattekarRenditionProviderPlanPrivate::WaterTargetIndexKey(TargetKey));
	if (CatalogEpoch == 0 || TargetKey.IsEmpty() || Candidates == nullptr || !Requested.IsValid())
	{
		return false;
	}
	const FMattekarRenditionProviderRecord* Selected = nullptr;
	FMattekarRenditionRequestVector SelectedEffective;
	int32 WinningScore = MIN_int32;
	int32 WinningCount = 0;
	for (const FMattekarRenditionProviderRecord& Candidate : *Candidates)
	{
		if (ExcludedCandidateIds &&
			ExcludedCandidateIds->Contains(Candidate.ProviderCandidateId))
		{
			continue;
		}
		FMattekarRenditionRequestVector Effective;
		if (!MattekarRenditionProviderPlanPrivate::MatchesCompatibility(Candidate, Requested, Effective) ||
			Effective.Get(EMattekarRenditionFamily::Environment) != Candidate.Rendition)
		{
			continue;
		}
		const int32 Score = MattekarRenditionProviderPlanPrivate::ProviderSelectionPriority(Candidate) * 100 +
			static_cast<uint8>(Candidate.Rendition);
		if (Score > WinningScore)
		{
			WinningScore = Score;
			WinningCount = 1;
			Selected = &Candidate;
			SelectedEffective = Effective;
		}
		else if (Score == WinningScore)
		{
			++WinningCount;
		}
	}
	if (Selected == nullptr || WinningCount != 1)
	{
		return false;
	}
	FMattekarBiomePresentationResolution Projection;
	if (!ProjectBiomeBundle(*Selected, Projection))
	{
		return false;
	}
	OutResolution.TargetKey = Selected->TargetKey;
	OutResolution.ProviderCandidateId = Selected->ProviderCandidateId;
	OutResolution.PackId = Selected->PackId;
	OutResolution.Recipe = Selected->Recipe;
	OutResolution.RecipeRevision = Selected->RecipeRevision;
	OutResolution.CatalogEpoch = CatalogEpoch;
	OutResolution.Requested = Requested;
	OutResolution.Effective = SelectedEffective;
	OutResolution.ProfileDefinitionPath = MoveTemp(Projection.ProfileDefinitionPath);
	OutResolution.MicroMeshPath = MoveTemp(Projection.MicroMeshPath);
	OutResolution.MicroMaterialPath = MoveTemp(Projection.MicroMaterialPath);
	OutResolution.MesoMeshPath = MoveTemp(Projection.MesoMeshPath);
	OutResolution.MesoMaterialPath = MoveTemp(Projection.MesoMaterialPath);
	OutResolution.Species = MoveTemp(Projection.Species);
	OutResolution.RepresentationCandidates = Selected->Representations;
	OutResolution.ProviderRole = Selected->Role;
	OutResolution.Family = Selected->Family;
	OutResolution.EffectiveRendition = Selected->Rendition;
	return true;
}
