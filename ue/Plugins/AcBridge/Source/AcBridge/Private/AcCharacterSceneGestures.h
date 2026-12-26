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
class UAcRetainedPartAnimInstance;
class USkeletalMesh;
class USkeletalMeshComponent;

/**
 * What a figure in a character scene does besides standing (#9476): a nod when the player chooses it, every so often one of
 * retail's own small motions, and the stand of a combat stance while it shows its weapon, blended over its idle. The clips
 * are the body's own, from the player's DATs.
 */
class FAcCharacterSceneGestures final
{
public:
	/** How much of a gesture shows Seconds into one of Length: in and out softly, 0 outside it. */
	static float FindWeight(double Seconds, double Length);

	/** The body standing now, whose DATs it is from, and whether it holds something. */
	void SetBody(const FString& DatDirectory, uint32 InSetupId, bool bInArmed);
	/** Stands ready in one of retail's combat styles from now on, until 0: at ease. A style the body lacks is at ease. */
	void SetStance(uint32 Style) { Stance = Style; }
	/** The style it stands in or is on its way to; 0 at ease. */
	uint32 GetStance() const { return Stance; }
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
	/** The stance, coming, standing or going; false when it is all at ease and a gesture may show. */
	bool UpdateStance(UAcCharacterPresentationDomain& Presentation, UAcRetainedPartAnimInstance& Instance,
		const USkeletalMesh& Mesh, double Now);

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
	/** The combat style asked for, and the one whose stand shows; 0 at ease. */
	uint32 Stance = 0;
	uint32 ShownStance = 0;
	/** 0 to 1: how much of the stand shows over the idle, and how far ShownStance has come over the one before it. */
	double StanceShare = 0.0;
	double StanceChange = 1.0;
	double StanceSeconds = 0.0;
	double LastSeconds = 0.0;
	TArray<FTransform> StancePose;
	/** The pose another stance took over from. */
	TArray<FTransform> BeforeStance;
};
