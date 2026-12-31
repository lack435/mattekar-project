#pragma once

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/StaticArray.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/CriticalSection.h"
#include "HAL/Runnable.h"
#include "Templates/Function.h"

#include <atomic>

class FRunnableThread;

/**
 * Times the game thread's waits. A synchronous load is timed from the engine's own load delegates. For everything else a
 * second thread looks at the game thread's position about every millisecond: one that has not moved for MinMs is waiting,
 * and its callstack says where. Symbols are looked up on that second thread. Create and destroy on the game thread.
 */
class FAcFirstUseWaitRecorder final : public FRunnable
{
public:
	FAcFirstUseWaitRecorder(double InMinMs, TFunction<void(const FString&)> InSink);
	~FAcFirstUseWaitRecorder();

	/** A wait the game thread timed itself. */
	void AddTimed(const TCHAR* Kind, const FString& What, double Ms);

	uint32 Run() override;
	void Stop() override;

private:
	static constexpr uint32 MaxFrames = 96;

	struct FWait
	{
		const TCHAR* Kind = TEXT("wait");
		FString What;
		double Ms = 0.0;
		/** Loads too short to list alone, added up over one frame. */
		int32 Count = 1;
		uint32 Depth = 0;
		TStaticArray<uint64, MaxFrames> Frames{InPlace, 0};
	};

	struct FFrameName
	{
		FString Function;
		bool bOurs = false;
	};

	void OnSyncLoad(const FString& PackageName);
	void OnLoadProgress();
	void FinishLoad();
	void OnEndFrame();
	void Queue(FWait&& Wait);
	void Sample();
	void ReportQueued();
	const FFrameName& NameOf(uint64 ProgramCounter);
	void Report(const FWait& Wait);

	const double MinMs;
	const TFunction<void(const FString&)> Sink;

	// Game thread.
	FWait Load;
	bool bLoading = false;
	double LoadStart = 0.0;
	double LoadEnd = 0.0;
	FWait ShortLoads;
	double LongestShortLoad = 0.0;
	FDelegateHandle SyncLoadHandle;
	FDelegateHandle LoadProgressHandle;
	FDelegateHandle EndFrameHandle;

	FCriticalSection QueueLock;
	TArray<FWait> Queued;

	// The second thread.
	void* GameThread = nullptr;
	uint64 LastPosition = 0;
	uint64 LastStack = 0;
	double StillSince = 0.0;
	double StillUntil = 0.0;
	FWait Waiting;
	TMap<uint64, FFrameName> Names;

	std::atomic<bool> bStopping{false};
	FRunnableThread* Thread = nullptr;
};
#endif
