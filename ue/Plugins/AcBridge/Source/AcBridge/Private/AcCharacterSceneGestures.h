#pragma once

#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Transform.h"

namespace AcCore
{
	class FDatContainer;
}

class UAcCharacterPresentationDomain;
class USkeletalMeshComponent;

/**
 * What a figure in a character scene does besides standing (#9476): a nod when the player chooses it, and every so often
 * one of retail's own small motions, blended over its idle. The clips are the body's own, from the player's DATs.
 */
class FAcCharacterSceneGestures final
{
public:
	/** How much of a gesture shows Seconds into one of Length: in and out softly, 0 outside it. */
	static float FindWeight(double Seconds, double Length);

	/** The body standing now, whose DATs it is from, and whether it holds something. */
	void SetBody(const FString& DatDirectory, uint32 InSetupId, bool bInArmed);
	/** The figure was just chosen: it nods once it may move. */
	void Greet() { bGreets = true; }
	/** Plays one of retail's motion commands next, to try it. */
	void Try(uint32 Command) { Tried = Command; }
	/** Once a frame for the body shown. While bMayMove is false nothing begins, and what plays ends early. */
	void Update(UAcCharacterPresentationDomain& Presentation, USkeletalMeshComponent& Rig, bool bMayMove);
	/** The body goes: whatever played ends with it. */
	void Reset();

private:
	struct FClip
	{
		uint32 AnimationId = 0;
		/** The part of the animation's frames played (backwards when From is the later), and for how long at retail's pace. */
		float From = 0.0f;
		float To = 1.0f;
		double Seconds = 0.0;
	};
	/** One gesture: often a clip into a stance, the stance, and the first clip backwards. */
	using FGesture = TArray<FClip>;
	using FClips = TMap<uint32, FGesture>;
	/** A body's motion table: its setup's own, or the one character creation gives a player's. 0 when there is none. */
	static uint32 FindMotionTable(const AcCore::FDatContainer& Portal, uint32 SetupId);
	static FClips Read(const FString& DatDirectory, uint32 SetupId);
	void Begin(uint32 Command, double Now);

	FString Directory;
	uint32 SetupId = 0;
	TFuture<FClips> Reading;
	/** By retail motion command. */
	FClips Clips;
	/** What plays or is about to; empty when nothing is. */
	FGesture Playing;
	/** 0 until its first pose is there. */
	double StartSeconds = 0.0;
	double AskedSeconds = 0.0;
	double NextIdleSeconds = 0.0;
	bool bArmed = false;
	uint32 LastIdle = 0;
	uint32 Tried = 0;
	bool bGreets = false;
	TArray<FTransform> Pose;
};
