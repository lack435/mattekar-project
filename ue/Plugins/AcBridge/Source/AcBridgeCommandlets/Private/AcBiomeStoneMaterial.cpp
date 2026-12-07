#include "AcBiomeStoneMaterial.h"
#include "AcBiomeP2AssetGenShared.h"
#include "AcPrecisionFieldGraph.h"
#include "AcSurfaceMaterialGeneratorLibrary.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Engine/Texture2D.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

static UMaterial* BuildStoneMaterial(bool bTundra)
{
	const FString AssetName = bTundra ? TEXT("M_BiomeTundraStone") : TEXT("M_BiomeStone");
	const FString PackageName = TEXT("/Game/Mattekar/Rendition/Biome/P2/") + AssetName;
	UMaterial* Material = LoadObject<UMaterial>(nullptr, *(PackageName + TEXT(".") + AssetName));
	UPackage* Package = Material ? Material->GetPackage() : CreatePackage(*PackageName);
	const bool bCreated = !Material;
	if (!Package) { return nullptr; }
	if (!Material)
	{
		Material = NewObject<UMaterial>(Package, *AssetName, RF_Public | RF_Standalone);
	}
	if (!Material) { return nullptr; }
	UAcSurfaceMaterialGeneratorLibrary::ClearExpressions(*Material);
	UMaterialExpressionVertexNormalWS* Normal = Cast<UMaterialExpressionVertexNormalWS>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVertexNormalWS::StaticClass(), -600, 320));
	UMaterialExpressionCustom* Stone = Cast<UMaterialExpressionCustom>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionCustom::StaticClass(), -250, 0));
	// The procedural field runs in the primitive's frame (#3953): absolute AC coordinates are too
	// far for the float the custom node receives, and the hash lattice collapses into blocks. One
	// landblock's instanced rocks share the field and each still shows its own part of it.
	UMaterialExpression* LocalFrame = AcPrecisionField::AddObjectFrameCm(*Material, -430, -320);
	if (!Normal || !Stone || !LocalFrame) { return nullptr; }
	// ue/Tools/shrub_stone_material.py finds this node by its description.
	LocalFrame->Desc = TEXT("Stone bounded local frame");
	UMaterialExpressionTextureSampleParameter2D* BedrockBase = nullptr;
	UMaterialExpressionTextureSampleParameter2D* BedrockNormal = nullptr;
	UMaterialExpressionTextureSampleParameter2D* BedrockSurface = nullptr;
	UMaterialExpressionTextureSampleParameter2D* BedrockMacro = nullptr;
	UMaterialExpressionVertexColor* VertexTint = nullptr;
	if (bTundra)
	{
		UTexture2D* BaseTexture = LoadObject<UTexture2D>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/SnowTundraGroundSurface/tundra-exposed-bedrock-basecolor.tundra-exposed-bedrock-basecolor"));
		UTexture2D* NormalTexture = LoadObject<UTexture2D>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/SnowTundraGroundSurface/tundra-exposed-bedrock-normal.tundra-exposed-bedrock-normal"));
		UTexture2D* SurfaceTexture = LoadObject<UTexture2D>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/SnowTundraGroundSurface/tundra-exposed-bedrock-surface.tundra-exposed-bedrock-surface"));
		UTexture2D* MacroTexture = LoadObject<UTexture2D>(nullptr,
			TEXT("/Game/Mattekar/RuntimeContent/SnowTundraGroundSurface/tundra-exposed-bedrock-macro.tundra-exposed-bedrock-macro"));
		if (!BaseTexture || !NormalTexture || !SurfaceTexture || !MacroTexture)
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("Tundra stone material could not load authored bedrock textures"));
			return nullptr;
		}
		// The bedrock maps stay world-anchored, so neighbouring stones show different parts of them.
		auto MakeUv = [&](float TileCm, int32 Y)
		{
			UMaterialExpressionConstant* Scale = Cast<UMaterialExpressionConstant>(
				UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionConstant::StaticClass(), -700, Y));
			if (!Scale) { return static_cast<UMaterialExpression*>(nullptr); }
			Scale->R = 1.0f / TileCm;
			return AcPrecisionField::AddWorldAnchoredUv(*Material, *Scale, nullptr, -430, Y);
		};
		UMaterialExpression* DetailUv = MakeUv(2400.0f, -180);
		UMaterialExpression* MacroUv = MakeUv(9600.0f, 180);
		if (!DetailUv || !MacroUv)
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("Tundra stone material could not build world-anchored UVs"));
			return nullptr;
		}
		auto MakeSample = [&](const TCHAR* ParameterName, UTexture2D* Texture,
			EMaterialSamplerType SamplerType, UMaterialExpression* Uv, int32 Y)
		{
			UMaterialExpressionTextureSampleParameter2D* Sample =
				Cast<UMaterialExpressionTextureSampleParameter2D>(
					UMaterialEditingLibrary::CreateMaterialExpression(
						Material, UMaterialExpressionTextureSampleParameter2D::StaticClass(), -220, Y));
			if (!Sample) { return static_cast<UMaterialExpressionTextureSampleParameter2D*>(nullptr); }
			Sample->ParameterName = ParameterName;
			Sample->Texture = Texture;
			Sample->SamplerType = SamplerType;
			if (!UMaterialEditingLibrary::ConnectMaterialExpressions(Uv, FString(), Sample, TEXT("UVs")))
			{
				return static_cast<UMaterialExpressionTextureSampleParameter2D*>(nullptr);
			}
			return Sample;
		};
		BedrockBase = MakeSample(TEXT("TundraBedrockBaseColor"), BaseTexture,
			SAMPLERTYPE_Color, DetailUv, -240);
		BedrockNormal = MakeSample(TEXT("TundraBedrockNormal"), NormalTexture,
			SAMPLERTYPE_Normal, DetailUv, -80);
		BedrockSurface = MakeSample(TEXT("TundraBedrockSurface"), SurfaceTexture,
			SAMPLERTYPE_Masks, DetailUv, 80);
		BedrockMacro = MakeSample(TEXT("TundraBedrockMacro"), MacroTexture,
			SAMPLERTYPE_Masks, MacroUv, 240);
		VertexTint = Cast<UMaterialExpressionVertexColor>(
			UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVertexColor::StaticClass(), -220, 400));
		if (!BedrockBase || !BedrockNormal || !BedrockSurface || !BedrockMacro || !VertexTint)
		{
			UE_LOG(LogAcBiomeP2AssetGen, Error, TEXT("Tundra stone material could not build authored texture samples"));
			return nullptr;
		}
	}
	Stone->Description = bTundra
		? TEXT("Original alpine slate: cold mineral layers, fractured seams, lichen and procedural snow crust")
		: TEXT("Original layered fieldstone: mineral mottling, fractured seams, grain and moss");
	Stone->OutputType = CMOT_Float3;
	Stone->Inputs.Reset();
	for (const FName Name : {FName(TEXT("PositionCm")), FName(TEXT("SurfaceNormal"))})
	{
		Stone->Inputs.AddDefaulted_GetRef().InputName = Name;
	}
	if (bTundra)
	{
		for (const FName Name : {FName(TEXT("BedrockBase")), FName(TEXT("BedrockNormal")),
			FName(TEXT("BedrockSurface")), FName(TEXT("BedrockMacro")), FName(TEXT("VertexTint"))})
		{
			Stone->Inputs.AddDefaulted_GetRef().InputName = Name;
		}
	}
	Stone->Inputs[0].Input.Expression = LocalFrame;
	Stone->Inputs[1].Input.Expression = Normal;
	if (bTundra)
	{
		Stone->Inputs[2].Input.Expression = BedrockBase;
		Stone->Inputs[3].Input.Expression = BedrockNormal;
		Stone->Inputs[4].Input.Expression = BedrockSurface;
		Stone->Inputs[5].Input.Expression = BedrockMacro;
		Stone->Inputs[6].Input.Expression = VertexTint;
	}
	FCustomOutput& NormalOutput = Stone->AdditionalOutputs.AddDefaulted_GetRef();
	NormalOutput.OutputName = TEXT("NormalWS");
	NormalOutput.OutputType = CMOT_Float3;
	FCustomOutput& RoughnessOutput = Stone->AdditionalOutputs.AddDefaulted_GetRef();
	RoughnessOutput.OutputName = TEXT("Roughness");
	RoughnessOutput.OutputType = CMOT_Float1;
	Stone->RebuildOutputs();
	// A 3D field in the bounded primitive frame: seamless across each primitive and stable across
	// origin rebases.
	Stone->Code = bTundra ? TEXT(R"HLSL(
struct StoneField {
    float hash(float3 p) {
        p = frac(p * .1031);
        p += dot(p, p.yzx + 33.33);
        return frac((p.x + p.y) * p.z);
    }
    float noise(float3 p) {
        float3 i = floor(p), f = frac(p);
        f = f*f*(3.0-2.0*f);
        return lerp(lerp(lerp(hash(i),hash(i+float3(1,0,0)),f.x),
                         lerp(hash(i+float3(0,1,0)),hash(i+float3(1,1,0)),f.x),f.y),
                    lerp(lerp(hash(i+float3(0,0,1)),hash(i+float3(1,0,1)),f.x),
                         lerp(hash(i+float3(0,1,1)),hash(i+float3(1,1,1)),f.x),f.y),f.z);
    }
};
StoneField field;
float3 p = PositionCm * .01;
float3 n = normalize(SurfaceNormal);
float grain = field.noise(p * 95.0);
float broad = field.noise(p * .78 + 19.0);
float ao = saturate(BedrockSurface.b);
float cavity = 1.0 - ao;
float vertexTone = saturate(dot(VertexTint, float3(.2126,.7152,.0722)) * 8.0);
float fleck = smoothstep(.70,.86,field.noise(p*.92+91.0)) * smoothstep(.08,.90,n.z);
float snowNoise = field.noise(p*1.18+17.0);
  float upperSnow = smoothstep(.38,.74,n.z) * smoothstep(.46,.70,snowNoise);
  float cleftSnow = cavity * smoothstep(.02,.64,n.z) * smoothstep(.34,.62,broad);
  float snow = saturate(upperSnow*.68 + cleftSnow*.50);
float3 color = BedrockBase * (.82 + .35*BedrockMacro.r);
color *= lerp(.60,1.03,ao) * lerp(.86,1.08,vertexTone) * lerp(.90,1.08,grain);
float3 mineralColor = lerp(float3(.075,.082,.038),float3(.20,.17,.075),grain);
color = lerp(color,mineralColor,fleck*.18*(1.0-snow));
  color = lerp(color,lerp(float3(.52,.58,.62),float3(.70,.72,.73),grain),snow*.80);
float3 detailN = normalize(float3(BedrockNormal.xy*1.25,max(BedrockNormal.z,.08)));
float3 tangentX = abs(n.z) > .995 ? float3(1,0,0) : normalize(cross(float3(0,0,1),n));
float3 tangentY = normalize(cross(n,tangentX));
float3 mappedNormal = normalize(tangentX*detailN.x + tangentY*detailN.y + n*detailN.z);
float height = .011*(BedrockSurface.g-.5) + .0025*(grain-.5) - .005*cavity + .002*snow;
float3 dx = ddx(p), dy = ddy(p);
float3 r1 = cross(dy,n), r2 = cross(n,dx);
float determinant = dot(dx,r1);
float3 gradient = (ddx(height)*r1 + ddy(height)*r2) * sign(determinant) / max(abs(determinant),1e-8);
float3 reliefNormal = normalize(n-gradient);
NormalWS = normalize(lerp(lerp(reliefNormal,mappedNormal,.78),n,snow*.28));
Roughness = clamp(.84+.14*BedrockSurface.r+.03*cavity+.04*snow,.86,.99);
return color;
)HLSL") : TEXT(R"HLSL(
struct StoneField {
    float hash(float3 p) {
        p = frac(p * .1031);
        p += dot(p, p.yzx + 33.33);
        return frac((p.x + p.y) * p.z);
    }
    float noise(float3 p) {
        float3 i = floor(p), f = frac(p);
        f = f*f*(3.0-2.0*f);
        return lerp(lerp(lerp(hash(i),hash(i+float3(1,0,0)),f.x),
                         lerp(hash(i+float3(0,1,0)),hash(i+float3(1,1,0)),f.x),f.y),
                    lerp(lerp(hash(i+float3(0,0,1)),hash(i+float3(1,0,1)),f.x),
                         lerp(hash(i+float3(0,1,1)),hash(i+float3(1,1,1)),f.x),f.y),f.z);
    }
};
StoneField field;
float3 p = PositionCm * .01;
float broad = field.noise(p * 4.0);
float mineral = field.noise(p * 19.0);
float grain = field.noise(p * 145.0);
float bands = abs(sin((p.z + .16*p.x + .04*broad)*53.0 + mineral*2.5));
float seam = (1.0-smoothstep(.045,.13,bands)) * smoothstep(.25,.65,broad);
float3 n = normalize(SurfaceNormal);
float moss = smoothstep(.50,.72,field.noise(p*6.0+31.0)) * smoothstep(.25,.85,n.z);
float3 color = lerp(float3(.10,.083,.059),float3(.40,.36,.27),
                    saturate(.10+.56*broad+.40*mineral));
color *= lerp(.76,1.18,grain) * lerp(1.0,.28,seam);
color = lerp(color,lerp(float3(.055,.076,.022),float3(.16,.19,.047),grain),moss*.85);
float height = .006*mineral + .0025*grain - .005*seam;
float3 dx = ddx(p), dy = ddy(p);
float3 r1 = cross(dy,n), r2 = cross(n,dx);
float determinant = dot(dx,r1);
float3 gradient = (ddx(height)*r1 + ddy(height)*r2) * sign(determinant) / max(abs(determinant),1e-8);
NormalWS = normalize(n-gradient);
Roughness = clamp(.88+.10*grain-.06*moss,.80,.98);
return color;
)HLSL");
	if (!UMaterialEditingLibrary::ConnectMaterialProperty(Stone, FString(), MP_BaseColor) ||
		!UMaterialEditingLibrary::ConnectMaterialProperty(Stone, TEXT("NormalWS"), MP_Normal) ||
		!UMaterialEditingLibrary::ConnectMaterialProperty(Stone, TEXT("Roughness"), MP_Roughness))
	{
		return nullptr;
	}
	Material->bTangentSpaceNormal = false;
	Material->bUsedWithInstancedStaticMeshes = true;
	// The dressing wrap carries each placement's landblock coverage (#2770).
	if (!UAcSurfaceMaterialGeneratorLibrary::ComposeDressingWeather(*Material, bTundra ? 0.10f : 0.16f)) { return nullptr; }
	UMaterialEditingLibrary::RecompileMaterial(Material);
	Material->PostEditChange();
	if (bCreated) { FAssetRegistryModule::AssetCreated(Material); }
	Material->MarkPackageDirty();
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	return UPackage::SavePackage(Package, Material, *Filename, Args) ? Material : nullptr;
}

UMaterial* BuildAcBiomeStoneMaterial()
{
	return BuildStoneMaterial(false);
}

UMaterial* BuildAcBiomeTundraStoneMaterial()
{
	return BuildStoneMaterial(true);
}
