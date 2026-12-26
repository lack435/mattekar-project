#pragma once

#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "Templates/UniquePtr.h"
#include "ac_bridge_protocol.h"

namespace AcCore { class FDatContainer; class FShadowState; struct FInboundMessage; }

// Owned by the native worker. The worker holds UpdateMutex for observations and copies.
class FAcNativeExternalContainer final
{
public:
	static uint32 ReadHouseStorageClassId(AcCore::FDatContainer& Portal);
	void SetHouseStorageClassId(uint32 ClassId);
	uint32 GetOpenId() const { return OpenId; }
	bool IsOpening() const { return OpeningId != 0; }
	bool IsOpening(uint32 ObjectId) const { return OpeningId != 0 && OpeningId == ObjectId; }
	bool HasCorpseBeenOpened(uint32 ObjectId) const { return OpenedCorpses.Contains(ObjectId); }
	/**
	 * True when the use goes to open a container outside the pack. The one viewed until then closes at the use, as
	 * retail's does; OutLeftId is that one when the server still has to hear of it, else 0.
	 */
	bool BeginUse(const AcCore::FShadowState& World, uint32 ItemId, bool bExplicitClose, double Deadline,
		uint32& OutLeftId);
	void FailUse(uint32 ItemId, bool bExplicitClose);
	/** The opening under way won't happen: a corpse it was the first try at counts as unopened again. */
	void ForgetOpening(uint32 CorpseId)
	{
		if (bOpeningFirstTry && IsOpening(CorpseId))
		{
			OpenedCorpses.Remove(CorpseId);
		}
	}
	/** The corpse last closed, or being closed, with things left in it, until another container opens or it is taken; else 0. */
	uint32 FindLeftCorpse(const AcCore::FShadowState& World) const;
	void TakeLeftCorpse() { LeftCorpseId = 0; }
	bool IsOpenOverdue(double Now) const { return OpeningId && Now >= OpeningDeadline; }
	void ExpireOpen(double Now);
	/**
	 * #6481: the player walked out of the open container's range: the window closes here, as retail's does. True
	 * when the server still has to hear of it; false when the player's own close already told it.
	 */
	bool CloseForRange()
	{
		const bool bCloseSent = ExplicitCloseId != 0 && ExplicitCloseId == OpenId;
		Close(AC_EXTERNAL_CLOSE_RANGE);
		return !bCloseSent;
	}
	/**
	 * The open container, or the walk to one, ends here: another is used, a vendor opened (#9637), or IsEndedBy.
	 * Returns the one the server still has to hear of, else 0.
	 */
	uint32 EndViewing();
	/** The container itself was moved, or the player could not reach what they used. */
	bool IsEndedBy(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message) const;
	void Observe(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message);
	bool Copy(const AcCore::FShadowState& World, uint32 InventoryRevision, uint32& InOutRevision,
		AcExternalContainerSnapshot& Out) const;

private:
	void Close(uint32 Reason);
	void Project(const AcCore::FShadowState& World, AcExternalContainerSnapshot& Out) const;

	uint32 HouseStorageClassId = 0;
	uint32 OpenId = 0;
	uint32 OpeningId = 0;
	uint32 ExplicitCloseId = 0;
	uint32 ClosedId = 0;
	uint32 CloseReason = AC_EXTERNAL_CLOSE_NONE;
	uint32 SessionGeneration = 0;
	uint32 SessionRevision = 1;
	uint32 LeftCorpseId = 0;
	double OpeningDeadline = 0.0;
	bool bOpeningFirstTry = false;
	// Retail's ACCWeenieObject opened-corpse set: recorded on open attempt, cleared on object delete.
	TSet<uint32> OpenedCorpses;

	mutable uint32 ProjectedSessionRevision = 0;
	mutable uint32 ProjectedInventoryRevision = 0;
	mutable TUniquePtr<AcExternalContainerSnapshot> Published;
};
