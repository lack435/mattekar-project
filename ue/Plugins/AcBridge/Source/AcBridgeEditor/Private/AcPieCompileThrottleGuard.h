#pragma once

#include "Containers/Ticker.h"

// Keeps the PIE world ticking while the editor compiles assets (#4069).
//
// FAssetCompilingManager holds a Slate responsive-mode request for as long as any asset is
// compiling, and UEditorEngine::Tick skips the PIE world tick while Slate is in responsive
// mode. After a DDC or distance-field cache invalidation the first PIE run rebuilds meshes
// for a minute or more, and the mirror of the live client froze for that whole span. While a
// play session runs and assets are compiling this guard disables Slate throttling, so the PIE
// world keeps ticking; it re-enables throttling as soon as either condition ends. The
// user-interaction throttle (window drags, open menus) is untouched outside that window.
class FAcPieCompileThrottleGuard final
{
public:
	FAcPieCompileThrottleGuard();
	~FAcPieCompileThrottleGuard();

	FAcPieCompileThrottleGuard(const FAcPieCompileThrottleGuard&) = delete;
	FAcPieCompileThrottleGuard& operator=(const FAcPieCompileThrottleGuard&) = delete;

private:
	bool Tick(float DeltaTime);
	void SetThrottleDisabled(bool bDisable, int32 RemainingAssets);

	FTSTicker::FDelegateHandle TickerHandle;
	bool bThrottleDisabled = false;
	double DisabledSinceSeconds = 0.0;
};
