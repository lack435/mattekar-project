#include "AcBridgeEditorLog.h"
#include "AcRuntimeContentCacheProofCommandlet.h"

#include "AcRuntimeContentCacheDomain.h"

#include "HAL/PlatformProcess.h"
#include "Misc/Parse.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	bool PumpUntil(
		UAcRuntimeContentCacheDomain& Cache,
		TFunctionRef<bool(const FAcRuntimeContentCacheStats&)> Predicate,
		FString& OutError)
	{
		const double Deadline = FPlatformTime::Seconds() + 30.0;
		while (FPlatformTime::Seconds() < Deadline)
		{
			Cache.Pump();
			const FAcRuntimeContentCacheStats Stats = Cache.GetStats();
			if (Predicate(Stats))
			{
				return true;
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
		OutError = FString::Printf(TEXT("cache proof timed out: %s"), *Cache.GetLastError());
		return false;
	}
}

int32 UAcRuntimeContentCacheProofCommandlet::Main(const FString& Params)
{
	FString ArchivePath;
	FString SourceText;
	FString VariantText;
	if (!FParse::Value(*Params, TEXT("Archive="), ArchivePath) ||
		!FParse::Value(*Params, TEXT("SourceId="), SourceText))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=Archive-and-SourceId-required"));
		return 1;
	}
	FParse::Value(*Params, TEXT("Variant="), VariantText);
	SourceText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	VariantText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	const uint32 SourceId = static_cast<uint32>(FCString::Strtoui64(*SourceText, nullptr, 16));
	const uint32 Variant = VariantText.IsEmpty()
		? 0 : static_cast<uint32>(FCString::Strtoui64(*VariantText, nullptr, 16));
	constexpr uint64 InitialBudget = 64ull * 1024ull * 1024ull;
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache(
		NewObject<UAcRuntimeContentCacheDomain>(GetTransientPackage()));
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> AdmissionProbe(
		NewObject<UAcRuntimeContentCacheDomain>(GetTransientPackage()));
	if (!Cache.IsValid() || !AdmissionProbe.IsValid())
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=cache-allocation"));
		return 1;
	}
	AdmissionProbe->BudgetBytes = 100;
	FAcRuntimeContentResidentMesh Evictable;
	Evictable.ChargeBytes = 40;
	Evictable.LastUse = 1;
	FAcRuntimeContentResidentMesh Pinned;
	Pinned.ChargeBytes = 40;
	Pinned.LastUse = 2;
	Pinned.PinCount = 1;
	AdmissionProbe->Resident.Add(1, MoveTemp(Evictable));
	AdmissionProbe->Resident.Add(2, MoveTemp(Pinned));
	AdmissionProbe->ResidentBytes = 80;
	if (AdmissionProbe->MakeRoom(70) || AdmissionProbe->Resident.Num() != 2 ||
		AdmissionProbe->ResidentBytes != 80 || AdmissionProbe->Evictions != 0)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=transactional-admission"));
		return 1;
	}
	AdmissionProbe->RecordFailure(3, TEXT("pinned capacity"), false, true);
	if (!AdmissionProbe->FailedRequests.Contains(3) ||
		!AdmissionProbe->IsFailureCurrent(AdmissionProbe->FailedRequests.FindChecked(3)))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=pin-failure-record"));
		return 1;
	}
	++AdmissionProbe->BudgetGeneration;
	if (AdmissionProbe->IsFailureCurrent(AdmissionProbe->FailedRequests.FindChecked(3)))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=pin-failure-budget-retry"));
		return 1;
	}
	FString Error;
	if (!Cache->ConfigureArchive(ArchivePath, InitialBudget, Error) ||
		!Cache->RequestBoundStaticMesh(SourceId, Variant) ||
		!Cache->RequestBoundStaticMesh(SourceId, Variant) ||
		!PumpUntil(*Cache, [](const FAcRuntimeContentCacheStats& Stats)
		{
			return Stats.ResidentCount == 1 || Stats.Rejections != 0 ||
				Stats.LoadFailures != 0 || Stats.RequestErrors != 0;
		}, Error))
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL load=%s"),
			Error.IsEmpty() ? *Cache->GetLastError() : *Error);
		return 1;
	}
	FAcRuntimeContentCacheStats Initial = Cache->GetStats();
	if (Initial.ResidentCount != 1 || Initial.ResidentBytes == 0 ||
		Initial.ResidentBytes > Initial.BudgetBytes || Initial.Misses != 1 ||
		Initial.Hits != 0 || Initial.CoalescedRequests != 1)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=initial-stats resident=%d bytes=%llu ")
			TEXT("budget=%llu misses=%llu hits=%llu coalesced=%llu error=%s"),
			Initial.ResidentCount, Initial.ResidentBytes, Initial.BudgetBytes,
			Initial.Misses, Initial.Hits, Initial.CoalescedRequests, *Cache->GetLastError());
		return 1;
	}
	CollectGarbage(RF_NoFlags, true);
	if (Cache->FindBoundStaticMesh(SourceId, Variant) == nullptr ||
		Cache->AcquireBoundStaticMesh(SourceId, Variant) == nullptr)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=gc-pin"));
		return 1;
	}
	FString ReconfigureError;
	if (Cache->ConfigureArchive(ArchivePath, InitialBudget, ReconfigureError) ||
		Cache->SetBudgetBytes(Initial.ResidentBytes - 1) ||
		Cache->FindBoundStaticMesh(SourceId, Variant) == nullptr ||
		!Cache->ReleaseBoundStaticMesh(SourceId, Variant) ||
		Cache->ConfigureArchive(ArchivePath + TEXT(".missing"), InitialBudget,
			ReconfigureError) ||
		Cache->FindBoundStaticMesh(SourceId, Variant) == nullptr ||
		!Cache->SetBudgetBytes(1) ||
		Cache->FindBoundStaticMesh(SourceId, Variant) != nullptr)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=reconfigure-pin-eviction error=%s"),
			*ReconfigureError);
		return 1;
	}
	const uint64 RejectionsBefore = Cache->GetStats().Rejections;
	if (!Cache->RequestBoundStaticMesh(SourceId, Variant) ||
		!PumpUntil(*Cache, [RejectionsBefore](const FAcRuntimeContentCacheStats& Stats)
		{
			return Stats.Rejections > RejectionsBefore;
		}, Error) ||
		Cache->GetStats().ResidentCount != 0 ||
		!Cache->SetBudgetBytes(InitialBudget) ||
		!Cache->RequestBoundStaticMesh(SourceId, Variant) ||
		!PumpUntil(*Cache, [](const FAcRuntimeContentCacheStats& Stats)
		{
			return Stats.CommitCount >= 2 || Stats.LoadFailures != 0 ||
				Stats.RequestErrors != 0;
		}, Error) || Cache->GetStats().CommitCount < 2)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=oversize-reload error=%s"),
			Error.IsEmpty() ? *Cache->GetLastError() : *Error);
		return 1;
	}
	const uint64 LoadFailuresBefore = Cache->GetStats().LoadFailures;
	const uint64 EvictionsBeforeFailure = Cache->GetStats().Evictions;
	constexpr uint32 MissingSourceId = 0x01FFFFE0;
	if (!Cache->RequestBoundStaticMesh(MissingSourceId, 0) ||
		!PumpUntil(*Cache, [LoadFailuresBefore](const FAcRuntimeContentCacheStats& Stats)
		{
			return Stats.LoadFailures > LoadFailuresBefore;
		}, Error))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=negative-cache-load error=%s"),
			Error.IsEmpty() ? *Cache->GetLastError() : *Error);
		return 1;
	}
	FString FailedRequestError;
	const uint64 MissesAfterFailure = Cache->GetStats().Misses;
	if (!Cache->GetRequestError(MissingSourceId, 0, FailedRequestError) ||
		FailedRequestError.IsEmpty() || Cache->RequestBoundStaticMesh(MissingSourceId, 0) ||
		Cache->GetStats().Misses != MissesAfterFailure ||
		Cache->GetStats().Evictions != EvictionsBeforeFailure ||
		Cache->FindBoundStaticMesh(SourceId, Variant) == nullptr)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=negative-cache-policy error=%s"),
			*FailedRequestError);
		return 1;
	}
	if (!Cache->SetBudgetBytes(1) || !Cache->SetBudgetBytes(InitialBudget) ||
		!Cache->RequestBoundStaticMesh(0x01FFFFF0, 0) ||
		!Cache->RequestBoundStaticMesh(0x01FFFFF1, 0) ||
		!Cache->RequestBoundStaticMesh(0x01FFFFF2, 0))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_CONTENT_CACHE_TEST FAIL reason=cancel-setup"));
		return 1;
	}
	Cache->Pump();
	const FAcRuntimeContentCacheStats BeforeShutdown = Cache->GetStats();
	Cache->Deinitialize();
	const FAcRuntimeContentCacheStats Final = Cache->GetStats();
	const bool bHadOutstandingShutdownWork = BeforeShutdown.QueuedCount > 0 ||
		BeforeShutdown.ActiveTasks > 0 || BeforeShutdown.PreparedCount > 0;
	const bool bPassed = bHadOutstandingShutdownWork && Final.bLastDrainComplete &&
		Final.LastDrainRequestCount >= 1 &&
		Final.Cancellations >= BeforeShutdown.Cancellations + Final.LastDrainRequestCount &&
		Final.Evictions >= 2 && Final.Rejections > RejectionsBefore &&
		Final.CommitCount >= 2;
	const FString Result = FString::Printf(
		TEXT("%s source=0x%08X variant=0x%08X commits=%llu evictions=%llu ")
		TEXT("rejections=%llu failures=%llu cancellations=%llu max_commit_ms=%.3f ")
		TEXT("max_drain_ms=%.3f resident=%d ")
		TEXT("active=%d prepared=%d peak_resident_bytes=%llu peak_prepared_bytes=%llu ")
		TEXT("drained=%d drain_requests=%d cancel_drains=%llu"),
		bPassed ? TEXT("PASS") : TEXT("FAIL final-stats"), SourceId, Variant,
		Final.CommitCount, Final.Evictions, Final.Rejections, Final.LoadFailures,
		Final.Cancellations,
		Final.MaximumCommitMilliseconds, Final.MaximumDrainMilliseconds,
		Final.ResidentCount, Final.ActiveTasks,
		Final.PreparedCount, Final.MaximumResidentBytes, Final.MaximumPreparedBytes,
		Final.bLastDrainComplete ? 1 : 0, Final.LastDrainRequestCount,
		Final.CancelDrainCount);
	if (bPassed)
	{
		UE_LOG(LogAcBridgeEditor, Display, TEXT("AC_RUNTIME_CONTENT_CACHE_TEST %s"), *Result);
	}
	else
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("AC_RUNTIME_CONTENT_CACHE_TEST %s"), *Result);
	}
	return bPassed ? 0 : 1;
}
