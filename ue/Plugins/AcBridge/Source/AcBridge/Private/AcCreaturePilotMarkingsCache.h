#pragma once

#include "AcCreatureMarkings.h"
#include "Async/Future.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTexture2D;

/** One correspondence on one Local rig, shared by every instance drawing the load (#3240). */
struct FAcMarkingMapEntry
{
	TSharedPtr<const FAcCreatureMarkingMap> Map;
	TFuture<FAcCreatureMarkingMap> Pending;
	bool bFailed = false;
};

/** One variant's overlay on one correspondence; an empty one paints nothing. */
struct FAcMarkingOverlayEntry
{
	TWeakObjectPtr<UTexture2D> Texture;
	TFuture<TArray<FColor>> Pending;
	bool bEmpty = false;
};

/**
 * The markings one payload load's pilots build from its drawn body and share (AcCreaturePilotMarkings.cpp): the
 * correspondences by Local rig and mark shifts, and the overlays further by the live variant's paint. It belongs to
 * the load, so a creature rebuilt in place (a teleport rebinds every pilot) finds its markings again, and a tier swap
 * or the load's release frees them (#4799; they used to stay for good). Game thread only.
 */
struct FAcCreaturePilotMarkingsCache
{
	TMap<FString, FAcMarkingMapEntry> Maps;
	TMap<FString, FAcMarkingOverlayEntry> Overlays;
};
