#pragma once

#include "AcRuntimeSkeletalMesh.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

/**
 * Optional payload bones.json (mattekar-authored-creature-bones-1) for a creature that is not
 * a 17-part humanoid (GitHub #2021): the Local part each authored bone rides. Its
 * presence selects rigid binding; LocalParts must equal the creature's Local part count.
 * bones-2 adds keep_parts_attached: a creature whose retail clips never throw a part keeps every
 * joint closed (#4491's detach is off), so a clip that only stretches a joint apart (the Tusker's
 * punch carries its forearm out of the elbow) does not tear the limb off.
 * bones-3 adds twist_shares: a bone named there turns by that share (0-1] of the twist its one child on
 * another part carries about the bone's own axis, as a forearm shares a hand's turn. A body drawn whole
 * otherwise takes all of it at the one joint, and its skin pinches there (the Tusker's clips turn the
 * hand up to 134 degrees about the forearm).
 */
struct FAcCreaturePilotBoneMap
{
	int32 LocalParts = 0;
	/** Indexed like FAcRuntimeSkeletalMeshData::Bones. */
	TArray<int32> PartOfBone;
	bool bKeepPartsAttached = false;
	/** Indexed like PartOfBone; 0 for a bone that takes no twist. Empty before bones-3. */
	TArray<double> TwistShareOfBone;
};

bool AcReadCreaturePilotBoneMap(const FString& Json, TConstArrayView<FAcRuntimeSkeletalBone> Bones,
	FAcCreaturePilotBoneMap& OutMap, FString& OutError);
/** An absent file is valid and leaves OutMap unset; a malformed one is an error. */
bool AcLoadCreaturePilotBoneMap(const FString& Directory, TConstArrayView<FAcRuntimeSkeletalBone> Bones,
	TOptional<FAcCreaturePilotBoneMap>& OutMap, FString& OutError);
