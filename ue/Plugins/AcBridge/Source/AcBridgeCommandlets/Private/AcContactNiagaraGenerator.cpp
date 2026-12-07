#include "AcContactNiagaraGenerator.h"

#include "AcNiagaraGeneratorShared.h"

#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDepthFade.h"
#include "Materials/MaterialExpressionDynamicParameter.h"
#include "Materials/MaterialExpressionEyeAdaptationInverse.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionParticleColor.h"
#include "Materials/MaterialExpressionParticleRandom.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTime.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/Modules/NiagaraStatelessModule_AccelerationForce.h"
#include "Stateless/Modules/NiagaraStatelessModule_AddVelocity.h"
#include "Stateless/Modules/NiagaraStatelessModule_CurlNoiseForce.h"
#include "Stateless/Modules/NiagaraStatelessModule_Drag.h"
#include "Stateless/Modules/NiagaraStatelessModule_DynamicMaterialParameters.h"
#include "Stateless/Modules/NiagaraStatelessModule_GravityForce.h"
#include "Stateless/Modules/NiagaraStatelessModule_InitializeParticle.h"
#include "Stateless/Modules/NiagaraStatelessModule_ScaleColor.h"
#include "Stateless/Modules/NiagaraStatelessModule_ScaleSpriteSize.h"
#include "Stateless/Modules/NiagaraStatelessModule_ShapeLocation.h"
#include "Stateless/Modules/NiagaraStatelessModule_SpriteFacingAndAlignment.h"
#include "Stateless/Modules/NiagaraStatelessModule_SpriteRotationRate.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcContactNiagaraGen, Log, All);

namespace
{
	using AcNiagaraGen::AddMaterialExpression;
	using AcNiagaraGen::FindOrAddModule;

	constexpr const TCHAR* ContactMaterialPackage = TEXT("/Game/Mattekar/Weather/M_AcContactSprite");
	constexpr const TCHAR* ContactMaterialName = TEXT("M_AcContactSprite");
	constexpr const TCHAR* SourceSystemPath =
		TEXT("/Game/Mattekar/Weather/NS_AcWeatherPrecipitation.NS_AcWeatherPrecipitation");
	const FName ContactTintParameter(TEXT("User.ContactTint"));
	// World-space wind acceleration for airborne particles of bursts whose component must not
	// drift (a ripple is pinned to its impact); zero for bursts that drift as a whole.
	const FName ContactWindParameter(TEXT("User.ContactWind"));
	// Ground normal in component space; ground-aligned sprites (ripples) face along it.
	const FName ContactNormalParameter(TEXT("User.ContactNormal"));

	// Matches the shape switch in AcContactParticle.ush.
	enum class EContactShape : uint8
	{
		Puff,
		Droplet,
		Ripple,
		Leaf,
		Grit,
		Powder,
		Glint,
		WetGrit,
		MudWater,
		Ember,
	};

	/**
	 * One burst emitter. The Effects domain yaws each component along the walker's travel, so
	 * local -X is "behind the foot": cone directions lean back to kick debris away from the step.
	 * Sprites are square unless Elongation says otherwise (velocity-aligned droplets only).
	 */
	struct FContactEmitterSpec
	{
		const TCHAR* Name;
		EContactShape Shape;
		int32 BurstMin;
		int32 BurstMax;
		float SpawnRadiusCm;
		float SpawnLiftCm;
		FVector3f ConeDirection;
		float ConeAngleDegrees;
		float SpeedMin;
		float SpeedMax;
		float SizeMin;
		float SizeMax;
		float Elongation;
		float GrowthAtDeath;
		float LifetimeMin;
		float LifetimeMax;
		float PeakAlpha;
		float FadeInEnd;
		float FadeOutStart;
		float GravityZ;
		float Drag;
		float CurlStrength;
		float SpinDegreesPerSecond;
		// Radial crown: spawn on a ring of SpawnRadiusCm and launch away from a point this far
		// below its centre, so every droplet flies outward from the impact at
		// atan(depth / radius) elevation. Zero keeps the cone launch.
		float RadialOriginDepthCm = 0.0f;
		// A second, identical burst this long after the first (concentric follow-up rings).
		float SecondBurstDelaySeconds = 0.0f;
		// Multiplies the surface tint per channel, so one emitter can be darker (cinders),
		// lighter, or hotter (embers) than the tint the runtime passes for the ground.
		FVector3f ColorScale = FVector3f::OneVector;
		// Issue #1581: a continuous emitter instead of a burst. Spawns at a rate bound to this
		// user float parameter (particles per second; the runtime drives it every frame) in
		// bounded loops, so BurstMin/BurstMax are ignored.
		const TCHAR* RateParameter = nullptr;
		// Spawn-shape centre offset along local +X (ahead of the walker for the bow).
		float SpawnForwardCm = 0.0f;
	};

	bool IsDropletShape(EContactShape Shape)
	{
		return Shape == EContactShape::Droplet || Shape == EContactShape::MudWater;
	}

	struct FContactSystemSpec
	{
		const TCHAR* AssetName;
		TArray<FContactEmitterSpec> Emitters;
	};

	const FVector3f Backward(-0.45f, 0.0f, 1.0f);
	const FVector3f SteepBackward(-0.55f, 0.0f, 1.0f);
	const FVector3f Upward(-0.2f, 0.0f, 1.0f);
	const FVector3f SprayForward(0.8f, 0.0f, 1.0f);

	constexpr const TCHAR* WakeSprayRateParameter = TEXT("User.WakeSprayRate");
	// Rate emitters sample their bound rate once per loop, so a live rate change lands within
	// this long; with lifetimes under a second it keeps live generations well under the GPU cap.
	constexpr float RateLoopSeconds = 0.5f;
	constexpr float RateBakedFallbackPerSecond = 30.0f;

	// Order matches EAcEnvironmentalContactParticleClassV1 (Dust, Ash, Leaves, Wet, Snow, Mud,
	// Water, Grass); the runtime system table depends on it. NS_AcWadingSpray (last) is the
	// issue #1581 bow spray, loaded by the runtime by name rather than by class.
	TArray<FContactSystemSpec> MakeContactSystems()
	{
		using S = EContactShape;
		// Sizes are exaggerated past real droplet/grain scale on purpose: at the follow camera's
		// ~4 m a centimetre is under three pixels, and anything thinner vanishes under TAA.
		return {
			{ TEXT("NS_AcContactDust"), {
				// A low billow that rolls out from the heel and hangs, plus grains that hop.
				{ TEXT("DustPuff"), S::Puff, 6, 9, 8.0f, 3.0f, Backward, 75.0f, 60.0f, 140.0f,
					10.0f, 18.0f, 1.0f, 3.2f, 0.9f, 1.5f, 0.32f, 0.06f, 0.3f, 20.0f, 2.2f, 20.0f, 30.0f },
				{ TEXT("DustGrit"), S::Grit, 4, 7, 5.0f, 2.0f, SteepBackward, 40.0f, 110.0f, 210.0f,
					2.2f, 3.8f, 1.0f, 1.0f, 0.35f, 0.55f, 0.95f, 0.0f, 0.7f, -980.0f, 0.4f, 0.0f, 0.0f },
			} },
			{ TEXT("NS_AcContactAsh"), {
				// Airborne ash fines scatter light and read paler than the cinder ground they
				// rise from, which carries the burst on dark volcanic slopes; the kicked cinders
				// themselves are darker than the ground, and a stride now and then turns up a
				// few live embers that glow as they rise and wink out.
				{ TEXT("AshPuff"), S::Puff, 5, 7, 8.0f, 3.0f, Backward, 65.0f, 40.0f, 100.0f,
					22.0f, 34.0f, 1.0f, 2.8f, 1.1f, 1.8f, 0.6f, 0.08f, 0.35f, 14.0f, 2.4f, 25.0f, 30.0f,
					0.0f, 0.0f, FVector3f(1.6f) },
				{ TEXT("AshCinders"), S::Grit, 8, 12, 6.0f, 2.0f, SteepBackward, 45.0f, 100.0f, 190.0f,
					5.0f, 7.5f, 1.0f, 1.0f, 0.45f, 0.75f, 1.0f, 0.0f, 0.65f, -980.0f, 0.6f, 0.0f, 180.0f,
					0.0f, 0.0f, FVector3f(0.18f) },
				{ TEXT("AshEmbers"), S::Ember, 1, 3, 6.0f, 3.0f, Upward, 35.0f, 60.0f, 140.0f,
					7.0f, 10.0f, 1.0f, 0.6f, 0.6f, 1.1f, 1.0f, 0.05f, 0.45f, -120.0f, 1.2f, 30.0f, 0.0f,
					0.0f, 0.0f, FVector3f(5.5f, 1.9f, 0.45f) },
			} },
			{ TEXT("NS_AcContactLeaves"), {
				// Forest litter: a few leaves flicked up to tumble down, over a faint puff.
				{ TEXT("LeafLitter"), S::Leaf, 2, 3, 8.0f, 3.0f, Backward, 55.0f, 80.0f, 160.0f,
					12.0f, 18.0f, 1.0f, 1.0f, 1.1f, 1.7f, 1.0f, 0.0f, 0.75f, -300.0f, 2.4f, 30.0f, 200.0f },
				{ TEXT("LeafDust"), S::Puff, 2, 3, 6.0f, 3.0f, Backward, 65.0f, 30.0f, 70.0f,
					12.0f, 18.0f, 1.0f, 2.2f, 0.7f, 1.1f, 0.14f, 0.08f, 0.35f, 5.0f, 3.0f, 15.0f, 25.0f },
			} },
			{ TEXT("NS_AcContactWet"), {
				// Rain-wet ground: a thin crown of droplets, one ripple, a breath of spray.
				// The ripple is pinned to the impact point and only grows; the crown and spray fly
				// radially outward from it.
				{ TEXT("SplashCrown"), S::Droplet, 12, 16, 4.0f, 1.0f, Upward, 0.0f, 130.0f, 230.0f,
					3.0f, 4.0f, 2.8f, 1.0f, 0.35f, 0.55f, 1.0f, 0.0f, 0.65f, -980.0f, 0.3f, 0.0f, 0.0f,
					5.0f },
				{ TEXT("SplashSpray"), S::Droplet, 8, 12, 2.5f, 1.0f, Upward, 0.0f, 170.0f, 280.0f,
					1.8f, 2.4f, 3.0f, 1.0f, 0.3f, 0.45f, 0.9f, 0.0f, 0.6f, -980.0f, 0.3f, 0.0f, 0.0f,
					7.0f },
				{ TEXT("SplashRipple"), S::Ripple, 1, 1, 0.0f, 3.0f, Upward, 0.0f, 0.0f, 0.0f,
					12.0f, 16.0f, 1.0f, 3.0f, 0.55f, 0.75f, 0.18f, 0.05f, 0.25f, 0.0f, 0.0f, 0.0f, 0.0f },
				{ TEXT("SplashMist"), S::Puff, 2, 3, 6.0f, 2.0f, Upward, 70.0f, 20.0f, 45.0f,
					8.0f, 14.0f, 1.0f, 2.0f, 0.35f, 0.55f, 0.1f, 0.1f, 0.3f, 0.0f, 3.0f, 0.0f, 20.0f },
			} },
			{ TEXT("NS_AcContactSnow"), {
				// Kicked snow is granular: a thin speckled spray that settles quickly (not a
				// hanging billow), clumps flung in an arc, and a few crystal glints.
				{ TEXT("SnowPowder"), S::Powder, 5, 7, 8.0f, 3.0f, Backward, 70.0f, 50.0f, 110.0f,
					14.0f, 24.0f, 1.0f, 1.8f, 0.55f, 0.9f, 0.65f, 0.04f, 0.35f, -180.0f, 2.5f, 10.0f, 20.0f },
				// Clods big enough that their shaded undersides read against sunlit snow.
				{ TEXT("SnowClumps"), S::Grit, 10, 14, 7.0f, 2.0f, SteepBackward, 45.0f, 140.0f, 240.0f,
					5.0f, 8.0f, 1.0f, 1.0f, 0.45f, 0.7f, 1.0f, 0.0f, 0.7f, -980.0f, 0.6f, 0.0f, 120.0f },
				{ TEXT("SnowGlints"), S::Glint, 6, 10, 6.0f, 2.0f, SteepBackward, 55.0f, 120.0f, 220.0f,
					1.6f, 2.6f, 1.0f, 1.0f, 0.35f, 0.6f, 1.0f, 0.0f, 0.5f, -700.0f, 0.8f, 0.0f, 0.0f },
			} },
			{ TEXT("NS_AcContactMud"), {
				// Treated like the snow kick: sizable sky-glossed clods flung back in an arc, over a
				// radial crown of silty water (lighter than the mud, so the splash carries the read
				// on dark ground) and a faint disturbance where the foot sank in.
				{ TEXT("MudClods"), S::WetGrit, 10, 14, 8.0f, 2.0f, SteepBackward, 50.0f, 150.0f, 260.0f,
					7.0f, 11.0f, 1.0f, 1.0f, 0.5f, 0.8f, 1.0f, 0.0f, 0.75f, -980.0f, 0.5f, 0.0f, 150.0f },
				{ TEXT("MudCrown"), S::MudWater, 14, 18, 6.0f, 1.0f, Upward, 0.0f, 160.0f, 250.0f,
					5.5f, 7.5f, 1.9f, 1.0f, 0.4f, 0.6f, 1.0f, 0.0f, 0.65f, -980.0f, 0.3f, 0.0f, 0.0f,
					5.0f },
				{ TEXT("MudSpray"), S::MudWater, 8, 12, 4.0f, 1.0f, Upward, 0.0f, 200.0f, 300.0f,
					3.5f, 5.0f, 2.3f, 1.0f, 0.35f, 0.55f, 0.95f, 0.0f, 0.6f, -980.0f, 0.3f, 0.0f, 0.0f,
					7.0f },
				{ TEXT("MudRipple"), S::Ripple, 1, 1, 0.0f, 3.0f, Upward, 0.0f, 0.0f, 0.0f,
					10.0f, 14.0f, 1.0f, 2.4f, 0.5f, 0.7f, 0.14f, 0.05f, 0.25f, 0.0f, 0.0f, 0.0f, 0.0f },
			} },
			{ TEXT("NS_AcContactWater"), {
				// Wading: a taller crown, a double ripple, heavier spray.
				{ TEXT("WadeCrown"), S::Droplet, 16, 22, 7.0f, 1.0f, Upward, 0.0f, 170.0f, 300.0f,
					3.2f, 4.4f, 3.0f, 1.0f, 0.45f, 0.7f, 1.0f, 0.0f, 0.65f, -980.0f, 0.3f, 0.0f, 0.0f,
					8.0f },
				{ TEXT("WadeSpray"), S::Droplet, 10, 14, 4.0f, 1.0f, Upward, 0.0f, 220.0f, 340.0f,
					2.0f, 2.8f, 3.2f, 1.0f, 0.4f, 0.6f, 0.9f, 0.0f, 0.6f, -980.0f, 0.3f, 0.0f, 0.0f,
					11.0f },
				// Two concentric rings from the same fixed point, the second trailing the first.
				{ TEXT("WadeRipple"), S::Ripple, 1, 1, 0.0f, 3.0f, Upward, 0.0f, 0.0f, 0.0f,
					18.0f, 26.0f, 1.0f, 3.4f, 0.8f, 1.1f, 0.2f, 0.05f, 0.25f, 0.0f, 0.0f, 0.0f, 0.0f,
					0.0f, 0.22f },
				{ TEXT("WadeMist"), S::Puff, 3, 4, 8.0f, 2.0f, Upward, 70.0f, 30.0f, 70.0f,
					12.0f, 20.0f, 1.0f, 2.2f, 0.5f, 0.8f, 0.12f, 0.1f, 0.3f, 0.0f, 3.0f, 0.0f, 20.0f },
			} },
			{ TEXT("NS_AcContactGrass"), {
				// Living turf has no loose dust; a step just flicks up a few small dark clumps,
				// kept subtle because grass is most of the world.
				{ TEXT("GrassClumps"), S::Grit, 5, 8, 6.0f, 1.5f, SteepBackward, 45.0f, 120.0f, 200.0f,
					6.0f, 9.0f, 1.0f, 1.0f, 0.4f, 0.6f, 1.0f, 0.0f, 0.7f, -980.0f, 0.6f, 0.0f, 150.0f },
			} },
			{ TEXT("NS_AcWadingSpray"), {
				// Issue #1581: spray thrown up off the bow of a body wading deep. The churn, rings
				// and foam on the water are shaded into the water surface itself (AcWaterWake.ush);
				// only the airborne droplets are particles. The runtime parks this at the waterline
				// on the body, yawed along travel, and drives the rate from depth x speed.
				{ TEXT("WakeSpray"), S::Droplet, 0, 0, 12.0f, 1.0f, SprayForward, 40.0f, 90.0f, 170.0f,
					2.6f, 3.6f, 2.6f, 1.0f, 0.3f, 0.45f, 0.9f, 0.0f, 0.6f, -980.0f, 0.3f, 0.0f, 0.0f,
					0.0f, 0.0f, FVector3f::OneVector, WakeSprayRateParameter, 28.0f },
			} },
		};
	}

	UMaterial* BuildContactMaterial()
	{
		const FString ObjectPath = FString::Printf(TEXT("%s.%s"), ContactMaterialPackage, ContactMaterialName);
		UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
		if (!Material)
		{
			UPackage* Package = CreatePackage(ContactMaterialPackage);
			Material = NewObject<UMaterial>(Package, ContactMaterialName,
				RF_Public | RF_Standalone | RF_Transactional);
			FAssetRegistryModule::AssetCreated(Material);
		}

		Material->GetExpressionCollection().Empty();
		Material->MaterialDomain = MD_Surface;
		Material->BlendMode = BLEND_Translucent;
		// Lit per pixel like the opaque ground (sun, shadows, local lights): dust is dark at night
		// and warm under a torch instead of glowing like the old emissive discs. The cheaper
		// translucency-volume lighting rendered every burst visibly darker than the ground
		// under the same light, so dark mud and white snow vanished against it.
		Material->SetShadingModel(MSM_DefaultLit);
		Material->TranslucencyLightingMode = TLM_SurfacePerPixelLighting;
		Material->TwoSided = true;
		Material->bUsedWithNiagaraSprites = true;
		// Small fast droplets and grit otherwise smear under temporal upscaling.
		Material->bEnableResponsiveAA = true;
		// A camera-facing card lit by its own normal goes dark whenever the sun or moon is behind
		// it, while the up-facing ground beside it stays lit, so bursts vanished looking away
		// from the light. Light every sprite as the ground is lit (world up); the procedural
		// shapes carry their own volume shading (lit top, darker underside).
		Material->bTangentSpaceNormal = false;

		UMaterialExpressionCustom* Sprite = AddMaterialExpression<UMaterialExpressionCustom>(*Material);
		Sprite->Description = TEXT("Procedural contact-burst sprite");
		Sprite->OutputType = CMOT_Float4;
		Sprite->IncludeFilePaths.Add(TEXT("/Plugin/AcBridge/Private/AcContactParticle.ush"));
		Sprite->Code = TEXT("return AcContactSprite(UV, Shape, Seed, Time, Tint, IntersectionFade);");
		auto AddInput = [Sprite](const TCHAR* Name, UMaterialExpression* Expression, int32 Output = 0)
		{
			FCustomInput& Input = Sprite->Inputs.AddDefaulted_GetRef();
			Input.InputName = Name;
			Input.Input.Connect(Output, Expression);
		};
		AddInput(TEXT("UV"), AddMaterialExpression<UMaterialExpressionTextureCoordinate>(*Material));
		// Dynamic Parameter output 0 is channel X, which carries the shape id.
		UMaterialExpressionDynamicParameter* ShapeId =
			AddMaterialExpression<UMaterialExpressionDynamicParameter>(*Material);
		AddInput(TEXT("Shape"), ShapeId);
		AddInput(TEXT("Seed"), AddMaterialExpression<UMaterialExpressionParticleRandom>(*Material));
		AddInput(TEXT("Time"), AddMaterialExpression<UMaterialExpressionTime>(*Material));
		// Particle Color output 5 is RGBA.
		AddInput(TEXT("Tint"), AddMaterialExpression<UMaterialExpressionParticleColor>(*Material), 5);
		// Soften where puffs meet the ground so no sprite shows a hard intersection line.
		UMaterialExpressionDepthFade* DepthFade =
			AddMaterialExpression<UMaterialExpressionDepthFade>(*Material);
		DepthFade->FadeDistanceDefault = 10.0f;
		AddInput(TEXT("IntersectionFade"), DepthFade);

		UMaterialExpressionComponentMask* Rgb =
			AddMaterialExpression<UMaterialExpressionComponentMask>(*Material);
		Rgb->R = true;
		Rgb->G = true;
		Rgb->B = true;
		Rgb->Input.Connect(0, Sprite);
		UMaterialExpressionComponentMask* Alpha =
			AddMaterialExpression<UMaterialExpressionComponentMask>(*Material);
		Alpha->A = true;
		Alpha->Input.Connect(0, Sprite);
		UMaterialExpressionConstant* Rough = AddMaterialExpression<UMaterialExpressionConstant>(*Material);
		Rough->R = 1.0f;
		UMaterialExpressionConstant* NoSpecular =
			AddMaterialExpression<UMaterialExpressionConstant>(*Material);
		NoSpecular->R = 0.0f;

		// Water catches light the way the rain streaks falling beside it do: droplets and ripples
		// add an exposure-invariant highlight (the rain material's recipe) so a splash stays
		// readable at dusk; dust, snow, mud and leaves stay purely lit.
		UMaterialExpressionCustom* Glint = AddMaterialExpression<UMaterialExpressionCustom>(*Material);
		Glint->Description = TEXT("Water highlight weight");
		Glint->OutputType = CMOT_Float1;
		// Droplets sparkle; ripples only sheen, so the ring stays a quiet disturbance on the ground.
		// Mud (clods and silty water) is carried mostly here too, see MudLit below.
		// Embers are the one self-lit shape: all emissive, no scene lighting.
		Glint->Code = TEXT("return Shape < 0.5 ? 0.0 : (Shape < 1.5 ? 0.9 : (Shape < 2.5 ? 0.3 : (Shape > 8.5 ? 1.0 : (Shape > 6.5 ? 0.85 : (Shape > 5.5 ? 0.6 : 0.0)))));");
		FCustomInput& GlintShape = Glint->Inputs.AddDefaulted_GetRef();
		GlintShape.InputName = TEXT("Shape");
		GlintShape.Input.Connect(0, ShapeId);
		UMaterialExpressionMultiply* GlintRgb = AddMaterialExpression<UMaterialExpressionMultiply>(*Material);
		GlintRgb->A.Connect(0, Rgb);
		GlintRgb->B.Connect(0, Glint);
		UMaterialExpressionConstant* FullyInvariant =
			AddMaterialExpression<UMaterialExpressionConstant>(*Material);
		FullyInvariant->R = 1.0f;
		UMaterialExpressionEyeAdaptationInverse* Emissive =
			AddMaterialExpression<UMaterialExpressionEyeAdaptationInverse>(*Material);
		Emissive->LightValueInput.Connect(0, GlintRgb);
		Emissive->AlphaInput.Connect(0, FullyInvariant);

		// Dark mud lit per pixel picks up the overcast sky as a cool grey sheen and ends up lighter
		// than the AC-lit ground it came off, so it vanished everywhere but against the sky. Mud
		// shapes keep only a little scene lighting and hold their authored brown on screen.
		UMaterialExpressionCustom* LitWeight = AddMaterialExpression<UMaterialExpressionCustom>(*Material);
		LitWeight->Description = TEXT("Scene-lit weight");
		LitWeight->OutputType = CMOT_Float1;
		LitWeight->Code = TEXT("return Shape > 8.5 ? 0.0 : (Shape > 6.5 ? 0.3 : 1.0);");
		FCustomInput& LitShape = LitWeight->Inputs.AddDefaulted_GetRef();
		LitShape.InputName = TEXT("Shape");
		LitShape.Input.Connect(0, ShapeId);
		UMaterialExpressionMultiply* LitRgb = AddMaterialExpression<UMaterialExpressionMultiply>(*Material);
		LitRgb->A.Connect(0, Rgb);
		LitRgb->B.Connect(0, LitWeight);

		UMaterialExpressionConstant3Vector* GroundNormal =
			AddMaterialExpression<UMaterialExpressionConstant3Vector>(*Material);
		GroundNormal->Constant = FLinearColor(0.0f, 0.0f, 1.0f);

		UMaterialEditorOnlyData* EditorData = Material->GetEditorOnlyData();
		EditorData->Normal.Connect(0, GroundNormal);
		EditorData->EmissiveColor.Connect(0, Emissive);
		EditorData->BaseColor.Connect(0, LitRgb);
		EditorData->Opacity.Connect(0, Alpha);
		EditorData->Roughness.Connect(0, Rough);
		EditorData->Specular.Connect(0, NoSpecular);
		Material->PostEditChange();
		Material->MarkPackageDirty();
		return AcNiagaraGen::SavePackageFor(*Material) ? Material : nullptr;
	}

	void SetConstantCurve(FRichCurve& Curve, float Value)
	{
		Curve.Reset();
		Curve.AddKey(0.0f, Value);
		Curve.AddKey(1.0f, Value);
	}

	bool ConfigureContactEmitter(UNiagaraStatelessEmitter& Emitter, const FContactEmitterSpec& Spec,
		UMaterialInterface& Material)
	{
		Emitter.SetUniqueEmitterName(Spec.Name);
		FStructProperty* StateProperty = FindFProperty<FStructProperty>(
			UNiagaraStatelessEmitter::StaticClass(), TEXT("EmitterState"));
		FNiagaraEmitterStateData* EmitterState = StateProperty
			? StateProperty->ContainerPtrToValuePtr<FNiagaraEmitterStateData>(&Emitter)
			: nullptr;
		if (!EmitterState)
		{
			UE_LOG(LogAcContactNiagaraGen, Error, TEXT("%s emitter state is unavailable"), Spec.Name);
			return false;
		}
		const bool bRate = Spec.RateParameter != nullptr;
		// Let the particles finish when the component deactivates (a burst's pool slot, or the
		// spray as the body stops or leaves the water).
		EmitterState->InactiveResponse = ENiagaraEmitterInactiveResponse::Complete;
		EmitterState->LoopDurationMode = ENiagaraLoopDurationMode::Fixed;
		if (bRate)
		{
			// Continuous, in bounded loops so the bound rate is re-read promptly (see
			// RateLoopSeconds and the dust field in the weather generator).
			EmitterState->LoopBehavior = ENiagaraLoopBehavior::Infinite;
			EmitterState->LoopDuration.InitConstant(RateLoopSeconds);
		}
		else
		{
			// One burst per activation.
			EmitterState->LoopBehavior = ENiagaraLoopBehavior::Once;
			EmitterState->LoopDuration.InitConstant(
				Spec.LifetimeMax + Spec.SecondBurstDelaySeconds + 0.1f);
		}
		EmitterState->bLoopDelayEnabled = false;
		EmitterState->bRecalculateDurationEachLoop = false;

		FNiagaraStatelessSpawnInfo* Spawn = Emitter.GetNumSpawnInfos() > 0
			? Emitter.GetSpawnInfoByIndex(0) : &Emitter.AddSpawnInfo();
		if (!Spawn)
		{
			return false;
		}
		if (bRate)
		{
			Spawn->Type = ENiagaraStatelessSpawnInfoType::Rate;
			// The baked constant must be non-zero under the binding: the stateless emitter reads
			// a zero baked rate as an emitter that can never spawn and completes the system on
			// activation, before the bound user parameter is ever consulted (the weather dust
			// field bakes its nominal rate for the same reason).
			Spawn->Rate.InitConstant(RateBakedFallbackPerSecond);
			Spawn->Rate.Mode = ENiagaraDistributionMode::Binding;
			Spawn->Rate.ParameterBinding = FNiagaraVariableBase(
				FNiagaraTypeDefinition::GetFloatDef(), Spec.RateParameter);
		}
		else
		{
			Spawn->Type = ENiagaraStatelessSpawnInfoType::Burst;
			Spawn->SpawnTime = 0.0f;
			Spawn->Amount.Mode = ENiagaraDistributionMode::UniformRange;
			Spawn->Amount.Min = Spec.BurstMin;
			Spawn->Amount.Max = FMath::Max(Spec.BurstMin, Spec.BurstMax);
		}
		Spawn->bEnabled = true;
		const FNiagaraStatelessSpawnInfo FirstBurst = *Spawn;
		if (!bRate && Spec.SecondBurstDelaySeconds > 0.0f)
		{
			FNiagaraStatelessSpawnInfo* Second = Emitter.GetNumSpawnInfos() > 1
				? Emitter.GetSpawnInfoByIndex(1) : &Emitter.AddSpawnInfo();
			if (!Second)
			{
				return false;
			}
			*Second = FirstBurst;
			Second->SpawnTime = Spec.SecondBurstDelaySeconds;
		}
		for (int32 Index = (!bRate && Spec.SecondBurstDelaySeconds > 0.0f) ? 2 : 1;
			Index < Emitter.GetNumSpawnInfos(); ++Index)
		{
			if (FNiagaraStatelessSpawnInfo* Extra = Emitter.GetSpawnInfoByIndex(Index))
			{
				Extra->bEnabled = false;
			}
		}

		// Disable everything the source emitter carries, then enable exactly what this spec uses.
		for (UNiagaraStatelessModule* Module : Emitter.GetModules())
		{
			if (Module && !Module->IsA<UNiagaraStatelessModule_InitializeParticle>() &&
				!Module->IsA<UNiagaraStatelessModule_ShapeLocation>() &&
				!Module->IsA<UNiagaraStatelessModule_SolveVelocitiesAndForces>())
			{
				Module->SetIsModuleEnabled(false);
			}
		}

		const bool bRadial = Spec.RadialOriginDepthCm > 0.0f;
		auto* Shape = FindOrAddModule<UNiagaraStatelessModule_ShapeLocation>(Emitter);
		if (bRadial)
		{
			// Exactly on the ring (no disc coverage), all the way around.
			Shape->ShapePrimitive = ENSM_ShapePrimitive::Ring;
			Shape->RingRadius.InitConstant(Spec.SpawnRadiusCm);
			Shape->DiscCoverage.InitConstant(0.0f);
			Shape->RingUDistribution.InitConstant(0.0f);
			Shape->ShapeScale.InitConstant(FVector3f(1.0f, 1.0f, 1.0f));
		}
		else
		{
			Shape->ShapePrimitive = ENSM_ShapePrimitive::Sphere;
			Shape->SphereRadius.InitConstant(Spec.SpawnRadiusCm);
			// A flattened sphere: the burst starts from the footprint, not a ball around the ankle.
			Shape->ShapeScale.InitConstant(FVector3f(1.0f, 1.0f, 0.25f));
		}
		Shape->CoordinateSpace = ENiagaraCoordinateSpace::Simulation;
		Shape->TransformOffset.InitConstant(FVector3f(Spec.SpawnForwardCm, 0.0f, Spec.SpawnLiftCm));

		auto* Initialize = FindOrAddModule<UNiagaraStatelessModule_InitializeParticle>(Emitter);
		Initialize->LifetimeDistribution.Mode = ENiagaraDistributionMode::UniformRange;
		Initialize->LifetimeDistribution.Min = Spec.LifetimeMin;
		Initialize->LifetimeDistribution.Max = Spec.LifetimeMax;
		// The ground's albedo arrives per burst from the classifier.
		Initialize->ColorDistribution.Mode = ENiagaraDistributionMode::Binding;
		Initialize->ColorDistribution.ParameterBinding =
			FNiagaraVariableBase(FNiagaraTypeDefinition::GetColorDef(), ContactTintParameter);
		// UniformRange samples one random for both axes, so a sprite keeps its aspect.
		Initialize->SpriteSizeDistribution.Mode = ENiagaraDistributionMode::UniformRange;
		Initialize->SpriteSizeDistribution.Min = FVector2f(Spec.SizeMin, Spec.SizeMin * Spec.Elongation);
		Initialize->SpriteSizeDistribution.Max = FVector2f(Spec.SizeMax, Spec.SizeMax * Spec.Elongation);
		Initialize->SpriteRotationDistribution.Mode = ENiagaraDistributionMode::UniformRange;
		Initialize->SpriteRotationDistribution.Min = 0.0f;
		Initialize->SpriteRotationDistribution.Max = IsDropletShape(Spec.Shape) ? 0.0f : 360.0f;

		auto* Fade = FindOrAddModule<UNiagaraStatelessModule_ScaleColor>(Emitter);
		Fade->ScaleDistribution.Mode = ENiagaraDistributionMode::ColorGradient;
		Fade->ScaleDistribution.ChannelCurves.SetNum(4);
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			SetConstantCurve(Fade->ScaleDistribution.ChannelCurves[Channel], Spec.ColorScale[Channel]);
		}
		FRichCurve& AlphaCurve = Fade->ScaleDistribution.ChannelCurves[3];
		AlphaCurve.Reset();
		AlphaCurve.AddKey(0.0f, Spec.FadeInEnd > 0.0f ? 0.0f : Spec.PeakAlpha);
		if (Spec.FadeInEnd > 0.0f)
		{
			AlphaCurve.AddKey(Spec.FadeInEnd, Spec.PeakAlpha);
		}
		AlphaCurve.AddKey(Spec.FadeOutStart, Spec.PeakAlpha);
		AlphaCurve.AddKey(1.0f, 0.0f);
		// Curve baking supplies the key-time range; UpdateTimeRangeFromDistribution would
		// overwrite it with the array form and collapse the age lookup (see the climate path).
		Fade->ScaleDistribution.UpdateValuesFromDistribution();
		Fade->SetIsModuleEnabled(true);

		auto* Grow = FindOrAddModule<UNiagaraStatelessModule_ScaleSpriteSize>(Emitter);
		if (!FMath::IsNearlyEqual(Spec.GrowthAtDeath, 1.0f))
		{
			// Fast early growth that eases out, the way a puff or ripple spreads.
			Grow->ScaleDistribution.Mode = ENiagaraDistributionMode::NonUniformCurve;
			Grow->ScaleDistribution.ChannelCurves.SetNum(2);
			for (FRichCurve& Curve : Grow->ScaleDistribution.ChannelCurves)
			{
				Curve.Reset();
				Curve.AddKey(0.0f, 1.0f);
				Curve.AddKey(0.35f, 1.0f + (Spec.GrowthAtDeath - 1.0f) * 0.7f);
				Curve.AddKey(1.0f, Spec.GrowthAtDeath);
			}
			Grow->ScaleDistribution.UpdateValuesFromDistribution();
			Grow->SetIsModuleEnabled(true);
		}

		if (Spec.SpeedMax > 0.0f && bRadial)
		{
			auto* Velocity = FindOrAddModule<UNiagaraStatelessModule_AddVelocity>(Emitter);
			Velocity->VelocityType = ENSM_VelocityType::FromPoint;
			Velocity->PointVelocityDistribution.Mode = ENiagaraDistributionMode::UniformRange;
			Velocity->PointVelocityDistribution.Min = Spec.SpeedMin;
			Velocity->PointVelocityDistribution.Max = Spec.SpeedMax;
			Velocity->PointVelocityScale.InitConstant(1.0f);
			Velocity->PointOrigin = FVector3f(0.0f, 0.0f, Spec.SpawnLiftCm - Spec.RadialOriginDepthCm);
			Velocity->CoordinateSpace = ENiagaraCoordinateSpace::Local;
			Velocity->SetIsModuleEnabled(true);
		}
		else if (Spec.SpeedMax > 0.0f)
		{
			auto* Velocity = FindOrAddModule<UNiagaraStatelessModule_AddVelocity>(Emitter);
			Velocity->VelocityType = ENSM_VelocityType::InCone;
			Velocity->ConeVelocityDistribution.Mode = ENiagaraDistributionMode::UniformRange;
			Velocity->ConeVelocityDistribution.Min = Spec.SpeedMin;
			Velocity->ConeVelocityDistribution.Max = Spec.SpeedMax;
			Velocity->ConeVelocityScale.InitConstant(1.0f);
			Velocity->ConeRotationType = ENSM_ConeRotationType::Direction;
			Velocity->ConeDirection.InitConstant(Spec.ConeDirection.GetSafeNormal());
			Velocity->ConeAngle = Spec.ConeAngleDegrees;
			Velocity->InnerCone = 0.0f;
			Velocity->CoordinateSpace = ENiagaraCoordinateSpace::Local;
			Velocity->SetIsModuleEnabled(true);
		}
		if (Spec.Shape != EContactShape::Ripple)
		{
			auto* Wind = FindOrAddModule<UNiagaraStatelessModule_AccelerationForce>(Emitter);
			Wind->AccelerationDistribution.Mode = ENiagaraDistributionMode::Binding;
			Wind->AccelerationDistribution.ParameterBinding =
				FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), ContactWindParameter);
			Wind->CoordinateSpace = ENiagaraCoordinateSpace::World;
			Wind->SetIsModuleEnabled(true);
		}
		if (Spec.GravityZ != 0.0f)
		{
			auto* Gravity = FindOrAddModule<UNiagaraStatelessModule_GravityForce>(Emitter);
			Gravity->GravityDistribution.Mode = ENiagaraDistributionMode::NonUniformConstant;
			Gravity->GravityDistribution.Min = FVector3f(0.0f, 0.0f, Spec.GravityZ);
			Gravity->GravityDistribution.Max = Gravity->GravityDistribution.Min;
			Gravity->SetIsModuleEnabled(true);
		}
		if (Spec.Drag > 0.0f)
		{
			auto* Drag = FindOrAddModule<UNiagaraStatelessModule_Drag>(Emitter);
			Drag->DragDistribution.InitConstant(Spec.Drag);
			Drag->SetIsModuleEnabled(true);
		}
		if (Spec.CurlStrength > 0.0f)
		{
			auto* Curl = FindOrAddModule<UNiagaraStatelessModule_CurlNoiseForce>(Emitter);
			Curl->NoiseStrength = Spec.CurlStrength;
			Curl->NoiseFrequency = 0.01f;
			Curl->SetIsModuleEnabled(true);
		}
		if (Spec.SpinDegreesPerSecond > 0.0f)
		{
			auto* Spin = FindOrAddModule<UNiagaraStatelessModule_SpriteRotationRate>(Emitter);
			Spin->RotationRateDistribution.Mode = ENiagaraDistributionMode::UniformRange;
			Spin->RotationRateDistribution.Min = -Spec.SpinDegreesPerSecond;
			Spin->RotationRateDistribution.Max = Spec.SpinDegreesPerSecond;
			Spin->SetIsModuleEnabled(true);
		}

		auto* ShapeId = FindOrAddModule<UNiagaraStatelessModule_DynamicMaterialParameters>(Emitter);
		ShapeId->bParameter0Enabled = true;
		ShapeId->bParameter1Enabled = false;
		ShapeId->bParameter2Enabled = false;
		ShapeId->bParameter3Enabled = false;
		ShapeId->Parameter0.bXChannelEnabled = true;
		ShapeId->Parameter0.bYChannelEnabled = false;
		ShapeId->Parameter0.bZChannelEnabled = false;
		ShapeId->Parameter0.bWChannelEnabled = false;
		ShapeId->Parameter0.XChannelDistribution.InitConstant(static_cast<float>(Spec.Shape));
		ShapeId->SetIsModuleEnabled(true);

		const bool bRipple = Spec.Shape == EContactShape::Ripple;
		const bool bDroplet = IsDropletShape(Spec.Shape) && Spec.Elongation > 1.0f;
		if (bRipple)
		{
			// Lie on the ground, tilted to its slope.
			auto* Facing = FindOrAddModule<UNiagaraStatelessModule_SpriteFacingAndAlignment>(Emitter);
			Facing->bSpriteFacingEnabled = true;
			Facing->SpriteFacing.Mode = ENiagaraDistributionMode::Binding;
			Facing->SpriteFacing.ParameterBinding =
				FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), ContactNormalParameter);
			Facing->bSpriteAlignmentEnabled = true;
			Facing->SpriteAlignment.InitConstant(FVector3f(1.0f, 0.0f, 0.0f));
			Facing->SetIsModuleEnabled(true);
		}

		for (UNiagaraRendererProperties* Renderer : Emitter.GetRenderers())
		{
			if (UNiagaraSpriteRendererProperties* SpriteRenderer =
				Cast<UNiagaraSpriteRendererProperties>(Renderer))
			{
				SpriteRenderer->Material = &Material;
				SpriteRenderer->MaterialUserParamBinding.Parameter = FNiagaraVariable();
				SpriteRenderer->FacingMode = bRipple
					? ENiagaraSpriteFacingMode::CustomFacingVector
					: ENiagaraSpriteFacingMode::FaceCamera;
				SpriteRenderer->Alignment = bRipple
					? ENiagaraSpriteAlignment::CustomAlignment
					: (bDroplet ? ENiagaraSpriteAlignment::VelocityAligned
						: ENiagaraSpriteAlignment::Unaligned);
			}
		}
		Emitter.PostEditChange();
		return true;
	}

	bool GenerateSystem(UNiagaraSystem& Source, const FContactSystemSpec& Spec, UMaterial& Material)
	{
		UE_LOG(LogAcContactNiagaraGen, Display, TEXT("configuring %s"), Spec.AssetName);
		UNiagaraSystem* System = AcNiagaraGen::LoadOrDuplicateSystem(Source, Spec.AssetName);
		if (!System || System->GetEmitterHandles().Num() == 0)
		{
			return false;
		}
		// Drop the retired weather-material binding the old contact systems carried.
		const FNiagaraVariable WeatherMaterialParameter(
			FNiagaraTypeDefinition::GetUMaterialDef(), TEXT("User.WeatherMaterial"));
		System->GetExposedParameters().RemoveParameter(WeatherMaterialParameter);
		const FNiagaraVariable TintParameter(FNiagaraTypeDefinition::GetColorDef(), ContactTintParameter);
		System->GetExposedParameters().AddParameter(TintParameter);
		System->GetExposedParameters().SetParameterValue(FLinearColor::White, TintParameter);
		const FNiagaraVariable WindParameter(FNiagaraTypeDefinition::GetVec3Def(), ContactWindParameter);
		System->GetExposedParameters().AddParameter(WindParameter);
		System->GetExposedParameters().SetParameterValue(FVector3f::ZeroVector, WindParameter);
		const FNiagaraVariable NormalParameter(FNiagaraTypeDefinition::GetVec3Def(), ContactNormalParameter);
		System->GetExposedParameters().AddParameter(NormalParameter);
		System->GetExposedParameters().SetParameterValue(FVector3f::UpVector, NormalParameter);
		for (const FContactEmitterSpec& EmitterSpec : Spec.Emitters)
		{
			if (EmitterSpec.RateParameter != nullptr)
			{
				// Rate-driven emitters start silent; the runtime raises the rate as the body wades.
				const FNiagaraVariable RateParameter(
					FNiagaraTypeDefinition::GetFloatDef(), EmitterSpec.RateParameter);
				System->GetExposedParameters().AddParameter(RateParameter);
				System->GetExposedParameters().SetParameterValue(0.0f, RateParameter);
			}
		}

		while (System->GetEmitterHandles().Num() > Spec.Emitters.Num())
		{
			System->RemoveEmitterHandle(System->GetEmitterHandle(System->GetEmitterHandles().Num() - 1));
		}
		while (System->GetEmitterHandles().Num() < Spec.Emitters.Num())
		{
			const int32 Index = System->GetEmitterHandles().Num();
			System->DuplicateEmitterHandle(System->GetEmitterHandle(0), FName(Spec.Emitters[Index].Name));
		}
		for (int32 Index = 0; Index < Spec.Emitters.Num(); ++Index)
		{
			FNiagaraEmitterHandle& Handle = System->GetEmitterHandle(Index);
			if (Handle.GetEmitterMode() != ENiagaraEmitterMode::Stateless ||
				!Handle.GetStatelessEmitter())
			{
				UE_LOG(LogAcContactNiagaraGen, Error, TEXT("%s emitter %d is not stateless"),
					Spec.AssetName, Index);
				return false;
			}
			Handle.SetName(FName(Spec.Emitters[Index].Name), *System);
			if (!ConfigureContactEmitter(*Handle.GetStatelessEmitter(), Spec.Emitters[Index], Material))
			{
				return false;
			}
		}
		System->SetWarmupTime(0.0f);
		System->SetWarmupTickDelta(1.0f / 30.0f);
		if (!AcNiagaraGen::SaveSystem(*System))
		{
			UE_LOG(LogAcContactNiagaraGen, Error, TEXT("failed to save %s"), Spec.AssetName);
			return false;
		}
		UE_LOG(LogAcContactNiagaraGen, Display, TEXT("generated %s"), Spec.AssetName);
		return true;
	}
}

int32 AcContactNiagaraGenerator::Generate()
{
	UMaterial* Material = BuildContactMaterial();
	UNiagaraSystem* Source = LoadObject<UNiagaraSystem>(nullptr, SourceSystemPath);
	if (!Material || !Source)
	{
		UE_LOG(LogAcContactNiagaraGen, Error,
			TEXT("contact generator requires its sprite material and the source precipitation system"));
		return 1;
	}
	for (const FContactSystemSpec& Spec : MakeContactSystems())
	{
		if (!GenerateSystem(*Source, Spec, *Material))
		{
			return 2;
		}
	}
	return 0;
}
