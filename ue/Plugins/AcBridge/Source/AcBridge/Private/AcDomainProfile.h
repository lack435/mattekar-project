#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

// Sub-step attribution inside a domain tick, on the same switch as ac.domains.Profile so one
// cvar drives both levels.
namespace AcDomainProfile
{
	/**
	 * ac.domains.Profile, read from the TU that owns it (AcBridgeSubsystem.cpp). Never cache an
	 * IConsoleVariable* for it: a Live Coding patch can re-register a plugin-owned cvar and free the
	 * old object, leaving the cached pointer dangling (issue #1976).
	 */
	bool IsEnabled();

	/** Adds the scope's wall time (ms) to Accum when enabled; free when disabled. */
	struct FScopedMs
	{
		FScopedMs(bool bInEnabled, double& InAccum)
			: Accum(InAccum)
			, Start(bInEnabled ? FPlatformTime::Seconds() : 0.0)
			, bEnabled(bInEnabled)
		{
		}
		~FScopedMs()
		{
			if (bEnabled)
			{
				Accum += (FPlatformTime::Seconds() - Start) * 1000.0;
			}
		}
		FScopedMs(const FScopedMs&) = delete;
		FScopedMs& operator=(const FScopedMs&) = delete;
		double& Accum;
		const double Start;
		const bool bEnabled;
	};

	/** The named steps timed since the last TakeSteps (game thread only). */
	inline TArray<TPair<const TCHAR*, double>>& Steps()
	{
		static TArray<TPair<const TCHAR*, double>> Taken;
		return Taken;
	}

	/** Times a step deep inside one object's work, for its owner to log with that object (TakeSteps). A step inside
	 *  another counts in both. Free when disabled. */
	struct FStep
	{
		explicit FStep(const TCHAR* InName)
			: FStep(InName, IsEnabled())
		{
		}
		/** For code that also runs on workers: pass false there, as only the game thread may keep steps. */
		FStep(const TCHAR* InName, bool bInEnabled)
			: Name(InName)
			, Scope(bInEnabled, Milliseconds)
		{
		}
		~FStep()
		{
			if (Scope.bEnabled)
			{
				Steps().Emplace(Name, (FPlatformTime::Seconds() - Scope.Start) * 1000.0);
			}
		}
		FStep(const FStep&) = delete;
		FStep& operator=(const FStep&) = delete;

	private:
		const TCHAR* Name;
		double Milliseconds = 0.0;
		FScopedMs Scope;
	};

	/** " name 1.2ms x3" per step timed since the last call, summed by name, and forgets them. */
	inline FString TakeSteps()
	{
		TMap<FString, TPair<double, int32>> Sums;
		for (const TPair<const TCHAR*, double>& Step : Steps())
		{
			TPair<double, int32>& Sum = Sums.FindOrAdd(Step.Key, TPair<double, int32>(0.0, 0));
			Sum.Key += Step.Value;
			++Sum.Value;
		}
		Steps().Reset();
		FString Text;
		for (const TPair<FString, TPair<double, int32>>& Sum : Sums)
		{
			Text += FString::Printf(TEXT(" | %s %.2fms x%d"), *Sum.Key, Sum.Value.Key, Sum.Value.Value);
		}
		return Text;
	}
}
