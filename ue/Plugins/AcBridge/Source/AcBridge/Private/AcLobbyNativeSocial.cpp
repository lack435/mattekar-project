#include "AcLobbyNativeSocial.h"

#include "AcLobbyDomain.h"
#include "AcNativeSession.h"
#include "AcNativeSocialState.h"

namespace AcLobbyNativeSocial
{
	bool CopySocial(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeSocialSnapshot& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopySocial(InOutRevision, Out);
	}

	EAcNativeGameplayResult RequestSocial(UAcLobbyDomain& Lobby, const FAcNativeSocialCommand& Command, uint32 Epoch)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Epoch);
		return Session ? Session->RequestSocial(Command) : EAcNativeGameplayResult::Unavailable;
	}
}
