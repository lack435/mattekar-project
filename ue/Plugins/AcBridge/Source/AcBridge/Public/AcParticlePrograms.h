#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/RandomStream.h"
#include "Math/Transform.h"
#include "Templates/Function.h"
#include "AcParticles.h"

enum class EAcParticleOperation : uint8
{
	Create,
	CreateBlocking,
	Stop,
	Destroy,
	CallPES,
	DefaultScript,
	DefaultScriptPart,
};

/** Raw source operation; frame coordinates remain AC meters/quaternion, not a baked pose. */
struct FAcParticleOperation
{
	EAcParticleOperation Kind = EAcParticleOperation::Create;
	double StartTime = 0.0;
	uint32 SourceIndex = 0;
	uint32 SourceScriptId = 0;
	uint32 EmitterInfo = 0;
	uint32 EmitterId = 0;
	uint32 PartIndex = MAX_uint32;
	FVector Offset = FVector::ZeroVector;
	FQuat Orientation = FQuat::Identity;
	uint32 ScriptId = 0;
	float Pause = 0.0f;
};

struct FAcParticleScript
{
	// Includes unsupported hooks (such as sound). They still hold a place in the queue.
	double Duration = 0.0;
	// Ordered by source time by the loader. Equal-time operations are not deduplicated.
	TArray<FAcParticleOperation> Operations;
};

struct FAcParticleSetupProgram
{
	uint32 DefaultScript = 0;
	int32 PartCount = 0;
	bool bFramesPresent = false;
	TArray<FTransform> PartFramesUe;
};

/** Immutable accepted source data, shared by static owners; contains no UObjects. */
struct FAcParticleProgramLibrary
{
	TMap<uint32, FAcEmitterSpec> EmitterInfos;
	TMap<uint32, FAcParticleScript> Scripts;
	TMap<uint32, FAcParticleSetupProgram> Setups;
};

/**
 * ScriptManager/CallPES timing for an uncaptured static owner, not native-event replay.
 * The caller supplies one immutable program map and one monotonic owner clock. Run
 * AdvanceScripts, update that owner's emitters, then AdvanceCalls, in that order.
 * A delayed call enqueued in the last phase cannot execute until the next update.
 */
class FAcParticleScriptQueue
{
public:
	bool Enqueue(uint32 ScriptId, double Now, const TMap<uint32, FAcParticleScript>& Programs, uint64 PresentationTicket = 0);
	bool Call(uint32 ScriptId, float Pause, double Now, const TMap<uint32, FAcParticleScript>& Programs,
		FRandomStream& Random);
	// False means a non-progressing/pathological script exhausted this update's work budget.
	// Keep the remaining queue, surface the diagnostic, and continue on the next update.
	bool AdvanceScripts(double Now, const TMap<uint32, FAcParticleScript>& Programs,
		FRandomStream& Random, TFunctionRef<void(const FAcParticleOperation&)> Execute,
		TFunction<void(uint64)> OnStarted = {});
	void AdvanceCalls(double Now, const TMap<uint32, FAcParticleScript>& Programs);
	// Earliest owner-clock time at which an update can do anything: the head script's next
	// operation (or its held end), or a timed call's completion. False when idle. An update
	// exactly at that time performs the work; nothing is due before it.
	bool GetNextDueTime(const TMap<uint32, FAcParticleScript>& Programs, double& OutDue) const;
	bool IsIdle() const { return Scripts.IsEmpty() && Calls.IsEmpty(); }
	int32 NumScripts() const { return Scripts.Num(); }
	int32 NumCalls() const { return Calls.Num(); }
	void Reset() { Scripts.Reset(); Calls.Reset(); }

private:
	struct FQueuedScript
	{
		uint32 Id = 0;
		double Start = 0.0;
		double End = 0.0;
		int32 NextOperation = 0;
		uint64 PresentationTicket = 0;
	};
	struct FDelayedCall
	{
		uint32 Id = 0;
		double Created = 0.0;
		float Delay = 0.0f;
	};
	TArray<FQueuedScript> Scripts;
	TArray<FDelayedCall> Calls;
};
