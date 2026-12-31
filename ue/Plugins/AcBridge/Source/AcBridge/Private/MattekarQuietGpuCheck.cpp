#include "MattekarQuietGpuCheck.h"

#include <atomic>

#include "AcBridgeLog.h"
#include "CommonRenderResources.h"
#include "GlobalShader.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "MattekarHardwareBenchmark.h"
#include "Misc/App.h"
#include "PipelineStateCache.h"
#include "PostProcess/DrawRectangle.h"
#include "RHICommandList.h"
#include "RHIGlobals.h"
#include "RHIResources.h"
#include "RHIStaticStates.h"
#include "RenderingThread.h"
#include "ShaderCore.h"
#include "TickableObjectRenderThread.h"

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
/** What a round should take: short enough for a frame to fit in between, long enough for the timer's microseconds. */
static constexpr double RoundSeconds = 0.01;
static constexpr int32 FewestQuads = 8;
static constexpr int32 MostQuads = 160;
/** The card is handed this much work ahead, so it never idles (and slows down again) while the render thread is busy. */
static constexpr double LoadingQueueSeconds = 0.12;
static constexpr double FramesQueueSeconds = 0.02;
static constexpr int32 FirstRounds = 4;
/** With frames on the screen the check ends after this long, settled or not. */
static constexpr double MostFramesSeconds = 1.5;
static constexpr int32 MostBadRounds = 20;
/** For a card that answers nothing: the check itself ends after three seconds of the card's time. */
static constexpr double MostSilentSeconds = 10.0;

namespace
{
	struct FGpuCheckRound
	{
		/** One before the first pass and one after each. */
		FRHIPooledRenderQuery Queries[PassCount + 1];
		int32 Quads = 0;
	};
}

// Render thread only, but for the atomics.
struct FMattekarQuietGpuCheck::FShared final : FTickableObjectRenderThread
{
	FRenderQueryPoolRHIRef Pool;
	FTextureRHIRef Targets[2];
	TShaderRef<FShader> VertexShader;
	TShaderRef<FShader> PixelShaders[PassCount];
	/** On their way through the card, oldest first. */
	TArray<FGpuCheckRound> Rounds;
	MattekarHardwareBenchmark::FSteadyIndex Steady;
	double BeganSeconds = 0.0;
	/** What a quad of each pass took in the last round read; 0 before the first. */
	double SecondsPerQuad = 0.0;
	int32 Quads = FewestQuads;
	int32 RoundsRead = 0;
	int32 BadRounds = 0;
	int32 Destination = 0;
	/** When the game began to draw frames, 0 before that. */
	std::atomic<double> FramesSeconds{0.0};
	/** Written once, before State says Done. */
	float GpuPerfIndex = -1.0f;
	std::atomic<EState> State{EState::Running};

	FShared() : FTickableObjectRenderThread(false) {}
	virtual void Tick(FRHICommandListImmediate& CommandList, float) override { Pump(CommandList); }
	virtual bool IsTickable() const override { return State == EState::Running; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(FMattekarQuietGpuCheck, STATGROUP_Tickables); }

	bool Prepare(FRHICommandListImmediate& CommandList);
	/** Reads the rounds that are done and hands the card more, until the index has settled. */
	void Pump(FRHICommandListImmediate& CommandList);
	void Draw(FRHICommandListImmediate& CommandList);
	/** False for one the timer could not measure. */
	bool Read(const FGpuCheckRound& Round);
	void Finish(EState Result);
	void Release()
	{
		Unregister();
		Rounds.Empty();
		Pool.SafeRelease();
		Targets[0].SafeRelease();
		Targets[1].SafeRelease();
	}
};

bool FMattekarQuietGpuCheck::FShared::Prepare(FRHICommandListImmediate& CommandList)
{
	FGlobalShaderMap* ShaderMap = GetGlobalShaderMap(GMaxRHIFeatureLevel);
	const FShaderType* VertexType = FShaderType::GetShaderTypeByName(TEXT("FPostProcessBenchmarkVS0"));
	if (!GSupportsTimestampRenderQueries || !ShaderMap || !VertexType)
	{
		return false;
	}
	VertexShader = ShaderMap->GetShader(const_cast<FShaderType*>(VertexType));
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
	return true;
}

void FMattekarQuietGpuCheck::FShared::Draw(FRHICommandListImmediate& CommandList)
{
	FGpuCheckRound& Round = Rounds.AddDefaulted_GetRef();
	Round.Quads = Quads;
	const auto Stamp = [this, &Round, &CommandList](int32 Index)
	{
		Round.Queries[Index] = Pool->AllocateQuery();
		CommandList.EndRenderQuery(Round.Queries[Index].GetQuery());
	};
	Stamp(0);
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

		for (int32 Repeat = 0; Repeat < Quads; ++Repeat)
		{
			UE::Renderer::PostProcess::DrawRectangle(CommandList, VertexShader, 0, 0, TargetSize, TargetSize, 0, 0, TargetSize,
				TargetSize, FIntPoint(TargetSize), FIntPoint(TargetSize));
		}
		CommandList.EndRenderPass();
		CommandList.Transition(FRHITransitionInfo(Target, ERHIAccess::RTV, ERHIAccess::SRVMask));
		Stamp(Pass + 1);
		Destination = 1 - Destination;
	}
	// One round to a submission, so a slow card never holds one long enough for Windows to reset it.
	CommandList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread, ERHISubmitFlags::SubmitToGPU);
}

bool FMattekarQuietGpuCheck::FShared::Read(const FGpuCheckRound& Round)
{
	uint64 Times[PassCount + 1] = {};
	for (int32 Index = 0; Index <= PassCount; ++Index)
	{
		if (!RHIGetRenderQueryResult(Round.Queries[Index].GetQuery(), Times[Index], true) || (Index > 0 && Times[Index] <= Times[Index - 1]))
		{
			return false;
		}
	}
	float Sum = 0.0f;
	float Weights = 0.0f;
	for (int32 Pass = 0; Pass < PassCount; ++Pass)
	{
		const float GigaPixels = static_cast<float>(Round.Quads) * TargetSize * TargetSize / 1000.0f / static_cast<float>(Times[Pass + 1] - Times[Pass]);
		Sum += 100.0f * GigaPixels / Passes[Pass].ReferenceGigaPixels * Passes[Pass].Weight;
		Weights += Passes[Pass].Weight;
	}
	const double Seconds = static_cast<double>(Times[PassCount] - Times[0]) * 1e-6;
	Steady.Add(Seconds, Sum / Weights);
	++RoundsRead;
	SecondsPerQuad = Seconds / Round.Quads;
	Quads = FMath::Clamp(FMath::RoundToInt32(RoundSeconds / SecondsPerQuad), FewestQuads, MostQuads);
	return true;
}

void FMattekarQuietGpuCheck::FShared::Finish(EState Result)
{
	GpuPerfIndex = Result == EState::Done ? Steady.GetIndex() : -1.0f;
	UE_LOG(LogAcUi, Display, TEXT("Quiet GPU check: index %.1f%s; card busy %.3fs in %d rounds; done %.2fs after its start; rose to %s"), GpuPerfIndex,
		Steady.IsSettled() ? TEXT("") : TEXT(" (cut short)"), Steady.GetBusySeconds(), RoundsRead, FPlatformTime::Seconds() - BeganSeconds,
		*Steady.GetClimb());
	Release();
	State = Result;
}

void FMattekarQuietGpuCheck::FShared::Pump(FRHICommandListImmediate& CommandList)
{
	if (State != EState::Running || CommandList.IsInsideRenderPass())
	{
		return;
	}
	uint64 Last = 0;
	while (!Rounds.IsEmpty() && RHIGetRenderQueryResult(Rounds[0].Queries[PassCount].GetQuery(), Last, false))
	{
		if (!Read(Rounds[0]))
		{
			// Perhaps too short for the timer.
			Quads = FMath::Min(Quads * 2, MostQuads);
			if (++BadRounds == MostBadRounds)
			{
				Finish(RoundsRead > 0 ? EState::Done : EState::Unavailable);
				return;
			}
		}
		Rounds.RemoveAt(0);
	}
	const double Frames = FramesSeconds;
	const double SecondsOfFrames = Frames > 0.0 ? FPlatformTime::Seconds() - Frames : 0.0;
	if (Steady.IsSettled() || SecondsOfFrames > (RoundsRead > 0 ? MostFramesSeconds : MostSilentSeconds))
	{
		Finish(RoundsRead > 0 ? EState::Done : EState::Unavailable);
		return;
	}
	double Queued = 0.0;
	for (const FGpuCheckRound& Round : Rounds)
	{
		Queued += Round.Quads * SecondsPerQuad;
	}
	const double Wanted = Frames > 0.0 ? FramesQueueSeconds : LoadingQueueSeconds;
	while (SecondsPerQuad > 0.0 ? Queued < Wanted : Rounds.Num() < FirstRounds)
	{
		Draw(CommandList);
		Queued += Quads * SecondsPerQuad;
	}
}

FMattekarQuietGpuCheck::~FMattekarQuietGpuCheck()
{
	if (Shared)
	{
		ENQUEUE_RENDER_COMMAND(MattekarQuietGpuCheckRelease)([Held = MoveTemp(Shared)](FRHICommandListImmediate&) { Held->Release(); });
	}
}

void FMattekarQuietGpuCheck::Start()
{
	if (Shared || !FApp::CanEverRender())
	{
		return;
	}
	Shared = MakeShared<FShared, ESPMode::ThreadSafe>();
	ENQUEUE_RENDER_COMMAND(MattekarQuietGpuCheckStart)([Held = Shared](FRHICommandListImmediate& CommandList)
	{
		Held->BeganSeconds = FPlatformTime::Seconds();
		if (!Held->Prepare(CommandList))
		{
			Held->State = EState::Unavailable;
			return;
		}
		Held->Register();
		Held->Pump(CommandList);
	});
}

void FMattekarQuietGpuCheck::MakeRoomForFrames()
{
	if (Shared)
	{
		Shared->FramesSeconds = FPlatformTime::Seconds();
	}
}

FMattekarQuietGpuCheck::EState FMattekarQuietGpuCheck::Poll()
{
	if (!Shared)
	{
		return FApp::CanEverRender() ? EState::Idle : EState::Unavailable;
	}
	const EState State = Shared->State;
	if (State == EState::Running)
	{
		// The engine ticks it only while a render thread runs.
		ENQUEUE_RENDER_COMMAND(MattekarQuietGpuCheckPump)([Held = Shared](FRHICommandListImmediate& CommandList) { Held->Pump(CommandList); });
	}
	return State;
}

float FMattekarQuietGpuCheck::MeasureNow()
{
	FMattekarQuietGpuCheck Check;
	Check.Start();
	const double Deadline = FPlatformTime::Seconds() + MostSilentSeconds;
	while (Check.Poll() == EState::Running && FPlatformTime::Seconds() < Deadline)
	{
		FlushRenderingCommands();
		FPlatformProcess::Sleep(0.005f);
	}
	return Check.GetGpuPerfIndex();
}

float FMattekarQuietGpuCheck::GetGpuPerfIndex() const
{
	return Shared && Shared->State == EState::Done ? Shared->GpuPerfIndex : -1.0f;
}
