#include "AcHoltburgShaderGuard.h"
#include "AcHoltburgPreviewLibrary.h"
#include "MaterialCachedData.h"
#include "MaterialShaderQualitySettings.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "RHI.h"
#include "ShaderCompiler.h"
#include "ShaderPlatformQualitySettings.h"

// The qualities Owner has shaders of its own for on Platform, chosen as a cook chooses them (UMaterial::GetNewResources):
// a quality with neither a switch input nor a platform override shares the default resource, EMaterialQualityLevel::Num,
// and one the platform discards has none. (The engine's own GetQualityLevelUsage is not exported.)
static TArray<EMaterialQualityLevel::Type> FindDistinctQualities(const UMaterialInterface& Owner, EShaderPlatform Platform)
{
	const TArray<bool>& Switched = Owner.GetCachedExpressionData().QualityLevelsUsed;
	const UShaderPlatformQualitySettings* Settings = UMaterialShaderQualitySettings::Get()->GetShaderPlatformQualitySettings(Platform);
	TArray<EMaterialQualityLevel::Type> Qualities;
	bool bNeedsDefault = false;
	for (int32 Index = 0; Index < EMaterialQualityLevel::Num; ++Index)
	{
		const EMaterialQualityLevel::Type Quality = static_cast<EMaterialQualityLevel::Type>(Index);
		const FMaterialQualityOverrides& Overrides = Settings->GetQualityOverrides(Quality);
		if (Overrides.bDiscardQualityDuringCook)
		{
			continue;
		}
		if ((Switched.IsValidIndex(Index) && Switched[Index]) ||
			(Overrides.bEnableOverride && Overrides.HasAnyOverridesSet() && Overrides.CanOverride(Platform)))
		{
			Qualities.Add(Quality);
		}
		else
		{
			bNeedsDefault = true;
		}
	}
	if (bNeedsDefault)
	{
		Qualities.Add(EMaterialQualityLevel::Num);
	}
	return Qualities;
}

static void CheckResource(const FMaterialResource& Resource, const FString& MaterialName, TArray<FString>& OutProblems)
{
	const EMaterialQualityLevel::Type Quality = Resource.GetQualityLevel();
	const FString Name = FString::Printf(TEXT("%s [%s quality]: "), *MaterialName,
		Quality == EMaterialQualityLevel::Num ? TEXT("default") : *LexToString(Quality));
	if (!Resource.IsCompilationFinished())
	{
		OutProblems.Add(Name + TEXT("shader compilation still pending"));
	}
	for (const FString& Error : Resource.GetCompileErrors())
	{
		OutProblems.Add(Name + Error);
	}
	// Not HasValidGameThreadShaderMap: with the shader job cache on (the editor default) a
	// material map is never "finalized" in the editor, only applied and flagged complete once
	// every required shader type is present -- that flag is what the engine's own
	// UMaterial::IsComplete reads, and what a failed permutation leaves false.
	if (Resource.GetGameThreadShaderMap() == nullptr)
	{
		OutProblems.Add(Name + TEXT("no game-thread shader map (compile failed)"));
	}
	else if (!Resource.IsGameThreadShaderMapComplete())
	{
		OutProblems.Add(Name + TEXT("shader map is incomplete -- a permutation failed to compile "
			"(an empty compile-error list means the base pass exceeded the "
			"64-resource D3D12 limit); affected blocks would render grey"));
	}
}

TArray<FString> AcHoltburgShaderGuard::CheckQualities(UMaterialInterface& Material, const FMaterialResource* Active)
{
	// The shaders belong to the nearest instance with a static permutation, else to the base material.
	UMaterialInstance* Instance = Cast<UMaterialInstance>(&Material);
	while (Instance && !Instance->bHasStaticPermutationResource)
	{
		Instance = Cast<UMaterialInstance>(Instance->Parent);
	}
	UMaterial* Base = Material.GetMaterial();
	const UMaterialInterface& Owner = Instance ? static_cast<const UMaterialInterface&>(*Instance) : *Base;
	TArray<FMaterialResource*> Others;
	// The editor can show a quality the platform discards; no player gets its shaders, so it is not judged.
	bool bActiveShips = false;
	for (const EMaterialQualityLevel::Type Quality : FindDistinctQualities(Owner, GMaxRHIShaderPlatform))
	{
		if (Active && Active->GetQualityLevel() == Quality)
		{
			bActiveShips = true;
			continue;
		}
		FMaterialResource* Resource = new FMaterialResource();
		Resource->SetMaterial(Base, Instance, GMaxRHIShaderPlatform, Quality);
		Resource->CacheShaders();
		Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::ForceLocal);
		Others.Add(Resource);
	}
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	const FString Name = Material.GetPathName();
	TArray<FString> Problems;
	if (bActiveShips)
	{
		CheckResource(*Active, Name, Problems);
	}
	for (FMaterialResource* Resource : Others)
	{
		Resource->FinishCompilation();
		CheckResource(*Resource, Name, Problems);
	}
	// Setting a shader map queued a render command that holds the resource. The array form always deletes behind it on
	// the render thread; DeferredDelete can delete at once, which is fatal while the resource is held.
	FMaterial::DeferredDeleteArray(Others);
	if (bActiveShips && Problems.IsEmpty() && !Material.IsComplete())
	{
		Problems.Add(Name + TEXT(": the shader map of another compiled feature level is incomplete"));
	}
	return Problems;
}

void UAcHoltburgPreviewLibrary::SubmitMaterialShaderMaps(const TArray<UMaterialInterface*>& Materials)
{
	for (UMaterialInterface* Material : Materials)
	{
		FMaterialResource* Resource = Material ? Material->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr;
		if (Resource && !Resource->IsGameThreadShaderMapComplete())
		{
			Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
		}
	}
}

TArray<FString> UAcHoltburgPreviewLibrary::VerifyMaterialShaderMaps(UMaterialInterface* Material)
{
	if (!Material)
	{
		return {TEXT("no material")};
	}
	// The editor compiles shaders on demand, so a material that has not been drawn since it
	// was (re)built has no game-thread shader map yet. EnsureIsComplete submits every shader
	// type the material needs for rendering and waits for them, which is the only way the
	// per-permutation failure this guard exists for can surface without a draw.
	Material->EnsureIsComplete();
	// The ERHIFeatureLevel overload is a sealed stub that returns null; the platform overload
	// with the default quality argument resolves the active scalability quality level, which
	// is the resource the engine's own UMaterial::IsComplete judges.
	const FMaterialResource* Active = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	if (!Active)
	{
		return {Material->GetPathName() + TEXT(": no material resource for the running shader platform")};
	}
	return AcHoltburgShaderGuard::CheckQualities(*Material, Active);
}
