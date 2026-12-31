#include "AcWeatherNiagaraGeneratorLibrary.h"

#include "AcContactNiagaraGenerator.h"
#include "AcNiagaraGeneratorShared.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture.h"
#include "MaterialDomain.h"
#include "Misc/PackageName.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionEyeAdaptationInverse.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionParticleColor.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionParticlePositionWS.h"
#include "Materials/MaterialExpressionParticleRelativeTime.h"
#include "Materials/MaterialExpressionParticleRandom.h"
#include "Materials/MaterialExpressionDepthFade.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/Modules/NiagaraStatelessModule_AddVelocity.h"
#include "Stateless/Modules/NiagaraStatelessModule_CurlNoiseForce.h"
#include "Stateless/Modules/NiagaraStatelessModule_Drag.h"
#include "Stateless/Modules/NiagaraStatelessModule_GravityForce.h"
#include "Stateless/Modules/NiagaraStatelessModule_InitializeParticle.h"
#include "Stateless/Modules/NiagaraStatelessModule_ScaleColor.h"
#include "Stateless/Modules/NiagaraStatelessModule_ShapeLocation.h"
#include "Stateless/Modules/NiagaraStatelessModule_SolveVelocitiesAndForces.h"
#include "Stateless/Modules/NiagaraStatelessModule_SpriteRotationRate.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcWeatherNiagaraGen, Log, All);

namespace
{
	constexpr const TCHAR* WeatherMaterialPath =
		TEXT("/Game/Mattekar/Weather/M_AcWeatherOccludedSprite.M_AcWeatherOccludedSprite");
	constexpr const TCHAR* RainWeatherMaterialPath =
		TEXT("/Game/Mattekar/Weather/M_AcWeatherRainSprite.M_AcWeatherRainSprite");
	constexpr const TCHAR* SnowWeatherMaterialPath =
		TEXT("/Game/Mattekar/Weather/M_AcWeatherSnowSprite.M_AcWeatherSnowSprite");
	constexpr const TCHAR* DustWeatherMaterialPath =
		TEXT("/Game/Mattekar/Weather/M_AcWeatherDustSprite.M_AcWeatherDustSprite");

	using AcNiagaraGen::AddMaterialExpression;
	using AcNiagaraGen::FindModule;
	using AcNiagaraGen::FindOrAddModule;

	void ConnectWeatherEmissive(UMaterial& Material, UMaterialExpression& Rgb, bool bDisplayReferred)
	{
		UMaterialExpressionScalarParameter* EmissiveBoost =
			AddMaterialExpression<UMaterialExpressionScalarParameter>(Material);
		EmissiveBoost->ParameterName = TEXT("EmissiveBoost");
		EmissiveBoost->DefaultValue = 1.7f;
		UMaterialExpressionMultiply* BoostedRgb = AddMaterialExpression<UMaterialExpressionMultiply>(Material);
		BoostedRgb->A.Connect(0, &Rgb);
		BoostedRgb->B.Connect(0, EmissiveBoost);
		if (bDisplayReferred)
		{
			// Dust renders in MTP_AfterMotionBlur (composited after TSR/DLSS and tonemap via
			// r.Translucency.AfterMotionBlur.Display=1) so fast low-alpha veils never corrupt
			// temporal upscaler history of clouds behind them (#8959). Tone-map and sRGB-encode
			// here, then divide out View.PreExposure so the display composite matches the HDR
			// day/night brightness curve.
			UMaterialExpressionCustom* DisplayColor = AddMaterialExpression<UMaterialExpressionCustom>(Material);
			DisplayColor->Description = TEXT("Display-referred ACES filmic + sRGB + PreExposure cancel");
			DisplayColor->OutputType = CMOT_Float3;
			DisplayColor->Code = TEXT(
				"float3 x = max(0.0, Color);\n"
				"float3 filmic = (x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14);\n"
				"return pow(saturate(filmic), 1.0 / 2.2) * View.OneOverPreExposure;");
			FCustomInput& ColorInput = DisplayColor->Inputs.AddDefaulted_GetRef();
			ColorInput.InputName = TEXT("Color");
			ColorInput.Input.Connect(0, BoostedRgb);
			Material.GetEditorOnlyData()->EmissiveColor.Connect(0, DisplayColor);
			return;
		}
		// The precipitation sprites are Unlit emissive but still pass through the scene
		// tonemapper and auto-exposure (eye adaptation). Against bright, auto-exposed
		// daylight the low-key emissive is crushed and the particles read as too dark
		// (visibly fine only in the Unlit view-mode, which bypasses adaptation).
		// Boost the emissive, then divide it back out by the current eye adaptation so
		// the sprites hold a constant on-screen brightness independent of scene exposure.
		UMaterialExpressionScalarParameter* ExposureInvariance =
			AddMaterialExpression<UMaterialExpressionScalarParameter>(Material);
		ExposureInvariance->ParameterName = TEXT("ExposureInvariance");
		// 1.0 = fully exposure-invariant (constant screen brightness); 0.0 = raw emissive.
		ExposureInvariance->DefaultValue = 1.0f;
		UMaterialExpressionEyeAdaptationInverse* ExposureInvariant =
			AddMaterialExpression<UMaterialExpressionEyeAdaptationInverse>(Material);
		ExposureInvariant->LightValueInput.Connect(0, BoostedRgb);
		ExposureInvariant->AlphaInput.Connect(0, ExposureInvariance);
		Material.GetEditorOnlyData()->EmissiveColor.Connect(0, ExposureInvariant);
	}

	UMaterial* BuildWeatherMaterial(const TCHAR* ObjectPath, const TCHAR* PackageName,
		const TCHAR* ObjectName, bool bResponsiveAA, bool bSnow = false, bool bDust = false)
	{
		UMaterial* Material = LoadObject<UMaterial>(nullptr, ObjectPath);
		UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(PackageName);
		if (!Material)
		{
			Material = NewObject<UMaterial>(Package, ObjectName,
				RF_Public | RF_Standalone | RF_Transactional);
			FAssetRegistryModule::AssetCreated(Material);
		}

		Material->GetExpressionCollection().Empty();
		Material->MaterialDomain = MD_Surface;
		Material->BlendMode = BLEND_Translucent;
		Material->SetShadingModel(MSM_Unlit);
		Material->TwoSided = true;
		Material->bUsedWithNiagaraSprites = true;
		// Snow's separate material rejects stale crystal silhouettes and supplies
		// particle motion vectors. Dust renders after temporal upscaling (MTP_AfterMotionBlur)
		// so wide low-alpha sheets cannot destabilize cloud history under TSR/DLSS (#8959).
		Material->bEnableResponsiveAA = bResponsiveAA || bSnow;
		if (bSnow) { Material->bOutputTranslucentVelocity = true; }
		if (bDust)
		{
			Material->TranslucencyPass = MTP_AfterMotionBlur;
			Material->bUseTranslucencyVertexFog = false;
		}

		UMaterialExpressionTextureObjectParameter* RoofTexture =
			AddMaterialExpression<UMaterialExpressionTextureObjectParameter>(*Material);
		RoofTexture->ParameterName = TEXT("RoofHeightMask");
		RoofTexture->Texture = LoadObject<UTexture>(nullptr,
			TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
		UMaterialExpressionWorldPosition* WorldPosition =
			AddMaterialExpression<UMaterialExpressionWorldPosition>(*Material);
		UMaterialExpressionVectorParameter* MaskParams =
			AddMaterialExpression<UMaterialExpressionVectorParameter>(*Material);
		MaskParams->ParameterName = TEXT("RoofMaskMinInvExtent");
		MaskParams->DefaultValue = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
		UMaterialExpressionScalarParameter* CaptureZ =
			AddMaterialExpression<UMaterialExpressionScalarParameter>(*Material);
		CaptureZ->ParameterName = TEXT("RoofCaptureZ");
		CaptureZ->DefaultValue = 0.0f;
		UMaterialExpressionParticleColor* ParticleColor =
			AddMaterialExpression<UMaterialExpressionParticleColor>(*Material);
		UMaterialExpressionTextureCoordinate* SpriteUv =
			AddMaterialExpression<UMaterialExpressionTextureCoordinate>(*Material);
		// Per-component fade weight. The weather domain drives this 0..1 so a relocating
		// field can cross-fade against its retiring twin at constant total density (the new
		// field is warmed to full, so complementary fade weights keep the sum constant and
		// the relocation invisible). Defaults to 1 = fully opaque.
		UMaterialExpressionScalarParameter* LayerOpacity =
			AddMaterialExpression<UMaterialExpressionScalarParameter>(*Material);
		LayerOpacity->ParameterName = TEXT("LayerOpacity");
		LayerOpacity->DefaultValue = 1.0f;

		UMaterialExpressionCustom* Occlusion = AddMaterialExpression<UMaterialExpressionCustom>(*Material);
		Occlusion->Description = TEXT("World-space roof height rejection");
		Occlusion->OutputType = CMOT_Float4;
		// Rain integrates a thin moving drop over the exposure, not a stretched disc.
		// Keep the round profile for the shared snow/dust/ash material.
		Occlusion->Code = FString(TEXT("float2 q = SpriteUV * 2.0 - 1.0;\n")) +
			(bResponsiveAA
				? TEXT("float edge = exp2(-32.0 * q.x * q.x) * saturate(1.0 - 4.0 * q.y * q.y) * smoothstep(150.0, 450.0, ViewDepth);\n")
				: TEXT("float edge = saturate((1.0 - length(q)) * 8.0);\n")) + TEXT(
			"float2 maskUv = (WorldPos.xy - MaskParams.xy) * MaskParams.zw;\n"
			"float inside = step(0.0, maskUv.x) * step(maskUv.x, 1.0) * "
				"step(0.0, maskUv.y) * step(maskUv.y, 1.0);\n"
			"float roofDepth = Texture2DSampleLevel(RoofTexture, RoofTextureSampler, "
				"saturate(maskUv), 0.0).r;\n"
			"float roofZ = CaptureZ - roofDepth;\n"
			"float belowRoof = inside * step(WorldPos.z + 5.0, roofZ);\n");
		if (bResponsiveAA)
		{
			Occlusion->Code += TEXT(
				"if (RainOrigin.w > 0.5) {\n"
				"  float3 delta = WorldPos - RainOrigin.xyz;\n"
				"  float2 rainUv = 0.5 + float2(dot(delta, RainRight), dot(delta, RainDown));\n"
				"  float rainInside = step(0.0, rainUv.x) * step(rainUv.x, 1.0) * step(0.0, rainUv.y) * step(rainUv.y, 1.0);\n"
				// Compare before filtering: interpolating roof and background depth invents
				// a sloped blocker at an eave, leaking rain just below the real roof.
				"  uint width, height; RainTexture.GetDimensions(width, height);\n"
				"  float2 pixel = saturate(rainUv) * float2(width, height) - 0.5;\n"
				"  int2 base = int2(floor(pixel)); float2 weight = frac(pixel);\n"
				"  int2 limit = int2(width, height) - 1;\n"
				"  float4 depths = float4(\n"
				"    RainTexture.Load(int3(clamp(base, int2(0,0), limit), 0)).r,\n"
				"    RainTexture.Load(int3(clamp(base + int2(1,0), int2(0,0), limit), 0)).r,\n"
				"    RainTexture.Load(int3(clamp(base + int2(0,1), int2(0,0), limit), 0)).r,\n"
				"    RainTexture.Load(int3(clamp(base + int2(1,1), int2(0,0), limit), 0)).r);\n"
				"  float4 blocked = step(depths + 5.0, dot(delta, RainForward));\n"
				"  belowRoof = rainInside * lerp(lerp(blocked.x, blocked.y, weight.x), lerp(blocked.z, blocked.w, weight.x), weight.y);\n"
				"}\n");
		}
		Occlusion->Code += TEXT(
			"return float4(ParticleTint.rgb, ParticleTint.a * edge * (1.0 - belowRoof) * LayerOpacity);");

		auto AddInput = [Occlusion](FName Name, UMaterialExpression* Expression, int32 OutputIndex = 0)
		{
			FCustomInput& Input = Occlusion->Inputs.AddDefaulted_GetRef();
			Input.InputName = Name;
			Input.Input.Connect(OutputIndex, Expression);
		};
		AddInput(TEXT("RoofTexture"), RoofTexture);
		AddInput(TEXT("WorldPos"), WorldPosition);
		// Vector parameters and Particle Color expose RGB on output 0 and RGBA on 5.
		// The custom expression needs alpha plus the vector parameter's W component.
		AddInput(TEXT("MaskParams"), MaskParams, 5);
		AddInput(TEXT("CaptureZ"), CaptureZ);
		AddInput(TEXT("ParticleTint"), ParticleColor, 5);
		AddInput(TEXT("SpriteUV"), SpriteUv);
		AddInput(TEXT("LayerOpacity"), LayerOpacity);
		if (!bResponsiveAA)
		{
			UMaterialExpressionScalarParameter* ClimateFamily =
				AddMaterialExpression<UMaterialExpressionScalarParameter>(*Material);
			ClimateFamily->ParameterName = TEXT("ClimateFamily");
			ClimateFamily->DefaultValue = bSnow ? 3.0f : (bDust ? 1.0f : 0.0f);
			AddInput(TEXT("ClimateFamily"), ClimateFamily);
			AddInput(TEXT("ViewDepth"), AddMaterialExpression<UMaterialExpressionPixelDepth>(*Material));
			AddInput(TEXT("Random"), AddMaterialExpression<UMaterialExpressionParticleRandom>(*Material));
			AddInput(TEXT("Time"), AddMaterialExpression<UMaterialExpressionTime>(*Material));
			if (bSnow)
			{
				// Velocity output writes depth, so scene-depth sampling is forbidden.
				// Normal depth testing still occludes snow behind opaque surfaces.
				auto* NoDepthFade = AddMaterialExpression<UMaterialExpressionConstant>(*Material);
				NoDepthFade->R = 1.0f;
				AddInput(TEXT("IntersectionFade"), NoDepthFade);
			}
			else
			{
				auto* DepthFade = AddMaterialExpression<UMaterialExpressionDepthFade>(*Material);
				DepthFade->FadeDistanceDefault = 80.0f;
				AddInput(TEXT("IntersectionFade"), DepthFade);
			}
			Occlusion->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcClimateParticle.ush"));
			Occlusion->Code = Occlusion->Code.Replace(
				TEXT("float edge = saturate((1.0 - length(q)) * 8.0);"),
				TEXT("float edge = ClimateFamily > 0.5 ? AcClimateParticleOpacity(SpriteUV, ClimateFamily, Random, Time, ViewDepth) * IntersectionFade : saturate((1.0 - length(q)) * 8.0);"));
			if (bSnow)
			{
				auto* Density = AddMaterialExpression<UMaterialExpressionScalarParameter>(*Material);
				Density->ParameterName = TEXT("SnowDensity");
				Density->DefaultValue = 1.0f;
				AddInput(TEXT("SnowDensity"), Density);
				Occlusion->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcSnowWeather.ush"));
				Occlusion->Code = Occlusion->Code.Replace(TEXT("ParticleTint.a * edge"),
					TEXT("ParticleTint.a * edge * AcSnowFlakeVisibility(frac(Random * 133.13 + 0.37), SnowDensity)"));
			}
			auto* Gust = AddMaterialExpression<UMaterialExpressionCustom>(*Material);
			Gust->Description = TEXT("Shared travelling gust displacement for snow, dust and ash");
			Gust->OutputType = CMOT_Float3;
			Gust->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcClimateParticle.ush"));
			Gust->Code = TEXT("return AcClimateGustOffset(ParticlePos, Origin, Wind.xy, PhaseOffset.xy, Time, Family);");
			if (bSnow)
			{
				Gust->Code = TEXT("return AcClimateGustOffset(ParticlePos, Origin, Wind.xy, PhaseOffset.xy, Time, Family) + AcSnowFlakeFlutter(Wind.xy, Random, Time) + AcSnowFlakeTumble(VertexPos - ParticlePos, Random, Time);");
			}
			auto GustInput = [Gust](const TCHAR* Name, UMaterialExpression* Node)
			{
				auto& Input = Gust->Inputs.AddDefaulted_GetRef();
				Input.InputName = Name;
				Input.Input.Connect(0, Node);
			};
			GustInput(TEXT("ParticlePos"), AddMaterialExpression<UMaterialExpressionParticlePositionWS>(*Material));
			GustInput(TEXT("Time"), AddMaterialExpression<UMaterialExpressionTime>(*Material));
			GustInput(TEXT("Family"), ClimateFamily);
			if (bSnow)
			{
				GustInput(TEXT("Random"), AddMaterialExpression<UMaterialExpressionParticleRandom>(*Material));
				auto* VertexPosition = AddMaterialExpression<UMaterialExpressionWorldPosition>(*Material);
				VertexPosition->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
				GustInput(TEXT("VertexPos"), VertexPosition);
			}
			auto* Wind = AddMaterialExpression<UMaterialExpressionVectorParameter>(*Material);
			Wind->ParameterName = TEXT("ClimateWind");
			Wind->DefaultValue = FLinearColor(0, 0, 0, 0);
			GustInput(TEXT("Wind"), Wind);
			for (bool bOrigin : {true, false})
			{
				auto* Parameter = AddMaterialExpression<UMaterialExpressionCollectionParameter>(*Material);
				Parameter->Collection = LoadObject<UMaterialParameterCollection>(nullptr, bOrigin
					? TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWorld.MPC_AcWorld")
					: TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
				Parameter->ParameterName = bOrigin ? TEXT("WorldOriginCm") : TEXT("WindPhaseOffset");
				if (Parameter->Collection)
					Parameter->ParameterId = Parameter->Collection->GetParameterId(Parameter->ParameterName);
				GustInput(bOrigin ? TEXT("Origin") : TEXT("PhaseOffset"), Parameter);
			}
			Material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, Gust);
		}
		if (bResponsiveAA)
		{
			AddInput(TEXT("ViewDepth"), AddMaterialExpression<UMaterialExpressionPixelDepth>(*Material));
			UMaterialExpressionTextureObjectParameter* RainTexture =
				AddMaterialExpression<UMaterialExpressionTextureObjectParameter>(*Material);
			RainTexture->ParameterName = TEXT("RainDepthMask");
			RainTexture->Texture = RoofTexture->Texture;
			AddInput(TEXT("RainTexture"), RainTexture);
			auto AddRainVector = [&Material, &AddInput](const TCHAR* ParameterName, const TCHAR* InputName, int32 Output)
			{
				auto* Parameter = AddMaterialExpression<UMaterialExpressionVectorParameter>(*Material);
				Parameter->ParameterName = ParameterName;
				Parameter->DefaultValue = FLinearColor(0, 0, 0, 0);
				AddInput(InputName, Parameter, Output);
				return Parameter;
			};
			auto* RainOrigin = AddRainVector(TEXT("RainCaptureOrigin"), TEXT("RainOrigin"), 5);
			AddRainVector(TEXT("RainCaptureRight"), TEXT("RainRight"), 0);
			AddRainVector(TEXT("RainCaptureDown"), TEXT("RainDown"), 0);
			AddRainVector(TEXT("RainCaptureForward"), TEXT("RainForward"), 0);
			auto* Spatial = AddMaterialExpression<UMaterialExpressionCustom>(*Material);
			Spatial->Description = TEXT("Per-drop launch gust and trajectory alignment");
			Spatial->OutputType = CMOT_Float3;
			Spatial->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcRainSpatialGust.ush"));
			Spatial->Code = TEXT("return AcRainSpatialOffset(WorldPos, ParticlePos, Age, Time, Origin, CurrentVelocity, PrevailingVelocity, RainOrigin.w, PhaseOffset.xy);");
			auto SpatialInput = [Spatial](const TCHAR* Name, UMaterialExpression* Node, int32 Output = 0)
			{
				auto& Input = Spatial->Inputs.AddDefaulted_GetRef();
				Input.InputName = Name;
				Input.Input.Connect(Output, Node);
			};
			SpatialInput(TEXT("WorldPos"), WorldPosition);
			SpatialInput(TEXT("ParticlePos"), AddMaterialExpression<UMaterialExpressionParticlePositionWS>(*Material));
			SpatialInput(TEXT("Age"), AddMaterialExpression<UMaterialExpressionParticleRelativeTime>(*Material));
			SpatialInput(TEXT("Time"), AddMaterialExpression<UMaterialExpressionTime>(*Material));
			auto* Origin = AddMaterialExpression<UMaterialExpressionCollectionParameter>(*Material);
			Origin->Collection = LoadObject<UMaterialParameterCollection>(nullptr,
				TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWorld.MPC_AcWorld"));
			Origin->ParameterName = TEXT("WorldOriginCm");
			if (Origin->Collection)
				Origin->ParameterId = Origin->Collection->GetParameterId(Origin->ParameterName);
			SpatialInput(TEXT("Origin"), Origin);
			auto* PhaseOffset = AddMaterialExpression<UMaterialExpressionCollectionParameter>(*Material);
			PhaseOffset->Collection = LoadObject<UMaterialParameterCollection>(nullptr,
				TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather"));
			PhaseOffset->ParameterName = TEXT("WindPhaseOffset");
			if (PhaseOffset->Collection)
			{
				PhaseOffset->ParameterId = PhaseOffset->Collection->GetParameterId(PhaseOffset->ParameterName);
			}
			SpatialInput(TEXT("PhaseOffset"), PhaseOffset);
			SpatialInput(TEXT("RainOrigin"), RainOrigin, 5);
			for (const TCHAR* Name : { TEXT("CurrentVelocity"), TEXT("PrevailingVelocity") })
			{
				auto* Parameter = AddMaterialExpression<UMaterialExpressionVectorParameter>(*Material);
				Parameter->ParameterName = FName(FString(TEXT("Rain")) + Name);
				Parameter->DefaultValue = FLinearColor(0, 0, -2400, 0);
				SpatialInput(Name, Parameter);
			}
			Material->GetEditorOnlyData()->WorldPositionOffset.Connect(0, Spatial);
		}

		UMaterialExpressionComponentMask* Rgb = AddMaterialExpression<UMaterialExpressionComponentMask>(*Material);
		Rgb->R = true;
		Rgb->G = true;
		Rgb->B = true;
		Rgb->Input.Connect(0, Occlusion);
		UMaterialExpressionComponentMask* Alpha = AddMaterialExpression<UMaterialExpressionComponentMask>(*Material);
		Alpha->A = true;
		Alpha->Input.Connect(0, Occlusion);

		ConnectWeatherEmissive(*Material, *Rgb, bDust);
		Material->GetEditorOnlyData()->Opacity.Connect(0, Alpha);
		Material->PostEditChange();
		Material->MarkPackageDirty();

		const FString Filename = FPackageName::LongPackageNameToFilename(
			PackageName, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(Package, Material, *Filename, Args) ? Material : nullptr;
	}

	struct FWeatherEffectSpec
	{
		const TCHAR* AssetName;
		const TCHAR* EmitterName;
		float SpawnRate;
		FVector3f BoxSize;
		FVector3f BoxOffset;
		FVector3f VelocityMin;
		FVector3f VelocityMax;
		FVector2f SpriteSizeMin;
		FVector2f SpriteSizeMax;
		float LifetimeMin;
		float LifetimeMax;
		FLinearColor Color;
		FVector3f Gravity;
		float Drag;
		float CurlStrength;
		float CurlFrequency;
		float RotationMin;
		float RotationMax;
		bool bVelocityAligned;
	};

	// Box XY half-extents set how far the player can travel before a field must recenter.
	// They are sized so UAcWeatherDomain's PrecipitationAnchorRecenterDistance leaves a
	// comfortable margin inside the box, and stay within the roof-depth capture footprint
	// (RoofMaskExtent) so per-particle occlusion still covers the whole field. Spawn rates
	// scale with box area to hold roughly constant on-screen density; final density and the
	// ADR tier GPU budgets are confirmed in the live tuning pass (ADR 0015 P7, section D).
	const FWeatherEffectSpec Specs[] =
	{
		// The broad stateless field preserves dense, smoothly recycled area rain. A separate
		// classic CPU emitter owns the collision-capable near-ground impact subset.
		{ TEXT("NS_AcWeatherRain"), TEXT("RainStreaks"), 2720.0f,
			FVector3f(2600.0f, 2600.0f, 1500.0f), FVector3f(0.0f, 0.0f, 1600.0f),
			FVector3f(80.0f, 25.0f, -2400.0f), FVector3f(220.0f, 90.0f, -1800.0f),
			FVector2f(5.0f, 45.0f), FVector2f(8.0f, 75.0f), 0.6f, 0.6f,
			FLinearColor(0.62f, 0.74f, 0.90f, 0.34f), FVector3f::ZeroVector,
			0.0f, 0.0f, 0.0f, 0.0f, 0.0f, true },
		{ TEXT("NS_AcWeatherSnow"), TEXT("SnowFlakes"), 10000.0f,
			FVector3f(3600.0f, 3600.0f, 1900.0f), FVector3f(0.0f, 0.0f, 550.0f),
			FVector3f(45.0f, -35.0f, -210.0f), FVector3f(150.0f, 70.0f, -110.0f),
			FVector2f(5.0f, 5.0f), FVector2f(13.0f, 13.0f), 4.0f, 6.0f,
			FLinearColor(0.68f, 0.72f, 0.78f, 0.80f), FVector3f::ZeroVector,
			0.08f, 35.0f, 0.0010f, 0.0f, 0.0f, false },
		{ TEXT("NS_AcWeatherDust"), TEXT("DustSheets"), 82.5f,
			FVector3f(3600.0f, 2600.0f, 650.0f), FVector3f(0.0f, 0.0f, -150.0f),
			FVector3f(260.0f, -45.0f, 5.0f), FVector3f(480.0f, 80.0f, 55.0f),
			FVector2f(200.0f, 75.0f), FVector2f(460.0f, 175.0f), 3.0f, 5.0f,
			FLinearColor(0.38f, 0.29f, 0.18f, 0.23f), FVector3f::ZeroVector,
			0.12f, 24.0f, 0.0010f, -8.0f, 8.0f, false },
		{ TEXT("NS_AcWeatherAsh"), TEXT("AshFlakes"), 720.0f,
			FVector3f(3600.0f, 3600.0f, 1800.0f), FVector3f(0.0f, 0.0f, 500.0f),
			FVector3f(20.0f, -45.0f, -150.0f), FVector3f(130.0f, 60.0f, -70.0f),
			FVector2f(4.0f, 6.0f), FVector2f(12.0f, 18.0f), 4.0f, 7.0f,
			FLinearColor(0.15f, 0.135f, 0.12f, 0.85f), FVector3f::ZeroVector,
			0.12f, 35.0f, 0.0018f, -85.0f, 85.0f, false },
	};

	// Redistribute the dust budget upward. High wisps are born translucent rather
	// than becoming opaque when the player moves beneath them.
	const FWeatherEffectSpec DustHighSpec =
	{
		TEXT("NS_AcWeatherDust"), TEXT("DustHighWisps"), 37.5f,
		FVector3f(3600.0f, 2600.0f, 550.0f), FVector3f(0.0f, 0.0f, 500.0f),
		FVector3f(260.0f, -45.0f, 5.0f), FVector3f(480.0f, 80.0f, 55.0f),
		FVector2f(200.0f, 75.0f), FVector2f(460.0f, 175.0f), 3.0f, 5.0f,
		FLinearColor(0.38f, 0.29f, 0.18f, 0.10f), FVector3f::ZeroVector,
		0.12f, 24.0f, 0.0010f, -8.0f, 8.0f, false
	};

	const FWeatherEffectSpec RainMistSpec =
	{
		TEXT("NS_AcWeatherRain"), TEXT("RainGroundMist"), 0.0f,
		FVector3f(2600.0f, 2600.0f, 180.0f), FVector3f(0.0f, 0.0f, -600.0f),
		FVector3f(15.0f, -25.0f, 5.0f), FVector3f(65.0f, 35.0f, 35.0f),
		FVector2f(65.0f, 28.0f), FVector2f(180.0f, 70.0f), 0.8f, 1.5f,
		FLinearColor(0.65f, 0.74f, 0.82f, 0.09f), FVector3f::ZeroVector,
		0.4f, 22.0f, 0.0012f, -8.0f, 8.0f, false
	};

	const FWeatherEffectSpec RainSplashSpec =
	{
		TEXT("NS_AcWeatherRain"), TEXT("RainGroundSplashes"), 0.0f,
		FVector3f(2600.0f, 2600.0f, 100.0f), FVector3f(0.0f, 0.0f, -680.0f),
		FVector3f(-35.0f, -35.0f, 80.0f), FVector3f(35.0f, 35.0f, 180.0f),
		FVector2f(3.0f, 6.0f), FVector2f(10.0f, 18.0f), 0.25f, 0.5f,
		FLinearColor(0.72f, 0.82f, 0.94f, 0.34f), FVector3f(0.0f, 0.0f, -700.0f),
		0.08f, 0.0f, 0.0f, -60.0f, 60.0f, false
	};

	bool ConfigureEmitter(UNiagaraStatelessEmitter& Emitter, const FWeatherEffectSpec& Spec,
		UMaterialInterface& WeatherMaterial)
	{
		Emitter.SetUniqueEmitterName(Spec.EmitterName);
		const bool bSnow = FCString::Strcmp(Spec.EmitterName, TEXT("SnowFlakes")) == 0;
		const bool bClimate = bSnow || FCString::Strcmp(Spec.EmitterName, TEXT("DustSheets")) == 0 ||
			FCString::Strcmp(Spec.EmitterName, TEXT("DustHighWisps")) == 0 ||
			FCString::Strcmp(Spec.EmitterName, TEXT("AshFlakes")) == 0;
		const bool bDust = FCString::Strcmp(Spec.AssetName, TEXT("NS_AcWeatherDust")) == 0;
		// Stateless emitters are always component-local in this engine version. The
		// weather field periodically relocates a component after meaningful player travel,
		// so a retiring instance must kill its analytic spawn history immediately.
		//
		// Most continuous rate spawning uses a SINGLE infinite-duration loop
		// (LoopBehavior::Once + LoopDurationMode::Infinite). The engine runs this as one
		// ~24h loop (see FNiagaraStatelessEmitterInstance::InitEmitterState), so a rate
		// spawn produces exactly one coalesced GPU spawn info for the emitter's whole life.
		// A finite looping duration instead re-seeds a fresh spawn generation every loop;
		// when the field is reset/reactivated during fast travel those generations stop
		// coalescing and stack up past the fixed eight GPU spawn-info slots for long-lived
		// snow/ash particles, producing the "overflowed spawn infos" flicker warning.
		// Dust overrides this below with bounded two-second loops for live rate changes.
		FStructProperty* StateProperty = FindFProperty<FStructProperty>(
			UNiagaraStatelessEmitter::StaticClass(), TEXT("EmitterState"));
		FNiagaraEmitterStateData* EmitterState = StateProperty
			? StateProperty->ContainerPtrToValuePtr<FNiagaraEmitterStateData>(&Emitter)
			: nullptr;
		if (!EmitterState)
		{
			UE_LOG(LogAcWeatherNiagaraGen, Error,
				TEXT("%s emitter state is unavailable"), Spec.AssetName);
			return false;
		}
		// Complete = "let particles finish, then kill". The weather domain crossfades a
		// relocating field by activating a fresh component at the new anchor while the
		// retiring component keeps its already-placed particles falling to their natural
		// end (Deactivate). That hides the relocation in the near field. A teleport / world-
		// origin rebase still hard-clears the field through DeactivateImmediate(), which
		// requests Complete/InactiveClear and kills the spawn history at once.
		EmitterState->InactiveResponse = ENiagaraEmitterInactiveResponse::Complete;
		EmitterState->LoopBehavior = ENiagaraLoopBehavior::Once;
		EmitterState->LoopDurationMode = ENiagaraLoopDurationMode::Infinite;
		EmitterState->bLoopDelayEnabled = false;
		if (bDust)
		{
			// Rate bindings are sampled per loop. With a five-second maximum life,
			// two-second loops retain at most four live generations, below the GPU cap of eight.
			EmitterState->LoopBehavior = ENiagaraLoopBehavior::Infinite;
			EmitterState->LoopDurationMode = ENiagaraLoopDurationMode::Fixed;
			EmitterState->LoopDuration.InitConstant(2.0f);
		}
		EmitterState->bRecalculateDurationEachLoop = false;
		FNiagaraStatelessSpawnInfo* Spawn = Emitter.GetNumSpawnInfos() > 0
			? Emitter.GetSpawnInfoByIndex(0) : &Emitter.AddSpawnInfo();
		if (!Spawn)
		{
			return false;
		}
		Spawn->Type = ENiagaraStatelessSpawnInfoType::Rate;
		Spawn->Rate.InitConstant(Spec.SpawnRate);
		if (bDust)
		{
			Spawn->Rate.Mode = ENiagaraDistributionMode::Binding;
			Spawn->Rate.ParameterBinding = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(),
				FCString::Strcmp(Spec.EmitterName, TEXT("DustHighWisps")) == 0
					? TEXT("User.DustHighSpawnRate") : TEXT("User.DustLowSpawnRate"));
		}
		Spawn->bEnabled = true;
		for (int32 Index = 1; Index < Emitter.GetNumSpawnInfos(); ++Index)
		{
			if (FNiagaraStatelessSpawnInfo* Extra = Emitter.GetSpawnInfoByIndex(Index))
			{
				Extra->bEnabled = false;
			}
		}

		UNiagaraStatelessModule_ShapeLocation* Shape = FindModule<UNiagaraStatelessModule_ShapeLocation>(Emitter);
		UNiagaraStatelessModule_InitializeParticle* Initialize =
			FindModule<UNiagaraStatelessModule_InitializeParticle>(Emitter);
		UNiagaraStatelessModule_AddVelocity* Velocity = FindModule<UNiagaraStatelessModule_AddVelocity>(Emitter);
		if (!Shape || !Initialize || !Velocity)
		{
			UE_LOG(LogAcWeatherNiagaraGen, Error,
				TEXT("%s source emitter lacks shape/initialize/velocity modules"), Spec.AssetName);
			return false;
		}

		Shape->ShapePrimitive = ENSM_ShapePrimitive::Box;
		Shape->BoxSize.Mode = ENiagaraDistributionMode::NonUniformConstant;
		Shape->BoxSize.Min = Spec.BoxSize;
		Shape->BoxSize.Max = Spec.BoxSize;
		Shape->CoordinateSpace = ENiagaraCoordinateSpace::Simulation;
		Shape->TransformOffset.InitConstant(Spec.BoxOffset);
		if (bSnow)
		{
			Shape->TransformOffset.Mode = ENiagaraDistributionMode::Binding;
			Shape->TransformOffset.ParameterBinding = FNiagaraVariableBase(
				FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.SnowSpawnOffset"));
		}
		Initialize->LifetimeDistribution.Mode = ENiagaraDistributionMode::UniformRange;
		Initialize->LifetimeDistribution.Min = Spec.LifetimeMin;
		Initialize->LifetimeDistribution.Max = Spec.LifetimeMax;
		Initialize->SpriteSizeDistribution.Mode = bSnow
			? ENiagaraDistributionMode::UniformRange : ENiagaraDistributionMode::NonUniformRange;
		Initialize->SpriteSizeDistribution.Min = Spec.SpriteSizeMin;
		Initialize->SpriteSizeDistribution.Max = Spec.SpriteSizeMax;
		Initialize->ColorDistribution.InitConstant(Spec.Color);
		UNiagaraStatelessModule_ScaleColor* AgeFade =
			FindOrAddModule<UNiagaraStatelessModule_ScaleColor>(Emitter);
		AgeFade->ScaleDistribution.Mode = ENiagaraDistributionMode::ColorGradient;
		AgeFade->ScaleDistribution.ChannelCurves.SetNum(4);
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			FRichCurve& Curve = AgeFade->ScaleDistribution.ChannelCurves[Channel];
			Curve.Reset();
			Curve.AddKey(0.0f, 1.0f);
			Curve.AddKey(1.0f, 1.0f);
		}
		FRichCurve& AlphaCurve = AgeFade->ScaleDistribution.ChannelCurves[3];
		AlphaCurve.Reset();
		AlphaCurve.AddKey(0.0f, bClimate ? 0.0f : 1.0f);
		if (bClimate) { AlphaCurve.AddKey(0.12f, 1.0f); }
		AlphaCurve.AddKey(0.65f, 1.0f);
		AlphaCurve.AddKey(0.85f, 0.65f);
		AlphaCurve.AddKey(1.0f, 0.0f);
		AgeFade->ScaleDistribution.UpdateValuesFromDistribution();
		// Curve baking already supplies the key-time range. The array normalization
		// helper overwrites it with (sample count - 1, 0), collapsing lookup to alpha 0.
		// Stateless age is intrinsic to simulation, not an exported material attribute.
		// Fade here; ParticleRelativeTime reads zero for these generated emitters.
		AgeFade->SetIsModuleEnabled(bClimate);

		Velocity->VelocityType = ENSM_VelocityType::Linear;
		Velocity->LinearVelocityDistribution.Mode = ENiagaraDistributionMode::NonUniformRange;
		Velocity->LinearVelocityDistribution.Min = Spec.VelocityMin;
		Velocity->LinearVelocityDistribution.Max = Spec.VelocityMax;
		Velocity->LinearVelocityScale.InitConstant(1.0f);
		if (bSnow)
		{
			// Stable per-flake speed variation keeps the prevailing heading while
			// faster crystals overtake slower ones instead of moving as one sheet.
			Velocity->LinearVelocityScale.Mode = ENiagaraDistributionMode::UniformRange;
			Velocity->LinearVelocityScale.Min = 0.7f;
			Velocity->LinearVelocityScale.Max = 1.3f;
		}
		Velocity->CoordinateSpace = ENiagaraCoordinateSpace::World;
		if (FCString::Strcmp(Spec.EmitterName, TEXT("RainStreaks")) == 0)
		{
			Velocity->LinearVelocityDistribution.Mode = ENiagaraDistributionMode::Binding;
			Velocity->LinearVelocityDistribution.ParameterBinding = FNiagaraVariableBase(
				FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.RainVelocity"));
		}
		else if (bClimate)
		{
			Velocity->LinearVelocityDistribution.Mode = ENiagaraDistributionMode::Binding;
			Velocity->LinearVelocityDistribution.ParameterBinding = FNiagaraVariableBase(
				FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.ClimateVelocity"));
		}

		UNiagaraStatelessModule_GravityForce* Gravity = FindOrAddModule<UNiagaraStatelessModule_GravityForce>(Emitter);
		Gravity->GravityDistribution.Mode = ENiagaraDistributionMode::NonUniformConstant;
		Gravity->GravityDistribution.Min = Spec.Gravity;
		Gravity->GravityDistribution.Max = Spec.Gravity;
		UNiagaraStatelessModule_Drag* Drag = FindOrAddModule<UNiagaraStatelessModule_Drag>(Emitter);
		Drag->DragDistribution.InitConstant(Spec.Drag);
		UNiagaraStatelessModule_CurlNoiseForce* Curl = FindOrAddModule<UNiagaraStatelessModule_CurlNoiseForce>(Emitter);
		Curl->NoiseStrength = Spec.CurlStrength;
		Curl->NoiseFrequency = Spec.CurlFrequency;
		Curl->SetIsModuleEnabled(Spec.CurlStrength > 0.0f);
		UNiagaraStatelessModule_SpriteRotationRate* Rotation =
			FindOrAddModule<UNiagaraStatelessModule_SpriteRotationRate>(Emitter);
		Rotation->RotationRateDistribution.Mode = ENiagaraDistributionMode::UniformRange;
		Rotation->RotationRateDistribution.Min = Spec.RotationMin;
		Rotation->RotationRateDistribution.Max = Spec.RotationMax;
		Rotation->SetIsModuleEnabled(Spec.RotationMin != 0.0f || Spec.RotationMax != 0.0f);

		for (UNiagaraRendererProperties* Renderer : Emitter.GetRenderers())
		{
			if (UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(Renderer))
			{
				Sprite->Material = &WeatherMaterial;
				Sprite->MaterialUserParamBinding.Parameter = FNiagaraVariable(
					FNiagaraTypeDefinition::GetUMaterialDef(), TEXT("User.WeatherMaterial"));
				Sprite->Alignment = Spec.bVelocityAligned
					? ENiagaraSpriteAlignment::VelocityAligned : ENiagaraSpriteAlignment::Unaligned;
				Sprite->FacingMode = ENiagaraSpriteFacingMode::FaceCamera;
			}
		}
		Emitter.PostEditChange();
		return true;
	}

	UNiagaraSystem* LoadOrDuplicateSystem(UNiagaraSystem& Source, const FWeatherEffectSpec& Spec)
	{
		return AcNiagaraGen::LoadOrDuplicateSystem(Source, Spec.AssetName);
	}

	bool SaveSystem(UNiagaraSystem& System) { return AcNiagaraGen::SaveSystem(System); }
}

static int32 GenerateWeather(bool bRainOnly, bool bClimateOnly, bool bSnowOnly = false)
{
	UMaterial* WeatherMaterial = (bRainOnly || bSnowOnly) ? nullptr : BuildWeatherMaterial(WeatherMaterialPath,
		TEXT("/Game/Mattekar/Weather/M_AcWeatherOccludedSprite"),
		TEXT("M_AcWeatherOccludedSprite"), false);
	UMaterial* DustWeatherMaterial = (bRainOnly || bSnowOnly) ? nullptr : BuildWeatherMaterial(DustWeatherMaterialPath,
		TEXT("/Game/Mattekar/Weather/M_AcWeatherDustSprite"),
		TEXT("M_AcWeatherDustSprite"), false, false, true);
	UMaterial* RainWeatherMaterial = (bClimateOnly || bSnowOnly) ? nullptr : BuildWeatherMaterial(RainWeatherMaterialPath,
		TEXT("/Game/Mattekar/Weather/M_AcWeatherRainSprite"),
		TEXT("M_AcWeatherRainSprite"), true);
	UMaterial* SnowWeatherMaterial = (bRainOnly || bClimateOnly) ? nullptr : BuildWeatherMaterial(SnowWeatherMaterialPath,
		TEXT("/Game/Mattekar/Weather/M_AcWeatherSnowSprite"),
		TEXT("M_AcWeatherSnowSprite"), false, true);
	if ((!bRainOnly && !bSnowOnly && (!WeatherMaterial || !DustWeatherMaterial)) ||
		(!bClimateOnly && !bSnowOnly && !RainWeatherMaterial) ||
		(!bRainOnly && !bClimateOnly && !SnowWeatherMaterial))
	{
		UE_LOG(LogAcWeatherNiagaraGen, Error, TEXT("failed to generate weather sprite materials"));
		return 1;
	}
	UNiagaraSystem* Source = LoadObject<UNiagaraSystem>(nullptr,
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherPrecipitation.NS_AcWeatherPrecipitation"));
	if (!Source)
	{
		UE_LOG(LogAcWeatherNiagaraGen, Error, TEXT("missing source precipitation system"));
		return 2;
	}

	for (const FWeatherEffectSpec& Spec : Specs)
	{
		const bool bRain = FCString::Strcmp(Spec.AssetName, TEXT("NS_AcWeatherRain")) == 0;
		const bool bDust = FCString::Strcmp(Spec.AssetName, TEXT("NS_AcWeatherDust")) == 0;
		const bool bAsh = FCString::Strcmp(Spec.AssetName, TEXT("NS_AcWeatherAsh")) == 0;
		const bool bSnow = FCString::Strcmp(Spec.AssetName, TEXT("NS_AcWeatherSnow")) == 0;
		if (bRainOnly && !bRain) { continue; }
		if (bClimateOnly && !bDust && !bAsh) { continue; }
		if (bSnowOnly && !bSnow) { continue; }
		UMaterial* SpecMaterial = bRain ? RainWeatherMaterial
			: (bSnow ? SnowWeatherMaterial : (bDust ? DustWeatherMaterial : WeatherMaterial));
		UE_LOG(LogAcWeatherNiagaraGen, Display, TEXT("configuring %s"), Spec.AssetName);
		UNiagaraSystem* System = LoadOrDuplicateSystem(*Source, Spec);
		if (!System)
		{
			return 3;
		}
		const FNiagaraVariable WeatherMaterialParameter(
			FNiagaraTypeDefinition::GetUMaterialDef(), TEXT("User.WeatherMaterial"));
		System->GetExposedParameters().AddParameter(WeatherMaterialParameter);
		System->GetExposedParameters().SetUObject(SpecMaterial, WeatherMaterialParameter);
		if (bDust || bAsh || bSnow)
		{
			const FNiagaraVariable ClimateVelocityParameter(
				FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.ClimateVelocity"));
			System->GetExposedParameters().AddParameter(ClimateVelocityParameter);
			System->GetExposedParameters().SetParameterValue(
				FVector3f(0.0f, 0.0f, bSnow ? -150.0f : (bDust ? -25.0f : -95.0f)), ClimateVelocityParameter);
		}
		if (bSnow)
		{
			const FNiagaraVariable SpawnOffset(
				FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.SnowSpawnOffset"));
			System->GetExposedParameters().AddParameter(SpawnOffset);
			System->GetExposedParameters().SetParameterValue(Spec.BoxOffset, SpawnOffset);
		}
		if (bRain)
		{
			const FNiagaraVariable RainVelocityParameter(
				FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.RainVelocity"));
			System->GetExposedParameters().AddParameter(RainVelocityParameter);
			System->GetExposedParameters().SetParameterValue(
				FVector3f(0.0f, 0.0f, -2400.0f), RainVelocityParameter);
		}
		if (bRain &&
			System->GetEmitterHandles().Num() > 0)
		{
			while (System->GetEmitterHandles().Num() < 3)
			{
				const int32 NewIndex = System->GetEmitterHandles().Num();
				System->DuplicateEmitterHandle(System->GetEmitterHandle(0),
					NewIndex == 1 ? FName(TEXT("RainGroundMist")) : FName(TEXT("RainGroundSplashes")));
			}
		}
		if (bDust && System->GetEmitterHandles().Num() == 1)
		{
			System->DuplicateEmitterHandle(System->GetEmitterHandle(0), FName(TEXT("DustHighWisps")));
		}
		if (bDust)
		{
			for (bool bHigh : {false, true})
			{
				const FNiagaraVariable Rate(FNiagaraTypeDefinition::GetFloatDef(),
					bHigh ? TEXT("User.DustHighSpawnRate") : TEXT("User.DustLowSpawnRate"));
				System->GetExposedParameters().AddParameter(Rate);
				System->GetExposedParameters().SetParameterValue(0.0f, Rate);
			}
		}
		bool bConfiguredEmitter = false;
		for (int32 EmitterIndex = 0; EmitterIndex < System->GetEmitterHandles().Num(); ++EmitterIndex)
		{
			FNiagaraEmitterHandle& Handle = System->GetEmitterHandle(EmitterIndex);
			if (Handle.GetEmitterMode() != ENiagaraEmitterMode::Stateless || !Handle.GetStatelessEmitter())
			{
				continue;
			}
			const FWeatherEffectSpec* EmitterSpec = &Spec;
			if (bDust && EmitterIndex == 1) { EmitterSpec = &DustHighSpec; }
			if (bRain)
			{
				EmitterSpec = EmitterIndex == 1 ? &RainMistSpec
					: (EmitterIndex == 2 ? &RainSplashSpec : &Spec);
			}
			Handle.SetName(FName(EmitterSpec->EmitterName), *System);
			bConfiguredEmitter |= ConfigureEmitter(*Handle.GetStatelessEmitter(), *EmitterSpec, *SpecMaterial);
		}
		if (!bConfiguredEmitter)
		{
			UE_LOG(LogAcWeatherNiagaraGen, Error,
				TEXT("%s source system has no configurable stateless emitter"), Spec.AssetName);
			return 4;
		}
		// Warm freshly activated fields to steady state so a relocated component is born full
		// instead of visibly filling from empty as the player moves toward the new anchor. The
		// weather domain re-activates a component on every travel recycle, and warmup re-runs on
		// each activation (FNiagaraSystemInstance::Reset). Bound it to ~6 coarse ticks: stateless
		// sim advances Age analytically, so a coarse dt is exact and cheap. Lower WarmupTime if a
		// relocation ever reads as a brief density bump where the retiring field still overlaps.
		System->SetWarmupTime(Spec.LifetimeMax);
		System->SetWarmupTickDelta(FMath::Max(Spec.LifetimeMax / 6.0f, 1.0f / 30.0f));
		if (!SaveSystem(*System))
		{
			UE_LOG(LogAcWeatherNiagaraGen, Error, TEXT("failed to save %s"), Spec.AssetName);
			return 5;
		}
		UE_LOG(LogAcWeatherNiagaraGen, Display, TEXT("generated %s"), Spec.AssetName);
	}
	return 0;
}

int32 UAcWeatherNiagaraGeneratorLibrary::Generate(bool bRainOnly)
{
	return GenerateWeather(bRainOnly, false);
}

int32 UAcWeatherNiagaraGeneratorLibrary::GenerateClimateParticles()
{
	return GenerateWeather(false, true);
}

int32 UAcWeatherNiagaraGeneratorLibrary::GenerateSnowParticles()
{
	return GenerateWeather(false, false, true);
}

int32 UAcWeatherNiagaraGeneratorLibrary::GenerateEnvironmentalContacts()
{
	return AcContactNiagaraGenerator::Generate();
}

int32 UAcWeatherNiagaraGeneratorLibrary::GenerateSpindrift()
{
	return AcContactNiagaraGenerator::GenerateSpindrift();
}

int32 UAcWeatherNiagaraGeneratorLibrary::GenerateFireflies()
{
	return AcContactNiagaraGenerator::GenerateFireflies();
}
