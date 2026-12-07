#pragma once

#include "Math/Vector.h"
#include "Containers/UnrealString.h"

/** Authored presentation parameters only; no sampled pose or Local binding data. */
struct FAcCreaturePilotFitSettings
{
	double LeftTiltDegrees = 8.0;
	FVector HandOffset[2] = {FVector::ZeroVector,FVector::ZeroVector};
	double ElbowSwivelDegrees[2] = {0.0,0.0};
	/** How far a hand near full reach is drawn toward its shoulder, as a fraction of the arm's reach
	 *  (fit-3; fit-2 and no file keep the Drudge's approved 0.12). 0 lands the hand on the Local one. */
	double HandPullIn = 0.12;
	/** Soft limit, per side (left, right), on how far a hand turns away from its fitted forearm's line toward
	 *  the Local hand's rotation (fit-4; older formats keep the Drudge's approved 5 and 15). A forearm split
	 *  unlike retail's stub points elsewhere than retail's, so a creature that cocks its wrist (the
	 *  Banderling's spear held beside its head and thrust level) needs a looser limit to hold the weapon
	 *  at retail's angle. */
	double WristLimitDegrees[2] = {5.0,15.0};
	/** Runtime, never authored: the left hand holds a launcher (bow, crossbow), so the right hand
	 *  nocks on it. When the left hand falls short of the Local one, the right target moves with it,
	 *  keeping the client's spread between the hands (a shorter draw) instead of the arrow off the bow. */
	bool bKeepHandSpread = false;
};

/** Strict authored constants only. Missing fit.json retains the established defaults. */
bool AcReadCreaturePilotFitSettings(const FString& Json, FAcCreaturePilotFitSettings& Out, FString& Error);
bool AcLoadCreaturePilotFitSettings(const FString& Directory, FAcCreaturePilotFitSettings& Out, FString& Error);
