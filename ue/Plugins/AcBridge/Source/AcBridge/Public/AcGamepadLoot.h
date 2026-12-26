#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UAcInventoryDomain;
class UAcUiWindowManager;
class UWorld;
struct FAcUiEscapeStep;
struct FAcUiInventoryOperationResult;

/**
 * Looting an open container with a gamepad (#9506). The game takes one item at a time, so a press while a take is under
 * way waits its turn. What was pressed leaves the list at once and comes back if it is refused. One press closes the
 * container whatever is in flight, and it closes by itself once these takes, or a Loot All, have emptied it.
 */
class ACBRIDGE_API FAcGamepadLoot final
{
public:
	/** A press on an item of the open container; false when it can't be taken now or enough wait already. */
	bool Take(UAcInventoryDomain& Domain, int64 Iid);
	/** Whether the item has been pressed, and left the list for it. */
	bool IsTaken(int64 Iid) const;
	/** The player went on to something else: what has not been sent stays in the container. */
	void DropWaiting(UAcInventoryDomain& Domain);
	/** The player pressed Loot All: the container closes once that has emptied it. */
	void FollowLootAll(const UAcInventoryDomain& Domain);
	/** Closes the open container, after the take under way; false when there is none to close. */
	bool Close(UAcInventoryDomain& Domain);

	void HandleResult(UAcInventoryDomain& Domain, const FAcUiInventoryOperationResult& Result);
	/** After the frame's snapshots. */
	void Tick(UAcInventoryDomain& Domain);

private:
	struct FTake
	{
		int64 Iid = 0;
		int32 StackSize = 0;
		/** The request it went out with; 0 while it waits. */
		int64 RequestId = 0;
		bool bConfirmed = false;
		/** It gives up at this time; 0 while the game has yet to answer. */
		double Deadline = 0.0;
	};

	bool IsClosing(const UAcInventoryDomain& Domain) const;
	/** What is kept is the open container's: another one starts afresh. */
	void AdoptSession(const UAcInventoryDomain& Domain);
	void SendNext(UAcInventoryDomain& Domain);
	void SettleConfirmed(UAcInventoryDomain& Domain);
	void TickClose(UAcInventoryDomain& Domain);
	static void RefreshList(const UAcInventoryDomain& Domain);

	/** The one under way first. */
	TArray<FTake> Takes;
	int32 Session = 0;
	bool bFollowsLootAll = false;
	bool bCloseWhenEmpty = false;
	/** The close waits until the game can take it, until this time; 0 with none. */
	double CloseDeadline = 0.0;
};

namespace AcGamepadLoot
{
	/** Whether Escape's next step is one the cancel button closes the open container for: the container's own, or the
	 *  close of an Inventory that opened with it. */
	bool IsLootStep(const UAcUiWindowManager& Windows, const FAcUiEscapeStep& Step);
	/** Those of Actors near Player that a wall or a floor hides from them. */
	TArray<uint32> FindBehindWalls(const UWorld& World, const AActor& Player, const TMap<uint32, TWeakObjectPtr<AActor>>& Actors);
}
