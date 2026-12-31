#include "AcPreviewFigureAssetGen.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcPreviewFigureGen, Log, All);

// The package the preview stage loads (AcCharacterPreviewStage.cpp's figure material path).
static const TCHAR* const GAcFigurePackageName = TEXT("/Game/Mattekar/UI/M_PreviewFigure");
static const TCHAR* const GAcFigureAssetName = TEXT("M_PreviewFigure");
static const TCHAR* const GAcFigureDefaultTexture = TEXT("/Engine/EngineResources/Black.Black");

template <typename ExpressionType>
static ExpressionType* AddFigureExpression(UMaterial& Material)
{
	ExpressionType* Expression = NewObject<ExpressionType>(&Material, NAME_None, RF_Transactional);
	Material.GetExpressionCollection().AddExpression(Expression);
	return Expression;
}

// The capture is scene colour over black (so already premultiplied by the figure's coverage) with that coverage
// inverted in alpha. Exposure scales it, a filmic curve (Narkowicz's ACES fit) rolls a pale skin's highlights off
// instead of clipping them, and the result is composited premultiplied: where nothing was drawn the page shows,
// and a particle's additive light still adds over the page. Whatever the view cuts off (a bust's shoulders, a
// close zoom) fades into the page over the edges, the bottom's most, rather than ending on a hard line.
static const TCHAR* FigureCode()
{
	return TEXT(
		"float4 Captured = Texture2DSample(Figure, FigureSampler, UV);\n"
		"float Coverage = saturate(1.0 - Captured.a);\n"
		"float3 Exposed = max(Captured.rgb * Exposure, 0.0) * 0.6;\n"
		"float3 Mapped = saturate((Exposed * (2.51 * Exposed + 0.03)) / (Exposed * (2.43 * Exposed + 0.59) + 0.14));\n"
		"float Fade = smoothstep(0.0, 0.06, UV.x) * smoothstep(0.0, 0.06, 1.0 - UV.x)\n"
		"    * smoothstep(0.0, 0.06, UV.y) * smoothstep(0.0, 0.22, 1.0 - UV.y);\n"
		"return float4(Mapped, Coverage) * Fade;");
}

static UMaterial* BuildPreviewFigureMaterial()
{
	UMaterial* Material = LoadObject<UMaterial>(
		nullptr, *(FString(GAcFigurePackageName) + TEXT(".") + GAcFigureAssetName));
	UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(GAcFigurePackageName);
	if (!Package)
	{
		return nullptr;
	}
	const bool bCreated = Material == nullptr;
	if (!Material)
	{
		Material = NewObject<UMaterial>(Package, GAcFigureAssetName, RF_Public | RF_Standalone | RF_Transactional);
	}
	if (!Material)
	{
		return nullptr;
	}

	Material->GetExpressionCollection().Empty();
	Material->MaterialDomain = MD_UI;
	// Premultiplied: Slate adds the emissive colour and keeps the page by one minus the opacity.
	Material->BlendMode = BLEND_AlphaComposite;
	Material->SetShadingModel(MSM_Unlit);

	UMaterialExpressionTextureObjectParameter* Figure = AddFigureExpression<UMaterialExpressionTextureObjectParameter>(*Material);
	Figure->ParameterName = TEXT("Figure");
	Figure->Texture = LoadObject<UTexture>(nullptr, GAcFigureDefaultTexture);
	// The stage sets it on its instance (AcCharacterPreview::FigureExposure); this default only shows in the editor.
	UMaterialExpressionScalarParameter* Exposure = AddFigureExpression<UMaterialExpressionScalarParameter>(*Material);
	Exposure->ParameterName = TEXT("Exposure");
	Exposure->DefaultValue = 1.0f;
	UMaterialExpressionTextureCoordinate* TexCoord = AddFigureExpression<UMaterialExpressionTextureCoordinate>(*Material);

	UMaterialExpressionCustom* Composite = AddFigureExpression<UMaterialExpressionCustom>(*Material);
	Composite->Description = TEXT("Character preview figure");
	Composite->OutputType = CMOT_Float4;
	Composite->Code = FigureCode();
	const auto AddInput = [Composite](const TCHAR* Name, UMaterialExpression* Expression, int32 Output)
	{
		FCustomInput& Input = Composite->Inputs.AddDefaulted_GetRef();
		Input.InputName = FName(Name);
		Input.Input.Connect(Output, Expression);
	};
	Composite->Inputs.Reset();
	AddInput(TEXT("Figure"), Figure, 0);
	AddInput(TEXT("Exposure"), Exposure, 0);
	AddInput(TEXT("UV"), TexCoord, 0);

	UMaterialExpressionComponentMask* Rgb = AddFigureExpression<UMaterialExpressionComponentMask>(*Material);
	Rgb->R = true;
	Rgb->G = true;
	Rgb->B = true;
	Rgb->Input.Connect(0, Composite);
	UMaterialExpressionComponentMask* Alpha = AddFigureExpression<UMaterialExpressionComponentMask>(*Material);
	Alpha->A = true;
	Alpha->Input.Connect(0, Composite);

	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Rgb);
	Material->GetEditorOnlyData()->Opacity.Connect(0, Alpha);
	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}

	const FString Filename = FPackageName::LongPackageNameToFilename(
		GAcFigurePackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	return UPackage::SavePackage(Package, Material, *Filename, Args) ? Material : nullptr;
}

int32 UAcPreviewFigureAssetGenCommandlet::Main(const FString& /*Params*/)
{
	if (!BuildPreviewFigureMaterial())
	{
		UE_LOG(LogAcPreviewFigureGen, Error, TEXT("Failed to build %s"), GAcFigureAssetName);
		return 1;
	}
	UE_LOG(LogAcPreviewFigureGen, Display, TEXT("Generated %s at %s"), GAcFigureAssetName, GAcFigurePackageName);
	return 0;
}
