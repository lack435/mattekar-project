#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcQuietVolcanicGround.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"
#include "PSOPrecache.h"
#include "PipelineStateCache.h"
#include "RHIGlobals.h"
#include "StaticParameterSet.h"
#include "Util/AcMeshPipelines.h"
#include "Util/AcRendererPipelines.h"

static void LoadRegionVariants(UMaterialInterface* SplatMaterial, const TCHAR* Region,
bool bRegionalLayers, TArray<TObjectPtr<UMaterialInterface>>& Variants)
{
Variants.Reset();
if (!SplatMaterial) { return; }
const TCHAR* Tiers[] = {TEXT("Off"), TEXT("Low"), TEXT("High"), TEXT("Ultra")};
for (int32 Tier = 0; Tier < UE_ARRAY_COUNT(Tiers); ++Tier)
{
	const FString Name = FString(TEXT("MI_AcSurfaceTerrain_")) + Region + TEXT("_") + Tiers[Tier];
	const FString Path = TEXT("/Game/Mattekar/RuntimeContent/SurfaceShaderVariants/") + Name + TEXT(".") + Name;
	UMaterialInstanceConstant* Variant = LoadObject<UMaterialInstanceConstant>(nullptr, *Path);
	bool bValid = Variant && Variant->Parent == SplatMaterial;
	if (bValid)
	{
		const FStaticParameterSet Parameters = Variant->GetStaticParameters();
		auto HasSwitch = [&Parameters](FName Name, bool Expected)
		{
			for (const FStaticSwitchParameter& Parameter : Parameters.StaticSwitchParameters)
			{
				if (Parameter.ParameterInfo.Name == Name)
				{
					return Parameter.bOverride && Parameter.Value == Expected;
				}
			}
			// Tundra and obsidian are optional in base-content builds, so a variant may lack either
			// gate. A Common variant that lacks one still draws right: the layer stays compiled in, as
			// it is in the fallback. Other missing switches (including quality) invalidate the variant.
			return Name == FName(TEXT("TundraCompositionEnabled")) ||
				Name == FName(TEXT("ObsidianLayerEnabled"));
		};
		bValid = HasSwitch(TEXT("VolcanicLayerEnabled"), false) &&
			HasSwitch(TEXT("TundraCompositionEnabled"), bRegionalLayers) &&
			HasSwitch(TEXT("ObsidianLayerEnabled"), bRegionalLayers) &&
			HasSwitch(TEXT("SurfaceTierEnabled"), Tier > 0) &&
			HasSwitch(TEXT("SurfaceTierHigh"), Tier >= 2);
	}
	if (!bValid)
	{
		Variants.Reset();
		UE_LOG(LogAcAssets, Warning,
			TEXT("regional terrain variant unavailable at %s; using full terrain shaders"), *Path);
		return;
	}
	Variants.Add(Variant);
}
UE_LOG(LogAcAssets, Log, TEXT("loaded four %s terrain shader variants"), Region);
}

void UAcAssetLibrary::LoadNonVolcanicTerrainVariants()
{
	LoadRegionVariants(SplatMaterial, TEXT("NoVolcanic"), true, NonVolcanicTerrainVariants);
	LoadRegionVariants(SplatMaterial, TEXT("Common"), false, CommonTerrainVariants);
	QuietTerrainVariants.Reset();
	for (const TObjectPtr<UMaterialInterface>& Full : SurfaceShaderVariants)
	{
		const FSoftObjectPath Path = Full && SplatMaterial && Full->GetMaterial() == SplatMaterial->GetMaterial()
			? AcQuietVolcanicGround::FindVariantPath(FSoftObjectPath(Full)) : FSoftObjectPath();
		if (Path.IsValid())
		{
			QuietTerrainVariants.Add(LoadObject<UMaterialInterface>(nullptr, *Path.ToString()));
		}
	}
}

void UAcAssetLibrary::RequestEntryPipelines(uint8 Tier)
{
	if (RequestedEntryTier == Tier || !bSurfaceShaderTierReady)
	{
		return;
	}
	const bool bFirst = RequestedEntryTier == INDEX_NONE;
	RequestedEntryTier = Tier;
	if (!FApp::CanEverRender() || !PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}
	if (UMaterialInterface* Material = CommonTerrainVariants.IsValidIndex(Tier) ? CommonTerrainVariants[Tier].Get() : nullptr)
	{
		// As a landblock's component draws it (UAcWorldStreamer::SpawnTerrainGenerated).
		// NonVolcanicTerrainVariants is requested on demand by areas that actually show obsidian ground (#9798).
		FPSOPrecacheParams Params;
		Params.bCastShadowAsTwoSided = true;
		Params.bAnyMaterialHasWorldPositionOffset = Material->IsUsingWorldPositionOffset_Concurrent(GMaxRHIShaderPlatform);
		Params.SetMobility(EComponentMobility::Static);
		AcUtil::RequestMeshPipelines(*Material, Params, EPSOPrecachePriority::Medium);
	}
	if (bFirst)
	{
		const FSoftObjectPath CloudPath(TEXT("/Game/Mattekar/Rendition/Sky/M_AcVolumetricCloud.M_AcVolumetricCloud"));
		UAssetManager::GetStreamableManager().RequestAsyncLoad(CloudPath, FStreamableDelegate::CreateWeakLambda(this, [CloudPath]()
		{
			if (const UMaterialInterface* Clouds = Cast<UMaterialInterface>(CloudPath.ResolveObject()))
			{
				AcRendererPipelines::RequestClouds(*Clouds);
			}
		}));
	}
}

void UAcAssetLibrary::RequestTownInteriorPipelines()
{
	if (bTownInteriorPipelinesRequested || !FApp::CanEverRender() || !PipelineStateCache::IsPSOPrecachingEnabled())
	{
		return;
	}
	bTownInteriorPipelinesRequested = true;
	// Holtburg's and shared Aluvian rooms ask for their own, but only on arrival, when the portal would wait for them.
	const FSoftObjectPath Path(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/M_Interior.M_Interior"));
	UAssetManager::GetStreamableManager().RequestAsyncLoad(Path, FStreamableDelegate::CreateWeakLambda(this, [this, Path]()
	{
		EntryRoomMaterial = Cast<UMaterialInterface>(Path.ResolveObject());
		if (EntryRoomMaterial)
		{
			FPSOPrecacheParams Params;
			Params.bCastShadowAsTwoSided = true;
			Params.SetMobility(EComponentMobility::Static);
			AcUtil::RequestMeshPipelines(*EntryRoomMaterial, Params, EPSOPrecachePriority::High);
		}
	}));
}
