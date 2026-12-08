#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Optional.h"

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
	void Tick(double Now);
	/** The session is closing its endpoint: the host should exit on its own before Now plus the grace period. */
	void Release(double Now);
	/** Ask a running host to unload its plugins without closing the native session. */
	void Stop(double Now);
	bool IsRunning() const { return Process.IsValid(); }
	bool IsStopping() const { return StopDeadline.IsSet(); }
	/** The Decal plugins and services this host (and any before it this login) reported failing to start, by name. */
	const TArray<FString>& GetFailedComponents() const { return FailedComponents; }

	/**
	 * The name in one of the host's "<plugin|service> <name> {clsid}: failed to start (0x...)" lines
	 * (tools/decal_plugin_host PluginLifecycle.cs AnnounceFailure); false for any other line.
	 */
	static bool ParseFailedComponent(const FString& Line, FString& OutName);

private:
	friend struct FAcNativeDecalChoiceTestAccess;
	void DrainOutput();
	void LogLine(const FString& Line);
	void Reap();
	void ClosePipes();

	FProcHandle Process;
	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	void* StopEvent = nullptr;
	FString PartialLine;
	TOptional<double> StopDeadline;
	TArray<FString> FailedComponents;
};
