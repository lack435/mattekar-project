#include "AcFirstUseWaits.h"

#if !UE_BUILD_SHIPPING
#include "AcBridgeLog.h"
#include "AcFirstUseWaitRecorder.h"
#include "Containers/ArrayView.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformStackWalk.h"
#include "HAL/PlatformTime.h"
#include "HAL/RunnableThread.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "UObject/UObjectThreadContext.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// Waits every frame has, and those that are already timed as a load or a write.
static const TCHAR* IgnoredFunctions[] =
{
	TEXT("FFrameEndSync"), TEXT("UpdateTimeAndHandleMaxTickRate"), TEXT("PumpMessages"), TEXT("LoadPackageInternal"),
	TEXT("AcWriteFileAtomically"),
};

// How a thread waits, and how the engine walks a stack: they say nothing about who waits for what.
static const TCHAR* PlumbingFunctions[] =
{
	TEXT("AcFirstUse"), TEXT("PlatformStackWalk"), TEXT("ManualResetEvent"), TEXT("ParkingLot"), TEXT("FEventWin"),
	TEXT("Delegate"), TEXT("ntdll.dll+"), TEXT("KERNELBASE.dll+"), TEXT("KERNEL32.DLL+"),
};

static bool ContainsAny(const FString& Function, const TConstArrayView<const TCHAR*> Names)
{
	return Names.ContainsByPredicate([&Function](const TCHAR* Name) { return Function.Contains(Name); });
}

FAcFirstUseWaitRecorder::FAcFirstUseWaitRecorder(const double InMinMs, TFunction<void(const FString&)> InSink)
	: MinMs(InMinMs)
	, Sink(MoveTemp(InSink))
{
	check(IsInGameThread());
	SyncLoadHandle = FCoreDelegates::OnSyncLoadPackage.AddRaw(this, &FAcFirstUseWaitRecorder::OnSyncLoad);
	LoadProgressHandle = FCoreDelegates::OnAsyncLoadingFlushUpdate.AddRaw(this, &FAcFirstUseWaitRecorder::OnLoadProgress);
	EndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FAcFirstUseWaitRecorder::OnEndFrame);
#if PLATFORM_WINDOWS
	GameThread = ::OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME, false, GGameThreadId);
#endif
	Thread = FRunnableThread::Create(this, TEXT("AcFirstUseWaits"), 0, TPri_AboveNormal);
}

FAcFirstUseWaitRecorder::~FAcFirstUseWaitRecorder()
{
	check(IsInGameThread());
	FCoreDelegates::OnSyncLoadPackage.Remove(SyncLoadHandle);
	FCoreDelegates::OnAsyncLoadingFlushUpdate.Remove(LoadProgressHandle);
	FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
	OnEndFrame();
	if (Thread)
	{
		Thread->Kill(true);
		delete Thread;
	}
#if PLATFORM_WINDOWS
	if (GameThread)
	{
		::CloseHandle(GameThread);
	}
#endif
}

void FAcFirstUseWaitRecorder::Stop()
{
	bStopping.store(true);
}

uint32 FAcFirstUseWaitRecorder::Run()
{
	while (!bStopping.load())
	{
		FPlatformProcess::SleepNoStats(0.001f);
		Sample();
		ReportQueued();
	}
	ReportQueued();
	return 0;
}

void FAcFirstUseWaitRecorder::Queue(FWait&& Wait)
{
	FScopeLock Lock(&QueueLock);
	Queued.Add(MoveTemp(Wait));
}

void FAcFirstUseWaitRecorder::AddTimed(const TCHAR* Kind, const FString& What, const double Ms)
{
	if (Ms < MinMs)
	{
		return;
	}
	FWait Wait;
	Wait.Kind = Kind;
	Wait.What = What;
	Wait.Ms = Ms;
	Wait.Depth = FPlatformStackWalk::CaptureStackBackTrace(Wait.Frames.GetData(), MaxFrames);
	Queue(MoveTemp(Wait));
}

void FAcFirstUseWaitRecorder::OnSyncLoad(const FString& PackageName)
{
	// A load asked for while another runs is part of that one.
	if (!IsInGameThread() || FUObjectThreadContext::Get().SyncLoadUsingAsyncLoaderCount > 0)
	{
		return;
	}
	FinishLoad();
	bLoading = true;
	Load = FWait{};
	Load.Kind = TEXT("load");
	Load.What = PackageName;
	Load.Depth = FPlatformStackWalk::CaptureStackBackTrace(Load.Frames.GetData(), MaxFrames);
	LoadStart = LoadEnd = FPlatformTime::Seconds();
}

void FAcFirstUseWaitRecorder::OnLoadProgress()
{
	// The engine says when a load starts and that it goes on, not that it ended: the last word is its end. The frame's
	// own look at background loads speaks here too, but then no synchronous load is under way.
	if (bLoading && IsInGameThread() && FUObjectThreadContext::Get().SyncLoadUsingAsyncLoaderCount > 0)
	{
		LoadEnd = FPlatformTime::Seconds();
	}
}

void FAcFirstUseWaitRecorder::FinishLoad()
{
	if (!bLoading)
	{
		return;
	}
	bLoading = false;
	Load.Ms = (LoadEnd - LoadStart) * 1000.0;
	if (Load.Ms >= MinMs)
	{
		Queue(MoveTemp(Load));
		return;
	}
	const double TotalMs = ShortLoads.Ms + Load.Ms;
	const int32 Count = ShortLoads.Ms > 0.0 ? ShortLoads.Count + 1 : 1;
	if (Load.Ms > LongestShortLoad)
	{
		LongestShortLoad = Load.Ms;
		ShortLoads = MoveTemp(Load);
	}
	ShortLoads.Ms = TotalMs;
	ShortLoads.Count = Count;
}

void FAcFirstUseWaitRecorder::OnEndFrame()
{
	FinishLoad();
	if (ShortLoads.Ms >= MinMs && ShortLoads.Depth > 0)
	{
		Queue(MoveTemp(ShortLoads));
	}
	ShortLoads = FWait{};
	LongestShortLoad = 0.0;
}

void FAcFirstUseWaitRecorder::Sample()
{
#if PLATFORM_WINDOWS
	if (!GameThread || ::SuspendThread(GameThread) == static_cast<DWORD>(-1))
	{
		return;
	}
	// Nothing here may take a lock: the suspended thread could hold it.
	CONTEXT Context;
	Context.ContextFlags = CONTEXT_CONTROL;
	const bool bRead = ::GetThreadContext(GameThread, &Context) != 0;
	::ResumeThread(GameThread);
	if (!bRead)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Context.Rip == LastPosition && Context.Rsp == LastStack)
	{
		StillUntil = Now;
		if (Waiting.Depth == 0 && (Now - StillSince) * 1000.0 >= MinMs)
		{
			Waiting.Depth = FPlatformStackWalk::CaptureThreadStackBackTrace(GGameThreadId, Waiting.Frames.GetData(), MaxFrames);
			if (Waiting.Depth > 0 && Waiting.Frames[0] != LastPosition)
			{
				Waiting.Depth = 0; // it moved on just now
			}
		}
		return;
	}
	if (Waiting.Depth > 0)
	{
		Waiting.Ms = (StillUntil - StillSince) * 1000.0;
		Report(Waiting);
		Waiting = FWait{};
	}
	LastPosition = Context.Rip;
	LastStack = Context.Rsp;
	StillSince = StillUntil = Now;
#endif
}

void FAcFirstUseWaitRecorder::ReportQueued()
{
	TArray<FWait> Ready;
	{
		FScopeLock Lock(&QueueLock);
		Swap(Ready, Queued);
	}
	for (const FWait& Wait : Ready)
	{
		Report(Wait);
	}
}

const FAcFirstUseWaitRecorder::FFrameName& FAcFirstUseWaitRecorder::NameOf(const uint64 ProgramCounter)
{
	if (const FFrameName* Known = Names.Find(ProgramCounter))
	{
		return *Known;
	}
	FProgramCounterSymbolInfo Symbol;
	FPlatformStackWalk::ProgramCounterToSymbolInfo(ProgramCounter, Symbol);
	FFrameName Name;
	Name.Function = ANSI_TO_TCHAR(Symbol.FunctionName);
	Name.Function.RemoveFromEnd(TEXT("()"));
	const FString Source = ANSI_TO_TCHAR(Symbol.Filename);
	Name.bOurs = Source.Contains(TEXT("AcBridge")) || Source.Contains(TEXT("Source\\Mattekar\\"));
	if (Name.Function.IsEmpty())
	{
		// No symbols: the module and offset can still be looked up later. The file name only, as a path can name a person.
		Name.Function = FString::Printf(TEXT("%s+0x%llx"), *FPaths::GetCleanFilename(ANSI_TO_TCHAR(Symbol.ModuleName)),
			static_cast<unsigned long long>(Symbol.OffsetInModule));
	}
	return Names.Add(ProgramCounter, MoveTemp(Name));
}

void FAcFirstUseWaitRecorder::Report(const FWait& Wait)
{
	constexpr int32 CallersNamed = 8;
	TArray<FString> Ours;
	TArray<FString> Others;
	FString Asked;
	for (uint32 Index = 0; Index < Wait.Depth && Wait.Frames[Index] != 0; ++Index)
	{
		const FFrameName& Name = NameOf(Wait.Frames[Index]);
		if (FCString::Strcmp(Wait.Kind, TEXT("wait")) == 0 && ContainsAny(Name.Function, IgnoredFunctions))
		{
			return;
		}
		if (ContainsAny(Name.Function, PlumbingFunctions))
		{
			continue;
		}
		if (Name.bOurs)
		{
			if (Ours.IsEmpty() || Ours.Last() != Name.Function) // a recursion is one caller
			{
				Ours.Add(Name.Function);
			}
		}
		else if (Ours.IsEmpty())
		{
			Asked = Name.Function;
			Others.Add(Name.Function);
		}
	}
	// Our own functions say which feature it is. Without any, the engine's do.
	TArray<FString>& Callers = Ours.IsEmpty() ? Others : Ours;
	if (Ours.IsEmpty())
	{
		Asked = Others.IsEmpty() ? FString() : Others[0];
		constexpr int32 EngineFrames = 14;
		Callers.SetNum(FMath::Min(Callers.Num(), EngineFrames));
	}
	else
	{
		Callers.SetNum(FMath::Min(Callers.Num(), CallersNamed));
	}
	Sink(FString::Printf(TEXT("AC_FIRST_USE kind=%s ms=%.1f count=%d what=%s by=%s"), Wait.Kind, Wait.Ms, Wait.Count,
		Wait.What.IsEmpty() ? *Asked : *Wait.What, *FString::Join(Callers, TEXT(" < "))));
}

static TUniquePtr<FAcFirstUseWaitRecorder> GAcFirstUseWaits;

void AcFirstUseWaits::StartupIfRequested()
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("MattekarFirstUse")) || IsRunningCommandlet())
	{
		return;
	}
	constexpr double MinMs = 5.0;
	GAcFirstUseWaits = MakeUnique<FAcFirstUseWaitRecorder>(MinMs, [](const FString& Line)
	{
		UE_LOG(LogAcBridge, Display, TEXT("%s"), *Line);
	});
	UE_LOG(LogAcBridge, Display, TEXT("AC_FIRST_USE recording waits of %.0f ms and more"), MinMs);
}

void AcFirstUseWaits::Shutdown()
{
	GAcFirstUseWaits.Reset();
}

AcFirstUseWaits::FFileWrite::FFileWrite(const FString& InPath)
	: Path(InPath)
{
	if (GAcFirstUseWaits && IsInGameThread())
	{
		StartSeconds = FPlatformTime::Seconds();
	}
}

AcFirstUseWaits::FFileWrite::~FFileWrite()
{
	if (StartSeconds > 0.0 && GAcFirstUseWaits)
	{
		GAcFirstUseWaits->AddTimed(TEXT("write"), FPaths::GetCleanFilename(Path), (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
	}
}
#endif
