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
	return Host->IsRunning() && !Host->IsStopping() ? TEXT("running") : TEXT("not_running");
}

TArray<FString> UAcLobbyDomain::GetDecalFailedComponents() const
{
	bool bManual = false;
	const FAcNativeDecalSidecar* Host = GetNativeDecalHost(bManual);
	return Host ? Host->GetFailedComponents() : TArray<FString>();
}
