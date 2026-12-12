#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Optional.h"

class UAcBridgeSubsystem;

/**
 * The x86 Decal plugin host (tools/decal_plugin_host, MattekarPlugins.exe) for one native login whose player
 * chose Load Decal (#5875). It attaches to the session's local Decal endpoint and loads the player's enabled
 * Decal services, filters and plugins (re/wire/native-decal-actions.md). Its output goes to the log. It exits
 * by itself when the session closes the endpoint; Release gives it a grace period before it is stopped.
 */
class FAcNativeDecalSidecar final
{
public:
	FAcNativeDecalSidecar() = default;
	FAcNativeDecalSidecar(const FAcNativeDecalSidecar&) = delete;
	FAcNativeDecalSidecar& operator=(const FAcNativeDecalSidecar&) = delete;
	~FAcNativeDecalSidecar();

	/** The plugin host this install carries (DecalHost beside the game, out/decal_plugin_host in a checkout); empty when absent. */
	static FString FindExecutable();

	/** Start the host for Endpoint; false when it is already running or could not start. */
	bool Start(const FString& Endpoint);
	/** Forward its output, notice its exit, and stop it once a released host's grace period has passed. */
	void Tick(double Now, const UAcBridgeSubsystem* NoticeOwner = nullptr);
	/** The session is closing its endpoint: the host should exit on its own before Now plus the grace period. */
	void Release(double Now);
	/** Ask a running host to unload its plugins without closing the native session. */
	void Stop(double Now);
	bool IsRunning() const { return Process.IsValid(); }
	bool IsStopping() const { return StopDeadline.IsSet(); }
	bool HasWineAddressConflict() const { return bWineAddressConflict; }
	/** Whether a host was started this login (GetExitReport is then not empty). */
	bool HasStarted() const { return Exit != EExit::NeverStarted; }
	/**
	 * #7498: a new login: what a report carries (failed components, lines, how the host ended) starts over, so a
	 * report never names an earlier login's host. A previous host still in its grace period is reaped as before but
	 * adds nothing to this login's report, and this login has not started a host until it starts its own.
	 */
	void BeginLogin();
	/** The Decal plugins and services this host (and any before it this login) reported failing to start, by name. */
	const TArray<FString>& GetFailedComponents() const { return FailedComponents; }

	/**
	 * #7498: this host's lines (and any before it this login) as a feedback report carries them, oldest first: each
	 * rebuilt by AcFeedback::FRedactor::SummarizeDecalHostLine, so only what a report uses is kept. The first
	 * ReportHeadLines (the start, where a plugin fails) and the last ReportTailLines (where it ended) are kept, with
	 * a line saying how many between them were left out. Not redacted for names: the report does that.
	 */
	TArray<FString> GetReportLines() const;
	/**
	 * #7498: how the last host ended, for the report's decal_exit tag: "running", "stopping", "stopped" (the game
	 * ended it after its grace period), its exit code as 0x%08X, "unknown" when Windows gave none, or empty when no
	 * host was started this login.
	 */
	FString GetExitReport() const;

	/**
	 * The name in one of the host's "<plugin|service> <name> {clsid}: failed to start (0x...)" lines
	 * (tools/decal_plugin_host PluginLifecycle.cs AnnounceFailure); false for any other line.
	 */
	static bool ParseFailedComponent(const FString& Line, FString& OutName);

	static constexpr int32 ReportHeadLines = 150;
	static constexpr int32 ReportTailLines = 100;

private:
	friend struct FAcNativeDecalChoiceTestAccess;
	friend struct FAcNativeDecalReportTestAccess;
	void DrainOutput();
	void LogLine(const FString& Line);
	/** Keeps Text's summary for the report, when it has one (a game line about the host or one of the host's). */
	void RecordReportLine(const FString& Text);
	void Reap();
	void ClosePipes();

	/** How the last host ended (GetExitReport). */
	enum class EExit : uint8
	{
		NeverStarted,
		Running,
		Terminated,
		Exited,
		Unknown,
	};

	FProcHandle Process;
	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	void* StopEvent = nullptr;
	FString PartialLine;
	TOptional<double> StopDeadline;
	TArray<FString> FailedComponents;
	TArray<FString> ReportHead;
	/** The latest lines past the head, oldest first; at most ReportTailLines. */
	TArray<FString> ReportTail;
	int32 ReportLinesOmitted = 0;
	EExit Exit = EExit::NeverStarted;
	int32 ExitCode = 0;
	bool bAnnouncedInstallationFailure = false;
	bool bWineAddressConflict = false;
	bool bAnnouncedWineAddressConflict = false;
	/** The running process is an earlier login's host, still exiting: it reports nothing into this login's report. */
	bool bEarlierLoginHost = false;
};
