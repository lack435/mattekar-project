#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "Materials/MaterialInstanceConstant.h"
#include "StaticParameterSet.h"

static void LoadRegionVariants(UMaterialInterface* SplatMaterial, const TCHAR* Region,
bool bTundraEnabled, TArray<TObjectPtr<UMaterialInterface>>& Variants)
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
			// Tundra is optional in base-content builds. NoVolcanic remains valid
			// without that gate; Common must still explicitly disable it. Other
			// missing switches (including quality) always invalidate the variant.
			return Name == FName(TEXT("TundraCompositionEnabled")) && Expected;
		};
		bValid = HasSwitch(TEXT("VolcanicLayerEnabled"), false) &&
			HasSwitch(TEXT("TundraCompositionEnabled"), bTundraEnabled) &&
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
}
