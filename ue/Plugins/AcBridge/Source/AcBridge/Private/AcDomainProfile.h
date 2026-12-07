#pragma once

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
}
