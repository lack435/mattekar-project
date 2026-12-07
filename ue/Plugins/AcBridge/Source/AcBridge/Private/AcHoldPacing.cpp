#include "AcHoldPacing.h"

#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "UObject/UObjectGlobals.h"

static TAutoConsoleVariable<int32> CVarHoldFrameTimeBudgets(TEXT("ac.hold.FrameTimeBudgets"), 1,
	TEXT("Scale the per-frame work of a loading hold by the Frame Rate Limit, so a limited frame rate ")
	TEXT("does not stretch the hold (1 = on, 0 = fixed per-frame budgets, for comparison)."));

double AcHoldPacing::GetBudgetScaleForFrameRateLimit(float FrameRateLimit)
{
	if (CVarHoldFrameTimeBudgets.GetValueOnGameThread() == 0 || FrameRateLimit <= 0.0f)
	{
		return 1.0;
	}
	return FMath::Clamp(static_cast<double>(ReferenceFramesPerSecond) / FrameRateLimit, 1.0, MaximumBudgetScale);
}

double AcHoldPacing::GetBudgetScale()
{
	return GEngine ? GetBudgetScaleForFrameRateLimit(GEngine->GetMaxFPS()) : 1.0;
}

double AcHoldPacing::ScaleSeconds(double Seconds, double Scale)
{
	return Seconds * FMath::Max(1.0, Scale);
}

int32 AcHoldPacing::ScaleCount(int32 Count, double Scale)
{
	const double Scaled = static_cast<double>(Count) * FMath::Max(1.0, Scale);
	return FMath::Max(Count, static_cast<int32>(FMath::Min(Scaled, static_cast<double>(MAX_int32))));
}

void AcHoldPacing::AdvanceAsyncLoading(double Scale)
{
	if (Scale <= 1.0 || !IsAsyncLoading())
	{
		return;
	}
	static const IConsoleVariable* const TimeLimitMs =
		IConsoleManager::Get().FindConsoleVariable(TEXT("s.AsyncLoadingTimeLimit"));
	const double FrameSliceSeconds = TimeLimitMs ? FMath::Max(0.0f, TimeLimitMs->GetFloat()) / 1000.0 : 0.0;
	const double ExtraSeconds = FrameSliceSeconds * (Scale - 1.0);
	if (ExtraSeconds > 0.0)
	{
		ProcessAsyncLoading(true, false, ExtraSeconds);
	}
}
