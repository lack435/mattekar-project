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
 * How far a figure has gone from standing at ease to ready in one of retail's combat styles. There is one way per style, in
 * and out by the same motion, so whatever is asked for last is headed for from wherever the figure is, and every other
 * stance lies beyond standing at ease.
 */
struct FAcStanceWay
{
	/** The style whose way it is on or at the end of; 0 at ease. */
	uint32 Style = 0;
	/** Gone along that way, at retail's pace. */
	double Seconds = 0.0;
	/** Something else was asked for halfway: back to standing at ease without keeping the player waiting. */
	bool bHurries = false;

	/** Once a frame before Go: what is asked for now, and Goal, what the change under way is to end in. */
	void Ask(uint32 Wanted, uint32 Goal, double Length);
	/** DeltaSeconds nearer to Wanted, 0 for at ease; Length is how long the way of Style is, or of Wanted at ease. */
	void Go(uint32 Wanted, double Length, double DeltaSeconds);

private:
	uint32 LastWanted = 0;
	uint32 LastGoal = 0;
};

/**
 * What a figure in a character scene does besides standing (#9476): a nod when the player chooses it, every so often one of
 * retail's own small motions, and the stand of a combat stance while it shows its weapon, which it takes up and leaves by
 * retail's own motions. The clips are the body's own, from the player's DATs.
 */
class FAcCharacterSceneGestures final
{
public:
	/** How much of a gesture shows Seconds into one of Length: in and out softly, 0 outside it. */
	static float FindWeight(double Seconds, double Length);

	/** The body standing now, whose DATs it is from, and whether it holds something. */
	void SetBody(const FString& DatDirectory, uint32 InSetupId, bool bInArmed);
	/** Stands ready in one of retail's combat styles from now on, until 0: at ease. A style the body lacks is at ease.
	 *  Next, unless 0, will be asked for soon: its clips are loaded meanwhile. */
	void SetStance(uint32 Style, uint32 Next = 0) { Stance = Style; NextStance = Next; }
	/** 0 at ease to 1 in the stance. */
	double GetStanceShare() const { return StanceShare; }
	/** Neither in a stance nor in the middle of a gesture: what it holds can change. */
	bool IsAtEase() const { return Way.Style == 0 && Playing.IsEmpty(); }
	/** The figure was just chosen: it nods once it may move. */
	void Greet() { bGreets = true; }
	/** Plays one of retail's motion commands next, to try it. */
	void Try(uint32 Command) { Tried = Command; }
	/** One of its motions shows, or is about to. */
	bool IsPlaying() const { return !Playing.IsEmpty(); }
	/** It is taking up a combat stance, or leaving one. */
	bool IsBetweenStances() const { return Way.Style != 0u && StandShare < 1.0; }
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
	/** A combat stance: from standing at ease into it, and its stand. */
	struct FStand
	{
		FGesture Way;
		FClip Clip;
	};
	struct FMotions
	{
		/** By retail motion command. */
		TMap<uint32, FGesture> Gestures;
		/** By combat style. */
		TMap<uint32, FStand> Stands;
	};
	static double FindLength(const FGesture& Gesture);
	/** A body's motion table: its setup's own, or the one character creation gives a player's. 0 when there is none. */
	static uint32 FindMotionTable(const AcCore::FDatContainer& Portal, uint32 SetupId);
	static FMotions Read(const FString& DatDirectory, uint32 SetupId);
	void Begin(uint32 Command, double Now);
	/** The pose Seconds into Gesture at retail's pace; false while its clip there is not loaded. */
	bool Sample(UAcCharacterPresentationDomain& Presentation, const USkeletalMesh& Mesh, const FGesture& Gesture,
		double Seconds, TArray<FTransform>& OutPose) const;
	/** Asks for all of the stance's clips, or keeps them; true once all are loaded. */
	bool Load(UAcCharacterPresentationDomain& Presentation, const FStand& Stand) const;
	/** The stance, coming, standing or going; false when it is all at ease and a gesture may show. */
	bool UpdateStance(UAcCharacterPresentationDomain& Presentation, UAcRetainedPartAnimInstance& Instance,
		const USkeletalMesh& Mesh, double Now);

	FString Directory;
	uint32 SetupId = 0;
	TFuture<FMotions> Reading;
	FMotions Motions;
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
	/** The combat style asked for, and the one to come after it; 0 at ease. */
	uint32 Stance = 0;
	uint32 NextStance = 0;
	FAcStanceWay Way;
	double StanceShare = 0.0;
	/** 0 to 1: how much the stand has taken over from the end of the way into it, and how long it has stood. */
	double StandShare = 0.0;
	double StandSeconds = 0.0;
	double LastSeconds = 0.0;
	TArray<FTransform> StancePose;
	TArray<FTransform> StandPose;
};
