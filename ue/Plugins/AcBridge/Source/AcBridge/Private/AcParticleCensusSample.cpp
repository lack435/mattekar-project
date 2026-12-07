#include "AcParticles.h"

#include "AcNativeParticleState.h"
#include "AcParticlePoseSample.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

void UAcParticleComponent::SampleNativeEmitter(const AcObject& Object, const FTransform& Root,
	FAcNativeParticleEmitter& Out) const
{
	const FIntVector WorldOrigin = GetWorld() ? GetWorld()->OriginLocation : FIntVector::ZeroValue;
	AcParticleEmitterState& Census = Out.Census;
	Census.part_index = static_cast<uint32>(Spec.PartIndex);
	Census.flags = AC_PARTICLE_EMITTER_VALID | AC_PARTICLE_EMITTER_ELIGIBILITY_VALID | AC_PARTICLE_EMITTER_ELIGIBLE;
	if (bStopped)
	{
		Census.flags |= AC_PARTICLE_EMITTER_STOPPED;
	}
	if (Spec.IsPersistent())
	{
		Census.flags |= AC_PARTICLE_EMITTER_PERSISTENT;
	}
	Census.admitted_count = NumAdmitted;
	Census.total_emitted = TotalEmitted;
	Census.occupied_count = NumAlive;
	Census.max_particles = Particles.Num();
	Census.last_update_time = Clock;
	Census.last_emit_time = LastEmit;
	Census.last_emit_origin = AcParticlePoseSample::PositionInCell(LastEmitLoc, Object.cell_id, WorldOrigin);
	Census.max_emit_distance_m = MaximumViewDistanceM();
	Census.hook_origin = {static_cast<float>(Spec.AcOffset.X), static_cast<float>(Spec.AcOffset.Y),
		static_cast<float>(Spec.AcOffset.Z)};
	Census.hook_rotation = {static_cast<float>(Spec.AcRot.W), static_cast<float>(Spec.AcRot.X),
		static_cast<float>(Spec.AcRot.Y), static_cast<float>(Spec.AcRot.Z)};
	Census.pose.flags = AC_PARTICLE_POSE_ROOT_VALID | AC_PARTICLE_POSE_PART_VALID | AC_PARTICLE_POSE_CELL_PRESENT;
	Census.pose.object_id = Object.object_id;
	Census.pose.setup_id = Object.setup_id;
	Census.pose.cell_id = Object.cell_id;
	Census.pose.origin = AcParticlePoseSample::PositionInCell(Root.GetLocation(), Object.cell_id, WorldOrigin);
	Census.pose.rotation = AcParticlePoseSample::RotationInAc(Root.GetRotation());
	Census.pose.scale = static_cast<float>(Root.GetScale3D().Z);
	// The component is already mounted at the part before applying the script's hook offset.
	const FTransform& Part = GetComponentTransform();
	Census.pose.part_origin = AcParticlePoseSample::PositionInCell(Part.GetLocation(), Object.cell_id, WorldOrigin);
	Census.pose.part_rotation = AcParticlePoseSample::RotationInAc(Part.GetRotation());
	Out.Range.flags = AC_PARTICLE_VISUAL_RANGE_COMPLETE | AC_PARTICLE_VISUAL_CHILD_CELL_PRESENT;
	Out.Range.child_cell_id = Object.cell_id;
	Out.Range.child_origin = AcParticlePoseSample::PositionInCell(GetEmitterOriginUe(), Object.cell_id, WorldOrigin);
	Out.bDrawnPose = true;
	for (int32 Index = 0; Index < Particles.Num(); ++Index)
	{
		const FParticle& Particle = Particles[Index];
		if (!Particle.bAlive)
		{
			continue;
		}
		const float Age = static_cast<float>(Clock - Particle.Birth);
		const float Fraction = GetParticleLifeFraction(Particle, Age);
		const float Scale = FMath::Lerp(Particle.StartScale, Particle.FinalScale, Fraction);
		const FTransform Transform = EvaluateSimulationTransform(Particle, Age, Scale);
		AcParticleVisualState State{};
		State.slot_index = Index;
		State.base_gfx_id = Spec.GfxId;
		State.cell_id = Object.cell_id;
		State.origin = AcParticlePoseSample::PositionInCell(Transform.GetLocation(), Object.cell_id, WorldOrigin);
		State.rotation = AcParticlePoseSample::RotationInAc(Transform.GetRotation());
		const FVector DrawScale = Transform.GetScale3D();
		State.scale = {static_cast<float>(DrawScale.X), static_cast<float>(DrawScale.Y), static_cast<float>(DrawScale.Z)};
		State.root_sort_center = {static_cast<float>(DrawPolicy.AcSortCenter.X),
			static_cast<float>(DrawPolicy.AcSortCenter.Y), static_cast<float>(DrawPolicy.AcSortCenter.Z)};
		State.material_alpha = FMath::Clamp(1.0f - FMath::Lerp(Particle.StartTrans, Particle.FinalTrans, Fraction), 0.0f, 1.0f);
		Out.States.Add(State);
	}
	Out.Range.count = Out.States.Num();
}
