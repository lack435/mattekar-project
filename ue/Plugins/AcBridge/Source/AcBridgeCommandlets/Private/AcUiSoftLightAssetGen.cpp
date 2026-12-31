#include "AcUiSoftLightAssetGen.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcUiSoftLightGen, Log, All);

// The package AcUiSoftLight loads (/Game/Mattekar/UI is always cooked in DefaultGame.ini).
static constexpr const TCHAR* SoftLightPackageName = TEXT("/Game/Mattekar/UI/M_UiSoftLight");
static constexpr const TCHAR* SoftLightAssetName = TEXT("M_UiSoftLight");

template <typename ExpressionType>
static ExpressionType* AddSoftLightExpression(UMaterial& Material)
{
	ExpressionType* Expression = NewObject<ExpressionType>(&Material, NAME_None, RF_Transactional);
	Material.GetExpressionCollection().AddExpression(Expression);
	return Expression;
}

// Drawn by AcUiSoftLight via FSlateDrawElement::MakeCustomVerts (ESlateShader::Custom, where UV0 and UV1 arrive
// directly from FSlateVertex::TexCoords[0..1] and TexCoords[2..3], and VertexColor passes straight through).
//   UV1.y < -500: Edge scrim mode; UV0.y = FromEdge (0 at dark edge, 1 at clear inner edge).
//   UV1.x >  500: Elliptical Halo (quintic SmootherStep); UV0 in [-1, 1], InnerRatio = saturate(UV1.x - 1000).
//   UV1.x < -500: PaintPool (quintic SmootherStep, BaseRadius = 1.0); Inner = (UV1.x + 1000, UV1.y).
//   UV1.y >  500: Tight-corner Paint (Inset <= 0, e.g. button glow, BaseRadius = 1.15, EaseOut 1.7); Inner = (UV1.x, UV1.y - 1000).
//   Otherwise:    Rounded-core Paint (Inset > 0, e.g. Around / Stage, BaseRadius = 2.0, quintic SmootherStep); Inner = UV1.
// Quintic SmootherStep (6u^5 - 15u^4 + 10u^3) has zero first AND second derivative at both ends, eliminating
// inner Mach bands and visible box edges on shades over bright or dark skies. A static screen-space triangular
// Interleaved Gradient Noise dither breaks 8-bit output banding without crawling or adding noise outside the falloff.
static const TCHAR* SoftLightCode()
{
	return TEXT(
		"float Whole = saturate(TintAlpha);\n"
		"float Alpha = 0.0;\n"
		"float Feather = 0.0;\n"
		"if (UV1.y < -500.0)\n"
		"{\n"
		"    float u = saturate(1.0 - UV0.y);\n"
		"    float s = u * u * u * (u * (u * 6.0 - 15.0) + 10.0);\n"
		"    Alpha = Whole * s;\n"
		"    Feather = u;\n"
		"}\n"
		"else if (UV1.x > 500.0)\n"
		"{\n"
		"    float InnerRatio = saturate(UV1.x - 1000.0);\n"
		"    float r = length(UV0);\n"
		"    float u = saturate((1.0 - r) / max(1.0 - InnerRatio, 0.001));\n"
		"    if (u > 0.0)\n"
		"    {\n"
		"        float f = u * u * u * (u * (u * 6.0 - 15.0) + 10.0);\n"
		"        Alpha = 1.0 - pow(max(1.0 - Whole, 0.0001), f);\n"
		"        Feather = u;\n"
		"    }\n"
		"}\n"
		"else\n"
		"{\n"
		"    bool bPool = UV1.x < -500.0;\n"
		"    bool bTight = !bPool && (UV1.y > 500.0);\n"
		"    float BaseRadius = bPool ? 1.0 : (bTight ? 1.15 : 2.0);\n"
		"    float2 Inner = float2(bPool ? (UV1.x + 1000.0) : UV1.x, bTight ? (UV1.y - 1000.0) : UV1.y);\n"
		"    float Offset = min(min(Inner.x, Inner.y), 0.0);\n"
		"    float2 Core = max(Inner, 0.0);\n"
		"    float2 Q = abs(UV0) - Core;\n"
		"    float Dist = length(max(Q, 0.0)) + min(max(Q.x, Q.y), 0.0);\n"
		"    float u = saturate(BaseRadius + Offset - Dist);\n"
		"    if (u > 0.0)\n"
		"    {\n"
		"        float f;\n"
		"        if (bTight)\n"
		"        {\n"
		"            const float Eps = 0.03;\n"
		"            float OmU = 1.0 - u;\n"
		"            float s = (sqrt(OmU * OmU + Eps * Eps) - Eps) / (sqrt(1.0 + Eps * Eps) - Eps);\n"
		"            f = 1.0 - pow(max(s, 0.0), 1.0 / 1.7);\n"
		"        }\n"
		"        else\n"
		"        {\n"
		"            f = u * u * u * (u * (u * 6.0 - 15.0) + 10.0);\n"
		"        }\n"
		"        Alpha = 1.0 - pow(max(1.0 - Whole, 0.0001), f);\n"
		"        Feather = u;\n"
		"    }\n"
		"}\n"
		"if (Alpha > 0.0 && Feather < 0.9999)\n"
		"{\n"
		"    float2 Px = floor(Parameters.SvPosition.xy);\n"
		"    float n1 = frac(52.9829189 * frac(dot(Px, float2(0.06711056, 0.00583715))));\n"
		"    float n2 = frac(52.9829189 * frac(dot(Px + float2(17.0, 31.0), float2(0.06711056, 0.00583715))));\n"
		"    float DitherScale = saturate(Alpha * (255.0 / 1.5));\n"
		"    float Dither = (n1 - n2) * (1.5 / 255.0) * DitherScale;\n"
		"    Alpha = saturate(Alpha + Dither);\n"
		"}\n"
		"return float4(TintColor, Alpha);");
}

static UMaterial* BuildSoftLightMaterial()
{
	UMaterial* Material = LoadObject<UMaterial>(
		nullptr, *(FString(SoftLightPackageName) + TEXT(".") + SoftLightAssetName));
	UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(SoftLightPackageName);
	if (!Package)
	{
		return nullptr;
	}
	const bool bCreated = Material == nullptr;
	if (!Material)
	{
		Material = NewObject<UMaterial>(Package, SoftLightAssetName, RF_Public | RF_Standalone | RF_Transactional);
	}
	if (!Material)
	{
		return nullptr;
	}

	Material->GetExpressionCollection().Empty();
	Material->MaterialDomain = MD_UI;
	Material->BlendMode = BLEND_Translucent;
	Material->SetShadingModel(MSM_Unlit);

	UMaterialExpressionTextureCoordinate* UV0 = AddSoftLightExpression<UMaterialExpressionTextureCoordinate>(*Material);
	UV0->CoordinateIndex = 0;
	UMaterialExpressionTextureCoordinate* UV1 = AddSoftLightExpression<UMaterialExpressionTextureCoordinate>(*Material);
	UV1->CoordinateIndex = 1;
	UMaterialExpressionVertexColor* Tint = AddSoftLightExpression<UMaterialExpressionVertexColor>(*Material);

	UMaterialExpressionCustom* SoftLight = AddSoftLightExpression<UMaterialExpressionCustom>(*Material);
	SoftLight->Description = TEXT("Continuous dithered UI soft light and scrim");
	SoftLight->OutputType = CMOT_Float4;
	SoftLight->Code = SoftLightCode();
	const auto AddInput = [SoftLight](const TCHAR* Name, UMaterialExpression* Expression, int32 Output)
	{
		FCustomInput& Input = SoftLight->Inputs.AddDefaulted_GetRef();
		Input.InputName = FName(Name);
		Input.Input.Connect(Output, Expression);
	};
	SoftLight->Inputs.Reset();
	AddInput(TEXT("UV0"), UV0, 0);
	AddInput(TEXT("UV1"), UV1, 0);
	AddInput(TEXT("TintColor"), Tint, 0);
	AddInput(TEXT("TintAlpha"), Tint, 4);

	UMaterialExpressionComponentMask* Rgb = AddSoftLightExpression<UMaterialExpressionComponentMask>(*Material);
	Rgb->R = true;
	Rgb->G = true;
	Rgb->B = true;
	Rgb->Input.Connect(0, SoftLight);
	UMaterialExpressionComponentMask* Alpha = AddSoftLightExpression<UMaterialExpressionComponentMask>(*Material);
	Alpha->A = true;
	Alpha->Input.Connect(0, SoftLight);

	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Rgb);
	Material->GetEditorOnlyData()->Opacity.Connect(0, Alpha);
	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}

	const FString Filename = FPackageName::LongPackageNameToFilename(
		SoftLightPackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	return UPackage::SavePackage(Package, Material, *Filename, Args) ? Material : nullptr;
}

int32 UAcUiSoftLightAssetGenCommandlet::Main(const FString& /*Params*/)
{
	if (!BuildSoftLightMaterial())
	{
		UE_LOG(LogAcUiSoftLightGen, Error, TEXT("Failed to build %s"), SoftLightAssetName);
		return 1;
	}
	UE_LOG(LogAcUiSoftLightGen, Display, TEXT("Generated %s at %s"), SoftLightAssetName, SoftLightPackageName);
	return 0;
}
