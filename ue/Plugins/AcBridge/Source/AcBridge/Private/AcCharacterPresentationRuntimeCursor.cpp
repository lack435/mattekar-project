#include "AcCharacterPresentationDomain.h"

#include "AcObjectMirror.h"

FAcActorMirrorState& UAcCharacterPresentationDomain::UpdateRuntimeAnimationCursor(const FAcFrameContextV2& Ctx,
	const FAcAnimatedObjectPresentationFrameV1& Published, bool bDyingCreature)
{
	const AcObject& Object = Published.Object;
	FAcActorMirrorState& State = PresentationStates.FindOrAdd(Object.object_id);
	if (State.AnimationCursorSetupId != Object.setup_id)
	{
		State.AnimationCursor.Reset();
		State.RetainedPartHistory.Reset();
		State.AppliedRetainedParts = {};
		State.RetainedPartComponentTransform.Reset();
		State.AnimationCursorSetupId = Object.setup_id;
	}
	FAcAnimationCursorSampler::FObservation Observation;
	Observation.SourceFrameIndex = Ctx.PresentationFrame().SourceFrameIndex;
	// The same stamp the mirror gives this object's root motion, so pose and root share one clock.
	Observation.ObservedTime = Ctx.CharacterSourceTimeSeconds(Object.object_id);
	Observation.ObjectEpoch = Published.ObjectEpoch;
	Observation.SourceEpoch = Ctx.PresentationFrame().SourceEpoch;
	Observation.AnimationId = Object.playback_anim_id;
	Observation.Generation = Object.playback_seq;
	Observation.LowFrame = Object.playback_low_frame;
	Observation.HighFrame = Object.playback_high_frame;
	Observation.SignedFps = Object.playback_framerate;
	Observation.Flags = Object.playback_flags;
	Observation.Cursor = Object.playback_frame;
	if (State.AnimationCursor.Observe(Observation))
	{
		PrepareObservedRuntimeAnimation(Object, Object.object_id == Ctx.PlayerGuid);
	}
	const int32* ObjectIndex = Ctx.PresentationFrame().ObjectIndexById.Find(Object.object_id);
	if (!bDyingCreature)
	{
		State.RetainedPartHistory.Observe(Observation, Object, Ctx.AnimationParts,
			ObjectIndex ? *ObjectIndex : INDEX_NONE);
	}
	const bool bCharacterMover = (Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) != 0u;
	State.AnimationDisplayTime = bDyingCreature ? Observation.ObservedTime : bCharacterMover
		? Ctx.CharacterDisplayTimeSeconds(Object.object_id) : Ctx.PresentationNowSeconds;
	State.DisplayAnimationCursor = State.AnimationCursor.Sample(
		State.AnimationDisplayTime, Ctx.PresentationNowSeconds);
	State.DisplayRetainedParts = State.RetainedPartHistory.Sample(
		State.AnimationDisplayTime, Ctx.PresentationNowSeconds);
	if (Mirror && !bDyingCreature)
	{
		if (const TOptional<FAcAnimationCursorSampler::FSample> RunPose = Mirror->GetRemoteLandingRunPose(Object.object_id))
		{
			State.DisplayAnimationCursor = *RunPose;
		}
	}
	return State;
}
