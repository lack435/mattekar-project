#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"

// What the session keeps about a split or a merge until the server has answered it.

/** What a merge from the ground leaves in both stacks once the server has done it. */
struct FAcNativePendingGroundMerge
{
	uint32 SourceRemaining = 0;
	uint32 TargetTotal = 0;
};

/** The split or merge whose resulting stack takes the selection. */
struct FAcNativeStackSelection
{
	uint32 SourceId = 0;
	uint32 MergeTargetId = 0;
	uint32 PartialMergeTargetTotal = 0;
	uint32 SplitContainerId = 0;
	uint32 SplitAmount = 0;
	uint32 RemainingAmount = 0;
	uint32 WeenieClassId = 0;
	double Deadline = 0.0;
	bool bSplitConfirmed = false;
	TArray<uint32, TInlineAllocator<2>> NewStacks;
	TArray<uint32> CreatedObjects; // Since the request: a new stack's description can come before its placement.
};

/** A split to the ground whose new stack has not shown up yet. */
struct FAcNativeUnresolvedGroundSplit
{
	// Only set for an unambiguous ground split.
	uint32 SourceId = 0;
	double Deadline = 0.0;
};

/** The stack a split in progress put into a container, for Trade. */
struct FAcNativePendingSplitPlacement
{
	uint64 RequestId = 0;
	uint32 SourceId = 0;
	uint32 ContainerId = 0;
	uint32 Remainder = 0;
	uint32 CandidateId = 0;
	double Deadline = 0.0;
	bool bAmbiguous = false;
	TArray<uint32> CreatedObjects; // As in the stack selection.
};
