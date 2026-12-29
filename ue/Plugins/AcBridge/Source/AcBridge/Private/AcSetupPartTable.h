#pragma once

#include "HAL/Platform.h"
#include "Math/Transform.h"

struct FAcRuntimeRigidPart;
struct FAcRuntimeRigidRigData;

/**
 * The Setup part tables of the player's bound-mesh corpus (#4467): each part's GfxObj (0 for one that draws
 * nothing), DefaultScale and canonical frame in the Setup's UE space. Read from the accepted Local set, decoded
 * once per Setup and kept until another content slot is selected; game thread only. A composite Setup draws part by part from these,
 * and a kit mounts on any placement of its model through its fitted Setup's bake.
 */
namespace AcSetupPartTable
{
	/** The part table of SetupId, or null for a Setup with no table (or no corpus mounted). */
	const FAcRuntimeRigidRigData* Find(uint32 SetupId);
	/** Forget every table read: another content slot was selected (AcBoundMeshCorpus::Reload). */
	void Reset();
	/** Where a part draws in its Setup: its canonical frame with its DefaultScale. */
	FTransform PartTransform(const FAcRuntimeRigidPart& Part);
}
