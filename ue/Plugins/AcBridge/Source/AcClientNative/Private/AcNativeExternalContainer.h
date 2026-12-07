#pragma once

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
	void BeginUse(const AcCore::FShadowState& World, uint32 ItemId, bool bExplicitClose, double Deadline);
	void FailUse(uint32 ItemId, bool bExplicitClose);
	void ExpireOpen(double Now);
	/**
	 * #6481: the player walked out of the open container's range: the window closes here, as retail's does. True
	 * when the closing Use still has to go; false when the player's own close already sent it.
	 */
	bool CloseForRange()
	{
		const bool bCloseSent = ExplicitCloseId != 0 && ExplicitCloseId == OpenId;
		Close(AC_EXTERNAL_CLOSE_RANGE);
		return !bCloseSent;
	}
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

	mutable uint32 ProjectedSessionRevision = 0;
	mutable uint32 ProjectedInventoryRevision = 0;
	mutable TUniquePtr<AcExternalContainerSnapshot> Published;
};
