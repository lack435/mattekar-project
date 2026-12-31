#include "AcBridgeEditorLog.h"
#include "AcRuntimeSkeletalCacheProofCommandlet.h"

#include "AcRuntimeSkeletalCacheDomain.h"

#include "HAL/PlatformProcess.h"
#include "Misc/Parse.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	bool PumpUntil(
		UAcRuntimeSkeletalCacheDomain& Cache,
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
		OutError = FString::Printf(TEXT("skeletal cache proof timed out: %s"), *Cache.GetLastError());
		return false;
	}
}

int32 UAcRuntimeSkeletalCacheProofCommandlet::Main(const FString& Params)
{
	FString ArchivePath;
	FString SetupText;
	FString MotionText;
	if (!FParse::Value(*Params, TEXT("Archive="), ArchivePath) ||
		!FParse::Value(*Params, TEXT("SetupId="), SetupText))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=Archive-and-SetupId-required"));
		return 1;
	}
	FParse::Value(*Params, TEXT("MotionKey="), MotionText);
	SetupText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	MotionText.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	const uint32 SetupId = static_cast<uint32>(FCString::Strtoui64(*SetupText, nullptr, 16));
	const uint32 MotionKey = MotionText.IsEmpty()
		? 0 : static_cast<uint32>(FCString::Strtoui64(*MotionText, nullptr, 16));
	constexpr uint64 InitialBudget = 64ull * 1024ull * 1024ull;
	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> Cache(
		NewObject<UAcRuntimeSkeletalCacheDomain>(GetTransientPackage()));
	TStrongObjectPtr<UAcRuntimeSkeletalCacheDomain> AdmissionProbe(
		NewObject<UAcRuntimeSkeletalCacheDomain>(GetTransientPackage()));
	if (!Cache.IsValid() || !AdmissionProbe.IsValid())
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=cache-allocation"));
		return 1;
	}
	AdmissionProbe->BudgetBytes = 100;
	FAcRuntimeSkeletalResident Evictable;
	Evictable.ChargeBytes = 40;
	Evictable.LastUse = 1;
	FAcRuntimeSkeletalResident Pinned;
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
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=transactional-admission"));
		return 1;
	}
	AdmissionProbe->RecordFailure(3, TEXT("pinned capacity"), false, true);
	if (!AdmissionProbe->FailedRequests.Contains(3) ||
		!AdmissionProbe->IsFailureCurrent(AdmissionProbe->FailedRequests.FindChecked(3)))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=pin-failure-record"));
		return 1;
	}
	++AdmissionProbe->BudgetGeneration;
	if (AdmissionProbe->IsFailureCurrent(AdmissionProbe->FailedRequests.FindChecked(3)))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=pin-failure-budget-retry"));
		return 1;
	}
	FString Error;
	if (!Cache->ConfigureArchive(ArchivePath, InitialBudget, Error) ||
		!Cache->RequestBoundSkeletalMesh(SetupId, MotionKey) ||
		!Cache->RequestBoundSkeletalMesh(SetupId, MotionKey) ||
		!PumpUntil(*Cache, [](const FAcRuntimeContentCacheStats& Stats)
		{
			return Stats.ResidentCount == 1 || Stats.Rejections != 0 ||
				Stats.LoadFailures != 0 || Stats.RequestErrors != 0;
		}, Error))
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL load=%s"),
			Error.IsEmpty() ? *Cache->GetLastError() : *Error);
		return 1;
	}
	FAcRuntimeContentCacheStats Initial = Cache->GetStats();
	if (Initial.ResidentCount != 1 || Initial.ResidentBytes == 0 ||
		Initial.ResidentBytes > Initial.BudgetBytes || Initial.Misses != 1 ||
		Initial.Hits != 0 || Initial.CoalescedRequests != 1)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=initial-stats resident=%d bytes=%llu ")
			TEXT("budget=%llu misses=%llu hits=%llu coalesced=%llu error=%s"),
			Initial.ResidentCount, Initial.ResidentBytes, Initial.BudgetBytes,
			Initial.Misses, Initial.Hits, Initial.CoalescedRequests, *Cache->GetLastError());
		return 1;
	}
	CollectGarbage(RF_NoFlags, true);
	if (Cache->FindBoundSkeletalMesh(SetupId, MotionKey) == nullptr ||
		Cache->FindBoundSkeletalSequence(SetupId, MotionKey) == nullptr ||
		Cache->AcquireBoundSkeletalMesh(SetupId, MotionKey) == nullptr)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=gc-pin"));
		return 1;
	}
	FString ReconfigureError;
	if (Cache->ConfigureArchive(ArchivePath, InitialBudget, ReconfigureError) ||
		Cache->SetBudgetBytes(Initial.ResidentBytes - 1) ||
		Cache->FindBoundSkeletalMesh(SetupId, MotionKey) == nullptr ||
		!Cache->ReleaseBoundSkeletalMesh(SetupId, MotionKey) ||
		Cache->ConfigureArchive(ArchivePath + TEXT(".missing"), InitialBudget,
			ReconfigureError) ||
		Cache->FindBoundSkeletalMesh(SetupId, MotionKey) == nullptr ||
		!Cache->SetBudgetBytes(1) ||
		Cache->FindBoundSkeletalMesh(SetupId, MotionKey) != nullptr)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=reconfigure-pin-eviction error=%s"),
			*ReconfigureError);
		return 1;
	}
	const uint64 RejectionsBefore = Cache->GetStats().Rejections;
	if (!Cache->RequestBoundSkeletalMesh(SetupId, MotionKey) ||
		!PumpUntil(*Cache, [RejectionsBefore](const FAcRuntimeContentCacheStats& Stats)
		{
			return Stats.Rejections > RejectionsBefore;
		}, Error) ||
		Cache->GetStats().ResidentCount != 0 ||
		!Cache->SetBudgetBytes(InitialBudget) ||
		!Cache->RequestBoundSkeletalMesh(SetupId, MotionKey) ||
		!PumpUntil(*Cache, [](const FAcRuntimeContentCacheStats& Stats)
		{
			return Stats.CommitCount >= 2 || Stats.LoadFailures != 0 ||
				Stats.RequestErrors != 0;
		}, Error) || Cache->GetStats().CommitCount < 2)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=oversize-reload error=%s"),
			Error.IsEmpty() ? *Cache->GetLastError() : *Error);
		return 1;
	}
	const uint64 LoadFailuresBefore = Cache->GetStats().LoadFailures;
	const uint64 EvictionsBeforeFailure = Cache->GetStats().Evictions;
	constexpr uint32 MissingSetupId = 0x02FFFFE0;
	if (!Cache->RequestBoundSkeletalMesh(MissingSetupId, 0) ||
		!PumpUntil(*Cache, [LoadFailuresBefore](const FAcRuntimeContentCacheStats& Stats)
		{
			return Stats.LoadFailures > LoadFailuresBefore;
		}, Error))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=negative-cache-load error=%s"),
			Error.IsEmpty() ? *Cache->GetLastError() : *Error);
		return 1;
	}
	FString FailedRequestError;
	const uint64 MissesAfterFailure = Cache->GetStats().Misses;
	if (!Cache->GetRequestError(MissingSetupId, 0, FailedRequestError) ||
		FailedRequestError.IsEmpty() || Cache->RequestBoundSkeletalMesh(MissingSetupId, 0) ||
		Cache->GetStats().Misses != MissesAfterFailure ||
		Cache->GetStats().Evictions != EvictionsBeforeFailure ||
		Cache->FindBoundSkeletalMesh(SetupId, MotionKey) == nullptr)
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=negative-cache-policy error=%s"),
			*FailedRequestError);
		return 1;
	}
	if (!Cache->SetBudgetBytes(1) || !Cache->SetBudgetBytes(InitialBudget) ||
		!Cache->RequestBoundSkeletalMesh(0x02FFFFF0, 0) ||
		!Cache->RequestBoundSkeletalMesh(0x02FFFFF1, 0) ||
		!Cache->RequestBoundSkeletalMesh(0x02FFFFF2, 0))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST FAIL reason=cancel-setup"));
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
		TEXT("%s setup=0x%08X motion=0x%08X commits=%llu evictions=%llu ")
		TEXT("rejections=%llu failures=%llu cancellations=%llu max_commit_ms=%.3f ")
		TEXT("max_drain_ms=%.3f resident=%d ")
		TEXT("active=%d prepared=%d peak_resident_bytes=%llu peak_prepared_bytes=%llu ")
		TEXT("drained=%d drain_requests=%d cancel_drains=%llu"),
		bPassed ? TEXT("PASS") : TEXT("FAIL final-stats"), SetupId, MotionKey,
		Final.CommitCount, Final.Evictions, Final.Rejections, Final.LoadFailures,
		Final.Cancellations,
		Final.MaximumCommitMilliseconds, Final.MaximumDrainMilliseconds,
		Final.ResidentCount, Final.ActiveTasks,
		Final.PreparedCount, Final.MaximumResidentBytes, Final.MaximumPreparedBytes,
		Final.bLastDrainComplete ? 1 : 0, Final.LastDrainRequestCount,
		Final.CancelDrainCount);
	if (bPassed)
	{
		UE_LOG(LogAcBridgeEditor, Display, TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST %s"), *Result);
	}
	else
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("AC_RUNTIME_SKELETAL_CACHE_TEST %s"), *Result);
	}
	return bPassed ? 0 : 1;
}
