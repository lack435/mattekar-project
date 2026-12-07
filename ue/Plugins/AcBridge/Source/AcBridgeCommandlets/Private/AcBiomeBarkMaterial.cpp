#include "AcBiomeBarkMaterial.h"
#include "AcSurfaceMaterialGeneratorLibrary.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

UMaterial* BuildAcBiomeBarkMaterial()
{
	const FString PackageName = TEXT("/Game/Mattekar/Rendition/Biome/P2/M_BiomeBark");
	UMaterial* Material = LoadObject<UMaterial>(nullptr, *(PackageName + TEXT(".M_BiomeBark")));
	UPackage* Package = Material ? Material->GetPackage() : CreatePackage(*PackageName);
	const bool bCreated = !Material;
	if (!Package) { return nullptr; }
	if (!Material)
	{
		Material = NewObject<UMaterial>(Package, TEXT("M_BiomeBark"), RF_Public | RF_Standalone);
	}
	if (!Material) { return nullptr; }
	UAcSurfaceMaterialGeneratorLibrary::ClearExpressions(*Material);
	UMaterialExpressionTextureCoordinate* Coordinates = Cast<UMaterialExpressionTextureCoordinate>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionTextureCoordinate::StaticClass(), -600, 0));
	UMaterialExpressionWorldPosition* Position = Cast<UMaterialExpressionWorldPosition>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionWorldPosition::StaticClass(), -600, 160));
	UMaterialExpressionVertexNormalWS* Normal = Cast<UMaterialExpressionVertexNormalWS>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVertexNormalWS::StaticClass(), -600, 320));
	UMaterialExpressionCustom* Bark = Cast<UMaterialExpressionCustom>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionCustom::StaticClass(), -250, 0));
	if (!Coordinates || !Position || !Normal || !Bark) { return nullptr; }
	Position->WorldPositionShaderOffset = WPT_ExcludeAllShaderOffsets;
	Bark->Description = TEXT("Original dry bark: lengthwise fissures, weathered ridges and fine grain");
	Bark->OutputType = CMOT_Float3;
	Bark->Inputs.Reset();
	for (const FName Name : {FName(TEXT("UV")), FName(TEXT("PositionCm")), FName(TEXT("SurfaceNormal"))})
	{
		Bark->Inputs.AddDefaulted_GetRef().InputName = Name;
	}
	Bark->Inputs[0].Input.Expression = Coordinates;
	Bark->Inputs[1].Input.Expression = Position;
	Bark->Inputs[2].Input.Expression = Normal;
	FCustomOutput& NormalOutput = Bark->AdditionalOutputs.AddDefaulted_GetRef();
	NormalOutput.OutputName = TEXT("NormalWS");
	NormalOutput.OutputType = CMOT_Float3;
	FCustomOutput& RoughnessOutput = Bark->AdditionalOutputs.AddDefaulted_GetRef();
	RoughnessOutput.OutputName = TEXT("Roughness");
	RoughnessOutput.OutputType = CMOT_Float1;
	Bark->RebuildOutputs();
	// No reference-image pixels are imported. Authored planar UVs keep the grain
	// attached to the fallen-branch mesh through instance rotation and origin rebases.
	Bark->Code = TEXT(R"HLSL(
struct BarkField {
    float hash(float2 p) {
        float3 q = frac(float3(p.xyx) * .1031);
        q += dot(q, q.yzx + 33.33);
        return frac((q.x + q.y) * q.z);
    }
    float noise(float2 p) {
        float2 i = floor(p), f = frac(p);
        f = f*f*(3.0-2.0*f);
        return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),
                    lerp(hash(i+float2(0,1)),hash(i+float2(1,1)),f.x),f.y);
    }
};
BarkField field;
float2 p = UV * float2(1.45,1.14);
float broad = field.noise(p * float2(6.0,18.0));
float warp = .012*(broad-.5) + .005*(field.noise(p*float2(24.0,40.0))-.5);
// Elongated, irregular cells form bark plates rather than evenly spaced stripes.
float2 plates = float2(p.x*18.0,(p.y+warp)*95.0);
float2 cell = floor(plates), fraction = frac(plates);
float nearest = 100.0, second = 100.0;
[unroll] for (int y=-1; y<=1; ++y) {
    [unroll] for (int x=-1; x<=1; ++x) {
        float2 offset = float2(x,y);
        float2 jitter = float2(field.hash(cell+offset),field.hash(cell+offset+37.0));
        float2 delta = offset + .15 + .70*jitter - fraction;
        float distanceSquared = dot(delta,delta);
        if (distanceSquared < nearest) { second=nearest; nearest=distanceSquared; }
        else { second=min(second,distanceSquared); }
    }
}
float edge = sqrt(second)-sqrt(nearest);
float crack = 1.0-smoothstep(.035,.105+fwidth(edge)*.65,edge);
float grain = field.noise(p * float2(95.0,480.0));
float ridge = field.noise(p * float2(22.0,170.0));
float3 color = lerp(float3(.080,.035,.013),float3(.27,.15,.062),saturate(.25+.5*broad+.3*ridge));
color = lerp(color,float3(.28,.235,.17),smoothstep(.60,.85,broad)*.45);
color *= lerp(.78,1.18,grain);
color = lerp(color,float3(.026,.014,.007),crack*.78);
float height = .0008*ridge + .0003*grain - .0013*crack;
float3 n = normalize(SurfaceNormal);
float3 worldMeters = PositionCm * .01;
float3 dx = ddx(worldMeters), dy = ddy(worldMeters);
float3 r1 = cross(dy,n), r2 = cross(n,dx);
float determinant = dot(dx,r1);
float3 gradient = (ddx(height)*r1 + ddy(height)*r2) * sign(determinant) / max(abs(determinant),1e-8);
NormalWS = normalize(n-gradient);
Roughness = clamp(.87 + .10*grain + .03*crack,.85,.99);
return color;
)HLSL");
	if (!UMaterialEditingLibrary::ConnectMaterialProperty(Bark, FString(), MP_BaseColor) ||
		!UMaterialEditingLibrary::ConnectMaterialProperty(Bark, TEXT("NormalWS"), MP_Normal) ||
		!UMaterialEditingLibrary::ConnectMaterialProperty(Bark, TEXT("Roughness"), MP_Roughness))
	{
		return nullptr;
	}
	Material->bTangentSpaceNormal = false;
	Material->bUsedWithInstancedStaticMeshes = true;
	Material->TwoSided = false;
	// The dressing wrap carries each placement's landblock coverage (#2770).
	if (!UAcSurfaceMaterialGeneratorLibrary::ComposeDressingWeather(*Material, .12f)) { return nullptr; }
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
