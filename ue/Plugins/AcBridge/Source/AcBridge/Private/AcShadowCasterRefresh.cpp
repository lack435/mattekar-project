#include "AcShadowCasterRefresh.h"

#include "AcBridgeLog.h"
#include "ComponentRecreateRenderStateContext.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"

static IConsoleVariable* ShadowQualityVariable = nullptr;
static FDelegateHandle ShadowQualityChangedHandle;
static FTSTicker::FDelegateHandle PendingRefreshHandle;
static bool bShadowsWereOn = true;
static int32 RefreshCount = 0;

static bool RunRefresh(float)
{
	PendingRefreshHandle.Reset();
	{
		FGlobalComponentRecreateRenderStateContext Context;
	}
	++RefreshCount;
	UE_LOG(LogAcBridge, Log, TEXT("Shadows: dynamic shadows turned on; re-added every primitive so existing ones cast"));
	return false;
}

// Scalability sets the whole shadow group's cvars in one call, so the refresh waits for the next tick:
// it then sees every shadow setting of the new tier, and several changes in one frame refresh once.
static void OnShadowQualityChanged(IConsoleVariable* Variable)
{
	const bool bShadowsOn = Variable->GetInt() > 0;
	if (bShadowsOn && !bShadowsWereOn && !PendingRefreshHandle.IsValid())
	{
		PendingRefreshHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&RunRefresh));
	}
	bShadowsWereOn = bShadowsOn;
}

namespace AcShadowCasterRefresh
{
	void Startup()
	{
		if (ShadowQualityVariable)
		{
			return;
		}
		ShadowQualityVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ShadowQuality"));
		if (!ShadowQualityVariable)
		{
			return;
		}
		bShadowsWereOn = ShadowQualityVariable->GetInt() > 0;
		ShadowQualityChangedHandle = ShadowQualityVariable->OnChangedDelegate().AddStatic(&OnShadowQualityChanged);
	}

	void Shutdown()
	{
		if (PendingRefreshHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(PendingRefreshHandle);
			PendingRefreshHandle.Reset();
		}
		if (ShadowQualityVariable)
		{
			ShadowQualityVariable->OnChangedDelegate().Remove(ShadowQualityChangedHandle);
			ShadowQualityChangedHandle.Reset();
			ShadowQualityVariable = nullptr;
		}
	}

	int32 GetRefreshCount()
	{
		return RefreshCount;
	}
}
