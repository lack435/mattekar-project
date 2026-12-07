#include "AcPieCompileThrottleGuard.h"

#include "AcBridgeEditorLog.h"
#include "Application/ThrottleManager.h"
#include "AssetCompilingManager.h"
#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"

FAcPieCompileThrottleGuard::FAcPieCompileThrottleGuard()
{
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FAcPieCompileThrottleGuard::Tick));
}

FAcPieCompileThrottleGuard::~FAcPieCompileThrottleGuard()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
	if (bThrottleDisabled && FSlateApplication::IsInitialized())
	{
		FSlateThrottleManager::Get().DisableThrottle(false);
		bThrottleDisabled = false;
	}
}

bool FAcPieCompileThrottleGuard::Tick(float DeltaTime)
{
	const bool bPlaySession = GEditor && GEditor->IsPlaySessionInProgress();
	const int32 RemainingAssets = bPlaySession
		? FAssetCompilingManager::Get().GetNumRemainingAssets() : 0;
	SetThrottleDisabled(bPlaySession && RemainingAssets > 0, RemainingAssets);
	return true;
}

void FAcPieCompileThrottleGuard::SetThrottleDisabled(bool bDisable, int32 RemainingAssets)
{
	if (bDisable == bThrottleDisabled || !FSlateApplication::IsInitialized())
	{
		return;
	}
	// DisableThrottle is counted, so this guard's single hold composes with any other owner.
	FSlateThrottleManager::Get().DisableThrottle(bDisable);
	bThrottleDisabled = bDisable;
	const double NowSeconds = FPlatformTime::Seconds();
	if (bDisable)
	{
		DisabledSinceSeconds = NowSeconds;
		UE_LOG(LogAcBridgeEditor, Display,
			TEXT("PIE keeps ticking while %d asset(s) compile (Slate compile throttle lifted)"),
			RemainingAssets);
	}
	else
	{
		UE_LOG(LogAcBridgeEditor, Display,
			TEXT("Slate throttle restored after %.1fs (asset compilation finished or PIE ended)"),
			NowSeconds - DisabledSinceSeconds);
	}
}
