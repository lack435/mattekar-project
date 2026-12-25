#pragma once

#include "Containers/UnrealString.h"

// Names what the game thread waits for: every synchronous package load, and any other wait (a file write, a worker, a
// lock, the render thread), with the asset or file and the function that asked. Only with -MattekarFirstUse, never in
// Shipping. Each wait is a log line "AC_FIRST_USE ...", which tools/first_use.py turns into the list a run ends with.
namespace AcFirstUseWaits
{
#if UE_BUILD_SHIPPING
	inline void StartupIfRequested() {}
	inline void Shutdown() {}

	struct FFileWrite
	{
		explicit FFileWrite(const FString&) {}
	};
#else
	void StartupIfRequested();
	void Shutdown();

	/** Around a whole file write, so that it counts as one wait and says which file. */
	struct FFileWrite
	{
		explicit FFileWrite(const FString& InPath);
		~FFileWrite();
		FFileWrite(const FFileWrite&) = delete;
		FFileWrite& operator=(const FFileWrite&) = delete;

	private:
		const FString& Path;
		double StartSeconds = 0.0;
	};
#endif
}
