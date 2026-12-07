#include "AcHoltburgPreviewLibrary.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "RHI.h"
#include "ShaderCompiler.h"

TArray<FString> UAcHoltburgPreviewLibrary::VerifyMaterialShaderMaps(UMaterialInterface* Material)
{
	TArray<FString> Problems;
	if (!Material)
	{
		Problems.Add(TEXT("no material"));
		return Problems;
	}
	// The editor compiles shaders on demand, so a material that has not been drawn since it
	// was (re)built has no game-thread shader map yet. EnsureIsComplete submits every shader
	// type the material needs for rendering and waits for them, which is the only way the
	// per-permutation failure this guard exists for can surface without a draw.
	Material->EnsureIsComplete();
	if (GShaderCompilingManager)
	{
		GShaderCompilingManager->FinishAllCompilation();
	}
	const FString Name = Material->GetPathName();
	// The ERHIFeatureLevel overload is a sealed stub that returns null; the platform overload
	// with the default quality argument resolves the active scalability quality level, which
	// is the resource the engine's own UMaterial::IsComplete judges.
	const FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
	if (!Resource)
	{
		Problems.Add(Name + TEXT(": no material resource for the running shader platform"));
		return Problems;
	}
	if (!Resource->IsCompilationFinished())
	{
		Problems.Add(Name + TEXT(": shader compilation still pending"));
	}
	for (const FString& Error : Resource->GetCompileErrors())
	{
		Problems.Add(Name + TEXT(": ") + Error);
	}
	// Not HasValidGameThreadShaderMap: with the shader job cache on (the editor default) a
	// material map is never "finalized" in the editor, only applied and flagged complete once
	// every required shader type is present -- that flag is what the engine's own
	// UMaterial::IsComplete reads, and what a failed permutation leaves false.
	if (Resource->GetGameThreadShaderMap() == nullptr)
	{
		Problems.Add(Name + TEXT(": no game-thread shader map (compile failed)"));
	}
	else if (!Resource->IsGameThreadShaderMapComplete() || !Material->IsComplete())
	{
		Problems.Add(Name + TEXT(": shader map is incomplete -- a permutation failed to compile "
		                         "(an empty compile-error list means the base pass exceeded the "
		                         "64-resource D3D12 limit); affected blocks would render grey"));
	}
	return Problems;
}
