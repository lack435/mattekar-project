#include "AcNativeDecalSidecar.h"

#include "AcBridgeSubsystem.h"
#include "AcDecalOverlayReader.h"
#include "AcFeedback.h"
#include "AcNotificationsDomain.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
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
// Startup exit codes from Bootstrap.cpp and ManagedStartup.cs.
static constexpr int32 MissingManagedHostExitCode = 10;
static constexpr int32 DecalInstallationFailureExitCode = 11;
#if PLATFORM_WINDOWS
// The host's plugins run on the thread that writes, and wait while the pipe is full. The default 4 KB holds a burst
// of log lines to 4 KB a game frame (#9033).
static constexpr DWORD OutputPipeBytes = 256 * 1024;
#endif

bool FAcDecalHostRestartPolicy::Allow(double StartedAt, double Now)
{
	Restarts.RemoveAll([Now](double Time) { return Now - Time >= WindowSeconds; });
	if (Now - StartedAt < HealthySeconds || Restarts.Num() >= MaximumInWindow)
	{
		return false;
	}
	Restarts.Add(Now);
	return true;
}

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

#if WITH_EDITOR
FString FAcNativeDecalSidecar::FindNewerSource(const FString& Executable, TConstArrayView<FString> Directories)
{
	IFileManager& Files = IFileManager::Get();
	FDateTime NewestTime = Files.GetTimeStamp(*Executable);
	FString Newest;
	for (const FString& Directory : Directories)
	{
		Files.IterateDirectoryStatRecursively(*Directory, [&](const TCHAR* Path, const FFileStatData& Stat)
		{
			if (!Stat.bIsDirectory && Stat.ModificationTime > NewestTime
				&& FPaths::GetExtension(Path) != TEXT("md"))
			{
				NewestTime = Stat.ModificationTime;
				Newest = Path;
			}
			return true;
		});
	}
	return Newest;
}
#endif

FString FAcNativeDecalSidecar::GetCrashDumpDirectory()
{
	FString Directory = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("DecalHostDumps")));
	FPaths::MakePlatformFilename(Directory);
	return Directory;
}

FString FAcNativeDecalSidecar::FindRecentCrashDump(const FString& Directory, const FDateTime& NowUtc)
{
	TArray<FString> Names;
	IFileManager& Files = IFileManager::Get();
	Files.FindFiles(Names, *FPaths::Combine(Directory, TEXT("DecalHost-*.dmp")), true, false);
	FString Newest;
	FDateTime NewestTime = FDateTime::MinValue();
	for (const FString& Name : Names)
	{
		const FString Path = FPaths::Combine(Directory, Name);
		const FDateTime Written = Files.GetTimeStamp(*Path);
		if (Written != FDateTime::MinValue() && Written > NewestTime && Written <= NowUtc
			&& NowUtc - Written <= CrashDumpMaximumAge)
		{
			Newest = Path;
			NewestTime = Written;
		}
	}
	return Newest;
}

bool FAcNativeDecalSidecar::Start(const FString& Endpoint)
{
	if (Process.IsValid() || Endpoint.IsEmpty())
	{
		return false;
	}
	auto Refuse = [this](const TCHAR* Why)
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("%s"), Why);
		RecordReportLine(Why);
		ClosePipes();
		return false;
	};
	const FString Executable = FindExecutable();
	if (Executable.IsEmpty())
	{
		return Refuse(TEXT("This install has no Decal plugin host, so Decal plugins won't load."));
	}
#if WITH_EDITOR
	// What tools/decal_plugin_host/build.ps1 compiles or includes (DECAL_HOST in tools/ci_changes.py).
	const FString Newer = FindNewerSource(Executable, {FPaths::ProjectDir() / TEXT("../tools/decal_plugin_host"),
		FPaths::ProjectDir() / TEXT("../bridge/third_party/minhook"), FPaths::ProjectDir() / TEXT("../shared/include"),
		FPaths::ProjectDir() / TEXT("../re/offsets"),
		FPaths::ProjectDir() / TEXT("Plugins/AcBridge/Source/AcClientCore/Public"),
		FPaths::ProjectDir() / TEXT("Plugins/AcBridge/Source/AcClientCore/Private/AcCore")});
	if (!Newer.IsEmpty())
	{
		UE_LOG(LogAcDecalHost, Warning,
			TEXT("The Decal plugin host is older than its sources (%s): run tools/decal_plugin_host/build.ps1."),
			*FPaths::GetCleanFilename(Newer));
	}
#endif
#if PLATFORM_WINDOWS
	SECURITY_ATTRIBUTES Inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, true};
	if (!CreatePipe(&ReadPipe, &WritePipe, &Inherited, OutputPipeBytes) ||
		!SetHandleInformation(ReadPipe, HANDLE_FLAG_INHERIT, 0))
	{
		return Refuse(TEXT("Could not create the Decal plugin host's output pipe."));
	}
	const FString StopName = FString(AcDecal::StopPrefix) + Endpoint;
	StopEvent = CreateEventW(nullptr, true, false, *StopName);
	if (!StopEvent)
	{
		return Refuse(TEXT("Could not create the Decal plugin host's stop event."));
	}
	ResetEvent(StopEvent);
#endif
	// The sidecar starts at the roster, before the in-world compositor can write the size.
	// Give the host its backbuffer size before VVS starts allocating resources on that device.
	if (GEngine && GEngine->GameViewport)
	{
		FVector2D ViewportSize = FVector2D::ZeroVector;
		GEngine->GameViewport->GetViewportSize(ViewportSize);
		if (ViewportSize.X > 0 && ViewportSize.Y > 0)
		{
			FAcDecalOverlayReader::PrimeRequestedSize(Endpoint, static_cast<uint32>(ViewportSize.X),
				static_cast<uint32>(ViewportSize.Y));
		}
	}
	// #8961: the host inherits the game's environment; this names where it writes a crash dump.
	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_DECAL_DUMP_DIR"), *GetCrashDumpDirectory());
	const FString Arguments = FString::Printf(TEXT("--native-actions %s %s"), *Endpoint, SidecarUnbounded);
	uint32 ProcessId = 0;
	Process = FPlatformProcess::CreateProc(*Executable, *Arguments, false, true, true, &ProcessId, 0,
		*FPaths::GetPath(Executable), WritePipe);
	if (!Process.IsValid())
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("Could not start the Decal plugin host %s."), *Executable);
		// The report keeps only the fixed text: the path names the player's folders.
		RecordReportLine(TEXT("Could not start the Decal plugin host."));
		ClosePipes();
		return false;
	}
	StopDeadline.Reset();
	StartTime = FPlatformTime::Seconds();
	bUnexpectedExit = false;
	Exit = EExit::Running;
	ExitCode = 0;
	bAnnouncedInstallationFailure = false;
	bVersionMismatch = false;
	bAnnouncedVersionMismatch = false;
	const FString Started = FString::Printf(TEXT("Started the Decal plugin host (pid %u) for endpoint %s."), ProcessId, *Endpoint);
	UE_LOG(LogAcDecalHost, Log, TEXT("%s"), *Started);
	RecordReportLine(Started);
	return true;
}

void FAcNativeDecalSidecar::Tick(double Now, const UAcBridgeSubsystem* NoticeOwner)
{
	if (NoticeOwner && Exit == EExit::Exited && !bAnnouncedInstallationFailure &&
		(ExitCode == MissingManagedHostExitCode || ExitCode == DecalInstallationFailureExitCode))
	{
		if (UAcNotificationsDomain* Notifications = NoticeOwner->GetDomain<UAcNotificationsDomain>())
		{
			const FText Message = ExitCode == MissingManagedHostExitCode
				? NSLOCTEXT("MattekarLobby", "DecalHostNeedsRepair", "Mattekar's Decal plugin host is incomplete. Run Mattekar Setup again to repair it, then restart the game.")
				: NSLOCTEXT("MattekarLobby", "DecalInstallNeedsRepair", "Decal plugins couldn't load. Repair your Decal 2.9.7.5 or 2.9.8.3 installation, or install Decal 2.9.8.3 from decaldev.com, then restart the game.");
			Notifications->Post(Message, EAcNotificationSeverity::Warning, true);
			bAnnouncedInstallationFailure = true;
		}
	}
	if (NoticeOwner && bWineAddressConflict && !bAnnouncedWineAddressConflict)
	{
		if (UAcNotificationsDomain* Notifications = NoticeOwner->GetDomain<UAcNotificationsDomain>())
		{
			Notifications->Post(NSLOCTEXT("MattekarLobby", "DecalWineAddressConflict",
				"Decal isn't supported on this Wine setup yet."), EAcNotificationSeverity::Warning, true);
			bAnnouncedWineAddressConflict = true;
		}
	}
	if (NoticeOwner && bVersionMismatch && !bAnnouncedVersionMismatch)
	{
		if (UAcNotificationsDomain* Notifications = NoticeOwner->GetDomain<UAcNotificationsDomain>())
		{
#if WITH_EDITOR
			const FText Message = NSLOCTEXT("MattekarLobby", "DecalHostOutdatedEditor", "Decal plugins didn't load: this checkout's plugin host is outdated. Run tools/decal_plugin_host/build.ps1, then type /decal restart.");
#else
			const FText Message = NSLOCTEXT("MattekarLobby", "DecalHostOutdated", "Decal plugins didn't load: the plugin host is from another version of Mattekar. Run Mattekar Setup again, then restart the game.");
#endif
			Notifications->Post(Message, EAcNotificationSeverity::Warning, true);
			bAnnouncedVersionMismatch = true;
		}
	}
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
		static const TCHAR* const Stopping = TEXT("The Decal plugin host did not exit with the session; stopping it.");
		UE_LOG(LogAcDecalHost, Warning, TEXT("%s"), Stopping);
		RecordReportLine(Stopping);
		const bool bThisLogin = !bEarlierLoginHost;
		FPlatformProcess::TerminateProc(Process, true);
		Reap();
		if (bThisLogin)
		{
			Exit = EExit::Terminated;
		}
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
	ConsumeOutput(FPlatformProcess::ReadPipe(ReadPipe), FPlatformTime::Seconds());
}

void FAcNativeDecalSidecar::ConsumeOutput(FStringView Output, double Now)
{
	if (Now - LineWindowStart >= 1.0)
	{
		ReportLeftOutLines();
		LineWindowStart = Now;
		LinesInWindow = 0;
	}
	while (!Output.IsEmpty())
	{
		int32 Break = INDEX_NONE;
		const bool bWholeLine = Output.FindChar(TEXT('\n'), Break);
		const FStringView Piece = bWholeLine ? Output.Left(Break) : Output;
		PartialLine += Piece.Left(MaximumLineCharacters - PartialLine.Len());
		if (!bWholeLine)
		{
			return;
		}
		Output.RightChopInline(Break + 1);
		// A few places are kept for the host's own crash line, which says why the host ended.
		const int32 Reserve = PartialLine.StartsWith(TEXT("Decal plugin host "), ESearchCase::CaseSensitive)
			? ReservedLinesPerSecond : 0;
		if (LinesInWindow < MaximumLinesPerSecond + Reserve)
		{
			++LinesInWindow;
			LogLine(PartialLine);
		}
		else
		{
			++LinesLeftOut;
			NoteHostState(PartialLine.TrimEnd());
		}
		PartialLine.Reset();
	}
}

void FAcNativeDecalSidecar::ReportLeftOutLines()
{
	if (LinesLeftOut > 0)
	{
		UE_LOG(LogAcDecalHost, Warning, TEXT("Left out %d Decal plugin host lines: it wrote more than %d in a second."),
			LinesLeftOut, MaximumLinesPerSecond);
		LinesLeftOut = 0;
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
	RecordReportLine(Trimmed);
	NoteHostState(Trimmed);
}

void FAcNativeDecalSidecar::NoteHostState(const FString& Line)
{
	// A feedback report names what failed to load (UMattekarFeedbackSubsystem's decal_failed tag).
	FString Name;
	if (!bEarlierLoginHost && ParseFailedComponent(Line, Name))
	{
		FailedComponents.AddUnique(MoveTemp(Name));
	}
	if (!bEarlierLoginHost && Line == TEXT("Decal sidecar startup blocked by Wine address layout"))
	{
		bWineAddressConflict = true;
	}
	// The host's own words (Program.cs OpenLiveRing), which hosts from before #10095 write too. A session that closed
	// while its host was starting has no ring either, and that is no mismatch.
	if (!bEarlierLoginHost && !StopDeadline
		&& Line.Contains(TEXT("No message ring matched the live writer and session"), ESearchCase::CaseSensitive))
	{
		bVersionMismatch = true;
	}
}

void FAcNativeDecalSidecar::RecordReportLine(const FString& Text)
{
	// An earlier login's host, still exiting, is no part of this login's report (BeginLogin).
	if (bEarlierLoginHost)
	{
		return;
	}
	// Stamped as the game log is (UTC), so the lines read against mattekar-log.txt.
	const FString Line = FDateTime::UtcNow().ToString(TEXT("[%Y.%m.%d-%H.%M.%S:%s]")) + TEXT("LogAcDecalHost: ") + Text;
	FString Summary;
	if (!AcFeedback::FRedactor::SummarizeDecalHostLine(Line, Summary))
	{
		return;
	}
	if (ReportHead.Num() < ReportHeadLines)
	{
		ReportHead.Add(MoveTemp(Summary));
		return;
	}
	if (ReportTail.Num() >= ReportTailLines)
	{
		ReportTail.RemoveAt(0);
		++ReportLinesOmitted;
	}
	ReportTail.Add(MoveTemp(Summary));
}

void FAcNativeDecalSidecar::BeginLogin()
{
	FailedComponents.Reset();
	ReportHead.Reset();
	ReportTail.Reset();
	ReportLinesOmitted = 0;
	Exit = EExit::NeverStarted;
	ExitCode = 0;
	bUnexpectedExit = false;
	bWineAddressConflict = false;
	bAnnouncedWineAddressConflict = false;
	bVersionMismatch = false;
	bAnnouncedVersionMismatch = false;
	// A host still exiting from the earlier login is reaped as before, but reports nothing into this one.
	bEarlierLoginHost = Process.IsValid();
}

TArray<FString> FAcNativeDecalSidecar::GetReportLines() const
{
	TArray<FString> Lines = ReportHead;
	if (ReportLinesOmitted > 0)
	{
		Lines.Add(FString::Printf(TEXT("... %d Decal plugin host lines left out ..."), ReportLinesOmitted));
	}
	Lines.Append(ReportTail);
	return Lines;
}

FString FAcNativeDecalSidecar::GetExitReport() const
{
	switch (Exit)
	{
	case EExit::NeverStarted:
		return FString();
	case EExit::Running:
		return IsStopping() ? TEXT("stopping") : TEXT("running");
	case EExit::Terminated:
		return TEXT("stopped");
	case EExit::Exited:
		return FString::Printf(TEXT("0x%08X"), static_cast<uint32>(ExitCode));
	case EExit::Unknown:
	default:
		return TEXT("unknown");
	}
}

bool FAcNativeDecalSidecar::ParseFailedComponent(const FString& Line, FString& OutName)
{
	// A plugin or service that failed to start, or a network filter that failed on a message (#7500: the host skips it
	// and runs on, but the filter is not working).
	static const FString FailedToStart(TEXT("}: failed to start ("));
	static const FString FailedOnMessage(TEXT("}: failed on a message ("));
	FString Rest;
	const FString* Failed = &FailedToStart;
	if (Line.StartsWith(TEXT("plugin "), ESearchCase::CaseSensitive))
	{
		Rest = Line.Mid(7);
	}
	else if (Line.StartsWith(TEXT("service "), ESearchCase::CaseSensitive))
	{
		Rest = Line.Mid(8);
	}
	else if (Line.StartsWith(TEXT("filter "), ESearchCase::CaseSensitive))
	{
		Rest = Line.Mid(7);
		Failed = &FailedOnMessage;
	}
	else
	{
		return false;
	}
	const int32 End = Rest.Find(*Failed, ESearchCase::CaseSensitive);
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
	ReportLeftOutLines();
	int32 ReturnCode = 0;
	const bool bExitCode = !FPlatformProcess::IsProcRunning(Process) && FPlatformProcess::GetProcReturnCode(Process, &ReturnCode);
	if (bExitCode)
	{
		const FString Exited = FString::Printf(TEXT("The Decal plugin host exited with code %d."), ReturnCode);
		UE_LOG(LogAcDecalHost, Log, TEXT("%s"), *Exited);
		RecordReportLine(Exited);
	}
	if (!bEarlierLoginHost)
	{
		Exit = bExitCode ? EExit::Exited : EExit::Unknown;
		ExitCode = ReturnCode;
		// The installation failures, the Wine conflict and a version mismatch have notices of their own (Tick), and no
		// restart helps them.
		bUnexpectedExit = bExitCode && ReturnCode != 0 && !StopDeadline && !bWineAddressConflict && !bVersionMismatch
			&& ReturnCode != MissingManagedHostExitCode && ReturnCode != DecalInstallationFailureExitCode;
	}
	bEarlierLoginHost = false;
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
