#include "AcBiomeP2MaterialGen.h"

#include "AcBiomeP2AssetGenShared.h"
#include "AcPrecisionFieldGraph.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSurfaceMaterialGeneratorLibrary.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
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
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionPerInstanceFadeAmount.h"
#include "Materials/MaterialExpressionTransformPosition.h"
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
	constexpr const TCHAR* SpellScourFunctionPath =
		TEXT("/Game/Mattekar/RuntimeContent/MF_AcSpellScour.MF_AcSpellScour");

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

	struct FWinterFrostBindings
	{
		UMaterialExpression* Season = nullptr;
		UMaterialExpression* Cover = nullptr;
		UMaterialExpression* Role = nullptr;
		UMaterialExpression* Position = nullptr;
		UMaterialExpression* Origin = nullptr;
		UMaterialExpression* UpPoint = nullptr;
	};

	static bool ConnectGrassSurface(UMaterial& Material, UMaterialExpressionVertexColor& VertexColor,
		UMaterialExpression*& OutGrass)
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
		Grass->PrimitiveDataIndex = AcPrimitiveDataSlots::BiomeGrassSurface;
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
		OutGrass = Grass;
		return UMaterialEditingLibrary::ConnectMaterialExpressions(ExistingColor, ColorPin, Surface, TEXT("ExistingColor")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(ExistingNormal, NormalPin, Surface, TEXT("ExistingNormal")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Coordinates, FString(), Surface, TEXT("UV")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(&VertexColor, TEXT("A"), Surface, TEXT("Tip")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Grass, FString(), Surface, TEXT("Grass")) &&
			UMaterialEditingLibrary::ConnectMaterialProperty(Surface, FString(), MP_BaseColor) &&
			UMaterialEditingLibrary::ConnectMaterialProperty(Surface, TEXT("BladeNormal"), MP_Normal);
	}

	/**
	 * Layer Winter hoar frost on grass and herb tips after AcBiomeGrassSurface so the blade's 0.42
	 * organic pigment darkener does not crush the snow albedo on short grass (#8380). Uses the
	 * shared AcSnowShadeAlbedo so frosted tips match ground snow by day and under moonlight, and
	 * carries soft two-sided subsurface scattering on frosted tips so backlit blades stay legible.
	 */
	static bool ConnectWinterFrost(UMaterial& Material, UMaterialExpressionVertexColor& VertexColor,
		UMaterialExpression& GrassSurface, const FWinterFrostBindings& Bindings, UMaterialParameterCollection& WorldCollection)
	{
		UMaterialExpression* ExistingColor = UMaterialEditingLibrary::GetMaterialPropertyInputNode(&Material, MP_BaseColor);
		const FString ColorPin = UMaterialEditingLibrary::GetMaterialPropertyInputNodeOutputName(&Material, MP_BaseColor);
		UMaterialExpression* ExistingSubsurface = UMaterialEditingLibrary::GetMaterialPropertyInputNode(&Material, MP_SubsurfaceColor);
		const FString SubsurfacePin = UMaterialEditingLibrary::GetMaterialPropertyInputNodeOutputName(&Material, MP_SubsurfaceColor);
		UMaterialExpressionCustom* Frost = Cast<UMaterialExpressionCustom>(
			UMaterialEditingLibrary::CreateMaterialExpression(&Material, UMaterialExpressionCustom::StaticClass(), 1600, 1500));
		auto* Autumn = Cast<UMaterialExpressionCollectionParameter>(UMaterialEditingLibrary::CreateMaterialExpression(
			&Material, UMaterialExpressionCollectionParameter::StaticClass(), 1380, 1740));
		auto* Stand = Cast<UMaterialExpressionPerInstanceCustomData>(UMaterialEditingLibrary::CreateMaterialExpression(
			&Material, UMaterialExpressionPerInstanceCustomData::StaticClass(), 1380, 1860));
		UMaterialFunctionInterface* ScourFunction = LoadObject<UMaterialFunctionInterface>(
			nullptr, SpellScourFunctionPath);
		auto* ScourCall = Cast<UMaterialExpressionMaterialFunctionCall>(UMaterialEditingLibrary::CreateMaterialExpression(
			&Material, UMaterialExpressionMaterialFunctionCall::StaticClass(), 1380, 1980));
		if (!ExistingColor || !Frost || !Autumn || !Stand || !ScourFunction || !ScourCall ||
			!ScourCall->SetMaterialFunction(ScourFunction) || !Bindings.Season || !Bindings.Cover || !Bindings.Role ||
			!Bindings.Position || !Bindings.Origin || !Bindings.UpPoint)
		{
			return false;
		}
		if (!ExistingSubsurface)
		{
			auto* Black = Cast<UMaterialExpressionConstant3Vector>(
				UMaterialEditingLibrary::CreateMaterialExpression(&Material, UMaterialExpressionConstant3Vector::StaticClass(), 1380, 1620));
			if (!Black) { return false; }
			Black->Constant = FLinearColor::Black;
			ExistingSubsurface = Black;
		}
		Autumn->Collection = &WorldCollection;
		Autumn->ParameterName = TEXT("SeasonAutumn");
		Autumn->ParameterId = WorldCollection.GetParameterId(Autumn->ParameterName);
		Stand->DataIndex = 8; // AutumnStandCustomData
		Stand->ConstDefaultValue = 0.0f;
		Frost->Description = TEXT("Autumn pasture and Winter hoar frost on grass and herbs");
		Frost->OutputType = CMOT_Float3;
		Frost->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcAutumnPasture.ush"));
		Frost->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcSnowShading.ush"));
		for (const TCHAR* Name : {TEXT("Surface"), TEXT("ExistingSubsurface"), TEXT("Season"), TEXT("Cover"),
			TEXT("Role"), TEXT("Position"), TEXT("Origin"), TEXT("UpPoint"), TEXT("Tip"), TEXT("GrassSurface"),
			TEXT("Autumn"), TEXT("Stand"), TEXT("Scour")})
		{
			Frost->Inputs.AddDefaulted_GetRef().InputName = Name;
		}
		FCustomOutput& SubsurfaceOutput = Frost->AdditionalOutputs.AddDefaulted_GetRef();
		SubsurfaceOutput.OutputName = TEXT("FrostSubsurface");
		SubsurfaceOutput.OutputType = CMOT_Float3;
		Frost->RebuildOutputs();
		Frost->Code = TEXT(R"(
FrostSubsurface = ExistingSubsurface;
[branch] if (Autumn * Stand > 0.0)
{
	float Height = dot(Position - Origin, normalize(UpPoint - Origin));
	Surface = AcAutumnPasture(Surface, Autumn * Stand, Height, GrassSurface);
}
float Winter = saturate(Season) * saturate(Cover);
[branch] if (Winter <= 0.0)
{
	return Surface;
}
float R = round(Role);
float Eligible = (R == 1.0 || R == 4.0 || R == 5.0) ? 1.0 : 0.0;
if (Eligible <= 0.0)
{
	return Surface;
}
float3 Axis = normalize(UpPoint - Origin);
float Height = dot(Position - Origin, Axis);
float Rime = frac(sin(dot(floor(Position.xy / 37.0), float2(12.9898, 78.233))) * 43758.5453);
float HeightMask = smoothstep(6.0, 32.0, Height);
float TipMask = GrassSurface >= 0.5 ? max(HeightMask, smoothstep(0.52, 0.94, saturate(Tip))) : HeightMask;
float Amount = Winter * Eligible * TipMask * lerp(0.45, 0.80, Rime) * (1.0 - saturate(Scour));
if (Amount <= 0.0)
{
	return Surface;
}
float3 Snow = AcSnowShadeAlbedo(AcSnowAlbedo, Axis, 1.0, Parameters.CameraVector);
FrostSubsurface = lerp(ExistingSubsurface, Snow * 0.35, Amount);
return lerp(Surface, Snow, Amount);
)");
		const bool bWired = UMaterialEditingLibrary::ConnectMaterialExpressions(ExistingColor, ColorPin, Frost, TEXT("Surface")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(ExistingSubsurface, SubsurfacePin, Frost, TEXT("ExistingSubsurface")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Bindings.Season, FString(), Frost, TEXT("Season")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Autumn, FString(), Frost, TEXT("Autumn")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Stand, FString(), Frost, TEXT("Stand")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Bindings.Cover, FString(), Frost, TEXT("Cover")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Bindings.Role, FString(), Frost, TEXT("Role")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Bindings.Position, FString(), Frost, TEXT("Position")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Bindings.Origin, FString(), Frost, TEXT("Origin")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Bindings.UpPoint, FString(), Frost, TEXT("UpPoint")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(&VertexColor, TEXT("A"), Frost, TEXT("Tip")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(&GrassSurface, FString(), Frost, TEXT("GrassSurface")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Bindings.Position, FString(), ScourCall, TEXT("Position")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(ScourCall, FString(), Frost, TEXT("Scour")) &&
			UMaterialEditingLibrary::ConnectMaterialProperty(Frost, FString(), MP_BaseColor) &&
			UMaterialEditingLibrary::ConnectMaterialProperty(Frost, TEXT("FrostSubsurface"), MP_SubsurfaceColor);
		return bWired;
	}

	static UMaterialExpressionCustom* AddWinterCustom(UMaterial& Material, const TCHAR* Description,
		const TCHAR* Code, std::initializer_list<TPair<const TCHAR*, UMaterialExpression*>> Bindings, int32 Y)
	{
		auto* Custom = Cast<UMaterialExpressionCustom>(UMaterialEditingLibrary::CreateMaterialExpression(
			&Material, UMaterialExpressionCustom::StaticClass(), 1000, Y));
		if (!Custom) { return nullptr; }
		Custom->Description = Description;
		Custom->OutputType = CMOT_Float3;
		Custom->Inputs.Reset();
		for (const TPair<const TCHAR*, UMaterialExpression*>& Binding : Bindings)
		{
			Custom->Inputs.AddDefaulted_GetRef().InputName = Binding.Key;
		}
		Custom->Code = Code;
		for (const TPair<const TCHAR*, UMaterialExpression*>& Binding : Bindings)
		{
			if (!Binding.Value || !UMaterialEditingLibrary::ConnectMaterialExpressions(
				Binding.Value, FString(), Custom, Binding.Key))
			{
				return nullptr;
			}
		}
		return Custom;
	}

	/**
	 * Winter ground cover (ADR 0062, #7915): MPC_AcWorld.SeasonWinter times the instance's winter cover (custom
	 * float 4, ACBD-HISM-v3; absent reads eligible) for the component's winter role (custom primitive float 1,
	 * EAcBiomeWinterRole; absent reads none). Grass turns to straw and settles to about half its height so only
	 * straw tips stand above settled snow. Loads above one shorten and bury more tufts. Most ferns, herbs and
	 * weeds collapse onto their root and the rest stand as pale dried stems. Woody scrub mutes to a dry
	 * olive-brown. A few bright flowers remain as dull short stems. Grass and herb tips take a hoar frost
	 * (#7943). Default writes 0 to SeasonWinter, so the colour is an exact
	 * lerp(x, y, 0) and the offset an exact zero. Outside the surface tier gates: winter needs no weather tier.
	 * The cull is staggered over the season's ease (ADR 0062 section 8): an instance goes once the weight passes its
	 * own variation's share, so flowers thin out across the toggle rather than all at its midpoint; at weight 1 the
	 * same instances are culled as before (those under the share on ground holding over half cover).
	 */
	static bool AddWinterGroundCover(UMaterial& Material, UMaterialParameterCollection& WorldCollection,
		UMaterialExpressionLinearInterpolate& DustedColor, UMaterialExpression& Variation,
		UMaterialExpression& Motion, UMaterialExpression& Rebase, UMaterialExpression*& OutOffset,
		FWinterFrostBindings& OutFrostBindings)
	{
		auto Create = [&Material](UClass* Class, int32 Y)
		{
			return UMaterialEditingLibrary::CreateMaterialExpression(&Material, Class, 760, Y);
		};
		auto* Season = Cast<UMaterialExpressionCollectionParameter>(
			Create(UMaterialExpressionCollectionParameter::StaticClass(), 1700));
		auto* Cover = Cast<UMaterialExpressionPerInstanceCustomData>(
			Create(UMaterialExpressionPerInstanceCustomData::StaticClass(), 1780));
		auto* Role = Cast<UMaterialExpressionScalarParameter>(
			Create(UMaterialExpressionScalarParameter::StaticClass(), 1860));
		auto* Position = Cast<UMaterialExpressionWorldPosition>(
			Create(UMaterialExpressionWorldPosition::StaticClass(), 1940));
		auto* Zero = Cast<UMaterialExpressionConstant3Vector>(
			Create(UMaterialExpressionConstant3Vector::StaticClass(), 2020));
		auto* Up = Cast<UMaterialExpressionConstant3Vector>(
			Create(UMaterialExpressionConstant3Vector::StaticClass(), 2100));
		auto* Origin = Cast<UMaterialExpressionTransformPosition>(
			Create(UMaterialExpressionTransformPosition::StaticClass(), 2020));
		auto* UpPoint = Cast<UMaterialExpressionTransformPosition>(
			Create(UMaterialExpressionTransformPosition::StaticClass(), 2100));
		auto* LawnFlowers = Cast<UMaterialExpressionScalarParameter>(
			Create(UMaterialExpressionScalarParameter::StaticClass(), 2260));
		auto* LawnCoordinates = Cast<UMaterialExpressionTextureCoordinate>(
			Create(UMaterialExpressionTextureCoordinate::StaticClass(), 2340));
		auto* PoseBaked = Cast<UMaterialExpressionScalarParameter>(
			Create(UMaterialExpressionScalarParameter::StaticClass(), 2420));
		if (!Season || !Cover || !Role || !Position || !Zero || !Up || !Origin || !UpPoint ||
			!LawnFlowers || !LawnCoordinates || !PoseBaked || !DustedColor.A.Expression)
		{
			return false;
		}
		Season->Collection = &WorldCollection;
		Season->ParameterName = TEXT("SeasonWinter");
		Season->ParameterId = WorldCollection.GetParameterId(Season->ParameterName);
		if (!Season->ParameterId.IsValid())
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("MPC_AcWorld has no SeasonWinter; rebuild it first"));
			return false;
		}
		Cover->DataIndex = 4;
		Cover->ConstDefaultValue = 1.0f;
		Role->ParameterName = TEXT("BiomeWinterRole");
		Role->DefaultValue = 0.0f;
		Role->bUseCustomPrimitiveData = true;
		Role->PrimitiveDataIndex = AcPrimitiveDataSlots::BiomeWinterRole;
		LawnFlowers->ParameterName = TEXT("BiomeLawnFlowers");
		LawnFlowers->DefaultValue = 0.0f;
		LawnFlowers->bUseCustomPrimitiveData = true;
		LawnFlowers->PrimitiveDataIndex = AcPrimitiveDataSlots::BiomeLawnFlowers;
		PoseBaked->ParameterName = TEXT("BiomeWinterPoseBaked");
		PoseBaked->DefaultValue = 0.0f;
		PoseBaked->bUseCustomPrimitiveData = true;
		PoseBaked->PrimitiveDataIndex = AcPrimitiveDataSlots::BiomeWinterPoseBaked;
		Position->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
		Zero->Constant = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
		Up->Constant = FLinearColor(0.0f, 0.0f, 100.0f, 0.0f);
		for (UMaterialExpressionTransformPosition* Transform : {Origin, UpPoint})
		{
			Transform->TransformSourceType = TRANSFORMPOSSOURCE_Instance;
			Transform->TransformType = TRANSFORMPOSSOURCE_World;
		}
		Origin->Input.Expression = Zero;
		UpPoint->Input.Expression = Up;

		UMaterialExpressionCustom* Color = AddWinterCustom(Material, TEXT("Winter dormant ground cover"), TEXT(R"(
float Winter=saturate(Season)*saturate(Cover);
float R=round(Role);
float Grass=R==1.0?1.0:0.0;
float Woody=R==2.0?1.0:0.0;
float Herb=(R==4.0||R==5.0)?1.0:0.0;
float L=dot(Surface,float3(0.2126,0.7152,0.0722));
float3 Straw=L*float3(1.70,1.28,0.66);
if(R==7.0) { return lerp(Surface,Straw,Winter); }
float3 Dried=lerp(Straw,float3(0.20,0.16,0.10),0.5);
float3 Muted=L*float3(1.30,1.08,0.78);
float3 Target=Straw*Grass+Dried*Herb+Muted*Woody;
return lerp(Surface,Target,Winter*(Grass*0.92+Herb*0.9+Woody*0.6));
)"), {{TEXT("Surface"), DustedColor.A.Expression}, {TEXT("Season"), Season}, {TEXT("Cover"), Cover},
			{TEXT("Role"), Role}}, 1500);
		UMaterialExpressionCustom* Settle = AddWinterCustom(Material, TEXT("Winter ground cover settle and flower cull"),
			TEXT(R"(
[branch] if (Baked > 0.5)
{
    if (LawnFlowers > 0.5 && abs(LawnUV.x - 0.5) < 0.001 && Cover > 0.0 && Season > 0.0 && Season >= Variation)
    {
        return Origin - Position;
    }
    return Offset;
}
float Winter=saturate(Season)*saturate(Cover);
float R=round(Role);
float Deep=smoothstep(1.0,1.22,Cover);
// Sink vertically at the local snow edge. Collapsing a partly covered runner to
// its origin would stretch triangles back across the exposed mud.
[branch] if(R==5.0||R==6.0)
{
    float3 Wind=R==5.0?Offset:float3(0,0,0);
    [branch] if(Winter<=0.0) { return Wind; }
    float Depth=length(Position-Camera);
    float Sink=AcGroundPlantBurial(WSAdd(LWCPosition,WSPromote(Rebase.xyz)),Cover,Season,Depth);
    float3 Axis=normalize(UpPoint-Origin);
    return Wind-Axis*(max(0.0,dot(Position-Origin+Wind,Axis))+4.0)*Sink;
}
float Keep=R==1.0?lerp(0.5,0.15,Deep):R==2.0?0.9:R==3.0?0.6:R==4.0?0.85:1.0;
float3 Axis=normalize(UpPoint-Origin);
float Height=dot(Position-Origin,Axis);
float3 Settled=Offset-Axis*(Height*(1.0-Keep)*Winter);
float Share=R==1.0?0.78*Deep:R==3.0?0.82:R==4.0?0.7:0.0;
float Cull=(Variation<Share*saturate(Season)&&Cover>0.5)?1.0:0.0;
// Lawn B/C have disconnected five-petal fans. Only their vertices use U=0.5;
// both edges of each blade and stem use 0 or 1. Stagger whole heads by tuft.
if(LawnFlowers>0.5 && abs(LawnUV.x-0.5)<0.001 && Cover>0.0 && Season>0.0 && Season>=Variation)
{
    return Origin-Position;
}
return lerp(Settled,Origin-Position,Cull);
)"), {{TEXT("Offset"), &Motion}, {TEXT("Position"), Position}, {TEXT("Origin"), Origin},
			{TEXT("UpPoint"), UpPoint}, {TEXT("Variation"), &Variation}, {TEXT("Season"), Season},
			{TEXT("Cover"), Cover}, {TEXT("Role"), Role}, {TEXT("Rebase"), &Rebase},
			{TEXT("LawnFlowers"), LawnFlowers}, {TEXT("LawnUV"), LawnCoordinates},
			{TEXT("Baked"), PoseBaked},
			{TEXT("Camera"), Create(UMaterialExpressionCameraPositionWS::StaticClass(), 2180)}}, 1700);
		if (!Color || !Settle) { return false; }
		Settle->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcSeasonGroundPlants.ush"));
		DustedColor.A.Connect(0, Color);
		OutOffset = Settle;
		OutFrostBindings = {Season, Cover, Role, Position, Origin, UpPoint};
		return true;
	}

	static bool ConnectSpringCards(UMaterial& Material, UTexture2D& Atlas,
		UMaterialParameterCollection& WorldCollection, UMaterialExpressionMultiply& Pigment)
	{
		auto Create = [&Material](UClass* Class, int32 Y)
		{
			return UMaterialEditingLibrary::CreateMaterialExpression(&Material, Class, -1200, Y);
		};
		auto* Sample = Cast<UMaterialExpressionTextureSample>(Create(UMaterialExpressionTextureSample::StaticClass(), 0));
		auto* Spring = Cast<UMaterialExpressionCollectionParameter>(
			Create(UMaterialExpressionCollectionParameter::StaticClass(), 320));
		auto* Fade = Cast<UMaterialExpressionPerInstanceFadeAmount>(
			Create(UMaterialExpressionPerInstanceFadeAmount::StaticClass(), 400));
		auto* Mask = Cast<UMaterialExpressionCustom>(Create(UMaterialExpressionCustom::StaticClass(), 480));
		if (!Sample || !Spring || !Fade || !Mask)
		{
			return false;
		}
		Spring->Collection = &WorldCollection;
		Spring->ParameterName = TEXT("SeasonSpring");
		Spring->ParameterId = WorldCollection.GetParameterId(Spring->ParameterName);
		if (!Spring->ParameterId.IsValid())
		{
			return false;
		}
		Material.BlendMode = BLEND_Masked;
		Material.OpacityMaskClipValue = 0.33f;
		Material.SetShadingModel(MSM_TwoSidedFoliage);
		Sample->Texture = &Atlas;
		Sample->SamplerType = SAMPLERTYPE_Color;
		// Texture alpha cuts the silhouettes. Vertex alpha remains available for motion.
		Mask->OutputType = CMOT_Float1;
		Mask->Inputs.Reset();
		for (const TCHAR* Name : {TEXT("Coverage"), TEXT("Spring"), TEXT("Fade")})
		{
			Mask->Inputs.AddDefaulted_GetRef().InputName = Name;
		}
		auto* Random = Cast<UMaterialExpressionPerInstanceRandom>(
			Create(UMaterialExpressionPerInstanceRandom::StaticClass(), 550));
		if (!Random)
		{
			return false;
		}
		Mask->Inputs.AddDefaulted_GetRef().InputName = TEXT("Gate");
		Mask->Code = TEXT("return Coverage * smoothstep(.92 * Gate, .92 * Gate + .08, Spring) * saturate(Fade);");
		return UMaterialEditingLibrary::ConnectMaterialExpressions(Sample, TEXT("RGB"), &Pigment, TEXT("A")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Sample, TEXT("A"), Mask, TEXT("Coverage")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Spring, FString(), Mask, TEXT("Spring")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Fade, FString(), Mask, TEXT("Fade")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Random, FString(), Mask, TEXT("Gate")) &&
			UMaterialEditingLibrary::ConnectMaterialProperty(Mask, FString(), MP_OpacityMask) &&
			UMaterialEditingLibrary::ConnectMaterialProperty(&Pigment, FString(), MP_SubsurfaceColor);
	}

	// During Winter burial the domain lifts UE's WPO cutoff. The motion
	// function still fades wind at the same distance in all passes.
	static bool ConnectWinterWindRadius(UMaterial& Material, UMaterialExpressionMaterialFunctionCall& Motion)
	{
		auto* Radius = Cast<UMaterialExpressionScalarParameter>(UMaterialEditingLibrary::CreateMaterialExpression(
			&Material, UMaterialExpressionScalarParameter::StaticClass(), 140, 1240));
		if (!Radius) { return false; }
		Radius->ParameterName = TEXT("BiomeWinterWindRadiusCm");
		Radius->DefaultValue = 0.0f;
		Radius->bUseCustomPrimitiveData = true;
		Radius->PrimitiveDataIndex = 2;
		return UMaterialEditingLibrary::ConnectMaterialExpressions(
			Radius, FString(), &Motion, TEXT("WinterWindRadiusCm"));
	}

	static bool ConnectMeadowInputs(UMaterial& Material, UMaterialParameterCollection& WorldCollection,
		UMaterialExpressionCustom& HealthColor)
	{
		UMaterialExpressionCollectionParameter* Spring = Cast<UMaterialExpressionCollectionParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				&Material, UMaterialExpressionCollectionParameter::StaticClass(), -700, 1340));
		// #8111: Spring aridity at the root, ACBD-HISM custom float 5 (SpringAridityCustomData). Absent data reads 0:
		// the full green-up.
		UMaterialExpressionPerInstanceCustomData* Arid = Cast<UMaterialExpressionPerInstanceCustomData>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				&Material, UMaterialExpressionPerInstanceCustomData::StaticClass(), -700, 1460));
		UMaterialExpressionCollectionParameter* Autumn = Cast<UMaterialExpressionCollectionParameter>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				&Material, UMaterialExpressionCollectionParameter::StaticClass(), -700, 1580));
		UMaterialExpressionPerInstanceCustomData* Exposure = Cast<UMaterialExpressionPerInstanceCustomData>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				&Material, UMaterialExpressionPerInstanceCustomData::StaticClass(), -700, 1700));
		UMaterialExpressionPerInstanceCustomData* Woodland = Cast<UMaterialExpressionPerInstanceCustomData>(
			UMaterialEditingLibrary::CreateMaterialExpression(
				&Material, UMaterialExpressionPerInstanceCustomData::StaticClass(), -700, 1820));
		if (!Spring || !Arid || !Autumn || !Exposure || !Woodland)
		{
			return false;
		}
		// AutumnExposureCustomData at the root. The unbound contact tufts on
		// Holtburg common have the same open exposure as the surrounding lawn.
		Exposure->DataIndex = 6;
		Exposure->ConstDefaultValue = 1.0f;
		Woodland->DataIndex = 7; // AutumnWoodlandCustomData
		Woodland->ConstDefaultValue = 0.0f;
		Autumn->Collection = &WorldCollection;
		Autumn->ParameterName = TEXT("SeasonAutumn");
		Autumn->ParameterId = WorldCollection.GetParameterId(Autumn->ParameterName);
		if (!Autumn->ParameterId.IsValid())
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("MPC_AcWorld has no SeasonAutumn"));
			return false;
		}
		Arid->DataIndex = 5;
		Arid->ConstDefaultValue = 0.0f;
		Spring->Collection = &WorldCollection;
		Spring->ParameterName = TEXT("SeasonSpring");
		Spring->ParameterId = WorldCollection.GetParameterId(Spring->ParameterName);
		if (!Spring->ParameterId.IsValid())
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("MPC_AcWorld has no SeasonSpring"));
			return false;
		}
		return UMaterialEditingLibrary::ConnectMaterialExpressions(Spring, FString(), &HealthColor, TEXT("Spring")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Arid, FString(), &HealthColor, TEXT("Arid")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Autumn, FString(), &HealthColor, TEXT("Autumn")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Exposure, FString(), &HealthColor, TEXT("AutumnExposure")) &&
			UMaterialEditingLibrary::ConnectMaterialExpressions(Woodland, FString(), &HealthColor, TEXT("Woodland"));
	}

	static UMaterial* BuildFoliageMaterial(UTexture2D* SpringAtlas)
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
		const FString AssetName = SpringAtlas ? TEXT("M_SpringFlowers") : TEXT("M_BiomeFoliage");
		const FString PackageName = FString(AssetRoot) + TEXT("/") + AssetName;
		UMaterial* Material = LoadObject<UMaterial>(
			nullptr, *(PackageName + TEXT(".") + AssetName));
		UPackage* Package = Material ? Material->GetPackage() : CreatePackage(*PackageName);
		if (Package == nullptr) { return nullptr; }
		const bool bCreated = Material == nullptr;
		if (Material == nullptr)
		{
			Material = NewObject<UMaterial>(
				Package, FName(*AssetName), RF_Public | RF_Standalone | RF_Transactional);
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
		if (!Position || !Origin || !HealthColor)
		{
			return nullptr;
		}
		Position->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
		Origin->Collection = WorldCollection;
		Origin->ParameterName = TEXT("WorldOriginCm");
		Origin->ParameterId = WorldCollection->GetParameterId(Origin->ParameterName);
		HealthColor->OutputType = CMOT_Float3;
		HealthColor->Description = TEXT("Soft lush-to-dry grass patches in absolute world space");
		HealthColor->Inputs.Reset();
		for (const TCHAR* Name : { TEXT("Position"), TEXT("Origin"), TEXT("BladeColor"), TEXT("TintedColor"),
			TEXT("Tip"), TEXT("Spring"), TEXT("Arid"), TEXT("Autumn"), TEXT("AutumnExposure"),
			TEXT("ShortGrass"), TEXT("Woodland") })
		{
			FCustomInput& Input = HealthColor->Inputs.AddDefaulted_GetRef();
			Input.InputName = Name;
		}
		FCustomOutput& Transmission = HealthColor->AdditionalOutputs.AddDefaulted_GetRef();
		Transmission.OutputName = TEXT("BladeTransmission");
		Transmission.OutputType = CMOT_Float3;
		HealthColor->RebuildOutputs();
		HealthColor->IncludeFilePaths.AddUnique(AcPrecisionField::IncludePath);
		HealthColor->IncludeFilePaths.AddUnique(TEXT("/Plugin/AcBridge/Private/AcAutumnMeadow.ush"));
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
float3 Grass = lerp(Green, Straw, Dry * 0.95);
// Only short grass uses the two-sided foliage model. Keep its unconnected
// transmission value (black) outside Spring.
BladeTransmission = 0.0;
[branch] if (Spring > 0.0)
{
	float3 Site = (Position.xyz + Origin.xyz) * 0.01;
	float Stage = AcSeasonSpringStage(-Site.y, Site.z);
	// The dry older clumps keep their dark roots and block more light, even
	// among the first shoots. Reuse the health field and the turf patch.
	float MeadowPatch = AcSpringMeadowPatch(AbsoluteXY);
	float3 Shoot = AcSpringMeadowColor(Grass, Stage, MeadowPatch, Tip);
	float Open = smoothstep(-0.16, 0.20, MeadowPatch) * (1.0 - 0.85 * Dry);
	// Arid ground keeps its straw: only a faint fresh flush near the tips (#8111).
	float Flush = Spring * AcSeasonSpringAridMeadow(Arid, Tip);
	BladeTransmission = Flush * AcSpringBladeTransmission(Shoot, Stage, Tip, Open);
	return lerp(Grass, Shoot, Flush);
}
// Skip the meadow noise for the other plants sharing this master.
float Turn = Autumn * AutumnExposure;
[branch] if (ShortGrass > 0.0 && Turn > 0.0)
{
	float3 Site = (Position.xyz + Origin.xyz) * 0.01;
	float Stage = AcAutumnStage(-Site.y, Site.z);
	float3 Blade = AcAutumnBladeColor(Grass, Stage, AcSpringMeadowPatch(AbsoluteXY), Tip, Woodland);
	return lerp(Grass, Blade, Turn);
}
return Grass;
)");
		if (!UMaterialEditingLibrary::ConnectMaterialExpressions(Position, FString(), HealthColor, TEXT("Position")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(Origin, FString(), HealthColor, TEXT("Origin")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(Color, FString(), HealthColor, TEXT("BladeColor")) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(Color, TEXT("A"), HealthColor, TEXT("Tip")) ||
			!ConnectMeadowInputs(*Material, *WorldCollection, *HealthColor) ||
			!UMaterialEditingLibrary::ConnectMaterialExpressions(GrassVariation, FString(), HealthColor, TEXT("ShortGrass")) ||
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
		UMaterialExpression* WinterOffset = nullptr;
		FWinterFrostBindings WinterFrostBindings;
		if (!AddWinterGroundCover(*Material, *WorldCollection, *DustedColor, *StableVariation, *Motion, *Origin,
			WinterOffset, WinterFrostBindings))
		{
			return nullptr;
		}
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
				WinterOffset, FString(), MP_WorldPositionOffset))
		{
			return nullptr;
		}
		Material->TwoSided = true;
		Material->DitheredLODTransition = true;
		Material->bAlwaysEvaluateWorldPositionOffset = false;
		if (SpringAtlas)
		{
			if (!ConnectSpringCards(*Material, *SpringAtlas, *WorldCollection, *CalibratedColor))
			{
				return nullptr;
			}
		}
		else if (!ConnectWinterWindRadius(*Material, *Motion) ||
			!ConnectGrassShading(Material, GrassVariation) ||
			!UMaterialEditingLibrary::ConnectMaterialProperty(HealthColor, TEXT("BladeTransmission"), MP_SubsurfaceColor))
		{
			return nullptr;
		}
		Material->bUsedWithInstancedStaticMeshes = true;
		if (!UAcSurfaceMaterialGeneratorLibrary::ComposeVegetationWeather(
			Material, /*bTree=*/false, /*bGrassFoliage=*/true)) { return nullptr; }
		UMaterialExpression* GrassSurface = nullptr;
		if (!ConnectGrassSurface(*Material, *Color, GrassSurface)) { return nullptr; }
		if (!ConnectWinterFrost(*Material, *Color, *GrassSurface, WinterFrostBindings, *WorldCollection)) { return nullptr; }
		UMaterialEditingLibrary::RecompileMaterial(Material);
		Material->PostEditChange();
		if (bCreated) { FAssetRegistryModule::AssetCreated(Material); }
		return SaveAsset(*Package, *Material) ? Material : nullptr;
	}

	UMaterial* BuildMaterial()
	{
		return BuildFoliageMaterial(nullptr);
	}
}

UMaterial* UAcSurfaceMaterialGeneratorLibrary::BuildSpringFlowers(UTexture2D* Atlas)
{
	return Atlas ? AcBiomeP2AssetGenPrivate::BuildFoliageMaterial(Atlas) : nullptr;
}
