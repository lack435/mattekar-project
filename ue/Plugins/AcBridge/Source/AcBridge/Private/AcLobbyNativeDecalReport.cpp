#include "AcLobbyDomain.h"

#include "AcNativeDecalSidecar.h"

// What a feedback report says about Decal (UMattekarFeedbackSubsystem's decal and decal_failed tags).

FString UAcLobbyDomain::GetDecalReportState() const
{
	bool bManual = false;
	const FAcNativeDecalSidecar* Host = GetNativeDecalHost(bManual);
	if (bManual)
	{
		return TEXT("manual");
	}
	if (!State.bLoadDecal)
	{
		return TEXT("off");
	}
	if (!bDecalInstalled)
	{
		return TEXT("not_installed");
	}
	if (IsDecalHostMissing())
	{
		return TEXT("host_missing");
	}
	if (!Host)
	{
		return TEXT("on");
	}
	// An earlier login's host still exiting is not this login's (FAcNativeDecalSidecar::BeginLogin).
	if (Host->HasStarted() && Host->IsRunning() && !Host->IsStopping())
	{
		return TEXT("running");
	}
	// #7498: a host this login never started (it could not start, or the login never reached the character list) is
	// not one that ran and stopped; decal_exit and decal-host.txt then say how it ended.
	return Host->HasStarted() ? TEXT("not_running") : TEXT("not_started");
}

TArray<FString> UAcLobbyDomain::GetDecalFailedComponents() const
{
	bool bManual = false;
	const FAcNativeDecalSidecar* Host = GetNativeDecalHost(bManual);
	return Host ? Host->GetFailedComponents() : TArray<FString>();
}

FString UAcLobbyDomain::GetDecalExitReport() const
{
	bool bManual = false;
	const FAcNativeDecalSidecar* Host = GetNativeDecalHost(bManual);
	return Host && !bManual ? Host->GetExitReport() : FString();
}

TArray<FString> UAcLobbyDomain::GetDecalReportLines() const
{
	bool bManual = false;
	const FAcNativeDecalSidecar* Host = GetNativeDecalHost(bManual);
	return Host ? Host->GetReportLines() : TArray<FString>();
}
