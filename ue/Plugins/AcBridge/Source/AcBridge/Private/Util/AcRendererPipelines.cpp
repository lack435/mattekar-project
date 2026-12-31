#include "Util/AcRendererPipelines.h"

#include "AcBridgeLog.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "GlobalShader.h"
#include "LocalVertexFactory.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshMaterialShader.h"
#include "Misc/App.h"
#include "PipelineStateCache.h"
#include "PSOPrecacheSettings.h"
#include "RenderingThread.h"
#include "RHIGlobals.h"

// Until its specialised shader is compiled, the virtual shadow map projection draws with a general one, so the first frame
// with a sun or a lamp waits for that one: 0.4-1.6 s with a cold driver cache. The engine means to ask for it at start-up,
// but FVirtualShadowMapProjectionCS::ShouldPrecachePermutation turns down every permutation that can visualise, and the
// general ones can: packages waited too. The type is private to the renderer, so it is found by name. UBERSHADER is its
// last dimension, so the general permutations are in the upper half: one for the sun, one for other lights.
static TArray<TShaderRef<FShader>> FindShadowProjectionFallbacks(const FGlobalShaderMap& Shaders)
{
	TArray<TShaderRef<FShader>> Fallbacks;
	if (FShaderType* Type = FShaderType::GetShaderTypeByName(TEXT("FVirtualShadowMapProjectionCS")))
	{
		const int32 PermutationCount = Type->GetPermutationCount();
		for (int32 PermutationId = PermutationCount / 2; PermutationId < PermutationCount; ++PermutationId)
		{
			const TShaderRef<FShader> Shader = Shaders.GetShader(Type, PermutationId);
			if (Shader.IsValid())
			{
				Fallbacks.Add(Shader);
			}
		}
	}
	return Fallbacks;
}

// The permutations of the renderer's FRenderVolumetricCloudRenderViewCS (VolumetricCloudRendering.cpp), which is private to
// it: keep the same dimensions in the same order. The game's settings leave most of them off.
namespace
{
class FCloudPerSampleTransmittance : SHADER_PERMUTATION_BOOL("CLOUD_PER_SAMPLE_ATMOSPHERE_TRANSMITTANCE");
class FCloudLightShadowmap : SHADER_PERMUTATION_BOOL("CLOUD_SAMPLE_ATMOSPHERIC_LIGHT_SHADOWMAP");
class FCloudSecondLight : SHADER_PERMUTATION_BOOL("CLOUD_SAMPLE_SECOND_LIGHT");
class FCloudLocalLights : SHADER_PERMUTATION_BOOL("CLOUD_SAMPLE_LOCAL_LIGHTS");
class FCloudMinAndMaxDepth : SHADER_PERMUTATION_BOOL("CLOUD_MIN_AND_MAX_DEPTH");
class FCloudLocalFogVolume : SHADER_PERMUTATION_BOOL("PERMUTATION_SUPPORT_LOCAL_FOG_VOLUME");
class FCloudDebugViewMode : SHADER_PERMUTATION_BOOL("CLOUD_DEBUG_VIEW_MODE");
using FCloudViewPermutation = TShaderPermutationDomain<FCloudPerSampleTransmittance, FCloudLightShadowmap, FCloudSecondLight,
	FCloudLocalLights, FCloudMinAndMaxDepth, FCloudLocalFogVolume, FCloudDebugViewMode>;
}

static FPSOPrecacheRequestResult RequestComputePipeline(const TShaderRef<FShader>& Shader)
{
	FPSOPrecacheRequestParams Params;
	Params.PrecachePriority = EPSOPrecachePriority::High;
	if (FRHIShader* Compute = Shader.GetRHIShaderBase(SF_Compute, /*bRequired*/ false))
	{
		return PipelineStateCache::PrecacheComputePipelineState(
			FComputePipelineStateInitializer(static_cast<FRHIComputeShader*>(Compute), Shader.GetSpecializationConstants()), Params);
	}
	return {};
}

// The pass that draws the sky's clouds with their material (#9471).
static void RequestClouds(const UMaterialInterface& Material)
{
	const FMaterialRenderProxy* Proxy = FApp::CanEverRender() && PipelineStateCache::IsPSOPrecachingEnabled()
		? Material.GetRenderProxy() : nullptr;
	FShaderType* Type = FShaderType::GetShaderTypeByName(TEXT("FRenderVolumetricCloudRenderViewCS"));
	if (!Proxy || !Type)
	{
		return;
	}
	if (Type->GetPermutationCount() != FCloudViewPermutation::PermutationCount)
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Clouds: the renderer's permutations changed (%d, %d expected); not compiled ahead"),
			Type->GetPermutationCount(), FCloudViewPermutation::PermutationCount);
		return;
	}
	ENQUEUE_RENDER_COMMAND(AcRequestCloudPipelines)([Proxy, Type](FRHICommandListImmediate&)
	{
		const FMaterial* Resource = Proxy->GetMaterialNoFallback(GMaxRHIFeatureLevel);
		if (!Resource || !Resource->GetRenderingThreadShaderMap())
		{
			return;
		}
		// The scene behind the server list has local fog (AcCharacterSceneLights.cpp) and draws first (#10109). In the
		// world there is none; the second moon's light is on the clouds or not.
		FCloudViewPermutation LocalFog;
		LocalFog.Set<FCloudLocalFogVolume>(true);
		FCloudViewPermutation SecondLight;
		SecondLight.Set<FCloudSecondLight>(true);
		for (FCloudViewPermutation Permutation : {LocalFog, FCloudViewPermutation(), SecondLight})
		{
			Permutation.Set<FCloudPerSampleTransmittance>(true); // ac.weather.CloudPerSampleTransmittance
			FMaterialShaderTypes Types;
			Types.AddShaderType(Type, Permutation.ToDimensionValueId());
			FMaterialShaders Shaders;
			TShaderRef<FShader> Shader;
			if (Resource->TryGetShaders(Types, &FLocalVertexFactory::StaticType, Shaders) && Shaders.TryGetComputeShader(Shader))
			{
				RequestComputePipeline(Shader);
			}
		}
	});
}

void AcRendererPipelines::RequestAtStartup()
{
	check(IsInGameThread());
	if (FApp::CanEverRender() && PipelineStateCache::IsPSOPrecachingEnabled())
	{
		const FSoftObjectPath CloudPath(TEXT("/Game/Mattekar/Rendition/Sky/M_AcVolumetricCloud.M_AcVolumetricCloud"));
		UAssetManager::GetStreamableManager().RequestAsyncLoad(CloudPath, FStreamableDelegate::CreateLambda([CloudPath]()
		{
			if (const UMaterialInterface* Clouds = Cast<UMaterialInterface>(CloudPath.ResolveObject()))
			{
				RequestClouds(*Clouds);
			}
		}));
	}
	const FGlobalShaderMap* Shaders = FApp::CanEverRender() && PipelineStateCache::IsPSOPrecachingEnabled()
		? GetGlobalShaderMap(GMaxRHIShaderPlatform) : nullptr;
	if (!Shaders)
	{
		return;
	}
	TArray<TShaderRef<FShader>> Fallbacks = FindShadowProjectionFallbacks(*Shaders);
	if (Fallbacks.Num() != 2)
	{
		// More would mean that the engine's permutations changed, and could be hundreds.
		UE_LOG(LogAcBridge, Warning, TEXT("Shadow projection: %d general shaders found, 2 expected; not compiled ahead"),
			Fallbacks.Num());
		return;
	}
	ENQUEUE_RENDER_COMMAND(AcRequestRendererPipelines)([Fallbacks = MoveTemp(Fallbacks)](FRHICommandListImmediate&)
	{
		for (const TShaderRef<FShader>& Shader : Fallbacks)
		{
			RequestComputePipeline(Shader);
		}
	});
}

// The shaders of MegaLights that the engine asks for ahead itself (PrecacheComputePipelineStatesForGlobalShaders), chosen as
// it chooses them. The types are private to the renderer, so they are found by their source folder.
static TArray<TShaderRef<FShader>> FindMegaLightsShaders(const FGlobalShaderMap& Shaders)
{
	FPlatformTypeLayoutParameters LayoutParameters;
	LayoutParameters.InitializeForPlatform(nullptr);
	const EShaderPermutationFlags Flags = GetShaderPermutationFlags(LayoutParameters);
	TArray<TShaderRef<FShader>> Found;
	for (TLinkedList<FShaderType*>::TIterator It(FShaderType::GetTypeList()); It; It.Next())
	{
		FGlobalShaderType* Type = It->GetGlobalShaderType();
		if (!Type || Type->GetFrequency() != SF_Compute
			|| !FStringView(Type->GetShaderFilename()).StartsWith(TEXTVIEW("/Engine/Private/MegaLights/")))
		{
			continue;
		}
		for (int32 PermutationId = 0; PermutationId < Type->GetPermutationCount(); ++PermutationId)
		{
			if (Type->ShouldCompilePermutation(GMaxRHIShaderPlatform, PermutationId, Flags)
				&& Type->ShouldPrecachePermutation(GMaxRHIShaderPlatform, PermutationId, Flags) == EShaderPermutationPrecacheRequest::Precached)
			{
				const TShaderRef<FShader> Shader = Shaders.GetShader(Type, PermutationId);
				if (Shader.IsValid())
				{
					Found.Add(Shader);
				}
			}
		}
	}
	return Found;
}

void AcRendererPipelines::PutMegaLightsFirst()
{
	check(IsInGameThread());
	// The editor does not ask for the engine's shaders ahead (DefaultEngine.ini, #9327), so there is no queue to go before.
	const FGlobalShaderMap* Shaders = FApp::CanEverRender() && PipelineStateCache::IsPSOPrecachingEnabled()
		&& UPSOPrecacheSettingsManager::GetSettings().GlobalShaderMode != 0 ? GetGlobalShaderMap(GMaxRHIShaderPlatform) : nullptr;
	if (!Shaders)
	{
		return;
	}
	ENQUEUE_RENDER_COMMAND(AcPutMegaLightsFirst)([MegaLights = FindMegaLightsShaders(*Shaders)](FRHICommandListImmediate&)
	{
		int32 Waiting = 0;
		for (const TShaderRef<FShader>& Shader : MegaLights)
		{
			// Asking again for one already in the queue does not move it.
			const FPSOPrecacheRequestResult Request = RequestComputePipeline(Shader);
			if (Request.RequestID.IsValid() && PipelineStateCache::IsPrecaching(Request.RequestID))
			{
				PipelineStateCache::BoostPrecachePriority(EPSOPrecachePriority::High, Request.RequestID);
				++Waiting;
			}
		}
		UE_LOG(LogAcBridge, Log, TEXT("[megalights] %d pipelines, %d still to compile: before the engine's others"), MegaLights.Num(), Waiting);
	});
}
