#include "AcLobbyNativeMiniGame.h"

#include "ac_bridge_protocol.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"

namespace AcLobbyNativeMiniGame
{
	bool CopyChess(const UAcLobbyDomain& Lobby, uint32& InOutRevision, AcMiniGameSession& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyChess(InOutRevision, Out);
	}

	EAcNativeGameplayResult RequestChess(UAcLobbyDomain& Lobby, const AcMiniGameRequest& Request)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Request.bridge_epoch);
		return Session ? Session->RequestChess(Request) : EAcNativeGameplayResult::Unavailable;
	}
}
