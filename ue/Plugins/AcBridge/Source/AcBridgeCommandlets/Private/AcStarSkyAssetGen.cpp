#include "AcStarSkyAssetGen.h"
#include "AcPrecisionFieldGraph.h"
#include "AcStarSkyAssetGenInternal.h"
#include "AcWorldMaterialWeather.h"

#include "MaterialDomain.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionCloudLayer.h"
#include "Materials/MaterialExpressionDistance.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionSkyAtmosphereViewLuminance.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialInput.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialOutput.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Engine/VolumeTexture.h"
#include "Misc/Parse.h"

DEFINE_LOG_CATEGORY(LogAcStarSkyGen);

using AcStarSkyAssetGenInternal::AddSkyExpression;
using AcStarSkyAssetGenInternal::BlackTexture;
using AcStarSkyAssetGenInternal::BuildGroundWindWispMaterial;
using AcStarSkyAssetGenInternal::BuildLightningBoltMaterial;
using AcStarSkyAssetGenInternal::BuildRainCurtainMaterial;
using AcStarSkyAssetGenInternal::BuildRainbowMaterial;
using AcStarSkyAssetGenInternal::BuildSkyMaterial;
using AcStarSkyAssetGenInternal::FAcSkyMaterialGraph;
using AcStarSkyAssetGenInternal::SkyPackageRoot;

/** Create or reset a post-process parent at BlendableLocation, let Build wire its graph, and save it. */
template <typename BuildType>
static bool BuildPostProcessMaterial(const TCHAR* AssetName, EBlendableLocation Location, BuildType&& Build)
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
	Material->MaterialDomain = MD_PostProcess;
	Material->BlendableLocation = Location;
	Material->BlendableOutputAlpha = false;
	Build(FAcSkyMaterialGraph{ *Material });
	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, Material, *Filename, Args);
	UE_LOG(LogAcStarSkyGen, Display, TEXT("%s %s"), bSaved ? TEXT("Generated") : TEXT("FAILED"), *PackageName);
	return bSaved;
}

// ---- M_AcFarTerrain: the coarse ground past the streamed window (UAcFarTerrainDomain, #4719) --------
// Lit and opaque, so the sun, the sky light, the weather fog and the atmosphere's aerial perspective light and
// cover it as they do the streamed ground in front of it. Its colour is the vertex colour (the terrain type's
// flat colour, the map's palette) toned toward the streamed ground's: Saturation of the way from its grey and
// times Albedo; rough and dull, as land is from afar. Past the streamed window it fades into the horizon: from
// FadeStartCm (the window's edge) to FadeEndCm (its own far edge) its lit colour gives way, Haze of the way, to
// the atmosphere's horizon luminance in its compass direction (the horizon ring's colour), and loses
// HazeDesaturation of its colour, so the coarse ground reads as distance rather than as low detail.
// The vertex alpha is the vertex's winter cover; SeasonWinter (the season's eased weight, 0 in Default) of it turns
// the colour to SettledSnowColor first, so the far ground eases into and out of winter with the streamed ground.
// UV0 carries Spring's meadow share and stage. UV1.x holds the alpine remnant mean over that meadow.
// UAcFarTerrainDomain sets the weights, window and ac.FarTerrain.*. Weather never wets or whitens it
// (it lies past every surface response), so it carries a distant-terrain exemption.
static const TCHAR* HorizonDirectionCode();

static bool BuildFarTerrainMaterial()
{
	const TCHAR* const AssetName = TEXT("M_AcFarTerrain");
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
	Material->BlendMode = BLEND_Opaque;
	Material->SetShadingModel(MSM_DefaultLit);
	Material->TwoSided = false;
	// Direct world-space normal output from the baked 24 m normal map + procedural cliff/canopy relief (#8816).
	Material->bTangentSpaceNormal = false;
	Material->MaxWorldPositionOffsetDisplacement = 2800.0f;
	const FAcSkyMaterialGraph Graph{ *Material };
	UMaterialExpressionWorldPosition* WorldPos = AddSkyExpression<UMaterialExpressionWorldPosition>(*Material);
	UMaterialExpressionWorldPosition* WorldPosNoWpo = AddSkyExpression<UMaterialExpressionWorldPosition>(*Material);
	WorldPosNoWpo->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
	UMaterialExpressionCameraPositionWS* CameraPos = AddSkyExpression<UMaterialExpressionCameraPositionWS>(*Material);
	UMaterialExpressionCameraVectorWS* CameraVec = AddSkyExpression<UMaterialExpressionCameraVectorWS>(*Material);
	UMaterialExpressionVertexColor* VertexColor = AddSkyExpression<UMaterialExpressionVertexColor>(*Material);
	UMaterialExpressionVertexNormalWS* VertexNormal = AddSkyExpression<UMaterialExpressionVertexNormalWS>(*Material);
	UMaterialExpressionTextureObjectParameter* NormalCanopyMap = Graph.Texture(TEXT("NormalCanopyMap"));
	UMaterialExpressionTextureObjectParameter* AlbedoFeatureMap = Graph.Texture(TEXT("AlbedoFeatureMap"));
	UMaterialExpressionTextureCoordinate* WaterMaskCoord = Graph.TexCoord(2);
	UMaterialExpressionScalarParameter* FadeStartParam = Graph.Scalar(TEXT("FadeStartCm"), 140000.0f);
	UMaterialExpressionCustom* Direction = Graph.Custom(
		TEXT("Far terrain: this compass direction, just above the horizon"), CMOT_Float3, HorizonDirectionCode(),
		{ { TEXT("ViewDirection"), CameraVec } });
	UMaterialExpressionSkyAtmosphereViewLuminance* Horizon =
		AddSkyExpression<UMaterialExpressionSkyAtmosphereViewLuminance>(*Material);
	// WorldDirection is private on the engine class; it is the node's only input.
	if (FExpressionInput* WorldDirection = Horizon->GetInput(0))
	{
		WorldDirection->Connect(0, Direction);
	}
	UMaterialExpressionCustom* Wpo = Graph.Custom(
		TEXT("Far terrain: distance-faded alpine peak silhouette cragging (#8816)"),
		CMOT_Float3,
		TEXT("return AcFarEvaluateWpo(WorldPos, CameraPos, VertexNormal, WaterMask, FadeStart);"),
		{ { TEXT("WorldPos"), WorldPosNoWpo },
		  { TEXT("CameraPos"), CameraPos },
		  { TEXT("VertexNormal"), VertexNormal },
		  { TEXT("WaterMask"), WaterMaskCoord },
		  { TEXT("FadeStart"), FadeStartParam } });
	Wpo->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcFarTerrain.ush"));
	UMaterialExpression* AbsWorldM = AcPrecisionField::AddWorldPositionMeters(*Material, -200, 120);
	if (!AbsWorldM)
	{
		return false;
	}
	UMaterialExpressionCustom* Eval = Graph.Custom(
		TEXT("Far terrain: 24 m maps, slope cliffs, woodland canopy, cavity, water and weather-reconciled horizon (#8816)"),
		CMOT_Float3,
		TEXT("float3 BaseCol = 0.0f;\n")
		TEXT("float3 WorldNorm = float3(0.0f, 0.0f, 1.0f);\n")
		TEXT("float3 Emissive = 0.0f;\n")
		TEXT("float Rough = 1.0f;\n")
		TEXT("float Spec = 0.25f;\n")
		TEXT("AcFarEvaluateSurface(WorldPos, AbsWorldM, CameraPos, CameraVec, Color.rgb, Cover, VertexNormal, ")
		TEXT("Meadow, Dry, WaterMask, TileUV, NormalCanopyMap, NormalCanopyMapSampler, ")
		TEXT("AlbedoFeatureMap, AlbedoFeatureMapSampler, Snow.rgb, Winter, Spring, Autumn, ")
		TEXT("WaterHorizonTintScale, Saturation, Albedo, HazeDesaturation, Haze, WeatherFogStrength, ")
		TEXT("LandRoughness, LandSpecular, FadeStart, FadeEnd, Horizon.rgb, ")
		TEXT("BaseCol, WorldNorm, Emissive, Rough, Spec);\n")
		TEXT("OutWorldNormal = WorldNorm;\n")
		TEXT("OutEmissive = Emissive;\n")
		TEXT("OutRoughness = Rough;\n")
		TEXT("OutSpecular = Spec;\n")
		TEXT("return BaseCol;"),
		{ { TEXT("WorldPos"), WorldPos },
		  { TEXT("AbsWorldM"), AbsWorldM },
		  { TEXT("CameraPos"), CameraPos },
		  { TEXT("CameraVec"), CameraVec },
		  { TEXT("Color"), VertexColor },
		  { TEXT("Cover"), VertexColor },
		  { TEXT("VertexNormal"), VertexNormal },
		  { TEXT("Meadow"), Graph.TexCoord(0) },
		  { TEXT("Dry"), Graph.TexCoord(1) },
		  { TEXT("WaterMask"), WaterMaskCoord },
		  { TEXT("TileUV"), Graph.TexCoord(3) },
		  { TEXT("NormalCanopyMap"), NormalCanopyMap },
		  { TEXT("AlbedoFeatureMap"), AlbedoFeatureMap },
		  { TEXT("Snow"), Graph.Vector(TEXT("SettledSnowColor"), FLinearColor::White) },
		  { TEXT("Winter"), Graph.Scalar(TEXT("SeasonWinter"), 0.0f) },
		  { TEXT("Spring"), Graph.Scalar(TEXT("SeasonSpring"), 0.0f) },
		  { TEXT("Autumn"), Graph.Scalar(TEXT("SeasonAutumn"), 0.0f) },
		  { TEXT("WaterHorizonTintScale"), Graph.Scalar(TEXT("WaterHorizonTintScale"), 1.0f) },
		  { TEXT("Saturation"), Graph.Scalar(TEXT("Saturation"), 1.0f) },
		  { TEXT("Albedo"), Graph.Scalar(TEXT("Albedo"), 1.0f) },
		  { TEXT("HazeDesaturation"), Graph.Scalar(TEXT("HazeDesaturation"), 0.0f) },
		  { TEXT("Haze"), Graph.Scalar(TEXT("Haze"), 0.0f) },
		  { TEXT("WeatherFogStrength"), Graph.Scalar(TEXT("WeatherFogStrength"), 0.0f) },
		  { TEXT("LandRoughness"), Graph.Scalar(TEXT("Roughness"), 0.92f) },
		  { TEXT("LandSpecular"), Graph.Scalar(TEXT("Specular"), 0.25f) },
		  { TEXT("FadeStart"), FadeStartParam },
		  { TEXT("FadeEnd"), Graph.Scalar(TEXT("FadeEndCm"), 470000.0f) },
		  { TEXT("Horizon"), Horizon } });
	// VertexColor alpha (output 4) carries winter snow cover; Color reads RGB.
	Eval->Inputs[5].Input.Connect(4, VertexColor);
	Eval->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcSnowShading.ush"));
	Eval->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcAutumnMeadow.ush"));
	Eval->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcFarTerrain.ush"));
	Eval->AdditionalOutputs.Add({ TEXT("OutWorldNormal"), CMOT_Float3 });
	Eval->AdditionalOutputs.Add({ TEXT("OutEmissive"), CMOT_Float3 });
	Eval->AdditionalOutputs.Add({ TEXT("OutRoughness"), CMOT_Float1 });
	Eval->AdditionalOutputs.Add({ TEXT("OutSpecular"), CMOT_Float1 });
	Eval->RebuildOutputs();

	UMaterialEditorOnlyData& Inputs = *Material->GetEditorOnlyData();
	Inputs.BaseColor.Connect(0, Eval);
	Inputs.Normal.Connect(1, Eval);
	Inputs.EmissiveColor.Connect(2, Eval);
	Inputs.Roughness.Connect(3, Eval);
	Inputs.Specular.Connect(4, Eval);
	Inputs.WorldPositionOffset.Connect(0, Wpo);
	if (!UAcWorldMaterialWeatherLibrary::SetWeatherExemption(Material, TEXT("distant-terrain")))
	{
		return false;
	}
	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, Material, *Filename, Args);
	UE_LOG(LogAcStarSkyGen, Display, TEXT("%s %s"), bSaved ? TEXT("Generated") : TEXT("FAILED"), *PackageName);
	return bSaved;
}

// ---- M_AcFarForestCards: procedural distant forest ridge silhouettes (UAcFarTerrainDomain, #8998) ----
// Masked two-sided multi-tree copse cross-cards on wooded far-terrain tiles, fading smoothly into the
// ground at the streamed window boundary and sharing M_AcFarTerrain's seasonal and horizon haze math.
static bool BuildFarForestCardsMaterial()
{
	const TCHAR* const AssetName = TEXT("M_AcFarForestCards");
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
	Material->BlendMode = BLEND_Masked;
	Material->SetShadingModel(MSM_DefaultLit);
	Material->TwoSided = true;
	Material->OpacityMaskClipValue = 0.38f;
	Material->bTangentSpaceNormal = false;
	Material->MaxWorldPositionOffsetDisplacement = 3600.0f;

	const FAcSkyMaterialGraph Graph{ *Material };
	UMaterialExpressionWorldPosition* WorldPos = AddSkyExpression<UMaterialExpressionWorldPosition>(*Material);
	UMaterialExpressionWorldPosition* WorldPosNoWpo = AddSkyExpression<UMaterialExpressionWorldPosition>(*Material);
	WorldPosNoWpo->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
	UMaterialExpressionCameraPositionWS* CameraPos = AddSkyExpression<UMaterialExpressionCameraPositionWS>(*Material);
	UMaterialExpressionCameraVectorWS* CameraVec = AddSkyExpression<UMaterialExpressionCameraVectorWS>(*Material);
	UMaterialExpressionVertexColor* VertexColor = AddSkyExpression<UMaterialExpressionVertexColor>(*Material);
	UMaterialExpressionVertexNormalWS* VertexNormal = AddSkyExpression<UMaterialExpressionVertexNormalWS>(*Material);
	UMaterialExpressionTextureCoordinate* CardUV = Graph.TexCoord(0);
	UMaterialExpressionTextureCoordinate* CardMeta = Graph.TexCoord(1);
	UMaterialExpressionTextureCoordinate* CardHeight = Graph.TexCoord(2);
	UMaterialExpressionScalarParameter* FadeStartParam = Graph.Scalar(TEXT("FadeStartCm"), 140000.0f);

	UMaterialExpressionCustom* Direction = Graph.Custom(
		TEXT("Far forest cards: this compass direction, just above the horizon"), CMOT_Float3, HorizonDirectionCode(),
		{ { TEXT("ViewDirection"), CameraVec } });
	UMaterialExpressionSkyAtmosphereViewLuminance* Horizon =
		AddSkyExpression<UMaterialExpressionSkyAtmosphereViewLuminance>(*Material);
	if (FExpressionInput* WorldDirection = Horizon->GetInput(0))
	{
		WorldDirection->Connect(0, Direction);
	}

	UMaterialExpressionCustom* Wpo = Graph.Custom(
		TEXT("Far forest cards: smooth height emergence past the streamed window seam (#8998)"),
		CMOT_Float3,
		TEXT("return AcFarEvaluateForestCardWpo(WorldPos, CameraPos, CardUV, CardHeight, FadeStart, HeightScale);"),
		{ { TEXT("WorldPos"), WorldPosNoWpo },
		  { TEXT("CameraPos"), CameraPos },
		  { TEXT("CardUV"), CardUV },
		  { TEXT("CardHeight"), CardHeight },
		  { TEXT("FadeStart"), FadeStartParam },
		  { TEXT("HeightScale"), Graph.Scalar(TEXT("HeightScale"), 1.0f) } });
	Wpo->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcFarTerrain.ush"));

	UMaterialExpressionCustom* Eval = Graph.Custom(
		TEXT("Far forest cards: procedural conifer/broadleaf multi-crown silhouette, seasons and horizon haze (#8998)"),
		CMOT_Float3,
		TEXT("float3 BaseCol = 0.0f;\n")
		TEXT("float3 WorldNorm = float3(0.0f, 0.0f, 1.0f);\n")
		TEXT("float3 Emissive = 0.0f;\n")
		TEXT("float OpMask = 0.0f;\n")
		TEXT("AcFarEvaluateForestCardSurface(WorldPos, CameraPos, CameraVec, Color.rgb, Cover, VertexNormal, ")
		TEXT("CardUV, CardMeta, Snow.rgb, Winter, Autumn, Saturation, Albedo, HazeDesaturation, Haze, ")
		TEXT("WeatherFogStrength, FadeStart, FadeEnd, Horizon.rgb, ")
		TEXT("BaseCol, WorldNorm, Emissive, OpMask);\n")
		TEXT("OutWorldNormal = WorldNorm;\n")
		TEXT("OutEmissive = Emissive;\n")
		TEXT("OutOpacityMask = OpMask;\n")
		TEXT("return BaseCol;"),
		{ { TEXT("WorldPos"), WorldPos },
		  { TEXT("CameraPos"), CameraPos },
		  { TEXT("CameraVec"), CameraVec },
		  { TEXT("Color"), VertexColor },
		  { TEXT("Cover"), VertexColor },
		  { TEXT("VertexNormal"), VertexNormal },
		  { TEXT("CardUV"), CardUV },
		  { TEXT("CardMeta"), CardMeta },
		  { TEXT("Snow"), Graph.Vector(TEXT("SettledSnowColor"), FLinearColor::White) },
		  { TEXT("Winter"), Graph.Scalar(TEXT("SeasonWinter"), 0.0f) },
		  { TEXT("Autumn"), Graph.Scalar(TEXT("SeasonAutumn"), 0.0f) },
		  { TEXT("Saturation"), Graph.Scalar(TEXT("Saturation"), 0.45f) },
		  { TEXT("Albedo"), Graph.Scalar(TEXT("Albedo"), 0.55f) },
		  { TEXT("HazeDesaturation"), Graph.Scalar(TEXT("HazeDesaturation"), 0.5f) },
		  { TEXT("Haze"), Graph.Scalar(TEXT("Haze"), 0.5f) },
		  { TEXT("WeatherFogStrength"), Graph.Scalar(TEXT("WeatherFogStrength"), 0.0f) },
		  { TEXT("FadeStart"), FadeStartParam },
		  { TEXT("FadeEnd"), Graph.Scalar(TEXT("FadeEndCm"), 470000.0f) },
		  { TEXT("Horizon"), Horizon } });
	// VertexColor alpha (output 4) carries winter snow cover; Color reads RGB.
	Eval->Inputs[4].Input.Connect(4, VertexColor);
	Eval->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcSnowShading.ush"));
	Eval->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcAutumnMeadow.ush"));
	Eval->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcFarTerrain.ush"));
	Eval->AdditionalOutputs.Add({ TEXT("OutWorldNormal"), CMOT_Float3 });
	Eval->AdditionalOutputs.Add({ TEXT("OutEmissive"), CMOT_Float3 });
	Eval->AdditionalOutputs.Add({ TEXT("OutOpacityMask"), CMOT_Float1 });
	Eval->RebuildOutputs();

	UMaterialEditorOnlyData& Inputs = *Material->GetEditorOnlyData();
	Inputs.BaseColor.Connect(0, Eval);
	Inputs.Normal.Connect(1, Eval);
	Inputs.EmissiveColor.Connect(2, Eval);
	Inputs.OpacityMask.Connect(3, Eval);
	Inputs.Roughness.Connect(0, Graph.Scalar(TEXT("Roughness"), 0.94f));
	Inputs.Specular.Connect(0, Graph.Scalar(TEXT("Specular"), 0.08f));
	Inputs.WorldPositionOffset.Connect(0, Wpo);

	if (!UAcWorldMaterialWeatherLibrary::SetWeatherExemption(Material, TEXT("distant-terrain")))
	{
		return false;
	}
	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, Material, *Filename, Args);
	UE_LOG(LogAcStarSkyGen, Display, TEXT("%s %s"), bSaved ? TEXT("Generated") : TEXT("FAILED"), *PackageName);
	return bSaved;
}

// ---- M_AcSunRays: crepuscular rays from the sun's screen position (UAcLightingController) ---------
// Runs before bloom, after TSR/TAA, on the resolved image, so the rays are stable from frame to
// frame: the engine's light-shaft pass works on the jittered image before TSR and shimmered (it
// also drew a blocky square at its default half resolution). Each pixel marches toward the sun and
// gathers only bright SKY -- the far depth, which the volumetric clouds also leave -- so trees,
// roofs and the dark undersides of clouds cut rays out of the light streaming past them. The march
// start is offset by a fixed (not per-frame) dither, so the sample rings do not band and nothing
// flickers. SunDirection points toward the sun in world space; 0 Strength leaves the image alone.
//
// What makes it read as rays and not as bloom: every sample is a BOUNDED 0..1 "open bright sky"
// mask, and only sky within SourceRadius of the sun is a source. Gathering raw HDR color let the
// sun disc (orders of magnitude brighter than the sky) dominate every march that reached it, so
// each pixel got the same disc value scaled by distance -- a smooth radial glow -- and occluders
// only showed when they covered the disc itself. With the mask bounded, the disc counts as one
// more bright pixel and the angular pattern of gaps in front of the sun becomes the streaks.
// Brightness is measured RELATIVE to the open sky on two rings just outside the sun disc: scene
// color here sits far above display range, and the engine's eye-adaptation value did not match
// what reached the screen, so absolute units left the rays either invisible or all-bloom.
// Threshold is the fraction of that sky brightness a sample needs to feed the rays, and Strength
// the fraction of it the rays add. Every pixel reads the same ring taps, so the reference is
// uniform across the frame and moves only as the sky around the sun does.
//
// Cost: only sky within SourceRadius of the sun feeds the rays, so each pixel marches just the
// stretch of its ray inside that disc (t from the pixel at 0 to the sun at 1). Decay and the
// normalization keep the full-march meaning -- the weight falls by Decay every 1/64 of the march,
// and the sum is divided by the whole march's weight -- so a pixel far from the sun, whose clipped
// stretch is a small part of its march, still gets proportionally fainter rays. Every pixel then
// samples the same small region around the sun, which also keeps the texture cache warm.
static const TCHAR* SunRaysCode()
{
	return TEXT(R"HLSL(
float3 scene = Scene.rgb;
if (Strength <= 0.0 || Length <= 0.0)
{
    return scene;
}
float4 clip = mul(float4(SunDirection, 0.0), ResolvedView.TranslatedWorldToClip);
if (clip.w <= 0.0)
{
    return scene;
}
float2 sunUV = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
float2 uv = GetViewportUV(Parameters);
float2 aspect = float2(ViewSize.x / max(ViewSize.y, 1.0), 1.0);
float source = max(SourceRadius, 1e-3);
// Fade out as the sun leaves the frame, so the rays do not pop off at the edge.
float offscreen = length(max(abs(sunUV - 0.5) - 0.5, 0.0) * aspect);
float onScreen = saturate(1.0 - offscreen / source);
if (onScreen <= 0.0)
{
    return scene;
}
const float3 LUMA = float3(0.3, 0.59, 0.11);
// The reference is a geometric mean, so a tap that lands on the disc (a narrow field of view, or
// the disc at the frame edge) moves it a little instead of by the disc's thousands-fold
// brightness. Taps off the frame are skipped: a clamped lookup reads the edge pixel, which can be
// the disc itself, and which one it is changes with each frame's jitter (a flickering blow-out).
float logSum = 0.0;
float refCount = 0.0;
for (int r = 0; r < 8; r++)
{
    // Alternate the inner and outer ring, 45 degrees apart.
    float angle = r * 0.785398;
    float2 q = sunUV + float2(cos(angle), sin(angle)) * ((r & 1) ? 0.12 : 0.05) / aspect;
    float inside = all(q == saturate(q)) ? 1.0 : 0.0;
    float3 c = SceneTextureLookup(ClampSceneTextureUV(ViewportUVToSceneTextureUV(q, 14), 14), 14, false).rgb;
    float depth = SceneTextureLookup(ClampSceneTextureUV(ViewportUVToSceneTextureUV(q, 1), 1), 1, false).r;
    float sky = step(SkyDepth, depth) * inside;
    logSum += log(max(dot(c, LUMA), 1e-6)) * sky;
    refCount += sky;
}
if (refCount < 0.5)
{
    // No open sky around the sun on screen: nothing to stream from.
    return scene;
}
float reference = exp(logSum / refCount);
float span = length((sunUV - uv) * aspect);
float t0 = max(0.0, 1.0 - source / max(span, 1e-5));
float t1 = max(Length, 1e-4);
if (t1 <= t0)
{
    // The march stops short of the disc around the sun.
    return scene;
}
const int SAMPLES = 32;
float dt = (t1 - t0) / SAMPLES;
float k = 64.0 * log(clamp(Decay, 1e-4, 1.0)) / t1;
float full = abs(k) > 1e-5 ? (exp(k * t1) - 1.0) / k : t1;
float2 pixel = uv * ViewSize;
float dither = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
float rays = 0.0;
float knee = max(1.0 - Threshold, 0.05);
for (int i = 0; i < SAMPLES; i++)
{
    float t = t0 + (i + dither) * dt;
    float2 p = uv + (sunUV - uv) * t;
    // Past the frame edge there is no sky to read (the lookup would repeat the edge pixel), so
    // those samples add nothing and the rays fade as the sun leaves the frame.
    float inside = all(p == saturate(p)) ? 1.0 : 0.0;
    float3 c = SceneTextureLookup(ClampSceneTextureUV(ViewportUVToSceneTextureUV(p, 14), 14), 14, false).rgb;
    float depth = SceneTextureLookup(ClampSceneTextureUV(ViewportUVToSceneTextureUV(p, 1), 1), 1, false).r;
    float sky = step(SkyDepth, depth) * inside;
    float bright = saturate((dot(c, LUMA) / reference - Threshold) / knee);
    float proximity = saturate(1.0 - span * (1.0 - t) / source);
    rays += bright * sky * proximity * proximity * exp(k * t);
}
rays = pow(saturate(rays * dt / full), Contrast);
return scene + Tint * (rays * Strength * onScreen * reference);
)HLSL");
}

// ---- M_AcStars: the retail star layer (Classic / Restored) ----------------------------------------
// The star tile sampled with the retail UVs (the box tiles it 4.2x per face; the texture wraps),
// scaled by the live boost and the client's fade. Additive, so only the dots add light.
static const TCHAR* RetailStarCode()
{
	return TEXT(R"HLSL(
float3 stars = Texture2DSample(StarTexture, StarTextureSampler, UV).rgb;
return stars * EmissiveBoost * Opacity;
)HLSL");
}

// ---- M_AcSkyStarsRemastered: the authored catalogue as points (Remastered) -------------------------
// Each star is a zero-size quad on the unit sphere; the vertex stage expands it to a screen-constant
// footprint so a star stays a point at any resolution. Bright stars grow a little and get room for
// their sparkle spikes. The sizing below is shared verbatim by both stages.
static const TCHAR* StarOffsetCode()
{
	return TEXT(R"HLSL(
float flux = Star.x;
float size = 1.0 + 0.9 * saturate(log10(1.0 + flux * 10.0) * 0.5);
float quad = flux > 0.8 ? 4.0 : 1.6;
float pixel = 2.0 * TanHalfFov.y / max(ViewSize.y, 1.0);
float extent = SkyDistance * pixel * RadiusPixels * size * quad;
return (Corner.x * Right + Corner.y * Up) * extent;
)HLSL");
}

// The point itself: a Gaussian core, cross spikes on the brightest stars, scintillation (twinkle)
// that strengthens toward the horizon and turns chromatic there, a twilight limit so faint stars
// appear last and leave first, and moon glare that washes out the faint stars near a bright moon.
// Auberean's moons are up for nearly the whole dark window, so the sky-wide part stays small.
// Vector parameters reach a Custom node as float3, so each moon's weight travels as its own scalar.
static const TCHAR* StarColorCode()
{
	return TEXT(R"HLSL(
float flux = Star.x;
float seed = Star.y;
float quad = flux > 0.8 ? 4.0 : 1.6;
float2 p = Corner * quad;
float core = exp(-dot(p, p) * 2.8);
float spikes = 0.0;
if (flux > 0.8)
{
    float strength = saturate(log10(flux / 0.8) * 0.7 + 0.35);
    spikes = strength * 0.35 * (exp(-abs(p.x) * 1.6) * exp(-p.y * p.y * 40.0) +
                                exp(-abs(p.y) * 1.6) * exp(-p.x * p.x * 40.0));
}
float3 dir = normalize(-ViewDirection);
float low = 1.0 - saturate(dir.z);
float amplitude = Twinkle * (0.1 + 0.55 * low * low * low);
float t = Time * 1.7 + seed * 97.0;
float n = sin(t * 6.1) * 0.5 + sin(t * 2.3 + seed * 13.0) * 0.3 + sin(t * 11.7 + seed * 5.0) * 0.2;
float twinkle = max(0.0, 1.0 + amplitude * n);
float3 chroma = 1.0 + amplitude * 0.6 * saturate(low * 2.0) *
    float3(sin(t * 7.3), sin(t * 7.3 + 2.1), sin(t * 7.3 + 4.2));
float threshold = clamp(0.1 + 0.32 * -log10(max(flux, 1e-4)), 0.02, 0.95);
float glare = 0.0;
if (MoonWeightA > 0.0)
{
    float a = acos(clamp(dot(dir, normalize(MoonA)), -1.0, 1.0)) / 0.12;
    glare += MoonWeightA * (0.03 + 0.35 / (1.0 + a * a));
}
if (MoonWeightB > 0.0)
{
    float b = acos(clamp(dot(dir, normalize(MoonB)), -1.0, 1.0)) / 0.12;
    glare += MoonWeightB * 0.6 * (0.03 + 0.35 / (1.0 + b * b));
}
threshold = saturate(threshold + glare);
float visible = smoothstep(threshold - 0.08, threshold + 0.08, Envelope);
// Displays compress the sky's 1000:1 flux range the way the eye does: shown ~ flux^Contrast.
float shown = pow(flux, Contrast);
// The authored sky is a full sphere; the ground hides its lower half, but never let it show
// through a gap below the horizon (a water edge, an unstreamed cell).
float horizon = smoothstep(-0.035, 0.01, dir.z);
return max(Color.rgb * chroma, 0.0) * shown * Brightness * visible * twinkle * horizon * (core + spikes);
)HLSL");
}

// ---- M_AcSkyDust: the galactic band on the sky sphere (Remastered) --------------------------------
// The sphere's local direction (UE axes, AC y mirrored) maps to the authored equirect map; the top
// mip only, so the longitude wrap has no derivative seam.
static const TCHAR* DustCode()
{
	return TEXT(R"HLSL(
float3 d = normalize(LocalPosition);
float3 ac = float3(d.x, -d.y, d.z);
float longitude = atan2(ac.y, ac.x);
float latitude = asin(clamp(ac.z, -1.0, 1.0));
float2 uv = float2(frac(longitude / 6.28318531 + 0.5), 0.5 - latitude / 3.14159265);
float horizon = smoothstep(-0.035, 0.01, normalize(-ViewDirection).z);
return Texture2DSampleLevel(DustTexture, DustTextureSampler, uv, 0).rgb * Brightness * horizon;
)HLSL");
}

// ---- M_AcSkyMeteor: a shooting star's streak (Remastered) -----------------------------------------
// UV.x runs start -> end, UV.y across. A hot head at Progress, a tail fading behind it, and for a
// fireball a softer train that glows along the path after the head has burned out.
static const TCHAR* MeteorCode()
{
	return TEXT(R"HLSL(
float behind = Progress - UV.x;
float tailLength = max(TailFraction, 1e-3);
float tail = behind >= 0.0 ? exp(-behind / (tailLength * 0.5)) * saturate(1.0 - behind / tailLength) : 0.0;
float head = exp(-(behind * behind) / 0.0004);
float across = exp(-UV.y * UV.y * 5.0);
float streak = (tail * 0.8 + head * 2.0) * across * Brightness;
float ends = saturate(UV.x * 8.0) * saturate((1.0 - UV.x) * 8.0);
float train = (UV.x <= Progress ? 1.0 : 0.0) * TrainFade * exp(-UV.y * UV.y * 1.5) * 0.5 * ends;
return Color.rgb * (streak + train);
)HLSL");
}

// ---- M_AcWinterGrade: winter's grade (UAcSeasonDomain's overlay, applied by UAcLightingController) -------
// After DOF, on the pre-exposed HDR image at render resolution, before the temporal upscaler. Its
// depth sky mask is hard, so it must run before TSR: after it, jittered silhouettes against the sky
// flip between the sky and ground grades every frame and shimmer (#8053). The season volume is
// disabled at zero strength.
static const TCHAR* WinterGradeCode()
{
	return TEXT(R"HLSL(
float3 C = Scene.rgb;
[branch] if (Strength <= 0.0)
{
    return C;
}
float3 Weights = float3(0.2126, 0.7152, 0.0722);
float L = dot(C, Weights);
float Lead = C.g - max(C.r, C.b);
float Green = saturate(Lead / max(L, 1e-4) * 3.0);
C = lerp(C, L.xxx, Green * GreenDesaturation * Strength);
// Keep detail in dark timbers against a bright field. Fade the bounce into the midtones and leave black black.
float Sky = step(SkyDepth, Depth.r) * SkyShare;
float Bounce = Day * (1.0 - Sky) * ShadowLift / (1.0 + 16.0 * max(L, 0.0));
C *= 1.0 + Bounce * Strength;
float Shadow = 1.0 - smoothstep(ShadowLow, ShadowHigh, L);
C *= lerp(float3(1.0, 1.0, 1.0), ShadowTint.rgb, Shadow * Strength * lerp(0.35, 1.0, Day));
// Preserve the warm side of the light at sunrise and sunset. Only pale the sky as the sun clears the horizon.
float Highlight = smoothstep(HighlightLow, HighlightHigh, L);
float SunUp = smoothstep(0.02, 0.36, SunHeight) * Day;
float LowSun = Day * (1.0 - smoothstep(0.18, 0.65, SunHeight));
C *= lerp(float3(1.0, 1.0, 1.0), HighlightTint.rgb, Highlight * Strength * Day);
C *= lerp(float3(1.0, 1.0, 1.0), LowSunTint.rgb, smoothstep(0.8, 6.0, L) * Strength * LowSun);
float3 Direction = normalize(-CameraVector);
float Low = 1.0 - smoothstep(0.0, HorizonHeight, Direction.z);
float Horizon = Sky * Low * HorizonAmount * Strength * SunUp;
float3 Pale = dot(C, Weights) * HorizonTint.rgb;
C = lerp(C, Pale, Horizon);
// Preserve the atmosphere's colour and sun disc inside the low sun's aureole. The cool horizon
// takes over toward the other side of the sky. Only the sky gets this lift, never a foreground silhouette.
float ToSun = dot(Direction, View.AtmosphereLightDirection[0].xyz);
float Aureole = Sky * smoothstep(0.57, 0.98, ToSun) * Day * (1.0 - smoothstep(0.26, 0.68, SunHeight));
C = lerp(C, Scene.rgb * SunGlowTint.rgb, Aureole * Strength);
float3 Balance = lerp(NightCool.rgb, Cool.rgb, Day);
C *= lerp(float3(1.0, 1.0, 1.0), Balance, Strength);
return C;
)HLSL");
}

// ---- M_AcHorizonFill: the ring past the streamed ground (UAcHorizonFill) --------------------------
// The atmosphere's own luminance looking just above the horizon in this pixel's compass direction,
// so the ring reads as the horizon sky wherever no ground stands in front of it. Translucent at
// full opacity rather than opaque: an opaque edge against the sky left a dark halo where the
// reduced-resolution volumetric clouds reconstruct against scene depth, and no cloud can stand in
// front of a ring below eye level. Per-pixel height fog covers it like the distant ground.
static const TCHAR* HorizonDirectionCode()
{
	return TEXT(R"HLSL(
float3 d = normalize(-ViewDirection);
return normalize(float3(d.xy, max(d.z, 0.01)));
)HLSL");
}

// The mesh supplies the large folded silhouette. Move whole columns in the vertex
// shader and let the finer, slanting rays slip slowly across them in the pixel shader.
static bool BuildWinterAurora()
{
	return BuildSkyMaterial(TEXT("M_AcWinterAurora"), BLEND_Additive, MTP_AfterDOF, [](const FAcSkyMaterialGraph& Graph)
	{
		UMaterialExpressionTextureCoordinate* Coordinates = Graph.TexCoord(0);
		UMaterialExpressionTextureCoordinate* Layer = Graph.TexCoord(1);
		UMaterialExpressionScalarParameter* Drift = Graph.Scalar(TEXT("Drift"), 0.0f);
		UMaterialExpressionCustom* Offset = Graph.Custom(TEXT("Winter aurora folds"), CMOT_Float3, TEXT(R"HLSL(
float t = Drift * 0.14;
float p = UV.x * 15.0 + Layer.x * 3.6;
float sway = 0.035 * sin(p - t) + 0.008 * sin(p * 2.3 + t);
float lift = 0.014 * sin(p + t) + 0.009 * sin(p * 2.6 - 1.3 * t);
// Depth scales the lateral motion. Lean towards a common point near the zenith.
return SkyDistance * float3(Layer.y * sway - UV.y * 0.051, UV.y * 0.025, lift);
)HLSL"), { { TEXT("UV"), Coordinates }, { TEXT("Layer"), Layer }, { TEXT("Drift"), Drift },
			{ TEXT("SkyDistance"), Graph.Scalar(TEXT("SkyDistance"), 0.0f) } });
		UMaterialExpressionCustom* Curtain = Graph.Custom(TEXT("Winter aurora rays"), CMOT_Float3, TEXT(R"HLSL(
float u = UV.x;
float v = UV.y;
float x = u + Layer.x * 0.71 + Drift * 0.0023;
float edge = smoothstep(0.0, 0.24, min(u, 1.0 - u));
float pulse = 0.54 + 0.28 * sin(24.0 * x - Drift * 0.17) + 0.18 * sin(51.0 * x + Drift * 0.09);
float fold = 0.085 + 1.5 * pulse * pulse;
float strand = x + 0.006 * v * sin(37.0 * x - Drift * 0.08) + 0.003 * sin(94.0 * x + Drift * 0.11);
float rays = 0.74 + 0.15 * sin(183.0 * strand) + 0.11 * sin(447.0 * strand)
    + 0.10 * sin(769.0 * strand + Drift * 0.19) + 0.085 * sin(1251.0 * strand);
float activity = smoothstep(0.45, 1.0, Strength);
float reach = lerp(0.76, 1.0, smoothstep(1.0, 1.35, Strength));
float h = v / (reach * (0.28 + 0.24 * pulse + 0.40 * rays));
float veil = smoothstep(0.0, max(fwidth(v), 0.003), v) * (1.0 - smoothstep(0.55, 1.0, h));
float3 hem = float3(0.24, 1.0, 0.026);
float3 green = lerp(hem, float3(0.002, 1.0, 0.13), smoothstep(0.0, 0.055, h));
float3 fringe = lerp(float3(0.49, 0.055, 0.92), float3(0.92, 0.025, 0.59), smoothstep(0.9, 1.35, Strength));
// A narrow continuous lower edge breaks up into rays as it climbs.
float rim = activity * exp2(-65.0 * h);
float3 light = green * exp2(-7.8 * h) + fringe * (0.17 * smoothstep(0.19, 0.58, h));
float3 glow = float3(0.001, 0.046, 0.021) * (1.0 - smoothstep(0.0, 0.56, h));
float weight = lerp(0.76, 0.48, Layer.x * 0.5);
weight *= lerp(0.32, 1.0, activity) * lerp(1.0, activity, saturate(Layer.x));
return (light * rays + hem * rim + glow) * (veil * 73.0 * Brightness * Strength * edge * fold * weight);
)HLSL"), { { TEXT("UV"), Coordinates }, { TEXT("Layer"), Layer }, { TEXT("Drift"), Drift },
			{ TEXT("Strength"), Graph.Scalar(TEXT("Strength"), 1.0f) },
			{ TEXT("Brightness"), Graph.Scalar(TEXT("Brightness"), 0.0f) } });
		Graph.Material.GetEditorOnlyData()->WorldPositionOffset.Connect(0, Offset);
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Curtain);
	});
}

static bool BuildWinterGrade()
{
	return BuildPostProcessMaterial(TEXT("M_AcWinterGrade"), BL_SceneColorAfterDOF, [](const FAcSkyMaterialGraph& Graph)
	{
		UMaterialExpressionSceneTexture* Scene = AddSkyExpression<UMaterialExpressionSceneTexture>(Graph.Material);
		Scene->SceneTextureId = PPI_PostProcessInput0;
		UMaterialExpressionSceneTexture* Depth = AddSkyExpression<UMaterialExpressionSceneTexture>(Graph.Material);
		Depth->SceneTextureId = PPI_SceneDepth;
		UMaterialExpressionCustom* Grade = Graph.Custom(
			TEXT("Winter grade: muted greens, cool shadows, a pale cool horizon"), CMOT_Float3, WinterGradeCode(),
			{ { TEXT("Scene"), Scene }, { TEXT("Depth"), Depth },
			  { TEXT("CameraVector"), AddSkyExpression<UMaterialExpressionCameraVectorWS>(Graph.Material) },
			  { TEXT("Strength"), Graph.Scalar(TEXT("Strength"), 0.0f) },
			  { TEXT("Day"), Graph.Scalar(TEXT("Day"), 1.0f) },
			  { TEXT("SunHeight"), Graph.Scalar(TEXT("SunHeight"), 1.0f) },
			  { TEXT("ShadowLift"), Graph.Scalar(TEXT("ShadowLift"), 10.0f) },
			  { TEXT("LowSunTint"), Graph.Vector(TEXT("LowSunTint"), FLinearColor(1.62f, 1.07f, 0.60f)) },
			  { TEXT("SunGlowTint"), Graph.Vector(TEXT("SunGlowTint"), FLinearColor(1.95f, 1.32f, 0.82f)) },
			  { TEXT("GreenDesaturation"), Graph.Scalar(TEXT("GreenDesaturation"), 0.6f) },
			  { TEXT("ShadowLow"), Graph.Scalar(TEXT("ShadowLow"), 0.0f) },
			  { TEXT("ShadowHigh"), Graph.Scalar(TEXT("ShadowHigh"), 12.0f) },
			  { TEXT("ShadowTint"), Graph.Vector(TEXT("ShadowTint"), FLinearColor(0.92f, 0.965f, 1.09f)) },
			  { TEXT("HighlightLow"), Graph.Scalar(TEXT("HighlightLow"), 9.0f) },
			  { TEXT("HighlightHigh"), Graph.Scalar(TEXT("HighlightHigh"), 40.0f) },
			  { TEXT("HighlightTint"), Graph.Vector(TEXT("HighlightTint"), FLinearColor(0.81f, 0.76f, 0.72f)) },
			  { TEXT("SkyDepth"), Graph.Scalar(TEXT("SkyDepth"), 1000000.0f) },
			  { TEXT("SkyShare"), Graph.Scalar(TEXT("SkyShare"), 1.0f) },
			  { TEXT("HorizonHeight"), Graph.Scalar(TEXT("HorizonHeight"), 0.85f) },
			  { TEXT("HorizonAmount"), Graph.Scalar(TEXT("HorizonAmount"), 0.88f) },
			  { TEXT("HorizonTint"), Graph.Vector(TEXT("HorizonTint"), FLinearColor(1.8f, 2.36f, 3.72f)) },
			  // Stay neutral at night (#8395): UAcSeasonDomain::WinterAmbientTintNight cancels AC's purple night
			  // ambient on the SkyLight itself so unlit falling snow, moonlight and lamps do not turn green.
			  { TEXT("NightCool"), Graph.Vector(TEXT("NightCool"), FLinearColor(1.0f, 1.0f, 1.0f)) },
			  { TEXT("Cool"), Graph.Vector(TEXT("Cool"), FLinearColor(0.97f, 0.99f, 1.03f)) } });
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Grade);
	});
}

// ---- M_AcUngradedEffects: keeps After DOF effects out of the Winter grade (UAcLightingController) --------
// Passes the After DOF translucency layer through unchanged. The engine composes that layer after the
// BL_SceneColorAfterDOF materials whenever a BL_TranslucencyAfterDOF material is present, whatever the depth
// of field setting, so the grade recolours the world and never a spell in front of it (#10073).
static bool BuildUngradedEffects()
{
	return BuildPostProcessMaterial(TEXT("M_AcUngradedEffects"), BL_TranslucencyAfterDOF, [](const FAcSkyMaterialGraph& Graph)
	{
		// The layer's alpha is how much of the scene shows through it.
		Graph.Material.BlendableOutputAlpha = true;
		UMaterialExpressionSceneTexture* Layer = AddSkyExpression<UMaterialExpressionSceneTexture>(Graph.Material);
		Layer->SceneTextureId = PPI_PostProcessInput1;
		UMaterialExpressionCustom* Alpha = Graph.Custom(TEXT("Layer alpha"), CMOT_Float1, TEXT("return Layer.a;"),
			{ { TEXT("Layer"), Layer } });
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Layer);
		Graph.Material.GetEditorOnlyData()->Opacity.Connect(0, Alpha);
	});
}

// ---- M_AcVolumetricCloud: dual-layer phase-driven volumetric clouds (UAcWeatherDomain, #8814) ----
// Volume material using the shared 2D macro coverage field in AcCloudField.ush (also shared by
// simulated directional cloud shadows in #8815) plus UE's cooked 3D Perlin-Worley shape and
// erosion volumes. Evaluates a lower cumulus/stratus/cumulonimbus deck and an independent upper
// wispy cirrus veil in one raymarch, with conservative-density empty-space skipping.
static bool BuildVolumetricCloudMaterial()
{
	const TCHAR* const AssetName = TEXT("M_AcVolumetricCloud");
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
	UVolumeTexture* ShapeTex = LoadObject<UVolumeTexture>(nullptr,
		TEXT("/Engine/EngineSky/VolumetricClouds/T_VolumeNoiseShape128.T_VolumeNoiseShape128"));
	UVolumeTexture* ErosionTex = LoadObject<UVolumeTexture>(nullptr,
		TEXT("/Engine/EngineSky/VolumetricClouds/T_VolumeNoiseErosion32.T_VolumeNoiseErosion32"));
	if (!ShapeTex || !ErosionTex)
	{
		UE_LOG(LogAcStarSkyGen, Error, TEXT("M_AcVolumetricCloud: missing engine cloud volume textures"));
		return false;
	}

	Material->GetExpressionCollection().Empty();
	Material->MaterialDomain = MD_Volume;
	Material->BlendMode = BLEND_Additive;
	Material->SetShadingModel(MSM_DefaultLit);
	Material->bUsedWithVolumetricCloud = true;

	const FAcSkyMaterialGraph Graph{ *Material };
	UMaterialExpressionWorldPosition* WorldPos = AddSkyExpression<UMaterialExpressionWorldPosition>(*Material);
	UMaterialExpressionCameraPositionWS* CameraPos = AddSkyExpression<UMaterialExpressionCameraPositionWS>(*Material);
	UMaterialExpressionCloudSampleAttribute* CloudAttr = AddSkyExpression<UMaterialExpressionCloudSampleAttribute>(*Material);
	UMaterialExpressionVectorParameter* CloudTravel = Graph.Vector(TEXT("CloudTravel"), FLinearColor(0.0f, 0.0f, 900000.0f));
	UMaterialExpressionVectorParameter* WindDirection = Graph.Vector(TEXT("WindDirection"), FLinearColor(0.819f, 0.574f, 0.0f));
	UMaterialExpressionScalarParameter* Coverage = Graph.Scalar(TEXT("Coverage"), 0.38f);
	UMaterialExpressionScalarParameter* CloudType = Graph.Scalar(TEXT("CloudType"), 0.25f);
	UMaterialExpressionScalarParameter* Density = Graph.Scalar(TEXT("Density"), 0.028f);
	UMaterialExpressionScalarParameter* Erosion = Graph.Scalar(TEXT("Erosion"), 0.78f);
	UMaterialExpressionScalarParameter* LowerTopFrac = Graph.Scalar(TEXT("LowerTopFrac"), 0.48f);
	UMaterialExpressionScalarParameter* AnvilStrength = Graph.Scalar(TEXT("AnvilStrength"), 0.0f);
	UMaterialExpressionScalarParameter* CirrusAmount = Graph.Scalar(TEXT("CirrusAmount"), 0.35f);
	UMaterialExpressionVectorParameter* BaseAlbedo = Graph.Vector(TEXT("BaseAlbedo"), FLinearColor(0.90f, 0.92f, 0.95f));
	UMaterialExpressionVectorParameter* TopAlbedo = Graph.Vector(TEXT("TopAlbedo"), FLinearColor(0.99f, 0.99f, 1.0f));
	UMaterialExpressionScalarParameter* UndersideAO = Graph.Scalar(TEXT("UndersideAO"), 0.72f);
	UMaterialExpressionScalarParameter* PhaseG = Graph.Scalar(TEXT("PhaseG"), 0.68f);
	UMaterialExpressionScalarParameter* PhaseG2 = Graph.Scalar(TEXT("PhaseG2"), -0.28f);
	UMaterialExpressionScalarParameter* PhaseBlend = Graph.Scalar(TEXT("PhaseBlend"), 0.55f);
	UMaterialExpressionScalarParameter* MultiScatterContribution = Graph.Scalar(TEXT("MultiScatterContribution"), 0.72f);
	UMaterialExpressionScalarParameter* MultiScatterOcclusion = Graph.Scalar(TEXT("MultiScatterOcclusion"), 0.42f);
	UMaterialExpressionScalarParameter* MultiScatterEccentricity = Graph.Scalar(TEXT("MultiScatterEccentricity"), 0.55f);
	UMaterialExpressionVectorParameter* LightningFlashPosKm = Graph.Vector(TEXT("LightningFlashPosKm"), FLinearColor::Black);
	UMaterialExpressionScalarParameter* LightningFlashIntensity = Graph.Scalar(TEXT("LightningFlashIntensity"), 0.0f);
	UMaterialExpressionVectorParameter* LightningFlashAxis = Graph.Vector(TEXT("LightningFlashAxis"), FLinearColor(0.0f, 0.0f, 5.2f, 0.0f));
	UMaterialExpressionScalarParameter* LightningFlashCore = Graph.Scalar(TEXT("LightningFlashCore"), 0.0f);
	UMaterialExpressionVectorParameter* HorizonMistColor = Graph.Vector(TEXT("HorizonMistColor"), FLinearColor(0.45f, 0.50f, 0.55f));
	UMaterialExpressionScalarParameter* HorizonMistStrength = Graph.Scalar(TEXT("HorizonMistStrength"), 0.0f);
	UMaterialExpressionScalarParameter* CloudFastPath = Graph.Scalar(TEXT("CloudFastPath"), 1.0f);

	UMaterialExpressionTextureObject* ShapeVolume = AddSkyExpression<UMaterialExpressionTextureObject>(*Material);
	ShapeVolume->Texture = ShapeTex;
	ShapeVolume->AutoSetSampleType();
	UMaterialExpressionTextureObject* ErosionVolume = AddSkyExpression<UMaterialExpressionTextureObject>(*Material);
	ErosionVolume->Texture = ErosionTex;
	ErosionVolume->AutoSetSampleType();

	// Conservative 2D macro evaluation: skips 3D fetches and leaps across empty sky/inter-layer/horizon gaps.
	UMaterialExpressionCustom* Conservative = Graph.Custom(
		TEXT("Volumetric clouds: conservative 2D macro coverage and height envelope"),
		CMOT_Float4,
		TEXT("return AcCloudEvaluateConservative(WorldPos, CameraPos, NormAltitude, ")
		TEXT("CloudTravel.xy, CloudTravel.z, Coverage, CloudType, LowerTopFrac, AnvilStrength, ")
		TEXT("CirrusAmount, WindDirection.xy, CloudFastPath);"),
		{ { TEXT("WorldPos"), WorldPos },
		  { TEXT("CameraPos"), CameraPos },
		  { TEXT("NormAltitude"), CloudAttr },
		  { TEXT("CloudTravel"), CloudTravel },
		  { TEXT("WindDirection"), WindDirection },
		  { TEXT("Coverage"), Coverage },
		  { TEXT("CloudType"), CloudType },
		  { TEXT("LowerTopFrac"), LowerTopFrac },
		  { TEXT("AnvilStrength"), AnvilStrength },
		  { TEXT("CirrusAmount"), CirrusAmount },
		  { TEXT("CloudFastPath"), CloudFastPath } });
	// Output 2 of CloudSampleAttribute is NormAltitudeInLayer (guarded for non-cloud passes).
	Conservative->Inputs[2].Input.Connect(2, CloudAttr);
	Conservative->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcCloudField.ush"));

	UMaterialExpressionVolumetricAdvancedMaterialOutput* VolOut =
		AddSkyExpression<UMaterialExpressionVolumetricAdvancedMaterialOutput>(*Material);
	VolOut->PerSamplePhaseEvaluation = false;
	VolOut->MultiScatteringApproximationOctaveCount = 2;
	VolOut->bGroundContribution = false;
	VolOut->bGrayScaleMaterial = false;
	VolOut->bRayMarchVolumeShadow = true;
	VolOut->bClampMultiScatteringContribution = true;
	VolOut->PhaseG.Connect(0, PhaseG);
	VolOut->PhaseG2.Connect(0, PhaseG2);
	VolOut->PhaseBlend.Connect(0, PhaseBlend);
	VolOut->MultiScatteringContribution.Connect(0, MultiScatterContribution);
	VolOut->MultiScatteringOcclusion.Connect(0, MultiScatterOcclusion);
	VolOut->MultiScatteringEccentricity.Connect(0, MultiScatterEccentricity);
	VolOut->ConservativeDensity.Connect(0, Conservative);

	// Main volume evaluation consumes cached conservative data (output 1 = float4).
	UMaterialExpressionVolumetricAdvancedMaterialInput* VolIn =
		AddSkyExpression<UMaterialExpressionVolumetricAdvancedMaterialInput>(*Material);
	UMaterialExpressionCustom* Eval = Graph.Custom(
		TEXT("Volumetric clouds: dual-layer 3D shaping, albedo gradient, AO and sheet lightning"),
		CMOT_Float3,
		TEXT("float3 Extinction = 0.0f;\n")
		TEXT("float3 Albedo = 1.0f;\n")
		TEXT("float3 Emissive = 0.0f;\n")
		TEXT("float AO = 1.0f;\n")
		TEXT("AcCloudEvaluateVolume(WorldPos, CameraPos, NormAltitude, ConservativeData, ")
		TEXT("ShapeVolume, ShapeVolumeSampler, ErosionVolume, ErosionVolumeSampler, ")
		TEXT("CloudTravel.xy, CloudTravel.z, WindDirection.z, CloudType, Density, Erosion, AnvilStrength, ")
		TEXT("BaseAlbedo, TopAlbedo, UndersideAO, float4(LightningFlashPosKm, LightningFlashIntensity), ")
		TEXT("float4(LightningFlashAxis, LightningFlashCore), ")
		TEXT("HorizonMistColor, HorizonMistStrength, Extinction, Albedo, Emissive, AO);\n")
		TEXT("OutAlbedo = Albedo;\n")
		TEXT("OutEmissive = Emissive;\n")
		TEXT("OutAO = AO;\n")
		TEXT("return Extinction;"),
		{ { TEXT("WorldPos"), WorldPos },
		  { TEXT("CameraPos"), CameraPos },
		  { TEXT("NormAltitude"), CloudAttr },
		  { TEXT("ConservativeData"), VolIn },
		  { TEXT("ShapeVolume"), ShapeVolume },
		  { TEXT("ErosionVolume"), ErosionVolume },
		  { TEXT("CloudTravel"), CloudTravel },
		  { TEXT("WindDirection"), WindDirection },
		  { TEXT("CloudType"), CloudType },
		  { TEXT("Density"), Density },
		  { TEXT("Erosion"), Erosion },
		  { TEXT("AnvilStrength"), AnvilStrength },
		  { TEXT("BaseAlbedo"), BaseAlbedo },
		  { TEXT("TopAlbedo"), TopAlbedo },
		  { TEXT("UndersideAO"), UndersideAO },
		  { TEXT("LightningFlashPosKm"), LightningFlashPosKm },
		  { TEXT("LightningFlashIntensity"), LightningFlashIntensity },
		  { TEXT("LightningFlashAxis"), LightningFlashAxis },
		  { TEXT("LightningFlashCore"), LightningFlashCore },
		  { TEXT("HorizonMistColor"), HorizonMistColor },
		  { TEXT("HorizonMistStrength"), HorizonMistStrength } });
	// Reconnect NormAltitude (output 2) and ConservativeData (output 1 = float4).
	Eval->Inputs[2].Input.Connect(2, CloudAttr);
	Eval->Inputs[3].Input.Connect(1, VolIn);
	Eval->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcCloudField.ush"));
	Eval->AdditionalOutputs.Add({ TEXT("OutAlbedo"), CMOT_Float3 });
	Eval->AdditionalOutputs.Add({ TEXT("OutEmissive"), CMOT_Float3 });
	Eval->AdditionalOutputs.Add({ TEXT("OutAO"), CMOT_Float1 });
	Eval->RebuildOutputs();

	UMaterialEditorOnlyData& Inputs = *Material->GetEditorOnlyData();
	Inputs.SubsurfaceColor.Connect(0, Eval); // Extinction in MD_Volume (VolumetricCloud.usf)
	Inputs.BaseColor.Connect(1, Eval);       // OutAlbedo
	Inputs.EmissiveColor.Connect(2, Eval);   // OutEmissive (sheet lightning)
	Inputs.AmbientOcclusion.Connect(3, Eval); // OutAO (per-deck underside occlusion)

	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, Material, *Filename, Args);
	UE_LOG(LogAcStarSkyGen, Display, TEXT("%s %s"), bSaved ? TEXT("Generated") : TEXT("FAILED"), *PackageName);
	return bSaved;
}

// ---- M_AcCloudShadows: simulated rolling cloud shadows (UAcLightingController, #8815) ----
// Light function material attached to the overworld geometry directional sun light(s).
// Reuses AcCloudEvaluateShadow in AcCloudField.ush so rolling ground shadows stay 1:1 locked to
// M_AcVolumetricCloud's sky gaps with zero volumetric shadow raymarching cost.
static bool BuildCloudShadowMaterial()
{
	const TCHAR* const AssetName = TEXT("M_AcCloudShadows");
	const FString PackageName = FString(SkyPackageRoot) + AssetName;
	UMaterial* Material = LoadObject<UMaterial>(nullptr, *(PackageName + TEXT(".") + AssetName));
	UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(*PackageName);
	const bool bCreated = !Material;
	if (!Material)
	{
		Material = NewObject<UMaterial>(Package, AssetName, RF_Public | RF_Standalone);
	}
	UVolumeTexture* ShapeTex = LoadObject<UVolumeTexture>(nullptr,
		TEXT("/Engine/EngineSky/VolumetricClouds/T_VolumeNoiseShape128.T_VolumeNoiseShape128"));
	if (!ShapeTex)
	{
		UE_LOG(LogAcStarSkyGen, Error, TEXT("M_AcCloudShadows: missing T_VolumeNoiseShape128"));
		return false;
	}

	Material->GetExpressionCollection().Empty();
	Material->MaterialDomain = MD_LightFunction;
	Material->BlendMode = BLEND_Opaque;
	Material->SetShadingModel(MSM_Unlit);

	const FAcSkyMaterialGraph Graph{ *Material };
	UMaterialExpressionWorldPosition* WorldPos = AddSkyExpression<UMaterialExpressionWorldPosition>(*Material);
	UMaterialExpressionCameraPositionWS* CameraPos = AddSkyExpression<UMaterialExpressionCameraPositionWS>(*Material);
	UMaterialExpressionTextureObject* ShapeVolume = AddSkyExpression<UMaterialExpressionTextureObject>(*Material);
	ShapeVolume->Texture = ShapeTex;
	ShapeVolume->AutoSetSampleType();
	UMaterialExpressionVectorParameter* CloudTravel = Graph.Vector(
		TEXT("CloudTravel"), FLinearColor(0.0f, 0.0f, 620000.0f, 0.0f));
	UMaterialExpressionVectorParameter* SunDirection = Graph.Vector(
		TEXT("SunDirection"), FLinearColor(0.0f, 0.0f, 1.0f, 0.0f));
	UMaterialExpressionVectorParameter* WindDirection = Graph.Vector(
		TEXT("WindDirection"), FLinearColor(0.819f, 0.574f, 0.0f, 0.0f));
	UMaterialExpressionScalarParameter* Coverage = Graph.Scalar(TEXT("Coverage"), 0.0f);
	UMaterialExpressionScalarParameter* CloudType = Graph.Scalar(TEXT("CloudType"), 0.25f);
	UMaterialExpressionScalarParameter* AnvilStrength = Graph.Scalar(TEXT("AnvilStrength"), 0.0f);
	UMaterialExpressionScalarParameter* CloudShadowHeightCm = Graph.Scalar(TEXT("CloudShadowHeightCm"), 280000.0f);
	UMaterialExpressionScalarParameter* CloudShadowThicknessCm = Graph.Scalar(TEXT("CloudShadowThicknessCm"), 450000.0f);
	UMaterialExpressionScalarParameter* ShadowStrength = Graph.Scalar(TEXT("ShadowStrength"), 0.0f);
	UMaterialExpressionScalarParameter* ShadowMinTransmittance = Graph.Scalar(TEXT("ShadowMinTransmittance"), 0.12f);
	UMaterialExpressionScalarParameter* CloudShadowFadeCm = Graph.Scalar(TEXT("CloudShadowFadeCm"), 800000.0f);
	UMaterialExpressionScalarParameter* CloudFastPath = Graph.Scalar(TEXT("CloudFastPath"), 1.0f);

	UMaterialExpressionCustom* Eval = Graph.Custom(
		TEXT("Simulated directional cloud shadows locked to AcCloudField.ush (#8815)"),
		CMOT_Float3,
		TEXT("return AcCloudEvaluateShadow(WorldPos, CameraPos, ShapeVolume, ShapeVolumeSampler, CloudTravel.xy, ")
		TEXT("CloudTravel.z, WindDirection.z, Coverage, CloudType, AnvilStrength, WindDirection.xy, ")
		TEXT("SunDirection.xyz, CloudShadowHeightCm, CloudShadowThicknessCm, ShadowStrength, ShadowMinTransmittance, ")
		TEXT("CloudShadowFadeCm, CloudFastPath);"),
		{ { TEXT("WorldPos"), WorldPos },
		  { TEXT("CameraPos"), CameraPos },
		  { TEXT("ShapeVolume"), ShapeVolume },
		  { TEXT("CloudTravel"), CloudTravel },
		  { TEXT("SunDirection"), SunDirection },
		  { TEXT("WindDirection"), WindDirection },
		  { TEXT("Coverage"), Coverage },
		  { TEXT("CloudType"), CloudType },
		  { TEXT("AnvilStrength"), AnvilStrength },
		  { TEXT("CloudShadowHeightCm"), CloudShadowHeightCm },
		  { TEXT("CloudShadowThicknessCm"), CloudShadowThicknessCm },
		  { TEXT("ShadowStrength"), ShadowStrength },
		  { TEXT("ShadowMinTransmittance"), ShadowMinTransmittance },
		  { TEXT("CloudShadowFadeCm"), CloudShadowFadeCm },
		  { TEXT("CloudFastPath"), CloudFastPath } });
	Eval->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcCloudField.ush"));
	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Eval);

	Material->PostEditChange();
	Material->MarkPackageDirty();
	if (bCreated)
	{
		FAssetRegistryModule::AssetCreated(Material);
	}
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, Material, *Filename, Args);
	UE_LOG(LogAcStarSkyGen, Display, TEXT("%s %s"), bSaved ? TEXT("Generated") : TEXT("FAILED"), *PackageName);
	return bSaved;
}

int32 UAcStarSkyAssetGenCommandlet::Main(const FString& Params)
{
	if (FParse::Param(*Params, TEXT("AuroraOnly")))
	{
		return BuildWinterAurora() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("FarTerrainOnly")))
	{
		return (BuildFarTerrainMaterial() && BuildFarForestCardsMaterial()) ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("FarForestCardsOnly")))
	{
		return BuildFarForestCardsMaterial() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("RainCurtainOnly")))
	{
		return BuildRainCurtainMaterial() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("RainbowOnly")))
	{
		return BuildRainbowMaterial() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("GroundWindWispOnly")))
	{
		return BuildGroundWindWispMaterial() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("WinterGradeOnly")))
	{
		return BuildWinterGrade() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("UngradedEffectsOnly")))
	{
		return BuildUngradedEffects() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("VolumetricCloudOnly")))
	{
		return BuildVolumetricCloudMaterial() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("CloudShadowsOnly")))
	{
		return BuildCloudShadowMaterial() ? 0 : 1;
	}
	if (FParse::Param(*Params, TEXT("LightningBoltOnly")))
	{
		return BuildLightningBoltMaterial() ? 0 : 1;
	}
	bool bOk = true;
	bOk &= BuildFarTerrainMaterial();
	bOk &= BuildFarForestCardsMaterial();
	bOk &= BuildVolumetricCloudMaterial();
	bOk &= BuildCloudShadowMaterial();
	bOk &= BuildLightningBoltMaterial();
	bOk &= BuildRainCurtainMaterial();
	bOk &= BuildRainbowMaterial();
	bOk &= BuildGroundWindWispMaterial();
	bOk &= BuildWinterAurora();
	bOk &= BuildSkyMaterial(TEXT("M_AcHorizonFill"), BLEND_Translucent, MTP_BeforeDOF, [](const FAcSkyMaterialGraph& Graph)
	{
		UMaterialExpressionCustom* Direction = Graph.Custom(
			TEXT("Horizon fill: this compass direction, just above the horizon"), CMOT_Float3, HorizonDirectionCode(),
			{ { TEXT("ViewDirection"), AddSkyExpression<UMaterialExpressionCameraVectorWS>(Graph.Material) } });
		UMaterialExpressionSkyAtmosphereViewLuminance* Luminance =
			AddSkyExpression<UMaterialExpressionSkyAtmosphereViewLuminance>(Graph.Material);
		// WorldDirection is private on the engine class; it is the node's only input.
		if (FExpressionInput* WorldDirection = Luminance->GetInput(0))
		{
			WorldDirection->Connect(0, Direction);
		}
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Luminance);
	});
	bOk &= BuildPostProcessMaterial(TEXT("M_AcSunRays"), BL_SceneColorBeforeBloom, [](const FAcSkyMaterialGraph& Graph)
	{
		// The scene-texture nodes give the graph its PostProcessInput0 / SceneDepth access; the
		// Custom node samples both along each ray.
		UMaterialExpressionSceneTexture* Scene = AddSkyExpression<UMaterialExpressionSceneTexture>(Graph.Material);
		Scene->SceneTextureId = PPI_PostProcessInput0;
		UMaterialExpressionSceneTexture* Depth = AddSkyExpression<UMaterialExpressionSceneTexture>(Graph.Material);
		Depth->SceneTextureId = PPI_SceneDepth;
		UMaterialExpressionCustom* Rays = Graph.Custom(
			TEXT("Sun rays: march toward the sun, gathering bright sky"), CMOT_Float3, SunRaysCode(),
			{ { TEXT("Scene"), Scene }, { TEXT("Depth"), Depth },
			  { TEXT("ViewSize"), Graph.View(MEVP_ViewSize) },
			  { TEXT("SunDirection"), Graph.Vector(TEXT("SunDirection"), FLinearColor(0, 0, 1, 0)) },
			  { TEXT("Tint"), Graph.Vector(TEXT("Tint"), FLinearColor::White) },
			  { TEXT("Strength"), Graph.Scalar(TEXT("Strength"), 0.0f) },
			  { TEXT("Threshold"), Graph.Scalar(TEXT("Threshold"), 0.5f) },
			  { TEXT("Length"), Graph.Scalar(TEXT("Length"), 1.0f) },
			  { TEXT("Decay"), Graph.Scalar(TEXT("Decay"), 0.98f) },
			  { TEXT("SourceRadius"), Graph.Scalar(TEXT("SourceRadius"), 0.3f) },
			  { TEXT("Contrast"), Graph.Scalar(TEXT("Contrast"), 1.0f) },
			  { TEXT("SkyDepth"), Graph.Scalar(TEXT("SkyDepth"), 1000000.0f) } });
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Rays);
	});
	bOk &= BuildWinterGrade();
	bOk &= BuildUngradedEffects();
	bOk &= BuildSkyMaterial(TEXT("M_AcStars"), BLEND_Additive, MTP_AfterDOF, [](const FAcSkyMaterialGraph& Graph)
	{
		UMaterialExpressionCustom* Stars = Graph.Custom(
			TEXT("AC star layer: retail tile, additive, faded by the client (#1832)"), CMOT_Float3, RetailStarCode(),
			{ { TEXT("StarTexture"), Graph.Texture(TEXT("StarTexture")) }, { TEXT("UV"), Graph.TexCoord(0) },
			  { TEXT("EmissiveBoost"), Graph.Scalar(TEXT("EmissiveBoost"), 48.0f) },
			  { TEXT("Opacity"), Graph.Scalar(TEXT("Opacity"), 1.0f) } });
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Stars);
	});
	bOk &= BuildSkyMaterial(TEXT("M_AcSkyStarsRemastered"), BLEND_Additive, MTP_AfterDOF, [](const FAcSkyMaterialGraph& Graph)
	{
		UMaterialExpressionTextureCoordinate* Corner = Graph.TexCoord(0);
		UMaterialExpressionTextureCoordinate* Star = Graph.TexCoord(1);
		UMaterialExpressionScalarParameter* RadiusPixels = Graph.Scalar(TEXT("RadiusPixels"), 1.7f);
		UMaterialExpressionScalarParameter* SkyDistance = Graph.Scalar(TEXT("SkyDistance"), 20000000.0f);
		UMaterialExpressionCustom* Offset = Graph.Custom(
			TEXT("Remastered stars: screen-constant point footprint (#1832)"), CMOT_Float3, StarOffsetCode(),
			{ { TEXT("Corner"), Corner }, { TEXT("Star"), Star }, { TEXT("RadiusPixels"), RadiusPixels },
			  { TEXT("SkyDistance"), SkyDistance }, { TEXT("Right"), Graph.ViewAxis(FLinearColor(1, 0, 0)) },
			  { TEXT("Up"), Graph.ViewAxis(FLinearColor(0, 1, 0)) },
			  { TEXT("TanHalfFov"), Graph.View(MEVP_TanHalfFieldOfView) }, { TEXT("ViewSize"), Graph.View(MEVP_ViewSize) } });
		UMaterialExpressionCustom* Color = Graph.Custom(
			TEXT("Remastered stars: point, sparkle, twinkle, twilight, moon glare (#1832)"), CMOT_Float3, StarColorCode(),
			{ { TEXT("Corner"), Corner }, { TEXT("Star"), Star },
			  { TEXT("Color"), AddSkyExpression<UMaterialExpressionVertexColor>(Graph.Material) },
			  { TEXT("ViewDirection"), AddSkyExpression<UMaterialExpressionCameraVectorWS>(Graph.Material) },
			  { TEXT("Time"), AddSkyExpression<UMaterialExpressionTime>(Graph.Material) },
			  { TEXT("Envelope"), Graph.Scalar(TEXT("Envelope"), 1.0f) },
			  { TEXT("Brightness"), Graph.Scalar(TEXT("Brightness"), 40.0f) },
			  { TEXT("Twinkle"), Graph.Scalar(TEXT("Twinkle"), 1.0f) },
			  { TEXT("Contrast"), Graph.Scalar(TEXT("Contrast"), 0.6f) },
			  { TEXT("MoonA"), Graph.Vector(TEXT("MoonA"), FLinearColor(0, 0, 1, 0)) },
			  { TEXT("MoonB"), Graph.Vector(TEXT("MoonB"), FLinearColor(0, 0, 1, 0)) },
			  { TEXT("MoonWeightA"), Graph.Scalar(TEXT("MoonWeightA"), 0.0f) },
			  { TEXT("MoonWeightB"), Graph.Scalar(TEXT("MoonWeightB"), 0.0f) } });
		Graph.Material.GetEditorOnlyData()->WorldPositionOffset.Connect(0, Offset);
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Color);
	});
	bOk &= BuildSkyMaterial(TEXT("M_AcSkyDust"), BLEND_Additive, MTP_AfterDOF, [](const FAcSkyMaterialGraph& Graph)
	{
		UMaterialExpressionLocalPosition* Local = AddSkyExpression<UMaterialExpressionLocalPosition>(Graph.Material);
		UMaterialExpressionCustom* Dust = Graph.Custom(
			TEXT("Remastered galactic band on the sky sphere (#1832)"), CMOT_Float3, DustCode(),
			{ { TEXT("LocalPosition"), Local }, { TEXT("DustTexture"), Graph.Texture(TEXT("DustTexture")) },
			  { TEXT("ViewDirection"), AddSkyExpression<UMaterialExpressionCameraVectorWS>(Graph.Material) },
			  { TEXT("Brightness"), Graph.Scalar(TEXT("Brightness"), 16.0f) } });
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Dust);
	});
	bOk &= BuildSkyMaterial(TEXT("M_AcSkyMeteor"), BLEND_Additive, MTP_AfterDOF, [](const FAcSkyMaterialGraph& Graph)
	{
		UMaterialExpressionCustom* Streak = Graph.Custom(
			TEXT("Remastered shooting star streak (#1832)"), CMOT_Float3, MeteorCode(),
			{ { TEXT("UV"), Graph.TexCoord(0) }, { TEXT("Progress"), Graph.Scalar(TEXT("Progress"), 0.0f) },
			  { TEXT("TailFraction"), Graph.Scalar(TEXT("TailFraction"), 0.3f) },
			  { TEXT("Brightness"), Graph.Scalar(TEXT("Brightness"), 0.0f) },
			  { TEXT("TrainFade"), Graph.Scalar(TEXT("TrainFade"), 0.0f) },
			  { TEXT("Color"), Graph.Vector(TEXT("Color"), FLinearColor::White) } });
		Graph.Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Streak);
	});
	return bOk ? 0 : 1;
}
