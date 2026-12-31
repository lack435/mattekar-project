#include "AcPreviewHighlightAssetGen.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionFresnel.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcPreviewHighlightGen, Log, All);

// The package the preview stage loads (AcCharacterPreviewStageFigure.cpp's highlight material path).
static const TCHAR* const GAcHighlightPackageName = TEXT("/Game/Mattekar/UI/M_PreviewHighlight");
static const TCHAR* const GAcHighlightAssetName = TEXT("M_PreviewHighlight");

template <typename ExpressionType>
static ExpressionType* AddHighlightExpression(UMaterial& Material)
{
	ExpressionType* Expression = NewObject<ExpressionType>(&Material, NAME_None, RF_Transactional);
	Material.GetExpressionCollection().AddExpression(Expression);
	return Expression;
}

static UMaterial* BuildPreviewHighlightMaterial()
{
	UMaterial* Material = LoadObject<UMaterial>(
		nullptr, *(FString(GAcHighlightPackageName) + TEXT(".") + GAcHighlightAssetName));
	UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(GAcHighlightPackageName);
	if (!Package)
	{
		return nullptr;
	}
	const bool bCreated = Material == nullptr;
	if (!Material)
	{
		Material = NewObject<UMaterial>(Package, GAcHighlightAssetName, RF_Public | RF_Standalone | RF_Transactional);
	}
	if (!Material)
	{
		return nullptr;
	}

	Material->GetExpressionCollection().Empty();
	Material->MaterialDomain = MD_Surface;
	// Light added over the figure: the part keeps its own colours and reads brighter.
	Material->BlendMode = BLEND_Additive;
	Material->SetShadingModel(MSM_Unlit);
	// The posed copy of the figure is a skinned mesh; an armour piece's overlay a static one.
	Material->bUsedWithSkeletalMesh = true;
	// A remastered garment's cloth is drawn from both sides, whichever way its faces are wound.
	Material->TwoSided = true;
	Material->bUsedWithStaticLighting = false;

	// The stage sets Intensity on its instance (0 dark, 1 a selection's flash at its brightest).
	UMaterialExpressionScalarParameter* Intensity = AddHighlightExpression<UMaterialExpressionScalarParameter>(*Material);
	Intensity->ParameterName = TEXT("Intensity");
	Intensity->DefaultValue = 1.0f;
	UMaterialExpressionVectorParameter* Color = AddHighlightExpression<UMaterialExpressionVectorParameter>(*Material);
	Color->ParameterName = TEXT("Color");
	// Warm parchment light, the UI's accent rather than a game-world colour.
	Color->DefaultValue = FLinearColor(0.55f, 0.42f, 0.22f, 1.0f);

	// An even wash over the part with a stronger rim at its silhouette, so a lit arm reads against the body behind.
	UMaterialExpressionFresnel* Rim = AddHighlightExpression<UMaterialExpressionFresnel>(*Material);
	Rim->Exponent = 2.5f;
	Rim->BaseReflectFraction = 0.0f;
	UMaterialExpressionConstant* RimWeight = AddHighlightExpression<UMaterialExpressionConstant>(*Material);
	RimWeight->R = 0.9f;
	UMaterialExpressionMultiply* WeightedRim = AddHighlightExpression<UMaterialExpressionMultiply>(*Material);
	WeightedRim->A.Connect(0, Rim);
	WeightedRim->B.Connect(0, RimWeight);
	UMaterialExpressionConstant* Wash = AddHighlightExpression<UMaterialExpressionConstant>(*Material);
	Wash->R = 0.35f;
	UMaterialExpressionAdd* Shape = AddHighlightExpression<UMaterialExpressionAdd>(*Material);
	Shape->A.Connect(0, Wash);
	Shape->B.Connect(0, WeightedRim);
	UMaterialExpressionMultiply* Tinted = AddHighlightExpression<UMaterialExpressionMultiply>(*Material);
	Tinted->A.Connect(0, Color);
	Tinted->B.Connect(0, Shape);
	UMaterialExpressionMultiply* Emissive = AddHighlightExpression<UMaterialExpressionMultiply>(*Material);
	Emissive->A.Connect(0, Tinted);
	Emissive->B.Connect(0, Intensity);

	// A hair (a quarter centimetre) out along the normal: in front of the surface it lights, never level with it.
	UMaterialExpressionVertexNormalWS* Normal = AddHighlightExpression<UMaterialExpressionVertexNormalWS>(*Material);
	UMaterialExpressionConstant* Lift = AddHighlightExpression<UMaterialExpressionConstant>(*Material);
	Lift->R = 0.25f;
	UMaterialExpressionMultiply* Offset = AddHighlightExpression<UMaterialExpressionMultiply>(*Material);
	Offset->A.Connect(0, Normal);
	Offset->B.Connect(0, Lift);

	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Emissive);
	Material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, Offset);
	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}

	const FString Filename = FPackageName::LongPackageNameToFilename(
		GAcHighlightPackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	return UPackage::SavePackage(Package, Material, *Filename, Args) ? Material : nullptr;
}

int32 UAcPreviewHighlightAssetGenCommandlet::Main(const FString& /*Params*/)
{
	if (!BuildPreviewHighlightMaterial())
	{
		UE_LOG(LogAcPreviewHighlightGen, Error, TEXT("Failed to build %s"), GAcHighlightAssetName);
		return 1;
	}
	UE_LOG(LogAcPreviewHighlightGen, Display, TEXT("Generated %s at %s"), GAcHighlightAssetName, GAcHighlightPackageName);
	return 0;
}
