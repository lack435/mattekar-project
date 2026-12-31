#include "AcBiomeP2AssetGen.h"

#include "AcBiomeP2AssetGenShared.h"
#include "AcBiomeP2MaterialGen.h"
#include "AcBiomeP2MeshGen.h"
#include "AcBiomeP2ProfileGen.h"
#include "AcHoltburgHillBindings.h"

#include "AcBiomeProfileAsset.h"

#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Misc/Parse.h"
#include "UObject/Package.h"

constexpr double ForestAuthoredRevision = 11.0;
constexpr double DesertAuthoredRevision = 3.0;

int32 UAcBiomeP2AssetGenCommandlet::Main(const FString& Params)
{
	using namespace AcBiomeP2AssetGenPrivate;
	if (FParse::Param(*Params, TEXT("ForestShortGrassOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		UStaticMesh* Grass = Foliage ? BuildAuthoredMesh(
			TEXT("SM_ForestShortGrass"), Foliage, TEXT("R2B"),
			TEXT("forest-short-grass.mesh.json"), TEXT("forest-short-grass"),
			ForestAuthoredRevision) : nullptr;
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_FOREST_SHORT_GRASS %s"),
			Grass ? TEXT("PASS") : TEXT("FAIL"));
		return Grass ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("GroundCoverLodsOnly")))
	{
		// #3839: rebuild only the ground-cover meshes that gained reduction LODs, with the same
		// arguments as their full builds, without regenerating the material or profiles.
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		const bool bBuilt = Foliage &&
			BuildAuthoredMesh(TEXT("SM_ForestSpreadingGrass"), Foliage, TEXT("R2B/Groundcover"),
				TEXT("forest-spreading-grass.mesh.json"), TEXT("forest-spreading-grass"), 1) &&
			BuildAuthoredMesh(TEXT("SM_ForestBentGrass"), Foliage, TEXT("R2B/Groundcover"),
				TEXT("forest-bent-grass.mesh.json"), TEXT("forest-bent-grass"), 1) &&
			BuildAuthoredMesh(TEXT("SM_ForestDenseGrass"), Foliage, TEXT("R2B/CornerAccents"),
				TEXT("forest-dense-grass.mesh.json"), TEXT("forest-dense-grass"), 2) &&
			BuildAuthoredMesh(TEXT("SM_HoltburgCreepingWeed"), Foliage, TEXT("R3/HoltburgGroundCover"),
				TEXT("holtburg-creeping-weed.mesh.json"), TEXT("holtburg-creeping-weed"), 1,
				FVector3f(1.0f), true) &&
			BuildAuthoredMesh(TEXT("SM_HoltburgWhiteFlowers"), Foliage, TEXT("R3/HoltburgGroundCover"),
				TEXT("holtburg-white-flowers.mesh.json"), TEXT("holtburg-white-flowers"), 1,
				FVector3f(1.0f), false);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_GROUND_COVER_LODS %s"),
			bBuilt ? TEXT("PASS") : TEXT("FAIL"));
		return bBuilt ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("ForestMicroOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		if (!Foliage) { return 1; }
		UStaticMesh* Micro = BuildAuthoredMesh(
			TEXT("SM_ForestMicroComposite"), Foliage, TEXT("R2B"),
			TEXT("forest-micro-composite.mesh.json"), TEXT("forest-micro-composite"),
			ForestAuthoredRevision);
		UStaticMesh* Variant = BuildAuthoredMesh(
			TEXT("SM_ForestMicroCompositeB"), Foliage, TEXT("R2B"),
			TEXT("forest-micro-composite-b.mesh.json"), TEXT("forest-micro-composite-b"),
			ForestAuthoredRevision);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_FOREST_MICRO %s"),
			Micro && Variant ? TEXT("PASS") : TEXT("FAIL"));
		return Micro && Variant ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("HoltburgGroundCoverOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Foliage || !Profile || (!AddHoltburgGroundCoverBindings(*Profile, Foliage) || !AddHoltburgHillBindings(*Profile, Foliage, AssetRoot))) { return 1; }
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_HOLTBURG_COVER %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("VolcanicReliefOnly")))
	{
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Profile || !AddVolcanicReliefBindings(*Profile)) { return 1; }
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_VOLCANIC_RELIEF %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("SnowCornerOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Foliage || !Profile || !AddSnowCornerBindings(*Profile, Foliage)) { return 1; }
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_SNOW_CORNER %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("DesertGroundOnly")))
	{
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Profile || !AddDesertGroundBindings(*Profile)) { return 1; }
		Profile->PostEditChange();
		return SaveAsset(*Profile->GetPackage(), *Profile) ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("DesertUnderstoryOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Foliage || !Profile || !AddDesertUnderstoryBindings(*Profile, Foliage)) { return 1; }
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_DESERT_UNDERSTORY %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("DesertBroadStrokesOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Foliage || !Profile || !AddDesertBroadStrokesBindings(*Profile, Foliage)) { return 1; }
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_DESERT_BROAD_STROKES %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("DesertCornerOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Foliage || !Profile || !AddDesertCornerBindings(*Profile, Foliage)) { return 1; }
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_DESERT_CORNER %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("SpellBotanicalsOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Foliage || !Profile || !AddSpellBotanicalBindings(*Profile, Foliage)) { return 1; }
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_SPELL_BOTANICALS %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("CornerAccentsOnly")))
	{
		UMaterial* Foliage = LoadObject<UMaterial>(nullptr,
			*(FString(AssetRoot) + TEXT("/M_BiomeFoliage.M_BiomeFoliage")));
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Foliage || !Profile || !AddCornerAccentBindings(*Profile, Foliage)) { return 1; }
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_CORNER_ACCENTS %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	UMaterial* Material = BuildMaterial();
    if (FParse::Param(*Params, TEXT("HoltburgOnly")))
    {
        auto* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
            *(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
        if (!Material || !Profile || !AddHoltburgGroundCoverBindings(*Profile, Material)) { return 1; }
        Profile->PostEditChange();
        const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
        UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_HOLTBURG_COVER %s"), bSaved ? TEXT("PASS") : TEXT("FAIL"));
        return bSaved ? 0 : 1;
    }
	if (FParse::Param(*Params, TEXT("MaterialOnly")))
	{
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_BIOME_MATERIAL %s"),
			Material ? TEXT("PASS") : TEXT("FAIL"));
		return Material ? 0 : 1;
	}
	UStaticMesh* SpreadingMesh = Material ? BuildAuthoredMesh(
		TEXT("SM_ForestSpreadingGrass"), Material, TEXT("R2B/Groundcover"),
		TEXT("forest-spreading-grass.mesh.json"), TEXT("forest-spreading-grass"), 1) : nullptr;
	UStaticMesh* BentMesh = Material ? BuildAuthoredMesh(
		TEXT("SM_ForestBentGrass"), Material, TEXT("R2B/Groundcover"),
		TEXT("forest-bent-grass.mesh.json"), TEXT("forest-bent-grass"), 1) : nullptr;
	if (FParse::Param(*Params, TEXT("GroundcoverOnly")))
	{
		UAcBiomeProfileAsset* Profile = LoadObject<UAcBiomeProfileAsset>(nullptr,
			*(FString(AssetRoot) + TEXT("/DA_TemperateRemastered.DA_TemperateRemastered")));
		if (!Profile || !SpreadingMesh || !BentMesh) { return 1; }
		if (!AddCornerAccentBindings(*Profile, Material)) { return 1; }
		AddGroundcoverBindings(*Profile, SpreadingMesh, BentMesh, Material);
		Profile->PostEditChange();
		const bool bSaved = SaveAsset(*Profile->GetPackage(), *Profile);
		UE_LOG(LogAcBiomeP2AssetGen, Display, TEXT("MATTEKAR_BIOME_GROUNDCOVER %s"),
			bSaved ? TEXT("PASS") : TEXT("FAIL"));
		return bSaved ? 0 : 1;
	}
	UStaticMesh* MicroMesh = Material ? BuildAuthoredMesh(
		TEXT("SM_ForestMicroComposite"), Material, TEXT("R2B"),
		TEXT("forest-micro-composite.mesh.json"), TEXT("forest-micro-composite"),
		ForestAuthoredRevision) : nullptr;
	UStaticMesh* MesoMesh = LoadObject<UStaticMesh>(nullptr, FernClumpMeshPath);
	UStaticMesh* MicroVariantMesh = Material ? BuildAuthoredMesh(
		TEXT("SM_ForestMicroCompositeB"), Material, TEXT("R2B"),
		TEXT("forest-micro-composite-b.mesh.json"), TEXT("forest-micro-composite-b"),
		ForestAuthoredRevision) : nullptr;
	UStaticMesh* MesoVariantMesh = LoadObject<UStaticMesh>(nullptr, FernClumpVariantMeshPath);
	if (!MesoMesh || !MesoVariantMesh)
	{
		UE_LOG(LogAcBiomeP2AssetGen, Error,
			TEXT("The fern clumps are not imported; run ue/Tools/import_forest_fern_clumps.py in the editor first"));
	}
	UStaticMesh* ShortGrassMesh = Material ? BuildAuthoredMesh(
		TEXT("SM_ForestShortGrass"), Material, TEXT("R2B"),
		TEXT("forest-short-grass.mesh.json"), TEXT("forest-short-grass"),
		ForestAuthoredRevision) : nullptr;
	// The coastal kit importer owns the three authored debris LODs and their mineral atlas.
	UStaticMesh* DesertMicroMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertMicroComposite.SM_DesertMicroComposite"));
	// import_desert_plants.py owns the four levels, wind bounds and foliage surfaces.
	UStaticMesh* DesertMesoMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryTuftClump.SM_DesertDryTuftClump"));
	UStaticMesh* DesertShrubMesh = LoadObject<UStaticMesh>(nullptr,
		TEXT("/Game/Mattekar/Rendition/Biome/P2/SM_DesertDryShrubCluster.SM_DesertDryShrubCluster"));
	UStaticMesh* DesertSandstoneMesh = Material ? BuildAuthoredMesh(
		TEXT("SM_DesertSandstoneShards"), Material, TEXT("R3/Desert"),
		TEXT("desert-sandstone-shards.mesh.json"), TEXT("desert-sandstone-shards"),
		DesertAuthoredRevision) : nullptr;
	UStaticMesh* DesertStoryMesh = Material ? BuildAuthoredMesh(
		TEXT("SM_DesertStoryScatter"), Material, TEXT("R3/Desert"),
		TEXT("desert-story-scatter.mesh.json"), TEXT("desert-story-scatter"),
		DesertAuthoredRevision) : nullptr;
	UAcBiomeProfileAsset* Profile = MicroMesh && MesoMesh && MicroVariantMesh &&
		MesoVariantMesh && ShortGrassMesh && SpreadingMesh && BentMesh && DesertMicroMesh &&
		DesertMesoMesh && DesertShrubMesh && DesertSandstoneMesh && DesertStoryMesh
		? BuildProfile(MicroMesh, MesoMesh, MicroVariantMesh, MesoVariantMesh, ShortGrassMesh,
			SpreadingMesh, BentMesh, DesertMicroMesh, DesertMesoMesh,
			DesertShrubMesh, DesertSandstoneMesh, DesertStoryMesh, Material) : nullptr;
	UAcBiomeProfileAsset* ClassicNone = BuildClassicNone();
	if (Material == nullptr || MicroMesh == nullptr || MesoMesh == nullptr ||
		MicroVariantMesh == nullptr || MesoVariantMesh == nullptr || ShortGrassMesh == nullptr ||
		DesertMicroMesh == nullptr || DesertMesoMesh == nullptr ||
		DesertShrubMesh == nullptr || DesertSandstoneMesh == nullptr ||
		DesertStoryMesh == nullptr ||
		Profile == nullptr || ClassicNone == nullptr)
	{
		UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("MATTEKAR_BIOME_P2_ASSETS FAIL"));
		return 1;
	}
	UE_LOG(LogAcBiomeP2AssetGen, Display,
		TEXT("MATTEKAR_BIOME_P2_ASSETS PASS profile=%s classic=%s micro=%s meso=%s micro_b=%s meso_b=%s short_grass=%s desert_micro=%s desert_meso=%s desert_shrub=%s desert_sandstone=%s desert_story=%s material=%s"),
		*Profile->GetPathName(), *ClassicNone->GetPathName(),
		*MicroMesh->GetPathName(), *MesoMesh->GetPathName(),
		*MicroVariantMesh->GetPathName(), *MesoVariantMesh->GetPathName(),
		*ShortGrassMesh->GetPathName(),
		*DesertMicroMesh->GetPathName(), *DesertMesoMesh->GetPathName(),
		*DesertShrubMesh->GetPathName(), *DesertSandstoneMesh->GetPathName(),
		*DesertStoryMesh->GetPathName(),
		*Material->GetPathName());
	return 0;
}
