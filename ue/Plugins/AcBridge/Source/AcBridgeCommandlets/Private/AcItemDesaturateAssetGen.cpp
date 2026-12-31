#include "AcItemDesaturateAssetGen.h"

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

DEFINE_LOG_CATEGORY_STATIC(LogAcItemDesaturateGen, Log, All);

// The package the kit loads (AcUiItemSlot.cpp's desaturate material path).
static constexpr const TCHAR* DesaturatePackageName = TEXT("/Game/Mattekar/UI/M_ItemDesaturate");
static constexpr const TCHAR* DesaturateAssetName = TEXT("M_ItemDesaturate");
static constexpr const TCHAR* DesaturateDefaultTexture = TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture");

template <typename ExpressionType>
static ExpressionType* AddDesaturateExpression(UMaterial& Material)
{
	ExpressionType* Expression = NewObject<ExpressionType>(&Material, NAME_None, RF_Transactional);
	Material.GetExpressionCollection().AddExpression(Expression);
	return Expression;
}

// The art mixed toward its own luminance (Rec. 709 weights on the linear colour), shaded, then tinted by
// the brush (the slot's fade arrives as the vertex colour); its alpha keeps the art's shape.
static const TCHAR* DesaturateCode()
{
	return TEXT(
		"float4 Color = Texture2DSample(Art, ArtSampler, UV);\n"
		"float Luminance = dot(Color.rgb, float3(0.2126, 0.7152, 0.0722));\n"
		"float3 Grey = lerp(Color.rgb, Luminance.xxx, saturate(Desaturation)) * Shade * TintColor;\n"
		"return float4(Grey, Color.a * TintAlpha);");
}

static UMaterial* BuildItemDesaturateMaterial()
{
	UMaterial* Material = LoadObject<UMaterial>(nullptr, *(FString(DesaturatePackageName) + TEXT(".") + DesaturateAssetName));
	UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(DesaturatePackageName);
	if (!Package)
	{
		return nullptr;
	}
	const bool bCreated = Material == nullptr;
	if (!Material)
	{
		Material = NewObject<UMaterial>(Package, DesaturateAssetName, RF_Public | RF_Standalone | RF_Transactional);
	}
	if (!Material)
	{
		return nullptr;
	}

	Material->GetExpressionCollection().Empty();
	Material->MaterialDomain = MD_UI;
	Material->BlendMode = BLEND_Translucent;
	Material->SetShadingModel(MSM_Unlit);

	UMaterialExpressionTextureObjectParameter* Art = AddDesaturateExpression<UMaterialExpressionTextureObjectParameter>(*Material);
	Art->ParameterName = TEXT("Art");
	Art->Texture = LoadObject<UTexture>(nullptr, DesaturateDefaultTexture);

	// The kit sets both on each instance (AcUiKitMetrics); these defaults only show in the editor.
	UMaterialExpressionScalarParameter* Desaturation = AddDesaturateExpression<UMaterialExpressionScalarParameter>(*Material);
	Desaturation->ParameterName = TEXT("Desaturation");
	Desaturation->DefaultValue = 1.0f;
	UMaterialExpressionScalarParameter* Shade = AddDesaturateExpression<UMaterialExpressionScalarParameter>(*Material);
	Shade->ParameterName = TEXT("Shade");
	Shade->DefaultValue = 1.0f;

	UMaterialExpressionTextureCoordinate* TexCoord = AddDesaturateExpression<UMaterialExpressionTextureCoordinate>(*Material);
	UMaterialExpressionVertexColor* Tint = AddDesaturateExpression<UMaterialExpressionVertexColor>(*Material);

	UMaterialExpressionCustom* Desaturate = AddDesaturateExpression<UMaterialExpressionCustom>(*Material);
	Desaturate->Description = TEXT("Item art desaturate");
	Desaturate->OutputType = CMOT_Float4;
	Desaturate->Code = DesaturateCode();
	const auto AddInput = [Desaturate](const TCHAR* Name, UMaterialExpression* Expression, int32 Output)
	{
		FCustomInput& Input = Desaturate->Inputs.AddDefaulted_GetRef();
		Input.InputName = FName(Name);
		Input.Input.Connect(Output, Expression);
	};
	AddInput(TEXT("Art"), Art, 0);
	AddInput(TEXT("Desaturation"), Desaturation, 0);
	AddInput(TEXT("Shade"), Shade, 0);
	AddInput(TEXT("UV"), TexCoord, 0);
	// The vertex colour's outputs: 0 is its RGB, 4 its alpha.
	AddInput(TEXT("TintColor"), Tint, 0);
	AddInput(TEXT("TintAlpha"), Tint, 4);

	UMaterialExpressionComponentMask* Rgb = AddDesaturateExpression<UMaterialExpressionComponentMask>(*Material);
	Rgb->R = true;
	Rgb->G = true;
	Rgb->B = true;
	Rgb->Input.Connect(0, Desaturate);
	UMaterialExpressionComponentMask* Alpha = AddDesaturateExpression<UMaterialExpressionComponentMask>(*Material);
	Alpha->A = true;
	Alpha->Input.Connect(0, Desaturate);

	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Rgb);
	Material->GetEditorOnlyData()->Opacity.Connect(0, Alpha);
	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}

	const FString Filename = FPackageName::LongPackageNameToFilename(DesaturatePackageName,
		FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	return UPackage::SavePackage(Package, Material, *Filename, Args) ? Material : nullptr;
}

int32 UAcItemDesaturateAssetGenCommandlet::Main(const FString& Params)
{
	(void)Params;
	if (!BuildItemDesaturateMaterial())
	{
		UE_LOG(LogAcItemDesaturateGen, Error, TEXT("Failed to build %s"), DesaturateAssetName);
		return 1;
	}
	UE_LOG(LogAcItemDesaturateGen, Display, TEXT("Generated %s at %s"), DesaturateAssetName, DesaturatePackageName);
	return 0;
}
