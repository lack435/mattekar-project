#include "AcHiddenFramePacing.h"

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING
#include "AcBridgeLog.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "RHICommandList.h"
#include "RHIResources.h"
#include "RenderingThread.h"

static TAutoConsoleVariable<bool> CVarHiddenFramePacing(TEXT("ac.HiddenFramePacing"), true,
	TEXT("In a game started with -RenderOffscreen, wait for the GPU as a game with a window does, so its frame times compare."),
	ECVF_RenderThreadSafe);

static FDelegateHandle EndFrameHandle;
// Render thread. A window's wait is on the RHI thread, one frame behind this one, so here the wait is for the GPU to
// finish the frame before the last.
static FGPUFenceRHIRef LastFrame;
static FGPUFenceRHIRef FrameBeforeLast;
static TOptional<bool> LoggedState;

static void WaitForFrame(FRHICommandListImmediate& CommandList, FGPUFenceRHIRef& Fence)
{
	if (Fence)
	{
		const FRenderThreadIdleScope Idle(ERenderThreadIdleTypes::WaitingForAllOtherSleep);
		Fence->Wait(CommandList, FRHIGPUMask::All());
		Fence.SafeRelease();
	}
}

static void PaceFrame()
{
	const bool bPace = CVarHiddenFramePacing.GetValueOnRenderThread();
	if (LoggedState != bPace)
	{
		LoggedState = bPace;
		UE_LOG(LogAcBridge, Log, TEXT("Hidden game: %s (ac.HiddenFramePacing %d)"),
			bPace ? TEXT("each frame waits for the GPU as in a window") : TEXT("frames do NOT wait for the GPU, so long frames are not a player's"), bPace);
	}
	FRHICommandListImmediate& CommandList = FRHICommandListExecutor::GetImmediateCommandList();
	WaitForFrame(CommandList, FrameBeforeLast);
	if (!bPace)
	{
		WaitForFrame(CommandList, LastFrame); // its write may still be queued, so it is not just let go
		return;
	}
	FrameBeforeLast = MoveTemp(LastFrame);
	LastFrame = RHICreateGPUFence(TEXT("HiddenFramePacing"));
	CommandList.WriteGPUFence(LastFrame);
}
#endif

namespace AcHiddenFramePacing
{
	void StartupIfHidden()
	{
#if !UE_BUILD_SHIPPING
		if (!EndFrameHandle.IsValid() && FApp::CanEverRender() && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
		{
			EndFrameHandle = FCoreDelegates::OnEndFrameRT.AddStatic(&PaceFrame);
		}
#endif
	}

	void Shutdown()
	{
#if !UE_BUILD_SHIPPING
		if (EndFrameHandle.IsValid())
		{
			FlushRenderingCommands();
			FCoreDelegates::OnEndFrameRT.Remove(EndFrameHandle);
			EndFrameHandle.Reset();
			LastFrame.SafeRelease();
			FrameBeforeLast.SafeRelease();
			LoggedState.Reset();
		}
#endif
	}
}
