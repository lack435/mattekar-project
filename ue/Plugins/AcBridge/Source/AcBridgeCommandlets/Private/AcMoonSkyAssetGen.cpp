#include "AcMoonSkyAssetGen.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogAcMoonSkyGen, Log, All);

namespace
{
	constexpr const TCHAR* MoonPackageName = TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonRemastered");
	constexpr const TCHAR* MoonAssetName = TEXT("M_AcMoonRemastered");
	constexpr const TCHAR* MoonDefaultTexture =
		TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture");

	template <typename T>
	T* AddMoonExpression(UMaterial& Material)
	{
		T* Expression = NewObject<T>(&Material, NAME_None, RF_Transactional);
		Material.GetExpressionCollection().AddExpression(Expression);
		return Expression;
	}

	// The lit disc. The quad's UV is the authored retail mapping (u right, v down as seen
	// from the sky origin); the sphere normal is rebuilt from it in the quad's own frame, and
	// SunDirDisc is the sun direction expressed in that same frame (right, up, toward viewer)
	// by AcLightingControllerMoons.cpp. So a full moon is L = (0,0,1) and the terminator is
	// where n.L crosses zero -- no world-space basis reaches the shader.
	//
	// Shading: a soft terminator (smoothstep over TerminatorSoftness of the radius) with a
	// little limb darkening toward it, and an Earthshine floor so the night side stays a
	// faint body against the sky rather than vanishing into it. The atmosphere (Alb'arel)
	// is a limb glow plus a slowly drifting haze band, both confined to the lit side so a
	// crescent reads as one sphere: the #1485 rim-on-the-dark-side defect cannot come back.
	const TCHAR* MoonCode()
	{
		return TEXT(R"HLSL(
float4 tex = Texture2DSample(MoonTexture, MoonTextureSampler, UV);
float2 p = float2(UV.x - 0.5, 0.5 - UV.y) * 2.0 / max(DiscRadius, 0.05);
float r2 = dot(p, p);
float3 n = normalize(float3(p, sqrt(saturate(1.0 - r2))));
float3 n0 = n; // the bare sphere normal: the storm projection uses it, relief tilts n below
// Live storm layer (Remastered art, #1478): a cloud sheet in the storm's own tangent
// frame, projected onto the sphere around a centre the controller drifts, and spun with
// differential rotation (fast at the eye, a slow floor outside). Two half-period phases
// crossfade so the shear never accumulates. StormCenter = (x, y, sheet radius, -),
// StormSpin = (core rad/s, outer floor rad/s, falloff radius in sheet units); StormPeriod
// is the flow-map phase period in seconds. Vector parameters reach a Custom node as
// float3, so the period travels as its own scalar.
float3 baseColor = tex.rgb;
float stormHaze = 0.0;
if (StormValid > 0.5)
{
    float2 c = StormCenter.xy;
    float3 C = float3(c, sqrt(saturate(1.0 - dot(c, c))));
    float3 east = normalize(cross(float3(0.0, 1.0, 0.0), C));
    float3 north = cross(C, east);
    float R = max(StormCenter.z, 0.05);
    float2 e = float2(dot(n0, east), dot(n0, north)) / R;
    float rr = length(e);
    float w = StormSpin.x / (1.0 + (rr * rr) / max(StormSpin.z * StormSpin.z, 1e-4)) + StormSpin.y;
    float period = max(StormPeriod, 1.0);
    float f1 = frac(Time / period);
    float f2 = frac(Time / period + 0.5);
    float a1 = -w * (f1 - 0.5) * period; // clockwise for positive spin
    float a2 = -w * (f2 - 0.5) * period;
    float2 e1 = float2(e.x * cos(a1) - e.y * sin(a1), e.x * sin(a1) + e.y * cos(a1));
    float2 e2 = float2(e.x * cos(a2) - e.y * sin(a2), e.x * sin(a2) + e.y * cos(a2));
    float4 s1 = Texture2DSample(StormMap, StormMapSampler, float2(e1.x, -e1.y) * 0.5 + 0.5);
    float4 s2 = Texture2DSample(StormMap, StormMapSampler, float2(e2.x, -e2.y) * 0.5 + 0.5);
    float4 s = lerp(s1, s2, abs(f1 - 0.5) * 2.0);
    float inside = step(rr, 1.0) * step(0.02, dot(n0, C));
    float a = saturate(s.a) * inside;
    baseColor = lerp(tex.rgb, s.rgb, a);
    stormHaze = a;
}
// Authored surface map (Remastered art, #1478): R height, G atmosphere haze mask.
// The height gradient tilts the sphere normal in the disc frame so craters and cloud
// decks catch the terminator; SurfaceMapValid gates it so the retail art (no map)
// shades the bare sphere exactly as before.
float authoredHaze = 0.0;
if (SurfaceMapValid > 0.5)
{
    float2 e = float2(SurfaceTexel, 0.0);
    float hR = Texture2DSample(SurfaceMap, SurfaceMapSampler, UV + e.xy).r;
    float hL = Texture2DSample(SurfaceMap, SurfaceMapSampler, UV - e.xy).r;
    float hD = Texture2DSample(SurfaceMap, SurfaceMapSampler, UV + e.yx).r;
    float hU = Texture2DSample(SurfaceMap, SurfaceMapSampler, UV - e.yx).r;
    // Image v runs down, disc y runs up: the vertical gradient flips sign.
    float2 grad = float2(hR - hL, hU - hD) * ReliefStrength;
    float3 tx = normalize(float3(n.z, 0.0, -n.x));
    float3 ty = normalize(cross(n, tx));
    n = normalize(n - (tx * grad.x + ty * grad.y));
    authoredHaze = Texture2DSample(SurfaceMap, SurfaceMapSampler, UV).g;
}
float3 L = normalize(SunDirDisc.xyz);
float ndl = dot(n, L);
float soft = max(TerminatorSoftness, 0.001);
// Opposition: a moon has no limb darkening when the sun faces the viewer (its surface is
// retroreflective), but a plain n.L reads the whole limb as terminator at full phase and
// rings the disc dark against a bright sky. Bias the terminator test toward lit at the
// limb by how much the sun faces the viewer; a half moon (L.z ~ 0) keeps its exact line.
float limbBias = saturate(L.z) * (1.0 - n0.z) * 0.4;
float lit = smoothstep(-soft, soft, ndl + limbBias);
float wrap = saturate(ndl * 0.5 + 0.5);
// Terminator-side darkening: the retail fallback keeps its original 0.55 floor exactly; the
// authored art (the accepted Remastered look) keeps a gentler 0.8.
float wrapFloor = lerp(0.55, 0.8, SurfaceMapValid);
float shade = lerp(Earthshine, 1.0, lit * lerp(wrapFloor, 1.0, wrap));
// Value noise for the haze band (same hash family as the biome stone material).
float2 q = p * 2.5 + float2(Time * 0.013, -Time * 0.007);
float2 qi = floor(q), qf = frac(q);
qf = qf * qf * (3.0 - 2.0 * qf);
float4 h = frac(sin(float4(
    dot(qi, float2(127.1, 311.7)),
    dot(qi + float2(1, 0), float2(127.1, 311.7)),
    dot(qi + float2(0, 1), float2(127.1, 311.7)),
    dot(qi + float2(1, 1), float2(127.1, 311.7)))) * 43758.5453);
float haze = lerp(lerp(h.x, h.y, qf.x), lerp(h.z, h.w, qf.x), qf.y);
float band = smoothstep(0.45, 0.75, haze);
float limb = pow(saturate(1.0 - n.z), 2.5);
// With authored art the drifting haze band rides the authored cloud mask instead of
// covering the whole disc, so the atmosphere lives where the art puts its clouds.
float bandMask = lerp(1.0, max(authoredHaze, stormHaze), SurfaceMapValid);
float3 atmo = AtmosphereTint.rgb * AtmosphereStrength * lit *
    (limb * 0.9 + band * 0.22 * (1.0 - limb) * bandMask) * 0.35;
float inside = step(r2, 1.0);
float3 color = baseColor * shade + atmo * inside;
return float4(color * EmissiveBoost, tex.a * Opacity);
)HLSL");
	}

	UMaterial* BuildMoonRemasteredMaterial()
	{
		UMaterial* Material = LoadObject<UMaterial>(
			nullptr, *(FString(MoonPackageName) + TEXT(".") + MoonAssetName));
		UPackage* Package = Material ? Material->GetOutermost() : CreatePackage(MoonPackageName);
		if (Package == nullptr)
		{
			return nullptr;
		}
		const bool bCreated = Material == nullptr;
		if (Material == nullptr)
		{
			Material = NewObject<UMaterial>(
				Package, MoonAssetName, RF_Public | RF_Standalone | RF_Transactional);
		}
		if (Material == nullptr)
		{
			return nullptr;
		}

		Material->GetExpressionCollection().Empty();
		Material->MaterialDomain = MD_Surface;
		Material->BlendMode = BLEND_Translucent;
		Material->SetShadingModel(MSM_Unlit);
		Material->TwoSided = true;
		// Same translucency fog path as M_AcMoon (#1468/#1470): aerial perspective dims a low
		// moon and the volumetric clouds draw over the disc (per-pixel cloud fogging).
		Material->bUseTranslucencyVertexFog = true;
		Material->bApplyCloudFogging = true;
		Material->bComputeFogPerPixel = true;

		UTexture* Fallback = LoadObject<UTexture>(nullptr, MoonDefaultTexture);

		UMaterialExpressionTextureObjectParameter* MoonTexture =
			AddMoonExpression<UMaterialExpressionTextureObjectParameter>(*Material);
		MoonTexture->ParameterName = TEXT("MoonTexture");
		MoonTexture->Texture = Fallback;
		MoonTexture->SamplerType = SAMPLERTYPE_Color;
		// The authored surface map (linear: R height, G haze mask), unused until
		// SurfaceMapValid is set by the controller with promoted Remastered art.
		UMaterialExpressionTextureObjectParameter* SurfaceMap =
			AddMoonExpression<UMaterialExpressionTextureObjectParameter>(*Material);
		SurfaceMap->ParameterName = TEXT("SurfaceMap");
		SurfaceMap->Texture = Fallback;
		SurfaceMap->SamplerType = SAMPLERTYPE_LinearColor;
		// The live storm sheet (sRGB cloud colour + density alpha), Alb'arel only.
		UMaterialExpressionTextureObjectParameter* StormMap =
			AddMoonExpression<UMaterialExpressionTextureObjectParameter>(*Material);
		StormMap->ParameterName = TEXT("StormMap");
		StormMap->Texture = Fallback;
		StormMap->SamplerType = SAMPLERTYPE_Color;

		auto Scalar = [&](const TCHAR* Name, float Default)
		{
			UMaterialExpressionScalarParameter* P =
				AddMoonExpression<UMaterialExpressionScalarParameter>(*Material);
			P->ParameterName = Name;
			P->DefaultValue = Default;
			return P;
		};
		auto Vector = [&](const TCHAR* Name, const FLinearColor& Default)
		{
			UMaterialExpressionVectorParameter* P =
				AddMoonExpression<UMaterialExpressionVectorParameter>(*Material);
			P->ParameterName = Name;
			P->DefaultValue = Default;
			return P;
		};
		// Defaults mirror the runtime cvar defaults so a stray instance reads sensibly.
		UMaterialExpressionScalarParameter* EmissiveBoost = Scalar(TEXT("EmissiveBoost"), 48.0f);
		UMaterialExpressionScalarParameter* Opacity = Scalar(TEXT("Opacity"), 1.0f);
		UMaterialExpressionScalarParameter* TerminatorSoftness = Scalar(TEXT("TerminatorSoftness"), 0.18f);
		UMaterialExpressionScalarParameter* Earthshine = Scalar(TEXT("Earthshine"), 0.07f);
		UMaterialExpressionScalarParameter* DiscRadius = Scalar(TEXT("DiscRadius"), 0.96f);
		UMaterialExpressionScalarParameter* AtmosphereStrength = Scalar(TEXT("AtmosphereStrength"), 0.0f);
		UMaterialExpressionScalarParameter* SurfaceMapValid = Scalar(TEXT("SurfaceMapValid"), 0.0f);
		UMaterialExpressionScalarParameter* SurfaceTexel = Scalar(TEXT("SurfaceTexel"), 1.0f / 2048.0f);
		UMaterialExpressionScalarParameter* ReliefStrength = Scalar(TEXT("ReliefStrength"), 6.0f);
		UMaterialExpressionScalarParameter* StormValid = Scalar(TEXT("StormValid"), 0.0f);
		UMaterialExpressionVectorParameter* StormCenter =
			Vector(TEXT("StormCenter"), FLinearColor(0.0f, 0.0f, 1.0f, 0.0f));
		UMaterialExpressionVectorParameter* StormSpin =
			Vector(TEXT("StormSpin"), FLinearColor(0.035f, 0.0105f, 0.35f, 0.0f));
		UMaterialExpressionScalarParameter* StormPeriod = Scalar(TEXT("StormPeriod"), 45.0f);
		UMaterialExpressionVectorParameter* SunDirDisc =
			Vector(TEXT("SunDirDisc"), FLinearColor(0.0f, 0.0f, 1.0f, 0.0f));
		UMaterialExpressionVectorParameter* AtmosphereTint =
			Vector(TEXT("AtmosphereTint"), FLinearColor(1.0f, 0.92f, 0.75f, 1.0f));

		UMaterialExpressionTextureCoordinate* TexCoord =
			AddMoonExpression<UMaterialExpressionTextureCoordinate>(*Material);
		UMaterialExpressionTime* Time = AddMoonExpression<UMaterialExpressionTime>(*Material);

		UMaterialExpressionCustom* Disc = AddMoonExpression<UMaterialExpressionCustom>(*Material);
		Disc->Description = TEXT("Remastered moon: sun-lit sphere from the retail disc art (#1478)");
		Disc->OutputType = CMOT_Float4;
		Disc->Code = MoonCode();
		Disc->Inputs.Reset();
		auto AddInput = [Disc](const TCHAR* Name, UMaterialExpression* Expression, int32 Output = 0)
		{
			FCustomInput& Input = Disc->Inputs.AddDefaulted_GetRef();
			Input.InputName = FName(Name);
			Input.Input.Connect(Output, Expression);
		};
		AddInput(TEXT("MoonTexture"), MoonTexture);
		AddInput(TEXT("UV"), TexCoord);
		AddInput(TEXT("SunDirDisc"), SunDirDisc);
		AddInput(TEXT("TerminatorSoftness"), TerminatorSoftness);
		AddInput(TEXT("Earthshine"), Earthshine);
		AddInput(TEXT("DiscRadius"), DiscRadius);
		AddInput(TEXT("AtmosphereStrength"), AtmosphereStrength);
		AddInput(TEXT("AtmosphereTint"), AtmosphereTint);
		AddInput(TEXT("SurfaceMap"), SurfaceMap);
		AddInput(TEXT("SurfaceMapValid"), SurfaceMapValid);
		AddInput(TEXT("SurfaceTexel"), SurfaceTexel);
		AddInput(TEXT("ReliefStrength"), ReliefStrength);
		AddInput(TEXT("StormMap"), StormMap);
		AddInput(TEXT("StormValid"), StormValid);
		AddInput(TEXT("StormCenter"), StormCenter);
		AddInput(TEXT("StormSpin"), StormSpin);
		AddInput(TEXT("StormPeriod"), StormPeriod);
		AddInput(TEXT("EmissiveBoost"), EmissiveBoost);
		AddInput(TEXT("Opacity"), Opacity);
		AddInput(TEXT("Time"), Time);

		UMaterialExpressionComponentMask* Rgb =
			AddMoonExpression<UMaterialExpressionComponentMask>(*Material);
		Rgb->R = true; Rgb->G = true; Rgb->B = true;
		Rgb->Input.Connect(0, Disc);
		UMaterialExpressionComponentMask* Alpha =
			AddMoonExpression<UMaterialExpressionComponentMask>(*Material);
		Alpha->A = true;
		Alpha->Input.Connect(0, Disc);

		Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Rgb);
		Material->GetEditorOnlyData()->Opacity.Connect(0, Alpha);
		Material->PostEditChange();
		Material->MarkPackageDirty();
		if (bCreated)
		{
			FAssetRegistryModule::AssetCreated(Material);
		}

		const FString Filename = FPackageName::LongPackageNameToFilename(
			MoonPackageName, FPackageName::GetAssetPackageExtension());
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		Args.SaveFlags = SAVE_NoError;
		return UPackage::SavePackage(Package, Material, *Filename, Args) ? Material : nullptr;
	}
}

int32 UAcMoonSkyAssetGenCommandlet::Main(const FString& /*Params*/)
{
	UMaterial* Material = BuildMoonRemasteredMaterial();
	if (Material == nullptr)
	{
		UE_LOG(LogAcMoonSkyGen, Error, TEXT("Failed to build %s"), MoonAssetName);
		return 1;
	}
	UE_LOG(LogAcMoonSkyGen, Display, TEXT("Generated %s at %s"), MoonAssetName, MoonPackageName);
	return 0;
}
