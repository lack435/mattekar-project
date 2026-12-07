#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcObjectMirror.h"
#include "AcPresentationFrameDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/OutputDevice.h"

static void ReportRuntimeSkeletalObject(UAcBridgeSubsystem& Bridge, uint32 ObjectId, FOutputDevice& Output)
{
	const UAcCharacterPresentationDomain* Characters = Bridge.GetDomain<UAcCharacterPresentationDomain>();
	const UAcObjectMirror* Mirror = Bridge.GetDomain<UAcObjectMirror>();
	const UAcPresentationFrameDomain* Frames = Bridge.GetDomain<UAcPresentationFrameDomain>();
	const auto Frame = Frames != nullptr ? Frames->GetPresentationFrame() : nullptr;
	const FAcAnimatedObjectPresentationFrameV1* Source = Frame ? Frame->FindObject(ObjectId) : nullptr;
	const FAcAnimatedObjectPresentationFrameV1* Dying = Frame ? Frame->DyingCreatures.Find(ObjectId) : nullptr;
	if (!Source)
	{
		Source = Dying;
	}
	const FAcActorMirrorState* State = Characters != nullptr
		? Characters->GetPresentationStates().Find(ObjectId) : nullptr;
	const ASkeletalMeshActor* Actor = Mirror != nullptr
		? Cast<ASkeletalMeshActor>(Dying ? Mirror->FindDyingCreatureActor(ObjectId) : Mirror->FindMirroredActor(ObjectId))
		: nullptr;
	const USkeletalMeshComponent* Component = Actor != nullptr ? Actor->GetSkeletalMeshComponent() : nullptr;
	const UAnimSingleNodeInstance* Single = Component != nullptr ? Component->GetSingleNodeInstance() : nullptr;
	if (Source == nullptr || State == nullptr || Single == nullptr)
	{
		Output.Logf(TEXT("runtime_skeletal_object object=0x%08X unavailable"), ObjectId);
		return;
	}
	Output.Logf(TEXT("runtime_skeletal_object object=0x%08X now=%.6f source_frame=%llu coherent=%d "
		"source_clip=0x%08X source_position=%.4f source_rate=%.4f source_generation=%u source_flags=%u "
		"applied_setup=0x%08X applied_key=0x%08X authoritative=%d sequence_seconds=%.6f "
		"display_time=%.6f display_clip=0x%08X display_position=%.4f display_raw=%.4f sample_mode=%d "
		"parts_complete=%d parts_held=%d parts_first=%u parts_count=%d dying_visual=%d "
		"origin=%.3f,%.3f,%.3f actor=%s"),
		ObjectId, FPlatformTime::Seconds(), Frame->SourceFrameIndex, Frame->bCoherent,
		Source->Object.playback_anim_id, Source->Object.playback_frame, Source->Object.playback_framerate,
		Source->Object.playback_seq, Source->Object.playback_flags,
		State->AppliedRuntimeSetupId, State->AppliedRuntimeKey,
		State->bUsingAuthoritativePlayback, Single->GetCurrentTime(), State->AnimationDisplayTime,
		State->DisplayAnimationCursor.Node.AnimationId, State->DisplayAnimationCursor.Cursor,
		State->DisplayAnimationCursor.RawCursor, static_cast<int32>(State->DisplayAnimationCursor.Mode),
		State->DisplayRetainedParts.bComplete, State->DisplayRetainedParts.bHeld,
		State->AppliedRetainedParts.FirstPart, State->AppliedRetainedParts.Poses.Num(), Dying != nullptr,
		Source->Object.origin.x, Source->Object.origin.y, Source->Object.origin.z, *Actor->GetPathName());
}

static void ReportRuntimeSkeletalCache(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcRuntimeSkeletalCacheDomain* Cache = Bridge != nullptr
		? Bridge->GetDomain<UAcRuntimeSkeletalCacheDomain>() : nullptr;
	if (Cache == nullptr)
	{
		Output.Log(TEXT("runtime_skeletal_cache_unavailable"));
		return;
	}
	if (Arguments.Num() != 0)
	{
		TCHAR* End = nullptr;
		const uint64 ObjectId = FCString::Strtoui64(*Arguments[0], &End, 0);
		if (Arguments.Num() != 1 || End == *Arguments[0] || *End != 0 || ObjectId == 0 || ObjectId > MAX_uint32)
		{
			Output.Log(TEXT("Usage: ac.RuntimeSkeletalCache.Status [object ID]"));
			return;
		}
		ReportRuntimeSkeletalObject(*Bridge, static_cast<uint32>(ObjectId), Output);
		return;
	}
	const FAcRuntimeContentCacheStats Stats = Cache->GetStats();
	Output.Logf(TEXT("runtime_skeletal_cache resident=%d bytes=%llu budget=%llu "
		"queued=%d active=%d prepared=%d prepared_bytes=%llu "
		"commits=%llu evictions=%llu rejections=%llu failures=%llu "
		"peak_queue=%d peak_prepared_bytes=%llu max_commit_ms=%.3f max_drain_ms=%.3f"),
		Stats.ResidentCount, Stats.ResidentBytes, Stats.BudgetBytes,
		Stats.QueuedCount, Stats.ActiveTasks, Stats.PreparedCount, Stats.PreparedBytes,
		Stats.CommitCount, Stats.Evictions, Stats.Rejections, Stats.LoadFailures,
		Stats.MaximumQueuedCount, Stats.MaximumPreparedBytes,
		Stats.MaximumCommitMilliseconds, Stats.MaximumDrainMilliseconds);
	if (!Cache->GetLastError().IsEmpty())
	{
		Output.Logf(TEXT("runtime_skeletal_cache last_error=%s"), *Cache->GetLastError());
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice RuntimeSkeletalCacheStatusCommand(
	TEXT("ac.RuntimeSkeletalCache.Status"),
	TEXT("Report cookless demand/residency and commit cost, or a source/bound cursor for an optional object ID."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&ReportRuntimeSkeletalCache));
