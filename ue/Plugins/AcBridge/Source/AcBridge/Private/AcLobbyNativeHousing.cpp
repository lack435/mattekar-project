#include "AcLobbyNativeHousing.h"

#include "AcLobbyDomain.h"
#include "AcNativeSession.h"

namespace AcLobbyNativeHousing
{
	bool CopyProfile(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeHousingProfile& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyHousingProfile(InOutRevision, Out);
	}

	bool CopyState(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeHousingState& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyHousingState(InOutRevision, Out);
	}

	bool CopyAccess(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeHousingAccess& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyHousingAccess(InOutRevision, Out);
	}

	void Dismiss(UAcLobbyDomain& Lobby, uint32 Epoch, uint32 MarkerId)
	{
		if (FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Epoch))
		{
			Session->DismissHousing(MarkerId);
		}
	}

	bool RequestPayment(UAcLobbyDomain& Lobby, uint32 Epoch, const FAcNativeHousingPayment& Payment)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Epoch);
		return Session && Session->RequestHousingPayment(Payment);
	}

	bool RequestManagement(UAcLobbyDomain& Lobby, uint32 Epoch, const FAcNativeHousingManagement& Request)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Epoch);
		return Session && Session->RequestHousingManagement(Request);
	}

	bool TakeResult(UAcLobbyDomain& Lobby, uint64 RequestId, FAcNativeHousingResult& Out)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->TakeHousingResult(RequestId, Out);
	}
}
