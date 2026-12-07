#include "AcLobbyNativePlayerState.h"

#include "AcLobbyDomain.h"
#include "AcNativeSession.h"

namespace AcLobbyNativePlayerState
{
	bool CopyPlayerState(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativePlayerState& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyPlayerState(InOutRevision, Out);
	}

	bool RequestPlayerState(UAcLobbyDomain& Lobby, const FAcNativePlayerStateCommand& Command)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->RequestPlayerState(Command) == EAcNativeGameplayResult::Queued;
	}
}
