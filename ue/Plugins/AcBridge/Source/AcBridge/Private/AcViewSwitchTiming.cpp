#include "AcViewSwitchTiming.h"

#if !UE_BUILD_SHIPPING

#include "AcBridgeLog.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewScene.h"
#include "Containers/StaticArray.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "Templates/Atomic.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

static TAutoConsoleVariable<int32> CVarViewSwitchTiming(
	TEXT("ac.OriginalView.SwitchTiming"), 0,
	TEXT("Measure gameplay view switches to viewport backbuffer submission in Development builds."));
static constexpr double AcViewSwitchDeadlineSeconds = 15.0;

struct FAcViewSwitchTiming::FRenderState
{
	struct FFrame
	{
		FRequest Request;
		FAcViewSwitchReadiness Readiness;
		bool bTargetVisible = false;
	};

	struct FSample
	{
		uint64 RequestId = 0;
		double FirstImageMs = -1.0;
		double LongestGapMs = 0.0;
		uint32 LongGaps = 0;
		FAcViewSwitchReadiness FirstReadiness;

		void AddGap(double GapMs)
		{
			LongestGapMs = FMath::Max(LongestGapMs, GapMs);
			LongGaps += GapMs > 50.0 ? 1u : 0u;
		}
	};

	struct FPresentGap
	{
		double PresentSeconds = 0.0;
		double DurationMs = 0.0;
	};

	// Render-thread history includes gaps before a retail key's asynchronous result.
	static constexpr int32 GapHistoryLength = 512;
	TStaticArray<FPresentGap, GapHistoryLength> GapHistory;
	int32 NextGapIndex = 0;
	FFrame QueuedFrame;
	FSample Sample;
	double PreviousPresentSeconds = 0.0;
	TAtomic<uint64> CompletedId{0};

	void Present(double Now)
	{
		const double GapMs = PreviousPresentSeconds > 0.0 ? (Now - PreviousPresentSeconds) * 1000.0 : 0.0;
		PreviousPresentSeconds = Now;
		GapHistory[NextGapIndex] = {Now, GapMs};
		NextGapIndex = (NextGapIndex + 1) % GapHistoryLength;
		const FFrame Frame = QueuedFrame;
		QueuedFrame = {};
		if (Frame.Request.Id == 0 || Frame.Request.Id <= CompletedId.Load())
		{
			return;
		}
		if (Sample.RequestId != Frame.Request.Id)
		{
			Sample = {};
			Sample.RequestId = Frame.Request.Id;
			for (int32 Offset = 1; Offset <= GapHistoryLength; ++Offset)
			{
				const FPresentGap& Gap = GapHistory[(NextGapIndex + GapHistoryLength - Offset) % GapHistoryLength];
				if (Gap.PresentSeconds < Frame.Request.PressSeconds)
				{
					break;
				}
				Sample.AddGap(Gap.DurationMs);
			}
		}
		else
		{
			Sample.AddGap(GapMs);
		}
		const double ElapsedSeconds = Now - Frame.Request.PressSeconds;
		if (ElapsedSeconds >= AcViewSwitchDeadlineSeconds)
		{
			Finish(Frame.Request, Frame.Readiness, TEXT("timeout"));
			return;
		}
		const double ElapsedMs = ElapsedSeconds * 1000.0;
		if (Frame.bTargetVisible && Sample.FirstImageMs < 0.0)
		{
			Sample.FirstImageMs = ElapsedMs;
			Sample.FirstReadiness = Frame.Readiness;
		}
		if (Frame.bTargetVisible && Frame.Readiness.IsComplete())
		{
			Finish(Frame.Request, Frame.Readiness, TEXT("complete"), ElapsedMs);
		}
	}

	void Finish(const FRequest& Request, const FAcViewSwitchReadiness& Readiness, const TCHAR* Outcome,
		double CompleteMs = -1.0)
	{
		if (Request.Id <= CompletedId.Load())
		{
			return;
		}
		CompletedId.Store(Request.Id);
		const FSample Result = Sample.RequestId == Request.Id ? Sample : FSample{};
		UE_LOG(LogAcBridge, Display,
			TEXT("AC_VIEW_SWITCH request=%llu target=%s outcome=%s first_ms=%.3f complete_ms=%.3f ")
			TEXT("longest_gap_ms=%.3f gaps_over_50=%u first_pending=%u,%u,%u final_pending=%u,%u,%u missing=%u,%u"),
			Request.Id, Request.bEnteringOriginal ? TEXT("original") : TEXT("remastered"), Outcome,
			Result.FirstImageMs, CompleteMs, Result.LongestGapMs, Result.LongGaps,
			Result.FirstReadiness.TerrainPending, Result.FirstReadiness.StaticPending, Result.FirstReadiness.EntityPending,
			Readiness.TerrainPending, Readiness.StaticPending, Readiness.EntityPending,
			Readiness.StaticMissing, Readiness.EntityMissing);
	}
};

FAcViewSwitchTiming::FAcViewSwitchTiming(FSlateRenderer& InRenderer, const TSharedRef<SWindow>& InWindow)
	: Window(InWindow)
	, RenderState(MakeShared<FRenderState, ESPMode::ThreadSafe>())
{
	PresentHandle = InRenderer.OnBackBufferReadyToPresent().AddLambda(
		[State = RenderState, Target = &InWindow.Get()](SWindow& PresentedWindow, ISlateViewportProvider&)
		{
			if (&PresentedWindow == Target)
			{
				State->Present(FPlatformTime::Seconds());
			}
		});
}

FAcViewSwitchTiming::~FAcViewSwitchTiming()
{
	FinishPending(TEXT("canceled"));
	if (FSlateApplication::IsInitialized())
	{
		if (FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
		{
			Renderer->OnBackBufferReadyToPresent().Remove(PresentHandle);
		}
	}
}

bool FAcViewSwitchTiming::MatchesWindow(const SWindow& InWindow) const
{
	return Window.Pin().Get() == &InWindow;
}

void FAcViewSwitchTiming::Begin(double PressSeconds, bool bEnteringOriginal)
{
	FinishPending(TEXT("canceled"));
	Request = {PressSeconds, Request.Id + 1, bEnteringOriginal};
	LastReadiness = {};
}

bool FAcViewSwitchTiming::HasPendingRequest() const
{
	return Request.Id > FinishQueuedId && Request.Id > RenderState->CompletedId.Load();
}

void FAcViewSwitchTiming::Submit(bool bOriginalVisible, bool bEntryPending, const FAcViewSwitchReadiness& Readiness)
{
	LastReadiness = Readiness;
	const bool bTargetVisible = bOriginalVisible == Request.bEnteringOriginal;
	if (!bTargetVisible && !bEntryPending)
	{
		FinishPending(TEXT("canceled"));
		return;
	}
	if (FPlatformTime::Seconds() - Request.PressSeconds >= AcViewSwitchDeadlineSeconds)
	{
		FinishPending(TEXT("timeout"));
		return;
	}
	const FRenderState::FFrame Frame{Request, Readiness, bTargetVisible};
	// Earlier window draws are already queued. The next one uses the presentation
	// prepared by this update, including any newly submitted Original View target.
	ENQUEUE_RENDER_COMMAND(AcQueueViewSwitchTiming)(
		[State = RenderState, Frame](FRHICommandListImmediate&) { State->QueuedFrame = Frame; });
}

void FAcViewSwitchTiming::FinishPending(const TCHAR* Outcome)
{
	if (!HasPendingRequest())
	{
		return;
	}
	FinishQueuedId = Request.Id;
	// Close the record in render-thread order even if the window never presents again.
	ENQUEUE_RENDER_COMMAND(AcFinishViewSwitchTiming)(
		[State = RenderState, Ending = Request, Readiness = LastReadiness, Outcome](FRHICommandListImmediate&)
		{
			State->Finish(Ending, Readiness, Outcome);
		});
}

void UAcLegacyViewDomain::SyncViewSwitchTiming(UWorld* World)
{
	UGameViewportClient* Viewport = World && CVarViewSwitchTiming.GetValueOnGameThread() != 0
		? World->GetGameViewport() : nullptr;
	const TSharedPtr<SWindow> Window = Viewport ? Viewport->GetWindow() : nullptr;
	FSlateRenderer* Renderer = Window && FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetRenderer() : nullptr;
	if (!Renderer)
	{
		ViewSwitchTiming.Reset();
	}
	else if (!ViewSwitchTiming || !ViewSwitchTiming->MatchesWindow(*Window))
	{
		ViewSwitchTiming = MakeShared<FAcViewSwitchTiming>(*Renderer, Window.ToSharedRef());
	}
}

void UAcLegacyViewDomain::BeginViewSwitchTiming(double PressSeconds, bool bEnteringOriginal)
{
	if (ViewSwitchTiming && bLatestInWorld && PressSeconds > 0.0)
	{
		ViewSwitchTiming->Begin(PressSeconds, bEnteringOriginal);
	}
}

void UAcLegacyViewDomain::SubmitViewSwitchTiming() const
{
	if (!ViewSwitchTiming || !ViewSwitchTiming->HasPendingRequest())
	{
		return;
	}
	FAcViewSwitchReadiness Readiness;
	if (bEmulationActive && Emulation)
	{
		Readiness = Emulation->GetSwitchReadiness();
	}
	ViewSwitchTiming->Submit(Mode == EAcLegacyViewMode::Original,
		bEmulationEntryPending || Mode == EAcLegacyViewMode::WaitingForFreshFrame, Readiness);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcViewSwitchTimingLateBackbufferTest,
	"Mattekar.UI.OriginalView.SwitchTiming.LateBackbuffer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcViewSwitchTimingLateBackbufferTest::RunTest(const FString&)
{
	AddExpectedMessagePlain(TEXT("AC_VIEW_SWITCH request=1 target=original outcome=timeout first_ms=-1.000"));
	AddExpectedMessagePlain(TEXT("AC_VIEW_SWITCH request=2 target=remastered outcome=complete first_ms=14000.000"));
	FAcViewSwitchTiming::FRenderState State;
	State.QueuedFrame = {{100.0, 1, true}, {}, true};
	State.Present(115.0);
	State.QueuedFrame = {{115.0, 2, false}, {}, true};
	State.Present(129.0);
	return true;
}
#endif

#endif
