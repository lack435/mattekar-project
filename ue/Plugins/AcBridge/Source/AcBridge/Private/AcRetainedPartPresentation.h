#pragma once

class USkeletalMeshComponent;
struct FAcActorMirrorState;

/** Install cell-space retained poses relative to the component's displayed transform. */
bool AcApplyRetainedPartPresentation(USkeletalMeshComponent& Component, FAcActorMirrorState& State);
