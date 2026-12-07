#include "AcAutomationWorldReclaim.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeLog.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/WeakObjectPtr.h"

// Each test scene can reserve gigabytes of virtual RHI space (the 2 GiB buffer in #4466), so a
// handful of pending scenes stays well inside the 256 GB budget while keeping purges rare.
static constexpr int32 PendingSceneWorldsBeforePurge = 8;

static FDelegateHandle TestEndHandle;
static FDelegateHandle PostGarbageCollectHandle;
static TArray<FWeakObjectPtr> PurgedWorlds;
static bool bPurgeRequested = false;
static bool bCollectedSincePurgeRequest = false;

static void CollectDestroyedSceneWorlds(TArray<UWorld*>& OutWorlds)
{
	// UWorld::DestroyWorld cleans the world up and unroots it but does not mark it garbage, so
	// "destroyed" is a world that still owns a scene after cleanup cleared its initialized flag.
	ForEachObjectOfClass(UWorld::StaticClass(), [&OutWorlds](UObject* Object)
	{
		UWorld* World = static_cast<UWorld*>(Object);
		if (World->Scene && !World->IsInitialized() && !World->IsRooted())
		{
			OutWorlds.Add(World);
		}
	});
}

static void ReportSurvivors()
{
	for (const FWeakObjectPtr& Weak : PurgedWorlds)
	{
		// A collected world no longer resolves; one that does was still referenced.
		if (const UWorld* World = Cast<UWorld>(Weak.Get(true)))
		{
			if (World->Scene)
			{
				UE_LOG(LogAcBridge, Warning, TEXT("[test-world-reclaim] %s was destroyed but survived a "
					"full purge with its render scene; something still references it"), *World->GetPathName());
			}
		}
	}
	PurgedWorlds.Reset();
}

static void OnTestEnd(FAutomationTestBase* Test)
{
	if (!GEngine)
	{
		return;
	}
	if (bPurgeRequested)
	{
		if (!bCollectedSincePurgeRequest)
		{
			return;
		}
		ReportSurvivors();
		bPurgeRequested = false;
	}
	TArray<UWorld*> Pending;
	CollectDestroyedSceneWorlds(Pending);
	if (Pending.Num() < PendingSceneWorldsBeforePurge)
	{
		return;
	}
	UE_LOG(LogAcBridge, Log, TEXT("[test-world-reclaim] %d destroyed test worlds still hold a render scene "
		"after %s; requesting a full purge"), Pending.Num(), Test ? *Test->GetTestFullName() : TEXT("a test"));
	for (UWorld* World : Pending)
	{
		PurgedWorlds.Emplace(World);
	}
	bPurgeRequested = true;
	bCollectedSincePurgeRequest = false;
	// Collect on the next engine tick, between tests, rather than inside the framework's
	// test-end broadcast: a test's caller may still hold raw object pointers on this stack.
	GEngine->ForceGarbageCollection(true);
}

static void OnPostGarbageCollect()
{
	if (bPurgeRequested)
	{
		bCollectedSincePurgeRequest = true;
	}
}

void AcAutomationWorldReclaim::Startup()
{
	TestEndHandle = FAutomationTestFramework::Get().OnTestEndEvent.AddStatic(&OnTestEnd);
	PostGarbageCollectHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddStatic(&OnPostGarbageCollect);
}

void AcAutomationWorldReclaim::Shutdown()
{
	FAutomationTestFramework::Get().OnTestEndEvent.Remove(TestEndHandle);
	FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostGarbageCollectHandle);
	TestEndHandle.Reset();
	PostGarbageCollectHandle.Reset();
	PurgedWorlds.Reset();
	bPurgeRequested = false;
	bCollectedSincePurgeRequest = false;
}

#else

void AcAutomationWorldReclaim::Startup()
{
}

void AcAutomationWorldReclaim::Shutdown()
{
}

#endif
