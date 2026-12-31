#include "AcItemEffectRimAssetGen.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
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
	// Expand (#7821): the quad is that many times the base art's size, centred on it, so a rim round
	// art that reaches its tile's edge has room past that edge; outside the art's square its alpha is
	// none. At 1 (the default, every item) the rim is exactly the one above.
	// Mask (#7821, with UseMask 1): a layer drawn over the base art in the same square (a spell's corner
	// mark); the rim leaves out the base art under it, so nothing rings the layer on top. UseMask 0, the
	// default, leaves nothing out.
	// Desaturation and Shade: the rim in greys, as M_ItemDesaturate shows the art it rings (a desaturated
	// slot, a greyed cooldown); 0 and 1, the defaults, leave its colour alone. The brush's tint (a slot's or
	// a nameplate's fade) arrives as the vertex colour and multiplies the rim's colour and alpha.
	const TCHAR* RimCode()
	{
		return TEXT(
			"float2 c = (UV - 0.5) * Expand + 0.5;\n"
			"float edge = Expand > 1.0 ? 1.0 : 0.0;\n"
			"float centerA = Texture2DSample(BaseArt, BaseArtSampler, c).a\n"
			"    * lerp(1.0, step(0.0, c.x) * step(c.x, 1.0) * step(0.0, c.y) * step(c.y, 1.0), edge)\n"
			"    * (1.0 - UseMask * Texture2DSample(Mask, MaskSampler, c).a);\n"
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
			"        float2 p = c + d * r;\n"
			"        float inside = lerp(1.0, step(0.0, p.x) * step(p.x, 1.0) * step(0.0, p.y) * step(p.y, 1.0), edge);\n"
			"        float keep = 1.0 - UseMask * Texture2DSample(Mask, MaskSampler, p).a;\n"
			"        cover = max(cover, Texture2DSample(BaseArt, BaseArtSampler, p).a * inside * keep);\n"
			"    }\n"
			"}\n"
			"float ring = saturate(cover - centerA);\n"
			"float3 col = saturate(Texture2DSample(EffectColor, EffectColorSampler, saturate(c)).rgb * ColorBoost);\n"
			"col = lerp(col, dot(col, float3(0.2126, 0.7152, 0.0722)).xxx, saturate(Desaturation)) * Shade;\n"
			"return float4(col * TintColor, ring * TintAlpha);");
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

		UMaterialExpressionScalarParameter* Expand =
			AddRimExpression<UMaterialExpressionScalarParameter>(*Material);
		Expand->ParameterName = TEXT("Expand");
		Expand->DefaultValue = 1.0f;

		UMaterialExpressionTextureObjectParameter* Mask =
			AddRimExpression<UMaterialExpressionTextureObjectParameter>(*Material);
		Mask->ParameterName = TEXT("Mask");
		Mask->Texture = Fallback;

		UMaterialExpressionScalarParameter* UseMask =
			AddRimExpression<UMaterialExpressionScalarParameter>(*Material);
		UseMask->ParameterName = TEXT("UseMask");
		UseMask->DefaultValue = 0.0f;

		UMaterialExpressionScalarParameter* Desaturation =
			AddRimExpression<UMaterialExpressionScalarParameter>(*Material);
		Desaturation->ParameterName = TEXT("Desaturation");
		Desaturation->DefaultValue = 0.0f;

		UMaterialExpressionScalarParameter* Shade =
			AddRimExpression<UMaterialExpressionScalarParameter>(*Material);
		Shade->ParameterName = TEXT("Shade");
		Shade->DefaultValue = 1.0f;

		UMaterialExpressionTextureCoordinate* TexCoord =
			AddRimExpression<UMaterialExpressionTextureCoordinate>(*Material);

		UMaterialExpressionVertexColor* Tint = AddRimExpression<UMaterialExpressionVertexColor>(*Material);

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
		AddInput(TEXT("Expand"), Expand);
		AddInput(TEXT("Mask"), Mask);
		AddInput(TEXT("UseMask"), UseMask);
		AddInput(TEXT("Desaturation"), Desaturation);
		AddInput(TEXT("Shade"), Shade);
		AddInput(TEXT("UV"), TexCoord);
		// The vertex colour's outputs: 0 is its RGB, 4 its alpha.
		AddInput(TEXT("TintColor"), Tint, 0);
		AddInput(TEXT("TintAlpha"), Tint, 4);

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
