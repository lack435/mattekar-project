#pragma once

#include "Containers/Array.h"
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
	bool HasCorpseBeenOpened(uint32 ObjectId) const { return OpenedCorpses.Contains(ObjectId); }
	/** True when the use goes to open a container outside the pack. */
	bool BeginUse(const AcCore::FShadowState& World, uint32 ItemId, bool bExplicitClose, double Deadline);
	void FailUse(uint32 ItemId, bool bExplicitClose);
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
	/** #9637: a vendor opened, so the container or the walk to it ends. Returns those the server still has to hear of. */
	TArray<uint32> CloseForVendor();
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
	double OpeningDeadline = 0.0;
	// Retail's ACCWeenieObject opened-corpse set: recorded on open attempt, cleared on object delete.
	TSet<uint32> OpenedCorpses;

	mutable uint32 ProjectedSessionRevision = 0;
	mutable uint32 ProjectedInventoryRevision = 0;
	mutable TUniquePtr<AcExternalContainerSnapshot> Published;
};
