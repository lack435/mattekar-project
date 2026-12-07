#include "AcLobbyNativeServerDialog.h"

#include "AcLobbyDomain.h"
#include "AcNativeSession.h"

namespace AcLobbyNativeServerDialog
{
	bool CopyServerDialogs(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeServerDialogSnapshot& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyServerDialogs(InOutRevision, Out);
	}

	bool AnswerServerDialog(UAcLobbyDomain& Lobby, uint32 Epoch, uint32 Serial, bool bAccepted)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Epoch);
		return Session && Session->AnswerServerDialog(Serial, bAccepted);
	}
}
