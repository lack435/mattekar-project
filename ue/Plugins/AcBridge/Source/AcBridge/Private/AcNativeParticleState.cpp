#include "AcNativeParticleState.h"
#include "Util/AcFrameMath.h"

namespace
{
	bool Finite(const AcVec3& V)
	{
		return FMath::IsFinite(V.x) && FMath::IsFinite(V.y) && FMath::IsFinite(V.z);
	}

	bool ValidState(const AcParticleVisualState& S, uint32 MaxSlots)
	{
		const AcQuat& Q = S.rotation;
		const float Norm = Q.w * Q.w + Q.x * Q.x + Q.y * Q.y + Q.z * Q.z;
		return S.slot_index < MaxSlots && !(S.flags & ~AC_PARTICLE_VISUAL_NODRAW) &&
			(S.base_gfx_id >> 24) == 1 && Finite(S.origin) && Finite(S.scale) &&
			Finite(S.root_sort_center) && FMath::IsFinite(Norm) && Norm > 0.5f && Norm < 1.5f &&
			FMath::IsFinite(S.material_alpha) && S.material_alpha >= 0 && S.material_alpha <= 1;
	}

	// Validate the pairing and all structural associations before changing any retained state.
	bool ValidFrame(const AcBridgeFrame& F)
	{
		const AcParticleFrame& P = F.particles;
		const AcParticleVisualFrame& V = F.particle_visuals;
		if (!P.epoch || !(P.flags & AC_PARTICLE_FRAME_READY) ||
			!(V.flags & AC_PARTICLE_VISUAL_FRAME_READY) || P.epoch != V.epoch ||
			P.event_sequence != V.event_sequence || P.emitter_count != V.emitter_count ||
			P.emitter_count > AC_BRIDGE_MAX_PARTICLE_EMITTERS ||
			V.state_count > AC_BRIDGE_MAX_PARTICLE_VISUALS || F.header.object_count > AC_BRIDGE_MAX_OBJECTS)
		{
			return false;
		}
		TSet<uint32> ObjectIds, OwnerSerials, InstanceSerials;
		uint32 NextEmitter = 0, NextState = 0;
		for (uint32 I = 0; I < F.header.object_count; ++I)
		{
			const AcParticleOwnerState& O = P.owners[I];
			if (O.object_id != F.objects[I].object_id || !O.object_id || ObjectIds.Contains(O.object_id) ||
				O.first_emitter != NextEmitter || O.emitter_count > P.emitter_count - NextEmitter ||
				(O.flags & ~(AC_PARTICLE_OWNER_CENSUS_COMPLETE | AC_PARTICLE_OWNER_CENSUS_FAULT |
					AC_PARTICLE_OWNER_CENSUS_TRUNCATED))) { return false; }
			ObjectIds.Add(O.object_id);
			if (!O.owner_serial)
			{
				if (O.emitter_count || (O.flags & AC_PARTICLE_OWNER_CENSUS_COMPLETE)) { return false; }
				continue;
			}
			if (OwnerSerials.Contains(O.owner_serial)) { return false; }
			OwnerSerials.Add(O.owner_serial);
			if ((O.flags & AC_PARTICLE_OWNER_CENSUS_COMPLETE) &&
				(O.flags & (AC_PARTICLE_OWNER_CENSUS_FAULT | AC_PARTICLE_OWNER_CENSUS_TRUNCATED))) { return false; }
			TSet<uint32> EmitterIds;
			for (uint32 J = 0; J < O.emitter_count; ++J, ++NextEmitter)
			{
				const AcParticleEmitterState& E = P.emitters[NextEmitter];
				const AcParticleVisualRange& R = V.ranges[NextEmitter];
				if (E.owner_serial != O.owner_serial || !E.instance_serial || !E.emitter_id ||
					!(E.flags & AC_PARTICLE_EMITTER_VALID) || EmitterIds.Contains(E.emitter_id) ||
					InstanceSerials.Contains(E.instance_serial) || R.first != NextState ||
					R.count > V.state_count - NextState ||
					(R.flags & ~(AC_PARTICLE_VISUAL_RANGE_COMPLETE | AC_PARTICLE_VISUAL_RANGE_FAULT |
						AC_PARTICLE_VISUAL_RANGE_TRUNCATED | AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT))) { return false; }
				EmitterIds.Add(E.emitter_id);
				InstanceSerials.Add(E.instance_serial);
				const bool bComplete = (R.flags & AC_PARTICLE_VISUAL_RANGE_COMPLETE) != 0;
				if (!bComplete)
				{
					if (R.count) { return false; }
					continue; // partial native coordinates are deliberately not usable
				}
				if ((R.flags & (AC_PARTICLE_VISUAL_RANGE_FAULT | AC_PARTICLE_VISUAL_RANGE_TRUNCATED)) ||
					R.count != E.occupied_count || E.max_particles > AC_BRIDGE_MAX_PARTICLE_SLOTS ||
					!Finite(R.child_origin)) { return false; }
				TSet<uint32> Slots;
				for (uint32 K = 0; K < R.count; ++K, ++NextState)
				{
					const AcParticleVisualState& S = V.states[NextState];
					if (!ValidState(S, E.max_particles) || Slots.Contains(S.slot_index)) { return false; }
					Slots.Add(S.slot_index);
				}
			}
		}
		return NextEmitter == P.emitter_count && NextState == V.state_count;
	}
}

bool FAcNativeParticleState::IsRetainedFrame(const AcBridgeFrame& Frame, uint32 InBridgeEpoch) const
{
	return bHasFrame && InBridgeEpoch && BridgeEpoch == InBridgeEpoch &&
		(bSimulated || ParticleEpoch == Frame.particles.epoch) && Frame.header.frame_index <= FrameIndex;
}

void FAcNativeParticleState::Reset()
{
	Owners.Reset();
	ScriptByInstance.Reset();
	BridgeEpoch = ParticleEpoch = 0;
	FrameIndex = 0;
	bHasFrame = false;
	bSimulated = false;
}

bool FAcNativeParticleState::IsEmitterInView(const FAcNativeParticleEmitter& Emitter, const FVector& Viewer,
	const FVector& ChildOrigin)
{
	return FVector::Distance(Viewer, ChildOrigin) <= Emitter.Census.max_emit_distance_m * AcUtil::AcToUe &&
		(!(Emitter.Census.flags & AC_PARTICLE_EMITTER_ELIGIBILITY_VALID) ||
		 (Emitter.Census.flags & AC_PARTICLE_EMITTER_ELIGIBLE));
}

bool FAcNativeParticleState::IsDrawnRow(const AcParticleVisualState& State)
{
	return !(State.flags & AC_PARTICLE_VISUAL_NODRAW) && State.material_alpha > 0 && State.cell_id;
}

FTransform FAcNativeParticleState::WorldTransform(const AcParticleVisualState& State, const FIntVector& WorldOrigin)
{
	const FVector AcWorld(((State.cell_id >> 24) & 255u) * 192.0 + State.origin.x,
		((State.cell_id >> 16) & 255u) * 192.0 + State.origin.y, State.origin.z);
	return FTransform(FQuat(State.rotation.x, -State.rotation.y, State.rotation.z, -State.rotation.w).GetNormalized(),
		AcUtil::AcWorldToUe(AcWorld, WorldOrigin), FVector(State.scale.x, State.scale.y, State.scale.z));
}

FVector FAcNativeParticleState::ChildOrigin(const AcParticleVisualRange& Range, const FIntVector& WorldOrigin)
{
	return AcUtil::AcWorldToUe(FVector(
		((Range.child_cell_id >> 24) & 255u) * 192.0 + Range.child_origin.x,
		((Range.child_cell_id >> 16) & 255u) * 192.0 + Range.child_origin.y,
		Range.child_origin.z), WorldOrigin);
}

bool FAcNativeParticleState::TryGetRootTransform(const AcParticlePose& Pose, const FIntVector& WorldOrigin,
	FTransform& OutRoot)
{
	const AcQuat& Q = Pose.rotation;
	const float Norm = Q.w * Q.w + Q.x * Q.x + Q.y * Q.y + Q.z * Q.z;
	if (!(Pose.flags & AC_PARTICLE_POSE_ROOT_VALID) || (Pose.flags & AC_PARTICLE_POSE_LAST_KNOWN) ||
		!Pose.cell_id || !Finite(Pose.origin) || !FMath::IsFinite(Norm) || Norm < 0.5f || Norm > 1.5f ||
		!FMath::IsFinite(Pose.scale) || Pose.scale <= UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}
	const FVector AcWorld(((Pose.cell_id >> 24) & 255u) * 192.0 + Pose.origin.x,
		((Pose.cell_id >> 16) & 255u) * 192.0 + Pose.origin.y, Pose.origin.z);
	OutRoot = FTransform(FQuat(Q.x, -Q.y, Q.z, -Q.w).GetNormalized(), AcUtil::AcWorldToUe(AcWorld, WorldOrigin),
		FVector(Pose.scale));
	return true;
}

bool FAcNativeParticleState::Consume(const AcBridgeFrame& Frame, uint32 InBridgeEpoch,
	const FAcParticleEventBatch* Events)
{
	if (BridgeEpoch != InBridgeEpoch || ParticleEpoch != Frame.particles.epoch)
	{
		Reset();
		BridgeEpoch = InBridgeEpoch;
		ParticleEpoch = Frame.particles.epoch;
	}
	if (!InBridgeEpoch) { ++RejectedFrames; return false; }
	// Which script created an instance is a fact of that instance in this particle epoch, whatever the pairing: kept
	// from every ready batch until the instance's census row takes it (below).
	if (Events && Events->bReady && Events->Epoch == ParticleEpoch)
	{
		for (const AcParticleEvent& Event : Events->Events)
		{
			if ((Event.operation == AC_PARTICLE_CREATE || Event.operation == AC_PARTICLE_CREATE_BLOCKING) &&
				Event.result && Event.instance_serial && (Event.script_id >> 24) == 0x33)
			{
				if (ScriptByInstance.Num() >= static_cast<int32>(AC_BRIDGE_MAX_PARTICLE_EMITTERS))
				{
					// Bounded: entries no census took (instances gone between censuses) go first in a burst.
					ScriptByInstance.Reset();
				}
				ScriptByInstance.Add(Event.instance_serial, Event.script_id);
			}
		}
	}
	// A frame index already accepted under these epochs is the same published frame: the
	// retained state is current, so it is not re-validated (UE ticks faster than the client
	// publishes, so a large share of ticks see the previous frame again).
	if (IsRetainedFrame(Frame, InBridgeEpoch)) { return true; }
	if (!ValidFrame(Frame)) { ++RejectedFrames; return false; }
	FrameIndex = Frame.header.frame_index;
	bHasFrame = true;
	const bool bEventsPaired = Events && Events->bReady && Events->Epoch == ParticleEpoch &&
		Events->NextSequence == Frame.particles.event_sequence;
	if (bEventsPaired)
	{
		// Lifecycle events retire identities, never synthesize geometry. The current census
		// below wins over earlier operations, including destroy/recreate of the same ID.
		for (const AcParticleEvent& Event : Events->Events)
		{
			if (Event.operation != AC_PARTICLE_OWNER_RETIRE) { continue; }
			for (auto It = Owners.CreateIterator(); It; ++It)
			{
				if (It.Value().Serial == Event.owner_serial) { It.RemoveCurrent(); break; }
			}
		}
	}
	uint32 RetainedEmitters = 0, RetainedRows = 0;
	auto RemoveCounts = [&](const FAcNativeParticleOwner& Owner)
	{
		RetainedEmitters -= Owner.Emitters.Num();
		for (const auto& E : Owner.Emitters) { RetainedRows -= E.Value.States.Num(); }
	};
	for (auto& Pair : Owners)
	{
		Pair.Value.bPresent = false;
		RetainedEmitters += Pair.Value.Emitters.Num();
		for (const auto& E : Pair.Value.Emitters) { RetainedRows += E.Value.States.Num(); }
	}
	for (uint32 I = 0; I < Frame.header.object_count; ++I)
	{
		const AcParticleOwnerState& Source = Frame.particles.owners[I];
		FAcNativeParticleOwner* Existing = Owners.Find(Source.object_id);
		if (!Source.owner_serial)
		{
			if (Existing) { Existing->bPresent = true; }
			continue;
		}
		if (!Existing && Owners.Num() >= static_cast<int32>(AC_BRIDGE_MAX_OBJECTS))
		{
			// Bounded cache recovery if retire events were lost. Forgetting an absent cache is
			// not an authoritative retirement; a later census can adopt it without replay.
			// Any absent entry is eligible; this cache does not promise LRU retention.
			for (auto It = Owners.CreateIterator(); It; ++It)
			{
				bool bInFrame = false;
				for (uint32 J = 0; J < Frame.header.object_count; ++J)
				{
					if (Frame.objects[J].object_id == It.Key()) { bInFrame = true; break; }
				}
				if (!bInFrame)
				{
					RemoveCounts(It.Value());
					It.RemoveCurrent(); ++ForgottenAbsentOwners; break;
				}
			}
			// A valid bounded unique-object frame guarantees an absent entry when adding a
			// new ID to a full cache. Keep the hard bound explicit if that invariant changes.
			if (Owners.Num() >= static_cast<int32>(AC_BRIDGE_MAX_OBJECTS))
			{
				++CapacityDrops;
				continue;
			}
		}
		FAcNativeParticleOwner& Owner = Owners.FindOrAdd(Source.object_id);
		if (Owner.Serial != Source.owner_serial)
		{
			RemoveCounts(Owner);
			Owner = {};
			Owner.Serial = Source.owner_serial;
		}
		Owner.bPresent = true;
		TSet<uint32> Seen;
		for (uint32 J = 0; J < Source.emitter_count; ++J)
		{
			const uint32 Index = Source.first_emitter + J;
			const AcParticleEmitterState& E = Frame.particles.emitters[Index];
			if (!Owner.Emitters.Contains(E.emitter_id))
			{
				if (RetainedEmitters >= AC_BRIDGE_MAX_PARTICLE_EMITTERS) { ++CapacityDrops; continue; }
				++RetainedEmitters;
			}
			FAcNativeParticleEmitter& Retained = Owner.Emitters.FindOrAdd(E.emitter_id);
			if (Retained.Census.instance_serial != E.instance_serial)
			{
				RetainedRows -= Retained.States.Num();
				Retained = {};
			}
			Retained.Census = E;
			if (const uint32* Script = ScriptByInstance.Find(E.instance_serial))
			{
				Retained.ScriptId = *Script;
				ScriptByInstance.Remove(E.instance_serial);
			}
			Seen.Add(E.emitter_id);
			const AcParticleVisualRange& R = Frame.particle_visuals.ranges[Index];
			if (R.flags & AC_PARTICLE_VISUAL_RANGE_COMPLETE)
			{
				const uint32 OtherRows = RetainedRows - Retained.States.Num();
				if (R.count > AC_BRIDGE_MAX_PARTICLE_VISUALS - OtherRows) { ++CapacityDrops; continue; }
				RetainedRows = OtherRows + R.count;
				Retained.Range = R;
				Retained.States.Reset(R.count);
				Retained.States.Append(Frame.particle_visuals.states + R.first, R.count);
			}
		}
		if (Source.flags & AC_PARTICLE_OWNER_CENSUS_COMPLETE)
		{
			for (auto It = Owner.Emitters.CreateIterator(); It; ++It)
			{
				if (!Seen.Contains(It.Key()))
				{
					RetainedRows -= It.Value().States.Num();
					--RetainedEmitters;
					It.RemoveCurrent();
				}
			}
		}
	}
	if (bEventsPaired && Events->bReset && !(Frame.header.flags & AC_FRAME_TRUNCATED))
	{
		for (auto It = Owners.CreateIterator(); It; ++It)
		{
			if (!It.Value().bPresent) { It.RemoveCurrent(); ++ForgottenAbsentOwners; }
		}
	}
	return true;
}
