#include "AcLobbyNativeBarber.h"

#include "ac_bridge_protocol.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"

namespace AcLobbyNativeBarber
{
	bool CopyBarber(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeBarberState& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyBarber(InOutRevision, Out);
	}

	bool RequestBarber(UAcLobbyDomain& Lobby, const AcBarberRequest& Request, uint32& OutSequence)
	{
		OutSequence = 0u;
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Request.bridge_epoch);
		return Session && Session->RequestBarber(Request, OutSequence);
	}
}
