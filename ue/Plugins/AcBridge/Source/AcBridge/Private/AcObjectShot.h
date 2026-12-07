#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

struct FImage;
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

/** Render the shot into OutImage (BGRA8 sRGB). False with OutError when the object cannot be shot. */
bool AcRenderObjectShot(UWorld& World, const FAcObjectShotOptions& Options, FImage& OutImage, FString& OutError);

/** Write a shot under the screenshot directory's ObjectShots folder as <Stem>.png (Stem sanitized); empty on failure. */
FString AcSaveObjectShot(const FImage& Image, const FString& Stem);

/** Two shots side by side, left then right, for an A/B. */
void AcComposeObjectShots(const FImage& Left, const FImage& Right, FImage& OutImage);
