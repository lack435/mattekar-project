#include "MattekarQuietGpuCheck.h"

#include <atomic>

#include "AcBridgeLog.h"
#include "CommonRenderResources.h"
#include "GlobalShader.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "PipelineStateCache.h"
#include "PostProcess/DrawRectangle.h"
#include "RHICommandList.h"
#include "RHIGlobals.h"
#include "RHIResources.h"
#include "RHIStaticStates.h"
#include "RenderingThread.h"
#include "ShaderCore.h"

namespace
{
	// The engine benchmark's pixel passes: what its reference card fills in a second, and the pass's share of the index.
	struct FPass
	{
		const TCHAR* Shader;
		float ReferenceGigaPixels;
		float Weight;
	};
}

static constexpr FPass Passes[] = {
	{TEXT("FPostProcessBenchmarkPS0"), 4.601f, 1.0f},
	{TEXT("FPostProcessBenchmarkPS1"), 7.447f, 0.1f},
	{TEXT("FPostProcessBenchmarkPS2"), 3.847f, 0.1f},
	{TEXT("FPostProcessBenchmarkPS3"), 25.463f, 3.0f},
	{TEXT("FPostProcessBenchmarkPS4"), 1.072f, 1.0f}};
static constexpr int32 PassCount = UE_ARRAY_COUNT(Passes);
static constexpr int32 TargetSize = 512;
/** Until the card runs at its full clock (about a quarter of a second on an RTX 5050 Laptop), then the rounds that count. */
static constexpr int32 RampRounds = 10;
static constexpr int32 Rounds = 16;
/** Once the card's speed is known, a sample is sized to last this long, or a fast one is over before its clock is up. */
static constexpr double FullSampleSeconds = 0.5;
static constexpr int32 LargestSize = 8;

struct FMattekarQuietGpuCheck::FShared
{
	// Render thread only, but for the atomics.
	FRenderQueryPoolRHIRef Pool;
	TArray<FRHIPooledRenderQuery> Queries;
	TArray<int32> Quads;
	double BeganSeconds = 0.0;
	float GpuPerfIndex = -1.0f;
	/** How long the sample kept the card busy: valid once Done. */
	double BusySeconds = 0.0;
	/** Quads for each of the plain sample's, where a plain one is over too soon. */
	int32 Size = 1;
	std::atomic<EState> State{EState::Running};

	bool Draw(FRHICommandListImmediate& CommandList);
	void Read();
	void Release()
	{
		Queries.Empty();
		Pool.SafeRelease();
	}
};

bool FMattekarQuietGpuCheck::FShared::Draw(FRHICommandListImmediate& CommandList)
{
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
	const FShaderType* VertexType = FShaderType::GetShaderTypeByName(TEXT("FPostProcessBenchmarkVS0"));
	if (!GSupportsTimestampRenderQueries || !ShaderMap || !VertexType)
	{
		return false;
	}
	const TShaderRef<FShader> VertexShader = ShaderMap->GetShader(const_cast<FShaderType*>(VertexType));
	TShaderRef<FShader> PixelShaders[PassCount];
	for (int32 Pass = 0; Pass < PassCount; ++Pass)
	{
		if (FShaderType* Type = FShaderType::GetShaderTypeByName(Passes[Pass].Shader))
		{
			PixelShaders[Pass] = ShaderMap->GetShader(Type);
		}
		if (!VertexShader.IsValid() || !PixelShaders[Pass].IsValid() ||
			PixelShaders[Pass]->ParameterMapInfo.SRVs.Num() != 1 || PixelShaders[Pass]->ParameterMapInfo.TextureSamplers.Num() != 1 ||
			PixelShaders[Pass]->ParameterMapInfo.UniformBuffers.Num() != 0)
		{
			return false;
		}
	}

	FTextureRHIRef Targets[2];
	for (FTextureRHIRef& Target : Targets)
	{
		Target = CommandList.CreateTexture(FRHITextureCreateDesc::Create2D(TEXT("MattekarQuietGpuCheck"), TargetSize, TargetSize, PF_B8G8R8A8)
			.SetFlags(ETextureCreateFlags::RenderTargetable | ETextureCreateFlags::ShaderResource)
			.SetClearValue(FClearValueBinding::Black).SetInitialState(ERHIAccess::SRVMask));
		CommandList.Transition(FRHITransitionInfo(Target, ERHIAccess::SRVMask, ERHIAccess::RTV));
		CommandList.BeginRenderPass(FRHIRenderPassInfo(Target, ERenderTargetActions::Clear_Store), TEXT("QuietGpuCheckClear"));
		CommandList.EndRenderPass();
		CommandList.Transition(FRHITransitionInfo(Target, ERHIAccess::RTV, ERHIAccess::SRVMask));
	}

	Pool = RHICreateRenderQueryPool(RQT_AbsoluteTime);
	const auto Stamp = [this, &CommandList]
	{
		Queries.Add(Pool->AllocateQuery());
		CommandList.EndRenderQuery(Queries.Last().GetQuery());
	};
	Stamp();
	int32 Destination = 0;
	for (int32 Round = 0; Round < RampRounds + Rounds; ++Round)
	{
		// The engine repeats each pass 10 to 79 times and leaves the first third of its rounds out.
		const int32 Repeats = Size * (Round < RampRounds ? 80 : 33 + (Round - RampRounds) * 46 / (Rounds - 1));
		for (int32 Pass = 0; Pass < PassCount; ++Pass)
		{
			FRHITexture* Target = Targets[Destination];
			FRHITexture* Source = Targets[1 - Destination];
			CommandList.Transition(FRHITransitionInfo(Target, ERHIAccess::SRVMask, ERHIAccess::RTV));
			CommandList.BeginRenderPass(FRHIRenderPassInfo(Target, ERenderTargetActions::Load_Store), TEXT("QuietGpuCheck"));

			FGraphicsPipelineStateInitializer Pipeline;
			CommandList.ApplyCachedRenderTargets(Pipeline);
			Pipeline.BlendState = TStaticBlendState<>::GetRHI();
			Pipeline.RasterizerState = TStaticRasterizerState<>::GetRHI();
			Pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_Always>::GetRHI();
			Pipeline.BoundShaderState.VertexDeclarationRHI = GFilterVertexDeclaration.VertexDeclarationRHI;
			Pipeline.BoundShaderState.VertexShaderRHI = VertexShader.GetVertexShader();
			Pipeline.BoundShaderState.PixelShaderRHI = PixelShaders[Pass].GetPixelShader();
			Pipeline.PrimitiveType = PT_TriangleList;
			SetGraphicsPipelineState(CommandList, Pipeline, 0);

			const FShaderParameterMapInfo& Slots = PixelShaders[Pass]->ParameterMapInfo;
			FRHIBatchedShaderParameters& Parameters = CommandList.GetScratchShaderParameters();
			Parameters.SetShaderTexture(Slots.SRVs[0].BaseIndex, Source);
			Parameters.SetShaderSampler(Slots.TextureSamplers[0].BaseIndex, TStaticSamplerState<>::GetRHI());
			CommandList.SetBatchedShaderParameters(PixelShaders[Pass].GetPixelShader(), Parameters);

			for (int32 Repeat = 0; Repeat < Repeats; ++Repeat)
			{
				UE::Renderer::PostProcess::DrawRectangle(CommandList, VertexShader, 0, 0, TargetSize, TargetSize, 0, 0, TargetSize,
					TargetSize, FIntPoint(TargetSize), FIntPoint(TargetSize));
			}
			CommandList.EndRenderPass();
			CommandList.Transition(FRHITransitionInfo(Target, ERHIAccess::RTV, ERHIAccess::SRVMask));
			Stamp();
			Quads.Add(Repeats);
			Destination = 1 - Destination;
		}
		// One round to a submission, so a slow card never holds one long enough for Windows to reset it.
		CommandList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread, ERHISubmitFlags::SubmitToGPU);
	}
	return true;
}

void FMattekarQuietGpuCheck::FShared::Read()
{
	uint64 Last = 0;
	if (State != EState::Running || !RHIGetRenderQueryResult(Queries.Last().GetQuery(), Last, false))
	{
		return;
	}
	TArray<float> Rates[PassCount];
	uint64 First = 0;
	bool bRead = RHIGetRenderQueryResult(Queries[0].GetQuery(), First, true);
	uint64 Before = First;
	uint64 Ramped = First;
	for (int32 Index = 0; Index < Quads.Num() && bRead; ++Index)
	{
		uint64 After = 0;
		bRead = RHIGetRenderQueryResult(Queries[Index + 1].GetQuery(), After, true) && After > Before;
		if (Index >= RampRounds * PassCount)
		{
			Rates[Index % PassCount].Add(static_cast<float>(Quads[Index]) * TargetSize * TargetSize / 1000.0f / static_cast<float>(After - Before));
		}
		else
		{
			Ramped = After;
		}
		Before = After;
	}
	float Sum = 0.0f;
	float Weights = 0.0f;
	FString Detail;
	for (int32 Pass = 0; Pass < PassCount && bRead; ++Pass)
	{
		Rates[Pass].Sort();
		const float Index = 100.0f * Rates[Pass][Rates[Pass].Num() / 2] / Passes[Pass].ReferenceGigaPixels;
		Detail += FString::Printf(TEXT(" %.1f(%.1f..%.1f)"), Index, 100.0f * Rates[Pass][0] / Passes[Pass].ReferenceGigaPixels,
			100.0f * Rates[Pass].Last() / Passes[Pass].ReferenceGigaPixels);
		Sum += Index * Passes[Pass].Weight;
		Weights += Passes[Pass].Weight;
	}
	Release();
	GpuPerfIndex = bRead ? Sum / Weights : -1.0f;
	BusySeconds = static_cast<double>(Last - First) * 1e-6;
	UE_LOG(LogAcUi, Display, TEXT("Quiet GPU check: index %.1f; card busy %.3fs, %.3fs of it warming up; read %.2fs after its start; passes%s"),
		GpuPerfIndex, BusySeconds, static_cast<double>(Ramped - First) * 1e-6,
		FPlatformTime::Seconds() - BeganSeconds, *Detail);
	State = bRead ? EState::Done : EState::Unavailable;
}

FMattekarQuietGpuCheck::~FMattekarQuietGpuCheck()
{
	for (TSharedPtr<FShared, ESPMode::ThreadSafe>& Each : Samples)
	{
		ENQUEUE_RENDER_COMMAND(MattekarQuietGpuCheckRelease)([Held = MoveTemp(Each)](FRHICommandListImmediate&) { Held->Release(); });
	}
}

void FMattekarQuietGpuCheck::Sample()
{
	if (!FApp::CanEverRender())
	{
		return;
	}
	const TSharedRef<FShared, ESPMode::ThreadSafe> Shared = MakeShared<FShared, ESPMode::ThreadSafe>();
	for (const TSharedPtr<FShared, ESPMode::ThreadSafe>& Each : Samples)
	{
		if (Each->State == EState::Done && Each->BusySeconds > 0.0)
		{
			Shared->Size = FMath::Clamp(FMath::RoundToInt32(FullSampleSeconds * Each->Size / Each->BusySeconds), 1, LargestSize);
		}
	}
	Samples.Add(Shared);
	ENQUEUE_RENDER_COMMAND(MattekarQuietGpuCheckDraw)(
		[Held = Shared](FRHICommandListImmediate& CommandList)
	{
		Held->BeganSeconds = FPlatformTime::Seconds();
		if (!Held->Draw(CommandList))
		{
			Held->State = EState::Unavailable;
		}
	});
}

FMattekarQuietGpuCheck::EState FMattekarQuietGpuCheck::Poll()
{
	EState Result = Samples.IsEmpty() && FApp::CanEverRender() ? EState::Idle : EState::Unavailable;
	for (const TSharedPtr<FShared, ESPMode::ThreadSafe>& Each : Samples)
	{
		const EState State = Each->State;
		if (State == EState::Running)
		{
			ENQUEUE_RENDER_COMMAND(MattekarQuietGpuCheckRead)([Held = Each](FRHICommandListImmediate&) { Held->Read(); });
			Result = EState::Running;
		}
		else if (State == EState::Done && Result != EState::Running)
		{
			Result = EState::Done;
		}
	}
	return Result;
}

float FMattekarQuietGpuCheck::GetGpuPerfIndex() const
{
	float Best = -1.0f;
	for (const TSharedPtr<FShared, ESPMode::ThreadSafe>& Each : Samples)
	{
		Best = FMath::Max(Best, Each->State == EState::Done ? Each->GpuPerfIndex : -1.0f);
	}
	return Best;
}
