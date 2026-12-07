#pragma once

#include "CoreMinimal.h"

struct FAcRuntimeRigidPart
{
	uint32 GfxId = 0;
	FVector3f Scale = FVector3f(1.0f);
	FTransform3f BindTransform = FTransform3f::Identity;
};

struct FAcRuntimeRigidRigData
{
	uint32 SetupId = 0;
	TArray<FAcRuntimeRigidPart> Parts;
};

struct FAcRuntimeRigidAnimationData
{
	uint32 SetupId = 0;
	uint32 MotionTableId = 0;
	uint32 MotionKey = 0;
	float DurationSeconds = 0.0f;
	bool bLooping = false;
	/** UE-world axial velocity (radians/sec) established by a retail SetOmega hook. */
	FVector3f StaticAngularVelocity = FVector3f::ZeroVector;
	struct FSegment
	{
		uint32 AnimationId = 0;
		int32 LowFrame = 0;
		int32 HighFrame = 0;
		int32 SampleCount = 0;
		float FramesPerSecond = 0.0f;
		float StartSeconds = 0.0f;
		float DurationSeconds = 0.0f;
		bool bReverse = false;
		bool bHold = false;
	};
	struct FClip
	{
		uint32 AnimationId = 0;
		int32 PartCount = 0;
		int32 FrameCount = 0;
		TArray<FTransform3f> Samples;
	};
	TArray<FSegment> Segments;
	TMap<uint32, FClip> Clips;
	TArray<FTransform3f> BindPose;
	int32 PartCount = 0;
};

class FAcRuntimeRigidAnimation
{
public:
	static bool DecodeRig(
		const TArray<uint8>& Payload, FAcRuntimeRigidRigData& Out, FString& OutError);
	static bool DecodeAnimation(
		const TArray<uint8>& Payload, FAcRuntimeRigidAnimationData& Out, FString& OutError);
	static bool DecodeClip(
		const TArray<uint8>& Payload, FAcRuntimeRigidAnimationData::FClip& Out,
		FString& OutError);
	static bool Evaluate(
		const FAcRuntimeRigidAnimationData& Data, float TimeSeconds,
		TArray<FTransform3f>& OutPose, FString& OutError);
	/** Evaluate with the loop seam already classified (IsLoopSeamContinuous); for repeated sampling. */
	static bool Evaluate(
		const FAcRuntimeRigidAnimationData& Data, float TimeSeconds, bool bLoopSeamContinuous,
		TArray<FTransform3f>& OutPose, FString& OutError);
	/**
	 * Whether a loop blends its last frame into its first. Retail steps frames; the runtime blends
	 * them, which is only right across a continuous seam. A seam larger than twice the clip's own
	 * largest step per part (a quarter-turn rotor restarting on its next blade) steps like retail.
	 */
	static bool IsLoopSeamContinuous(const FAcRuntimeRigidAnimationData& Data);
	/**
	 * A stepped single-segment loop whose end is its start turned by a fixed amount (the rotor's
	 * quarter turn, the mill shaft's half turn; the end may be one or two steps short of it when
	 * the clip omits that turned start) restarts with a visible pop wherever a part's
	 * texture does not repeat with that turn -- retail pops there too. When the turn closes within
	 * a few repeats, Out is the loop unrolled through them (each repeat's poses turned once more),
	 * a closed cycle that keeps turning. False leaves the loop as it is.
	 */
	static bool UnrollTurningLoop(const FAcRuntimeRigidAnimationData& Data, FAcRuntimeRigidAnimationData& Out);
};
