#pragma once

#include "Containers/Array.h"
#include "Containers/ContainersFwd.h"
#include "Containers/Map.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcObjectMirror;
class USkeletalMeshComponent;

/**
 * Creatures new in view whose original body is not drawn while their remaster loads (#9405), so it never flashes first.
 * Only the body's draw passes go, as under a remaster that is on: its actor stays shown, so picking, its name, sounds and
 * effects carry on. What it holds is hidden with it. A wait lasts one tick unless it is asked for again.
 */
class FAcCreatureAwaitedBodies final
{
public:
	/** A creature shows its original body after this long, as it does when its remaster cannot load. */
	static constexpr double MaxWaitSeconds = 0.25;
	/** Draws every waiting body again, and what they hold. Called first in every tick, and when the owner goes. */
	void ShowAll(UAcObjectMirror* Mirror);
	/** Keeps Body undrawn until the next ShowAll. Only a body never drawn yet (bNew), or one that waited last tick, may
	 *  wait, and for MaxWaitSeconds at most. HeldItems are the objects it carries. False when it is left drawn. */
	bool Wait(uint32 ObjectId, USkeletalMeshComponent& Body, bool bNew, TConstArrayView<uint32> HeldItems,
		UAcObjectMirror* Mirror, double NowSeconds);
private:
	struct FWait
	{
		TWeakObjectPtr<USkeletalMeshComponent> Body;
		TArray<uint32> HiddenItems;
		double SinceSeconds = 0.0;
		bool bMainPass = false;
		bool bDepthPass = false;
		bool bShadow = false;
		bool bRayTracing = false;
	};
	TMap<uint32, FWait> Waiting;
	/** When each body shown by the last ShowAll began its wait. */
	TMap<uint32, double> LastTickSince;
};
