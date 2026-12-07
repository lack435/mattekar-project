#include "AcNativeServerPath.h"

#include "AcCore/AcRemoteMovement.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <atomic>
#include <map>
#include <vector>

static std::atomic<bool> bServerPathEnabled{false};
static FCriticalSection ServerPathLock;
static TArray<FAcNativeServerSample> ServerPathSamples;
static TArray<FAcNativeDrawnMotion> DrawnMotions;
static double DrawnMotionsSeconds = 0.0;
// Drawn motions older than this (the mirror stopped publishing) no longer choose a clip.
static constexpr double DrawnMotionsStaleSeconds = 0.5;
static AcCore::FPresentationTuning PresentationTuning;

bool AcNativeServerPath::IsEnabled()
{
	return bServerPathEnabled.load(std::memory_order_relaxed);
}

void AcNativeServerPath::SetEnabled(bool bEnabled)
{
	if (bServerPathEnabled.exchange(bEnabled) && !bEnabled)
	{
		FScopeLock Lock(&ServerPathLock);
		ServerPathSamples.Reset();
		DrawnMotions.Reset();
	}
}

void AcNativeServerPath::SetDrawnMotions(TArray<FAcNativeDrawnMotion>&& Motions)
{
	FScopeLock Lock(&ServerPathLock);
	DrawnMotions = MoveTemp(Motions);
	DrawnMotionsSeconds = FPlatformTime::Seconds();
}

void AcNativeServerPath::SetPresentationTuning(const AcCore::FPresentationTuning& Tuning)
{
	FScopeLock Lock(&ServerPathLock);
	PresentationTuning = Tuning;
}

void AcNativeServerPath::ApplyDrawnMotions(AcCore::FRemoteMovement& Remote)
{
	{
		FScopeLock Lock(&ServerPathLock);
		Remote.SetPresentationTuning(PresentationTuning);
	}
	std::map<uint32_t, AcCore::FPresentationDrawnMotion> Motions;
	if (bServerPathEnabled.load(std::memory_order_relaxed))
	{
		FScopeLock Lock(&ServerPathLock);
		if (FPlatformTime::Seconds() - DrawnMotionsSeconds <= DrawnMotionsStaleSeconds)
		{
			for (const FAcNativeDrawnMotion& Motion : DrawnMotions)
			{
				Motions[Motion.ObjectId] = {Motion.Forward, Motion.Side, Motion.TurnRate};
			}
		}
	}
	Remote.SetDrawnMotions(std::move(Motions));
}

bool AcNativeServerPath::FindLowerBody(uint32 ObjectId, uint32& OutAnimationId, float& OutFrame)
{
	OutAnimationId = 0;
	OutFrame = 0.0f;
	if (!bServerPathEnabled.load(std::memory_order_relaxed))
	{
		return false;
	}
	FScopeLock Lock(&ServerPathLock);
	for (const FAcNativeServerSample& Sample : ServerPathSamples)
	{
		if (Sample.ObjectId == ObjectId)
		{
			OutAnimationId = Sample.LowerBodyAnimationId;
			OutFrame = Sample.LowerBodyFrame;
			return OutAnimationId != 0;
		}
	}
	return false;
}

TArray<FAcNativeServerSample> AcNativeServerPath::CopySamples()
{
	FScopeLock Lock(&ServerPathLock);
	return ServerPathSamples;
}

bool AcNativeServerPath::FollowsProbe(const AcCore::FRemoteMotionProbe& Probe)
{
	return Probe.bCreature && !Probe.bPlayer && Probe.LastServer.has_value();
}

void AcNativeServerPath::PublishFrame(const AcCore::FRemoteMovement& Remote, double Now)
{
	if (!bServerPathEnabled.load(std::memory_order_relaxed))
	{
		return;
	}
	std::vector<AcCore::FRemoteMotionProbe> Probes;
	Remote.CollectMotionProbes(Probes);
	const double WallNow = FPlatformTime::Seconds();
	TArray<FAcNativeServerSample> Samples;
	Samples.Reserve(static_cast<int32>(Probes.size()));
	for (const AcCore::FRemoteMotionProbe& Probe : Probes)
	{
		// Creatures only: another player drawn 0.3 s behind on the server's path looked laggy, and keeps the smoother.
		if (!AcNativeServerPath::FollowsProbe(Probe))
		{
			continue;
		}
		const AcCore::FObjectPosition& Server = *Probe.LastServer;
		FAcNativeServerSample& Sample = Samples.AddDefaulted_GetRef();
		Sample.ObjectId = Probe.ObjectId;
		Sample.Position = FVector(static_cast<double>(Server.CellId >> 24) * 192.0 + Server.Origin.X,
			static_cast<double>((Server.CellId >> 16) & 0xFFu) * 192.0 + Server.Origin.Y, Server.Origin.Z);
		Sample.Rotation = FQuat(Server.Rotation.X, Server.Rotation.Y, Server.Rotation.Z, Server.Rotation.W);
		Sample.Count = Probe.ServerPositions;
		Sample.ArrivalSeconds = WallNow - (Now - Probe.LastServerTime);
		Sample.StickyTargetId = Probe.StickyTargetId;
		if (Probe.LowerBody && FMath::IsFinite(Probe.LowerBody->Frame))
		{
			Sample.LowerBodyAnimationId = Probe.LowerBody->Clip.AnimationId;
			Sample.LowerBodyFrame = static_cast<float>(Probe.LowerBody->Frame);
		}
	}
	FScopeLock Lock(&ServerPathLock);
	ServerPathSamples = MoveTemp(Samples);
}
