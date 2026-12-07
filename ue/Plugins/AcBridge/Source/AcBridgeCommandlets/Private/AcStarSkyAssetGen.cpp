#include "AcStarSkyAssetGen.h"
#include "AcWorldMaterialWeather.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionDistance.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionSkyAtmosphereViewLuminance.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionViewProperty.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcStarSkyGen, Log, All);

static constexpr const TCHAR* SkyPackageRoot = TEXT("/Game/Mattekar/Rendition/Sky/");
static constexpr const TCHAR* BlackTexture = TEXT("/Engine/EngineResources/Black.Black");

template <typename ExpressionType>
static ExpressionType* AddSkyExpression(UMaterial& Material)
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
		UMaterialExpressionScalarParameter* Parameter = AddSkyExpression<UMaterialExpressionScalarParameter>(Material);
		Parameter->ParameterName = Name;
		Parameter->DefaultValue = Default;
		return Parameter;
	}
	UMaterialExpressionVectorParameter* Vector(const TCHAR* Name, const FLinearColor& Default) const
	{
		UMaterialExpressionVectorParameter* Parameter = AddSkyExpression<UMaterialExpressionVectorParameter>(Material);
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
		UMaterialExpressionTextureCoordinate* Coordinate = AddSkyExpression<UMaterialExpressionTextureCoordinate>(Material);
		Coordinate->CoordinateIndex = Index;
		return Coordinate;
	}
	/** A view-space axis expressed in world space (x = screen right, y = screen up). */
	UMaterialExpressionTransform* ViewAxis(const FLinearColor& Axis) const
	{
		UMaterialExpressionConstant3Vector* Constant = AddSkyExpression<UMaterialExpressionConstant3Vector>(Material);
		Constant->Constant = Axis;
		UMaterialExpressionTransform* Transform = AddSkyExpression<UMaterialExpressionTransform>(Material);
		Transform->TransformSourceType = TRANSFORMSOURCE_View;
		Transform->TransformType = TRANSFORM_World;
		Transform->Input.Connect(0, Constant);
		return Transform;
	}
	UMaterialExpressionViewProperty* View(EMaterialExposedViewProperty Property) const
	{
		UMaterialExpressionViewProperty* Expression = AddSkyExpression<UMaterialExpressionViewProperty>(Material);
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
static bool BuildSkyMaterial(const TCHAR* AssetName, EBlendMode BlendMode, EMaterialTranslucencyPass TranslucencyPass,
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
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, Material, *Filename, Args);
	UE_LOG(LogAcStarSkyGen, Display, TEXT("%s %s"), bSaved ? TEXT("Generated") : TEXT("FAILED"), *PackageName);
	return bSaved;
}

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
// UAcFarTerrainDomain sets every parameter from the window and ac.FarTerrain.*. Weather never wets or whitens it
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
	const FAcSkyMaterialGraph Graph{ *Material };
	UMaterialExpressionScalarParameter* Haze = Graph.Scalar(TEXT("Haze"), 0.0f);
	// The camera-to-pixel range, not the view depth: the thresholds are ranges from the player, and a view depth
	// would fade off-axis ground later and shift the fade as the camera turns.
	UMaterialExpressionDistance* Range = AddSkyExpression<UMaterialExpressionDistance>(*Material);
	Range->A.Connect(0, AddSkyExpression<UMaterialExpressionWorldPosition>(*Material));
	Range->B.Connect(0, AddSkyExpression<UMaterialExpressionCameraPositionWS>(*Material));
	UMaterialExpressionCustom* Fade = Graph.Custom(TEXT("Far terrain: 0 at the window's edge, 1 at the far edge"),
		CMOT_Float1, TEXT("float T = saturate((Range - FadeStart) / max(FadeEnd - FadeStart, 1.0));\n")
			TEXT("return T * T * (3.0 - 2.0 * T);"),
		{ { TEXT("Range"), Range },
		  { TEXT("FadeStart"), Graph.Scalar(TEXT("FadeStartCm"), 140000.0f) },
		  { TEXT("FadeEnd"), Graph.Scalar(TEXT("FadeEndCm"), 470000.0f) } });
	UMaterialExpressionCustom* Albedo = Graph.Custom(TEXT("Far terrain: the type colour toned to the ground's, hazed"),
		CMOT_Float3, TEXT("float Grey = dot(Color.rgb, float3(0.299, 0.587, 0.114));\n")
			TEXT("float3 Toned = lerp(Grey.xxx, Color.rgb, Saturation * (1.0 - HazeDesaturation * Fade)) * Albedo;\n")
			TEXT("return Toned * (1.0 - Haze * Fade);"),
		{ { TEXT("Color"), AddSkyExpression<UMaterialExpressionVertexColor>(*Material) },
		  { TEXT("Saturation"), Graph.Scalar(TEXT("Saturation"), 1.0f) },
		  { TEXT("Albedo"), Graph.Scalar(TEXT("Albedo"), 1.0f) },
		  { TEXT("HazeDesaturation"), Graph.Scalar(TEXT("HazeDesaturation"), 0.0f) },
		  { TEXT("Haze"), Haze }, { TEXT("Fade"), Fade } });
	UMaterialExpressionCustom* Direction = Graph.Custom(
		TEXT("Far terrain: this compass direction, just above the horizon"), CMOT_Float3, HorizonDirectionCode(),
		{ { TEXT("ViewDirection"), AddSkyExpression<UMaterialExpressionCameraVectorWS>(*Material) } });
	UMaterialExpressionSkyAtmosphereViewLuminance* Horizon =
		AddSkyExpression<UMaterialExpressionSkyAtmosphereViewLuminance>(*Material);
	// WorldDirection is private on the engine class; it is the node's only input.
	if (FExpressionInput* WorldDirection = Horizon->GetInput(0))
	{
		WorldDirection->Connect(0, Direction);
	}
	UMaterialExpressionCustom* Distance = Graph.Custom(TEXT("Far terrain: the horizon taking over with distance"),
		CMOT_Float3, TEXT("return Horizon * (Haze * Fade);"),
		{ { TEXT("Horizon"), Horizon }, { TEXT("Haze"), Haze }, { TEXT("Fade"), Fade } });
	UMaterialEditorOnlyData& Inputs = *Material->GetEditorOnlyData();
	Inputs.BaseColor.Connect(0, Albedo);
	Inputs.EmissiveColor.Connect(0, Distance);
	Inputs.Roughness.Connect(0, Graph.Scalar(TEXT("Roughness"), 1.0f));
	Inputs.Specular.Connect(0, Graph.Scalar(TEXT("Specular"), 0.25f));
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

int32 UAcStarSkyAssetGenCommandlet::Main(const FString& /*Params*/)
{
	bool bOk = true;
	bOk &= BuildFarTerrainMaterial();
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
