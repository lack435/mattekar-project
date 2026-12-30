#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Box.h"

struct FImage;
class AActor;
class UPrimitiveComponent;
class UWorld;

/**
 * A framed perspective shot of one live mirrored object -- a dropped or wielded item, a creature
 * with its wielded equipment, a prop -- from a camera placed around the object, independent of the
 * follow camera. For looking at what the mirror actually draws (Classic or a Remastered overlay)
 * without fighting camera framing; ac_object_shot (MCP) and ac.ObjectShot drive it.
 */
struct FAcObjectShotOptions
{
	/** Object id ("0x..." or decimal), "player", or empty for the current selection. */
	FString ObjectId;
	/** Degrees around the object from its front (positive turns toward its right side). */
	double Yaw = 30.0;
	/** Degrees above the object's horizon. */
	double Pitch = 15.0;
	/** Isolated draws only the object on a transparent background; otherwise the whole scene. */
	bool bIsolated = true;
	/** Neutral reads base colour with no lighting (unlit colour for a translucent subject); otherwise world lighting and exposure. */
	bool bNeutral = false;
	/** A creature's wielded items join the frame. */
	bool bIncludeAttached = true;
	/** Characters draw their finest level, not the one the play camera's distance picked; false keeps play's, for judging
	 *  what the player sees. */
	bool bFullDetail = true;
	/** Output edge in pixels (rendered at twice this and downsampled). */
	int32 Size = 1024;
	/** Horizontal field of view in degrees. */
	double FieldOfView = 30.0;
	/** Frame one joint instead of the whole object: the Local part whose bone (Part<NN>) starts there, e.g. a
	 *  wrist or the neck for a garment's cuffs and collar. INDEX_NONE frames the whole object. */
	int32 FocusPart = INDEX_NONE;
	/** With FocusPart: the radius in centimetres framed around the joint. */
	double FocusRadius = 20.0;
};

/** What a shot of one live object draws: its mirrored actor and the components the player sees of it. */
struct FAcObjectShotSubject
{
	AActor* Subject = nullptr;
	/** Every drawn component: the object's, a creature pilot's in its place, and (bIncludeAttached) its wielded items'. */
	TArray<UPrimitiveComponent*> Components;
	/** The pose drawn now, effects left out (they pad their bounds for their particles' travel). */
	FBox Bounds = FBox(ForceInit);
};

/**
 * ObjectId's live mirrored actor and what of it is drawn (a hidden Classic source behind a Remastered overlay is left
 * out, as is a source a creature pilot draws in place of). False with OutError when it is not a shown mirrored actor or
 * draws nothing yet. The shot and the examine preview (#8701) frame the same subject.
 */
bool AcGatherObjectShotSubject(UWorld& World, uint32 ObjectId, bool bIncludeAttached, FAcObjectShotSubject& Out,
	FString& OutError);

/** The same for any actor (#8701: the examine preview's stand-in for an item in a pack); false when it draws nothing. */
bool AcGatherActorShotSubject(UWorld& World, AActor& Actor, FAcObjectShotSubject& Out);

/**
 * The wait before a full-detail shot (#10272): a creature small on the play camera's screen holds only its payload's
 * coarsest level and small maps (ADR 0057), so its full load is asked for and awaited, for a few seconds at most.
 */
class FAcObjectShotWait final
{
public:
	/** Game thread, once a frame until it returns true: the shot can be taken now. */
	bool IsReady(UWorld& World, const FAcObjectShotOptions& Options);
	/** The wait ran out: the shot shows the creature's coarse load. */
	bool IsStillCoarse() const { return bStillCoarse; }

private:
	double DeadlineSeconds = 0.0;
	double ReadyAtSeconds = 0.0;
	bool bStillCoarse = false;
};

/** Render the shot into OutImage (BGRA8 sRGB). False with OutError when the object cannot be shot. */
bool AcRenderObjectShot(UWorld& World, const FAcObjectShotOptions& Options, FImage& OutImage, FString& OutError);

/** Write a shot under the screenshot directory's ObjectShots folder as <Stem>.png (Stem sanitized); empty on failure. */
FString AcSaveObjectShot(const FImage& Image, const FString& Stem);

/** Two shots side by side, left then right, for an A/B. */
void AcComposeObjectShots(const FImage& Left, const FImage& Right, FImage& OutImage);
