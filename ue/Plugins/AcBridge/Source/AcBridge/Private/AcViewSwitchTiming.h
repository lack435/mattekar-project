#pragma once

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING

#include "Delegates/IDelegateInstance.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

class FSlateRenderer;
class SWindow;

struct FAcViewSwitchReadiness
{
	uint32 TerrainPending = 0;
	uint32 StaticPending = 0;
	uint32 EntityPending = 0;
	uint32 StaticMissing = 0;
	uint32 EntityMissing = 0;
	bool bSceneReady = true;

	bool IsComplete() const
	{
		return bSceneReady && TerrainPending == 0 && StaticPending == 0 && EntityPending == 0;
	}
};

class FAcViewSwitchTiming final
{
public:
	FAcViewSwitchTiming(FSlateRenderer& InRenderer, const TSharedRef<SWindow>& InWindow);
	~FAcViewSwitchTiming();

	bool MatchesWindow(const SWindow& InWindow) const;
	void Begin(double PressSeconds, bool bEnteringOriginal);
	bool HasPendingRequest() const;
	void Submit(bool bOriginalVisible, bool bEntryPending, const FAcViewSwitchReadiness& Readiness);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcViewSwitchTimingLateBackbufferTest;
#endif

	struct FRequest
	{
		double PressSeconds = 0.0;
		uint64 Id = 0;
		bool bEnteringOriginal = false;
	};

	void FinishPending(const TCHAR* Outcome);

	struct FRenderState;
	FRequest Request;
	FAcViewSwitchReadiness LastReadiness;
	uint64 FinishQueuedId = 0;
	TWeakPtr<SWindow> Window;
	TSharedRef<FRenderState, ESPMode::ThreadSafe> RenderState;
	FDelegateHandle PresentHandle;
};

#endif
