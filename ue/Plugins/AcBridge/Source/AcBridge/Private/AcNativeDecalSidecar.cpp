#include "AcNativeDecalSidecar.h"

#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/Paths.h"
#include "ac_decal_action_channel.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAcDecalHost, Log, All);

// The host's plugins save their settings as they shut down, after the session closes the endpoint.
static constexpr double SidecarGraceSeconds = 5.0;
// The host's run time in seconds: it stops with the endpoint, not on a timer.
static constexpr const TCHAR* SidecarUnbounded = TEXT("2147483647");

FAcNativeDecalSidecar::~FAcNativeDecalSidecar()
{
	const double Deadline = FPlatformTime::Seconds() + SidecarGraceSeconds;
	while (Process.IsValid() && FPlatformProcess::IsProcRunning(Process) && FPlatformTime::Seconds() < Deadline)
	{
		DrainOutput();
		FPlatformProcess::Sleep(0.05f);
	}
	if (Process.IsValid() && FPlatformProcess::IsProcRunning(Process))
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("The Decal plugin host did not exit with the session; stopping it."));
		FPlatformProcess::TerminateProc(Process, true);
	}
	Reap();
}

FString FAcNativeDecalSidecar::FindExecutable()
{
#if PLATFORM_WINDOWS
#if WITH_EDITOR
	const FString Directory = FPaths::Combine(FPaths::ProjectDir(), TEXT("../out/decal_plugin_host"));
#else
	// The player install's game folder (tools/make_product_bundle.py).
	const FString Directory = FPaths::Combine(FPaths::RootDir(), TEXT("DecalHost"));
#endif
	const FString Executable = FPaths::ConvertRelativePathToFull(FPaths::Combine(Directory, TEXT("MattekarPlugins.exe")));
	return FPaths::FileExists(Executable) ? Executable : FString();
#else
	return FString();
#endif
}

bool FAcNativeDecalSidecar::Start(const FString& Endpoint)
{
	if (Process.IsValid() || Endpoint.IsEmpty())
	{
		return false;
	}
	const FString Executable = FindExecutable();
	if (Executable.IsEmpty())
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("This install has no Decal plugin host, so Decal plugins won't load."));
		return false;
	}
	if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("Could not create the Decal plugin host's output pipe."));
		ClosePipes();
		return false;
	}
#if PLATFORM_WINDOWS
	const FString StopName = FString(AcDecal::StopPrefix) + Endpoint;
	StopEvent = CreateEventW(nullptr, true, false, *StopName);
	if (!StopEvent)
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("Could not create the Decal plugin host's stop event."));
		ClosePipes();
		return false;
	}
	ResetEvent(StopEvent);
#endif
	const FString Arguments = FString::Printf(TEXT("--native-actions %s %s"), *Endpoint, SidecarUnbounded);
	uint32 ProcessId = 0;
	Process = FPlatformProcess::CreateProc(*Executable, *Arguments, false, true, true, &ProcessId, 0,
		*FPaths::GetPath(Executable), WritePipe);
	if (!Process.IsValid())
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("Could not start the Decal plugin host %s."), *Executable);
		ClosePipes();
		return false;
	}
	StopDeadline.Reset();
	UE_LOG(LogAcDecalHost, Log, TEXT("Started the Decal plugin host (pid %u) for endpoint %s."), ProcessId, *Endpoint);
	return true;
}

void FAcNativeDecalSidecar::Tick(double Now)
{
	if (!Process.IsValid())
	{
		return;
	}
	DrainOutput();
	if (!FPlatformProcess::IsProcRunning(Process))
	{
		Reap();
		return;
	}
	if (StopDeadline && Now >= *StopDeadline)
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("The Decal plugin host did not exit with the session; stopping it."));
		FPlatformProcess::TerminateProc(Process, true);
		Reap();
	}
}

void FAcNativeDecalSidecar::Release(double Now)
{
	if (Process.IsValid() && !StopDeadline)
	{
		StopDeadline = Now + SidecarGraceSeconds;
	}
}

void FAcNativeDecalSidecar::Stop(double Now)
{
#if PLATFORM_WINDOWS
	if (StopEvent)
	{
		SetEvent(StopEvent);
	}
#endif
	Release(Now);
}

void FAcNativeDecalSidecar::DrainOutput()
{
	if (!ReadPipe)
	{
		return;
	}
	PartialLine += FPlatformProcess::ReadPipe(ReadPipe);
	int32 Break = INDEX_NONE;
	while (PartialLine.FindChar(TEXT('\n'), Break))
	{
		LogLine(PartialLine.Left(Break));
		PartialLine.RightChopInline(Break + 1);
	}
}

void FAcNativeDecalSidecar::LogLine(const FString& Line)
{
	FString Trimmed = Line;
	Trimmed.TrimEndInline();
	if (Trimmed.IsEmpty())
	{
		return;
	}
	UE_LOG(LogAcDecalHost, Log, TEXT("%s"), *Trimmed);
	// A feedback report names what failed to load (UMattekarFeedbackSubsystem's decal_failed tag).
	FString Name;
	if (ParseFailedComponent(Trimmed, Name))
	{
		FailedComponents.AddUnique(MoveTemp(Name));
	}
}

bool FAcNativeDecalSidecar::ParseFailedComponent(const FString& Line, FString& OutName)
{
	static const FString Failed(TEXT("}: failed to start ("));
	FString Rest;
	if (Line.StartsWith(TEXT("plugin "), ESearchCase::CaseSensitive))
	{
		Rest = Line.Mid(7);
	}
	else if (Line.StartsWith(TEXT("service "), ESearchCase::CaseSensitive))
	{
		Rest = Line.Mid(8);
	}
	else
	{
		return false;
	}
	const int32 End = Rest.Find(Failed, ESearchCase::CaseSensitive);
	if (End == INDEX_NONE)
	{
		return false;
	}
	// The clsid's opening brace before the failure: a name may itself hold braces.
	const int32 Brace = Rest.Find(TEXT(" {"), ESearchCase::CaseSensitive, ESearchDir::FromEnd, End);
	if (Brace <= 0)
	{
		return false;
	}
	OutName = Rest.Left(Brace).TrimStartAndEnd();
	return !OutName.IsEmpty();
}

void FAcNativeDecalSidecar::Reap()
{
	if (!Process.IsValid())
	{
		ClosePipes();
		return;
	}
	DrainOutput();
	if (!PartialLine.IsEmpty())
	{
		LogLine(PartialLine);
		PartialLine.Reset();
	}
	int32 ReturnCode = 0;
	if (!FPlatformProcess::IsProcRunning(Process) && FPlatformProcess::GetProcReturnCode(Process, &ReturnCode))
	{
		UE_LOG(LogAcDecalHost, Log, TEXT("The Decal plugin host exited with code %d."), ReturnCode);
	}
	FPlatformProcess::CloseProc(Process);
	Process.Reset();
	StopDeadline.Reset();
	ClosePipes();
}

void FAcNativeDecalSidecar::ClosePipes()
{
#if PLATFORM_WINDOWS
	if (StopEvent)
	{
		CloseHandle(StopEvent);
		StopEvent = nullptr;
	}
#endif
	if (ReadPipe || WritePipe)
	{
		FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	}
	ReadPipe = nullptr;
	WritePipe = nullptr;
}
