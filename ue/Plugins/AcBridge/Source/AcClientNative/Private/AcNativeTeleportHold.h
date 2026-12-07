#pragma once

#include "AcCore/AcPlayerMovement.h"
#include "AcNativeSessionTypes.h"

// #7282: the centre-screen status retail shows while the player waits in portal space.
inline constexpr const TCHAR* AcNativePortalSpaceNotice = TEXT("In Portal Space - Please Wait...");

// The worker owns this state under UpdateMutex. Only a resolved position for the latest
// teleport can arm the ACK deadline, and only its render hold can release it early.
class FAcNativeTeleportHold final
{
public:
	/** Returns whether this observation starts a new teleport (a new sequence). */
	bool Observe(const AcCore::FPlayerTeleportState& Teleport, double Now)
	{
		bool bStarted = false;
		if (!State.bActive || Stamp != Teleport.Stamp)
		{
			++State.Sequence;
			State.bActive = true;
			State.DestinationCell = 0;
			Stamp = Teleport.Stamp;
			bReady = false;
			bStarted = true;
		}
		if (State.DestinationCell != Teleport.DestinationCell)
		{
			State.DestinationCell = Teleport.DestinationCell;
			bReady = false;
		}
		if (State.DestinationCell && Deadline == 0.0)
		{
			Deadline = Now + 30.0;
		}
		return bStarted;
	}

	const FAcNativeTeleportState& GetState() const { return State; }

	bool RequestReady(uint32 Sequence, uint32 DestinationCell)
	{
		if (!State.bActive || !State.DestinationCell || State.Sequence != Sequence ||
			State.DestinationCell != DestinationCell)
		{
			return false;
		}
		bReady = true;
		return true;
	}

	bool IsExpired(double Now) const { return Deadline > 0.0 && Now >= Deadline; }
	bool CanComplete(double Now) const
	{
		return State.bActive && State.DestinationCell && (bReady || IsExpired(Now));
	}

	void Reset()
	{
		State.bActive = false;
		State.DestinationCell = 0;
		Deadline = 0.0;
		bReady = false;
	}

private:
	FAcNativeTeleportState State{};
	uint16 Stamp = 0;
	double Deadline = 0.0;
	bool bReady = false;
};
