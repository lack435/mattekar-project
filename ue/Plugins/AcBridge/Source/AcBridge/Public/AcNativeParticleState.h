#pragma once

#include "CoreMinimal.h"
#include "AcBridgeReaderTypes.h"

/** Retained geometry, never a birth/age/RNG replay. Actor residency is not ownership. */
struct FAcNativeParticleEmitter
{
	AcParticleEmitterState Census{};
	AcParticleVisualRange Range{};
	TArray<AcParticleVisualState> States;
	/** The PhysicsScript (0x33) whose hook created this instance, from its CREATE event (v166, #4742 S2); 0 when no
	 *  script created it (an animation hook) or its event was not seen (created before this reader joined, or lost). */
	uint32 ScriptId = 0;
	/** The in-process simulator already follows the drawn actor/rig, unlike retail's newest physics pose. */
	bool bDrawnPose = false;
};

struct FAcNativeParticleOwner
{
	uint32 Serial = 0;
	bool bPresent = false;
	TMap<uint32, FAcNativeParticleEmitter> Emitters; // native emitter ID, not slot
};

class FAcNativeParticleState
{
public:
	bool Consume(const AcBridgeFrame& Frame, uint32 InBridgeEpoch,
		const FAcParticleEventBatch* Events = nullptr);
	/** True when this frame (same bridge and particle epoch, frame index not beyond the last
	 *  accepted one) is already retained: Consume would change nothing, and the paired event
	 *  ring holds nothing new for it either, so a caller may skip both reads. */
	bool IsRetainedFrame(const AcBridgeFrame& Frame, uint32 InBridgeEpoch) const;
	void Reset();
	void ConsumeSimulated(uint64 InFrameIndex, uint32 InEpoch, TMap<uint32, FAcNativeParticleOwner> InOwners)
	{
		Owners = MoveTemp(InOwners);
		BridgeEpoch = ParticleEpoch = InEpoch;
		FrameIndex = InFrameIndex;
		bHasFrame = true;
		bSimulated = true;
	}
	bool Owns(uint32 ObjectId) const { return Owners.Contains(ObjectId); }
	const TMap<uint32, FAcNativeParticleOwner>& GetOwners() const { return Owners; }
	uint64 GetFrameIndex() const { return FrameIndex; }
	/** Create events whose instance has not reached a census yet, waiting to give it its ScriptId. */
	int32 GetPendingScriptCount() const { return ScriptByInstance.Num(); }
	/** The bridge and particle-frame epochs the retained census belongs to: an owner serial is unique only within them. */
	uint32 GetBridgeEpoch() const { return BridgeEpoch; }
	uint32 GetParticleEpoch() const { return ParticleEpoch; }
	uint64 RejectedFrames = 0;
	uint64 ForgottenAbsentOwners = 0;
	uint64 CapacityDrops = 0;
	static bool IsEmitterInView(const FAcNativeParticleEmitter& Emitter, const FVector& Viewer,
		const FVector& ChildOrigin);
	static bool IsDrawnRow(const AcParticleVisualState& State);
	static FTransform WorldTransform(const AcParticleVisualState& State, const FIntVector& WorldOrigin);
	/** The owner root the client posed an emitter's rows against, in the same UE world frame as
	 *  WorldTransform (the native uniform scale included). False without a current root: a last-known
	 *  fallback pose is stale against this frame's rows. */
	static bool TryGetRootTransform(const AcParticlePose& Pose, const FIntVector& WorldOrigin, FTransform& OutRoot);
	/** Where the client placed an emitter (its parent part and hook), in UE world space: where its rows start. */
	static FVector ChildOrigin(const AcParticleVisualRange& Range, const FIntVector& WorldOrigin);

private:
	TMap<uint32, FAcNativeParticleOwner> Owners;
	/** Instance serial to the script whose hook created it, from CREATE events, until the instance's census row
	 *  takes it. Bounded: an instance created and destroyed between censuses never takes its entry. */
	TMap<uint32, uint32> ScriptByInstance;
	uint32 BridgeEpoch = 0;
	uint32 ParticleEpoch = 0;
	uint64 FrameIndex = 0;
	bool bHasFrame = false;
	bool bSimulated = false;
};
