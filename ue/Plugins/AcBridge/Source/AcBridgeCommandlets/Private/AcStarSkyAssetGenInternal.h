#pragma once

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture.h"
#include "Logging/LogMacros.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionViewProperty.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DECLARE_LOG_CATEGORY_EXTERN(LogAcStarSkyGen, Log, All);

namespace AcStarSkyAssetGenInternal
{
	inline constexpr const TCHAR* SkyPackageRoot = TEXT("/Game/Mattekar/Rendition/Sky/");
	inline constexpr const TCHAR* BlackTexture = TEXT("/Engine/EngineResources/Black.Black");

	template <typename ExpressionType>
	ExpressionType* AddSkyExpression(UMaterial& Material)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Material, NAME_None, RF_Transactional);
		Material.GetExpressionCollection().AddExpression(Expression);
		return Expression;
	}

	/** One generated sky material under construction: the empty graph plus helpers for its nodes. */
	struct FAcSkyMaterialGraph
	{
		UMaterial& Material;

		UMaterialExpressionScalarParameter* Scalar(const TCHAR* Name, float Default) const
		{
			UMaterialExpressionScalarParameter* Parameter =
				AddSkyExpression<UMaterialExpressionScalarParameter>(Material);
			Parameter->ParameterName = Name;
			Parameter->DefaultValue = Default;
			return Parameter;
		}
		UMaterialExpressionVectorParameter* Vector(const TCHAR* Name, const FLinearColor& Default) const
		{
			UMaterialExpressionVectorParameter* Parameter =
				AddSkyExpression<UMaterialExpressionVectorParameter>(Material);
			Parameter->ParameterName = Name;
			Parameter->DefaultValue = Default;
			return Parameter;
		}
		UMaterialExpressionTextureObjectParameter* Texture(const TCHAR* Name) const
		{
			UMaterialExpressionTextureObjectParameter* Parameter =
				AddSkyExpression<UMaterialExpressionTextureObjectParameter>(Material);
			Parameter->ParameterName = Name;
			Parameter->Texture = LoadObject<UTexture>(nullptr, BlackTexture);
			Parameter->SamplerType = SAMPLERTYPE_Color;
			return Parameter;
		}
		UMaterialExpressionTextureCoordinate* TexCoord(int32 Index) const
		{
			UMaterialExpressionTextureCoordinate* Coordinate =
				AddSkyExpression<UMaterialExpressionTextureCoordinate>(Material);
			Coordinate->CoordinateIndex = Index;
			return Coordinate;
		}
		/** A view-space axis expressed in world space (x = screen right, y = screen up). */
		UMaterialExpressionTransform* ViewAxis(const FLinearColor& Axis) const
		{
			UMaterialExpressionConstant3Vector* Constant =
				AddSkyExpression<UMaterialExpressionConstant3Vector>(Material);
			Constant->Constant = Axis;
			UMaterialExpressionTransform* Transform = AddSkyExpression<UMaterialExpressionTransform>(Material);
			Transform->TransformSourceType = TRANSFORMSOURCE_View;
			Transform->TransformType = TRANSFORM_World;
			Transform->Input.Connect(0, Constant);
			return Transform;
		}
		UMaterialExpressionViewProperty* View(EMaterialExposedViewProperty Property) const
		{
			UMaterialExpressionViewProperty* Expression =
				AddSkyExpression<UMaterialExpressionViewProperty>(Material);
			Expression->Property = Property;
			return Expression;
		}
		UMaterialExpressionCustom* Custom(const TCHAR* Description, ECustomMaterialOutputType Output, const TCHAR* Code,
			std::initializer_list<TPair<const TCHAR*, UMaterialExpression*>> Inputs) const
		{
			UMaterialExpressionCustom* Node = AddSkyExpression<UMaterialExpressionCustom>(Material);
			Node->Description = Description;
			Node->OutputType = Output;
			Node->Code = Code;
			Node->Inputs.Reset();
			for (const TPair<const TCHAR*, UMaterialExpression*>& Input : Inputs)
			{
				FCustomInput& Pin = Node->Inputs.AddDefaulted_GetRef();
				Pin.InputName = FName(Input.Key);
				Pin.Input.Connect(0, Input.Value);
			}
			return Node;
		}
	};

	/** Create or reset an unlit translucent sky parent, let Build wire its graph, and save it. Every sky
	 *  parent shares the moon parents' translucency fog path (#1468/#1470): for additive blending the
	 *  fog and cloud terms only attenuate, so low layers dim through the atmosphere and clouds cover them;
	 *  a fully opaque translucent surface takes the fog like any other surface. TranslucencyPass is
	 *  explicit: MTP_AfterDOF (the engine default) keeps a sky layer sharp under the gameplay depth of
	 *  field (AcDepthOfField::ApplySkyTranslucency), MTP_BeforeDOF blurs a layer with the far ground. */
	template <typename BuildType>
	bool BuildSkyMaterial(const TCHAR* AssetName, EBlendMode BlendMode, EMaterialTranslucencyPass TranslucencyPass,
		BuildType&& Build)
	{
		const FString PackageName = FString(SkyPackageRoot) + AssetName;
		UMaterial* Material = LoadObject<UMaterial>(nullptr, *(PackageName + TEXT(".") + AssetName));
		UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(*PackageName);
		if (!Package)
		{
			return false;
		}
		const bool bCreated = Material == nullptr;
		if (!Material)
		{
			Material = NewObject<UMaterial>(Package, AssetName, RF_Public | RF_Standalone | RF_Transactional);
		}
		if (!Material)
		{
			return false;
		}
		Material->GetExpressionCollection().Empty();
		Material->MaterialDomain = MD_Surface;
		Material->BlendMode = BlendMode;
		Material->SetShadingModel(MSM_Unlit);
		Material->TwoSided = true;
		Material->bUseTranslucencyVertexFog = true;
		Material->bApplyCloudFogging = true;
		Material->bComputeFogPerPixel = true;
		Material->TranslucencyPass = TranslucencyPass;
		Build(FAcSkyMaterialGraph{ *Material });
		Material->PostEditChange();
		Material->MarkPackageDirty();
		if (bCreated)
		{
			FAssetRegistryModule::AssetCreated(Material);
		}
		const FString Filename = FPackageName::LongPackageNameToFilename(
			PackageName, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		const bool bSaved = UPackage::SavePackage(Package, Material, *Filename, Args);
		UE_LOG(LogAcStarSkyGen, Display, TEXT("%s %s"), bSaved ? TEXT("Generated") : TEXT("FAILED"), *PackageName);
		return bSaved;
	}

	bool BuildLightningBoltMaterial();
	bool BuildRainCurtainMaterial();
	bool BuildRainbowMaterial();
	bool BuildGroundWindWispMaterial();
}
