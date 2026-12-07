#include "AcItemEffectRimAssetGen.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcItemEffectRimGen, Log, All);

namespace
{
	constexpr const TCHAR* RimPackageName = TEXT("/Game/Mattekar/UI/M_ItemEffectRim");
	constexpr const TCHAR* RimAssetName = TEXT("M_ItemEffectRim");
	constexpr const TCHAR* RimDefaultTexture =
		TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture");

	template <typename T>
	T* AddRimExpression(UMaterial& Material)
	{
		T* Expression = NewObject<T>(&Material, NAME_None, RF_Transactional);
		Material.GetExpressionCollection().AddExpression(Expression);
		return Expression;
	}

	// Silhouette-traced rim. The color comes from the mapped effect gradient; the shape
	// comes from the base art's alpha. We build a smooth outward coverage envelope by
	// max-sampling the (bilinear) base alpha over a dense ring of directions and radii,
	// in UV space so the rim thickness is resolution-independent. Subtracting the interior
	// alpha leaves an antialiased rim -- the soft bilinear samples and dense taps keep the
	// outer edge smooth rather than stair-stepped. The envelope grows from every edge of the
	// alpha, so the rim also traces the inner edges of the base art's openings (a ring's centre,
	// a bow's string gap) and never fills them, as retail's 1-px white contour does (#3309).
	const TCHAR* RimCode()
	{
		return TEXT(
			"float centerA = Texture2DSample(BaseArt, BaseArtSampler, UV).a;\n"
			"float cover = centerA;\n"
			"const int N = 24;\n"
			"const int K = 3;\n"
			"[unroll] for (int i = 0; i < N; ++i)\n"
			"{\n"
			"    float ang = 6.2831853 * (float)i / (float)N;\n"
			"    float2 d = float2(cos(ang), sin(ang));\n"
			"    [unroll] for (int k = 1; k <= K; ++k)\n"
			"    {\n"
			"        float r = RimWidth * (float)k / (float)K;\n"
			"        cover = max(cover, Texture2DSample(BaseArt, BaseArtSampler, UV + d * r).a);\n"
			"    }\n"
			"}\n"
			"float ring = saturate(cover - centerA);\n"
			"float3 col = saturate(Texture2DSample(EffectColor, EffectColorSampler, UV).rgb * ColorBoost);\n"
			"return float4(col, ring);");
	}

	UMaterial* BuildItemEffectRimMaterial()
	{
		UMaterial* Material = LoadObject<UMaterial>(
			nullptr, *(FString(RimPackageName) + TEXT(".") + RimAssetName));
		UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(RimPackageName);
		if (Package == nullptr)
		{
			return nullptr;
		}
		const bool bCreated = Material == nullptr;
		if (Material == nullptr)
		{
			Material = NewObject<UMaterial>(
				Package, RimAssetName, RF_Public | RF_Standalone | RF_Transactional);
		}
		if (Material == nullptr)
		{
			return nullptr;
		}

		Material->GetExpressionCollection().Empty();
		Material->MaterialDomain = MD_UI;
		Material->BlendMode = BLEND_Translucent;
		Material->SetShadingModel(MSM_Unlit);

		UTexture* Fallback = LoadObject<UTexture>(nullptr, RimDefaultTexture);

		UMaterialExpressionTextureObjectParameter* BaseArt =
			AddRimExpression<UMaterialExpressionTextureObjectParameter>(*Material);
		BaseArt->ParameterName = TEXT("BaseArt");
		BaseArt->Texture = Fallback;

		UMaterialExpressionTextureObjectParameter* EffectColor =
			AddRimExpression<UMaterialExpressionTextureObjectParameter>(*Material);
		EffectColor->ParameterName = TEXT("EffectColor");
		EffectColor->Texture = Fallback;

		// Defaults tuned from the offline sweeps (user picks): a thin antialiased colored
		// outline with a slight color boost for legibility. RimWidth is in UV, so the rim
		// stays ~constant thickness regardless of the base icon's resolution.
		UMaterialExpressionScalarParameter* RimWidth =
			AddRimExpression<UMaterialExpressionScalarParameter>(*Material);
		RimWidth->ParameterName = TEXT("RimWidth");
		RimWidth->DefaultValue = 0.032f;

		UMaterialExpressionScalarParameter* ColorBoost =
			AddRimExpression<UMaterialExpressionScalarParameter>(*Material);
		ColorBoost->ParameterName = TEXT("ColorBoost");
		ColorBoost->DefaultValue = 1.15f;

		UMaterialExpressionTextureCoordinate* TexCoord =
			AddRimExpression<UMaterialExpressionTextureCoordinate>(*Material);

		UMaterialExpressionCustom* Rim = AddRimExpression<UMaterialExpressionCustom>(*Material);
		Rim->Description = TEXT("Item effect silhouette rim");
		Rim->OutputType = CMOT_Float4;
		Rim->Code = RimCode();
		auto AddInput = [Rim](const TCHAR* Name, UMaterialExpression* Expression, int32 Output = 0)
		{
			FCustomInput& Input = Rim->Inputs.AddDefaulted_GetRef();
			Input.InputName = FName(Name);
			Input.Input.Connect(Output, Expression);
		};
		AddInput(TEXT("BaseArt"), BaseArt);
		AddInput(TEXT("EffectColor"), EffectColor);
		AddInput(TEXT("RimWidth"), RimWidth);
		AddInput(TEXT("ColorBoost"), ColorBoost);
		AddInput(TEXT("UV"), TexCoord);

		UMaterialExpressionComponentMask* Rgb =
			AddRimExpression<UMaterialExpressionComponentMask>(*Material);
		Rgb->R = true; Rgb->G = true; Rgb->B = true;
		Rgb->Input.Connect(0, Rim);
		UMaterialExpressionComponentMask* Alpha =
			AddRimExpression<UMaterialExpressionComponentMask>(*Material);
		Alpha->A = true;
		Alpha->Input.Connect(0, Rim);

		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Rgb);
		Material->GetEditorOnlyData()->Opacity.Connect(0, Alpha);
		Material->PostEditChange();
		Material->MarkPackageDirty();
		if (bCreated)
		{
			FAssetRegistryModule::AssetCreated(Material);
		}

		const FString Filename = FPackageName::LongPackageNameToFilename(
			RimPackageName, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(Package, Material, *Filename, Args) ? Material : nullptr;
	}
}

int32 UAcItemEffectRimAssetGenCommandlet::Main(const FString& /*Params*/)
{
	UMaterial* Material = BuildItemEffectRimMaterial();
	if (Material == nullptr)
	{
		UE_LOG(LogAcItemEffectRimGen, Error, TEXT("Failed to build %s"), RimAssetName);
		return 1;
	}
	UE_LOG(LogAcItemEffectRimGen, Display, TEXT("Generated %s at %s"), RimAssetName, RimPackageName);
	return 0;
}
