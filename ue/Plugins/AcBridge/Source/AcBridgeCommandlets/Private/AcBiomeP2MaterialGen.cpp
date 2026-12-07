#include "AcBiomeP2MaterialGen.h"

#include "AcBiomeP2AssetGenShared.h"
#include "AcPrecisionFieldGraph.h"
#include "AcSurfaceMaterialGeneratorLibrary.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionIf.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionPerInstanceRandom.h"
#include "Materials/MaterialExpressionPower.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionShadingModel.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace AcBiomeP2AssetGenPrivate
{
	constexpr const TCHAR* BiomeMotionFunctionPath =
		TEXT("/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion.MF_AcBiomeMotion");

	static bool ConnectGrassShading(UMaterial* Material, UMaterialExpression* ShortGrass)
	{
		// Thin grass needs Lumen's foliage interpolation/history handling. The
		// shared parent also renders stones and mushrooms: retain Default Lit there.
		auto* Foliage = Cast<UMaterialExpressionShadingModel>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionShadingModel::StaticClass(), 800, 520));
		auto* Opaque = Cast<UMaterialExpressionShadingModel>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionShadingModel::StaticClass(), 800, 640));
		auto* Select = Cast<UMaterialExpressionIf>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionIf::StaticClass(), 1020, 520));
		if (!Foliage || !Opaque || !Select) { return false; }
		Foliage->ShadingModel = MSM_TwoSidedFoliage;
		Opaque->ShadingModel = MSM_DefaultLit;
		Select->A.Expression = ShortGrass;
		Select->ConstB = 0.5f;
		Select->AGreaterThanB.Expression = Foliage;
		Select->AEqualsB.Expression = Opaque;
		Select->ALessThanB.Expression = Opaque;
		// SetShadingModel constructs a single-model bitfield and cannot accept
		// FromMaterialExpression. Use the editor property path, then recompile below.
		auto* ModelProperty = FindFProperty<FByteProperty>(UMaterial::StaticClass(), TEXT("ShadingModel"));
		if (!ModelProperty) { return false; }
		ModelProperty->SetPropertyValue_InContainer(Material, MSM_FromMaterialExpression);
		return UMaterialEditingLibrary::ConnectMaterialProperty(Select, FString(), MP_ShadingModel);
	}

	static bool ConnectGrassSurface(UMaterial& Material, UMaterialExpressionVertexColor& VertexColor)
	{
		UMaterialExpression* ExistingColor = UMaterialEditingLibrary::GetMaterialPropertyInputNode(&Material, MP_BaseColor);
		UMaterialExpression* ExistingNormal = UMaterialEditingLibrary::GetMaterialPropertyInputNode(&Material, MP_Normal);
		const FString ColorPin = UMaterialEditingLibrary::GetMaterialPropertyInputNodeOutputName(&Material, MP_BaseColor);
		const FString NormalPin = UMaterialEditingLibrary::GetMaterialPropertyInputNodeOutputName(&Material, MP_Normal);
		UMaterialExpressionCustom* Surface = Cast<UMaterialExpressionCustom>(
			UMaterialEditingLibrary::CreateMaterialExpression(&Material, UMaterialExpressionCustom::StaticClass()));
		UMaterialExpressionTextureCoordinate* Coordinates = Cast<UMaterialExpressionTextureCoordinate>(
			UMaterialEditingLibrary::CreateMaterialExpression(&Material, UMaterialExpressionTextureCoordinate::StaticClass()));
		UMaterialExpressionScalarParameter* Grass = Cast<UMaterialExpressionScalarParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(&Material, UMaterialExpressionScalarParameter::StaticClass()));
		if (!ExistingColor || !ExistingNormal || !Surface || !Coordinates || !Grass)
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("grass surface is missing a color, normal or selector node"));
			return false;
		}
		Grass->ParameterName = TEXT("BiomeGrassSurface");
		Grass->DefaultValue = 0.0f;
		Grass->bUseCustomPrimitiveData = true;
		Grass->PrimitiveDataIndex = 0;
		Surface->Description = TEXT("Grass pigment, root shading and filtered lengthwise fibers");
		Surface->OutputType = CMOT_Float3;
		Surface->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcBiomeGrassSurface.ush"));
		Surface->Code = TEXT("return AcBiomeGrassSurface(ExistingColor, ExistingNormal, UV, Tip, Grass, BladeNormal);");
		for (const TCHAR* Name : {TEXT("ExistingColor"), TEXT("ExistingNormal"), TEXT("UV"), TEXT("Tip"), TEXT("Grass")})
		{
			Surface->Inputs.AddDefaulted_GetRef().InputName = Name;
		}
		FCustomOutput& NormalOutput = Surface->AdditionalOutputs.AddDefaulted_GetRef();
		NormalOutput.OutputName = TEXT("BladeNormal");
		NormalOutput.OutputType = CMOT_Float3;
		Surface->RebuildOutputs();
		return UMaterialEditingLibrary::ConnectMaterialExpressions(ExistingColor, ColorPin, Surface, TEXT("ExistingColor")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(ExistingNormal, NormalPin, Surface, TEXT("ExistingNormal")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Coordinates, FString(), Surface, TEXT("UV")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(&VertexColor, TEXT("A"), Surface, TEXT("Tip")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Grass, FString(), Surface, TEXT("Grass")) &&
			UMaterialEditingLibrary::ConnectMaterialProperty(Surface, FString(), MP_BaseColor) &&
			UMaterialEditingLibrary::ConnectMaterialProperty(Surface, TEXT("BladeNormal"), MP_Normal);
	}

	UMaterial* BuildMaterial()
	{
		UMaterialFunctionInterface* MotionFunction = LoadObject<UMaterialFunctionInterface>(
			nullptr, BiomeMotionFunctionPath);
		UMaterialParameterCollection* WorldCollection = LoadObject<UMaterialParameterCollection>(
			nullptr, TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWorld.MPC_AcWorld"));
		if (!MotionFunction || !WorldCollection)
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("missing shared biome motion/world material dependency"));
			return nullptr;
		}
		const FString PackageName = FString(AssetRoot) + TEXT("/M_BiomeFoliage");
		UMaterial* Material = LoadObject<UMaterial>(
			nullptr, *(PackageName + TEXT(".M_BiomeFoliage")));
		UPackage* Package = Material ? Material->GetPackage() : CreatePackage(*PackageName);
		if (Package == nullptr) { return nullptr; }
		const bool bCreated = Material == nullptr;
		if (Material == nullptr)
		{
			Material = NewObject<UMaterial>(
				Package, TEXT("M_BiomeFoliage"), RF_Public | RF_Standalone | RF_Transactional);
		}
		if (Material == nullptr) { return nullptr; }
		UAcSurfaceMaterialGeneratorLibrary::ClearExpressions(*Material);
		UMaterialExpressionVertexColor* Color = Cast<UMaterialExpressionVertexColor>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionVertexColor::StaticClass(), -520, 0));
		UMaterialExpressionPerInstanceRandom* Variation =
			Cast<UMaterialExpressionPerInstanceRandom>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionPerInstanceRandom::StaticClass(), -520, 180));
		UMaterialExpressionConstant* ShadeLow = Cast<UMaterialExpressionConstant>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant::StaticClass(), -520, 260));
		UMaterialExpressionConstant* ShadeHigh = Cast<UMaterialExpressionConstant>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant::StaticClass(), -520, 340));
		UMaterialExpressionLinearInterpolate* Shade =
			Cast<UMaterialExpressionLinearInterpolate>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionLinearInterpolate::StaticClass(), -300, 220));
		UMaterialExpressionMultiply* CalibratedColor = Cast<UMaterialExpressionMultiply>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionMultiply::StaticClass(), -80, 20));
		UMaterialExpressionConstant* Roughness = Cast<UMaterialExpressionConstant>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant::StaticClass(), -80, 160));
		UMaterialExpressionConstant* Specular = Cast<UMaterialExpressionConstant>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant::StaticClass(), -80, 240));
		if (Color == nullptr || Variation == nullptr || ShadeLow == nullptr ||
			ShadeHigh == nullptr || Shade == nullptr || CalibratedColor == nullptr ||
			Roughness == nullptr || Specular == nullptr)
		{
			return nullptr;
		}
		ShadeLow->R = 0.45f;
		ShadeHigh->R = 0.72f;
		Shade->A.Expression = ShadeLow;
		Shade->B.Expression = ShadeHigh;
		Shade->Alpha.Expression = Variation;
		CalibratedColor->A.Expression = Color;
		CalibratedColor->B.Expression = Shade;
		Roughness->R = 0.94f;
		Specular->R = 0.12f;
		if (!UMaterialEditingLibrary::ConnectMaterialProperty(
				CalibratedColor, FString(), MP_BaseColor) ||
			!UMaterialEditingLibrary::ConnectMaterialProperty(
				Roughness, FString(), MP_Roughness) ||
			!UMaterialEditingLibrary::ConnectMaterialProperty(
				Specular, FString(), MP_Specular))
		{
			return nullptr;
		}
		// The stable placement value is already carried in HISM custom float 2. Only
		// short grass opts into this chromatic branch; the accepted forest/desert kit
		// retains its prior material calibration.
		UMaterialExpressionPerInstanceCustomData* StableVariation =
			Cast<UMaterialExpressionPerInstanceCustomData>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionPerInstanceCustomData::StaticClass(), -700, 520));
		UMaterialExpressionConstant3Vector* CoolTint = Cast<UMaterialExpressionConstant3Vector>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant3Vector::StaticClass(), -520, 440));
		UMaterialExpressionConstant3Vector* WarmTint = Cast<UMaterialExpressionConstant3Vector>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant3Vector::StaticClass(), -520, 520));
		UMaterialExpressionLinearInterpolate* Tint = Cast<UMaterialExpressionLinearInterpolate>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionLinearInterpolate::StaticClass(), -300, 460));
		UMaterialExpressionLinearInterpolate* GrassShade = Cast<UMaterialExpressionLinearInterpolate>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionLinearInterpolate::StaticClass(), -300, 620));
		UMaterialExpressionMultiply* TintedColor = Cast<UMaterialExpressionMultiply>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionMultiply::StaticClass(), -80, 460));
		UMaterialExpressionMultiply* GrassColor = Cast<UMaterialExpressionMultiply>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionMultiply::StaticClass(), 140, 460));
		UMaterialExpressionScalarParameter* GrassVariation =
			Cast<UMaterialExpressionScalarParameter>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionScalarParameter::StaticClass(), 140, 620));
		UMaterialExpressionLinearInterpolate* FinalColor = Cast<UMaterialExpressionLinearInterpolate>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionLinearInterpolate::StaticClass(), 360, 80));
		UMaterialExpressionVectorParameter* BiomeColorTint =
			Cast<UMaterialExpressionVectorParameter>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionVectorParameter::StaticClass(), 500, 20));
		UMaterialExpressionMultiply* SpeciesColor = Cast<UMaterialExpressionMultiply>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionMultiply::StaticClass(), 640, 80));
		UMaterialExpressionVertexNormalWS* DustingNormal = Cast<UMaterialExpressionVertexNormalWS>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionVertexNormalWS::StaticClass(), 360, 300));
		UMaterialExpressionScalarParameter* DustingStrength =
			Cast<UMaterialExpressionScalarParameter>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionScalarParameter::StaticClass(), 360, 380));
		UMaterialExpressionCustom* DustingMask = Cast<UMaterialExpressionCustom>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionCustom::StaticClass(), 580, 300));
		UMaterialExpressionConstant3Vector* DustingTint = Cast<UMaterialExpressionConstant3Vector>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant3Vector::StaticClass(), 580, 160));
		UMaterialExpressionLinearInterpolate* DustedColor = Cast<UMaterialExpressionLinearInterpolate>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionLinearInterpolate::StaticClass(), 800, 80));
		UMaterialExpressionMaterialFunctionCall* Motion =
			Cast<UMaterialExpressionMaterialFunctionCall>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionMaterialFunctionCall::StaticClass(), 360, 760));
		UMaterialExpressionScalarParameter* MotionStrength =
			Cast<UMaterialExpressionScalarParameter>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionScalarParameter::StaticClass(), 140, 760));
		UMaterialExpressionScalarParameter* MotionArchetype =
			Cast<UMaterialExpressionScalarParameter>(
				UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionScalarParameter::StaticClass(), 140, 840));
		UMaterialExpressionConstant* CalmBreeze = Cast<UMaterialExpressionConstant>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant::StaticClass(), 140, 920));
		UMaterialExpressionScalarParameter* Rooted = Cast<UMaterialExpressionScalarParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionScalarParameter::StaticClass(), 140, 1000));
		UMaterialExpressionScalarParameter* RootHeight = Cast<UMaterialExpressionScalarParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionScalarParameter::StaticClass(), 140, 1080));
		UMaterialExpressionScalarParameter* MaximumOffset = Cast<UMaterialExpressionScalarParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionScalarParameter::StaticClass(), 140, 1160));
		if (!StableVariation || !CoolTint || !WarmTint || !Tint || !GrassShade ||
			!TintedColor || !GrassColor || !GrassVariation || !FinalColor ||
			!BiomeColorTint || !SpeciesColor || !DustingNormal ||
			!DustingStrength || !DustingMask || !DustingTint || !DustedColor || !Motion ||
			!MotionStrength || !MotionArchetype || !CalmBreeze || !Rooted || !RootHeight || !MaximumOffset ||
			!Motion->SetMaterialFunction(MotionFunction))
		{
			return nullptr;
		}
		StableVariation->DataIndex = 2;
		StableVariation->ConstDefaultValue = 0.5f;
		CoolTint->Constant = FLinearColor(0.70f, 0.98f, 0.82f, 1.0f);
		WarmTint->Constant = FLinearColor(1.30f, 1.04f, 0.72f, 1.0f);
		Tint->A.Expression = CoolTint;
		Tint->B.Expression = WarmTint;
		Tint->Alpha.Expression = StableVariation;
		GrassShade->A.Expression = ShadeLow;
		GrassShade->B.Expression = ShadeHigh;
		GrassShade->Alpha.Expression = StableVariation;
		TintedColor->A.Expression = Color;
		TintedColor->B.Expression = Tint;
		// World-anchored health patches soften the tuft-by-tuft color checkerboard.
		// Recover absolute coordinates so walking/rebasing cannot move the patches.
		UMaterialExpressionWorldPosition* Position = Cast<UMaterialExpressionWorldPosition>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionWorldPosition::StaticClass(), -700, 1100));
		UMaterialExpressionCollectionParameter* Origin = Cast<UMaterialExpressionCollectionParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionCollectionParameter::StaticClass(), -700, 1220));
		UMaterialExpressionCustom* HealthColor = Cast<UMaterialExpressionCustom>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionCustom::StaticClass(), -80, 1100));
		if (!Position || !Origin || !HealthColor) { return nullptr; }
		Position->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
		Origin->Collection = WorldCollection;
		Origin->ParameterName = TEXT("WorldOriginCm");
		Origin->ParameterId = WorldCollection->GetParameterId(Origin->ParameterName);
		HealthColor->OutputType = CMOT_Float3;
		HealthColor->Description = TEXT("Soft lush-to-dry grass patches in absolute world space");
		HealthColor->Inputs.Reset();
		for (const TCHAR* Name : { TEXT("Position"), TEXT("Origin"), TEXT("BladeColor"), TEXT("TintedColor") })
		{
			FCustomInput& Input = HealthColor->Inputs.AddDefaulted_GetRef();
			Input.InputName = Name;
		}
		HealthColor->IncludeFilePaths.AddUnique(AcPrecisionField::IncludePath);
		HealthColor->Code = TEXT(R"(
// The lattice is taken from the exact large-world position (#3975).
FWSVector2 AbsoluteXY = WSSwizzle(WSAdd(LWCPosition, WSPromote(Origin.xyz)), 0, 1);
float Patch = 0.78 * AcWorldValueNoise2(AbsoluteXY, 1800.0, 11.0)
            + 0.22 * AcWorldValueNoise2(AbsoluteXY, 550.0, float2(41.7, 19.3), 11.0);
float Lush = 1.0 - smoothstep(0.22, 0.50, Patch);
float Dry = smoothstep(0.52, 0.76, Patch);
float3 Green = lerp(TintedColor, BladeColor * float3(0.70, 1.03, 0.78), Lush * 0.7);
float Brightness = dot(BladeColor, float3(0.2126, 0.7152, 0.0722));
float3 Straw = Brightness * float3(1.35, 0.87, 0.42);
return lerp(Green, Straw, Dry * 0.95);
)");
		if (!UMaterialEditingLibrary::ConnectMaterialExpressions(Position, FString(), HealthColor, TEXT("Position")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(Origin, FString(), HealthColor, TEXT("Origin")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(Color, FString(), HealthColor, TEXT("BladeColor")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(TintedColor, FString(), HealthColor, TEXT("TintedColor")))
		{
			return nullptr;
		}
		GrassColor->A.Expression = HealthColor;
		GrassColor->B.Expression = GrassShade;
		GrassVariation->ParameterName = TEXT("BiomeShortGrass");
		GrassVariation->DefaultValue = 0.0f;
		FinalColor->A.Expression = CalibratedColor;
		FinalColor->B.Expression = GrassColor;
		FinalColor->Alpha.Expression = GrassVariation;
		BiomeColorTint->ParameterName = TEXT("BiomeColorTint");
		BiomeColorTint->DefaultValue = FLinearColor::White;
		SpeciesColor->A.Expression = FinalColor;
		SpeciesColor->B.Expression = BiomeColorTint;
		DustingStrength->ParameterName = TEXT("BiomeSnowDusting");
		DustingStrength->DefaultValue = 0.0f;
		DustingTint->Constant = FLinearColor(0.82f, 0.86f, 0.92f, 1.0f);
		DustingMask->OutputType = CMOT_Float1;
		DustingMask->Description = TEXT("Restrained upward-facing tundra snow dusting");
		DustingMask->Inputs.Reset();
		for (const TCHAR* Name : { TEXT("Normal"), TEXT("Amount"), TEXT("Position"), TEXT("Origin") })
		{
			FCustomInput& Input = DustingMask->Inputs.AddDefaulted_GetRef();
			Input.InputName = Name;
		}
		DustingMask->Code = TEXT(R"(
float2 P = Position.xy + Origin.xy;
float Breakup = 0.50
    + 0.25 * sin(P.x * 0.026 + 2.3 * sin(P.y * 0.017))
    + 0.25 * sin(P.y * 0.041 - P.x * 0.013);
float Coverage = smoothstep(0.30, 0.72, Breakup);
float Facing = smoothstep(0.22, 0.78, Normal.z);
return saturate(Amount) * Facing * lerp(0.30, 1.0, Coverage);
)");
		if (!UMaterialEditingLibrary::ConnectMaterialExpressions(
				DustingNormal, FString(), DustingMask, TEXT("Normal")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				DustingStrength, FString(), DustingMask, TEXT("Amount")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				Position, FString(), DustingMask, TEXT("Position")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				Origin, FString(), DustingMask, TEXT("Origin")))
		{
			return nullptr;
		}
		// ADR 0049 ground-cover tint: HISM custom float 3 (the foliage extension of ACBD-HISM)
		// shades the species color by 2^tint before snow dusting, so snow stays white. Absent
		// data reads the default 0, an exact 1x.
		auto* FieldTint = Cast<UMaterialExpressionPerInstanceCustomData>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionPerInstanceCustomData::StaticClass(), -300, 1400));
		auto* TintBase = Cast<UMaterialExpressionConstant>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionConstant::StaticClass(), -300, 1480));
		auto* TintFactor = Cast<UMaterialExpressionPower>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionPower::StaticClass(), -80, 1420));
		auto* FieldShaded = Cast<UMaterialExpressionMultiply>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				Material, UMaterialExpressionMultiply::StaticClass(), 120, 1300));
		if (!FieldTint || !TintBase || !TintFactor || !FieldShaded) { return nullptr; }
		FieldTint->DataIndex = 3;
		FieldTint->ConstDefaultValue = 0.0f;
		TintBase->R = 2.0f;
		TintFactor->Base.Expression = TintBase;
		TintFactor->Exponent.Expression = FieldTint;
		FieldShaded->A.Expression = SpeciesColor;
		FieldShaded->B.Expression = TintFactor;
		DustedColor->A.Expression = FieldShaded;
		DustedColor->B.Expression = DustingTint;
		DustedColor->Alpha.Expression = DustingMask;
		MotionStrength->ParameterName = TEXT("BiomeMotionStrength");
		MotionStrength->DefaultValue = 0.0f;
		MotionArchetype->ParameterName = TEXT("BiomeMotionArchetype");
		MotionArchetype->DefaultValue = 0.25f;
		CalmBreeze->R = 0.35f;
		Rooted->ParameterName = TEXT("BiomeRooted");
		Rooted->DefaultValue = 0.0f;
		RootHeight->ParameterName = TEXT("BiomeRootHeightCm");
		RootHeight->DefaultValue = 40.0f;
		MaximumOffset->ParameterName = TEXT("BiomeMaximumOffsetCm");
		MaximumOffset->DefaultValue = 0.0f;
		if (!UMaterialEditingLibrary::ConnectMaterialProperty(
				DustedColor, FString(), MP_BaseColor) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				MotionStrength, FString(), Motion, TEXT("MotionStrength")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				MotionArchetype, FString(), Motion, TEXT("Archetype")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				CalmBreeze, FString(), Motion, TEXT("CalmBreeze")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				Rooted, FString(), Motion, TEXT("Rooted")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				RootHeight, FString(), Motion, TEXT("RootHeightCm")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(
				MaximumOffset, FString(), Motion, TEXT("MaximumOffsetCm")) ||
			!UMaterialEditingLibrary::ConnectMaterialProperty(
				Motion, FString(), MP_WorldPositionOffset))
		{
			return nullptr;
		}
		Material->TwoSided = true;
		if (!ConnectGrassShading(Material, GrassVariation)) { return nullptr; }
		Material->bUsedWithInstancedStaticMeshes = true;
		if (!UAcSurfaceMaterialGeneratorLibrary::ComposeVegetationWeather(
			Material, /*bTree=*/false, /*bGrassFoliage=*/true)) { return nullptr; }
		if (!ConnectGrassSurface(*Material, *Color)) { return nullptr; }
		UMaterialEditingLibrary::RecompileMaterial(Material);
		Material->PostEditChange();
		if (bCreated) { FAssetRegistryModule::AssetCreated(Material); }
		return SaveAsset(*Package, *Material) ? Material : nullptr;
	}
}
