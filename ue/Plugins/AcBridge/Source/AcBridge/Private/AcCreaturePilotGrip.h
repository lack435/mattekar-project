#pragma once

#include "CoreMinimal.h"
#include "AcPresentationFrame.h"

/**
 * Authored grip corrections for an independent creature (issue #1504): one optional
 * offset per hand, applied in the wielded object's own axes after the client's
 * part-relative attachment frame. Shipped with the authored payload as grips.json;
 * absent means identity. No Local placement frame, skeleton or animation is stored.
 */
struct FAcCreaturePilotGrips
{
	/** Index 0 = left hand, 1 = right hand, matching FAcCreaturePilotFit's side order. */
	FTransform Hand[2] = {FTransform::Identity, FTransform::Identity};
	/** A grips.json was read; and, per hand, whether it names that hand (a rigid creature seats only those). */
	bool bAuthored = false;
	bool bHandAuthored[2] = {false, false};
};

/** Strict authored-only reader: format, optional left_hand/right_hand {position, rotation}. */
bool AcReadCreaturePilotGrips(const FString& Json, FAcCreaturePilotGrips& OutGrips, FString& OutError);

/**
 * Seat one client attachment on the independent hand. HandWorld is the fitted authored hand
 * bone's world transform; PartFromBone is the constant rotation that turns the authored hand
 * bone frame back into the Local part frame the client's child frame is relative to (the
 * inverse of the fit's calibration, Rest^-1 * Bind); Attachment.PartRelative is the client's
 * child frame in UE axes; Grip is the authored correction in the object's axes. The result
 * carries Scale so the mirrored actor keeps the client's object scale.
 */
FTransform AcSeatCreatureAttachment(const FTransform& HandWorld, const FQuat& PartFromBone,
	const FAcObjectAttachmentV1& Attachment, const FTransform& Grip, const FVector& Scale);

/** The client's LeftHand wield location (ParentLocation 2): where a bow or crossbow is held. A shield
 *  or an off-hand weapon uses another location. */
constexpr uint32 AcLeftHandWieldLocation = 2;
