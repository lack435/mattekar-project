#include "AcLobbyNativeProgression.h"

#include "AcLobbyDomain.h"
#include "AcNativeCharacterData.h"
#include "AcNativeContracts.h"
#include "AcNativeSession.h"
#include "AcNativeTitles.h"

namespace AcLobbyNativeProgression
{
	bool CopyContracts(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeContracts& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyContracts(InOutRevision, Out);
	}

	bool RequestContractAbandon(UAcLobbyDomain& Lobby, uint32 ContractId, uint32 Epoch)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Epoch);
		return Session && Session->RequestAbandonContract(ContractId) == EAcNativeGameplayResult::Queued;
	}

	bool CopyTitles(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeTitleSnapshot& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyTitles(InOutRevision, Out);
	}

	bool RequestTitle(UAcLobbyDomain& Lobby, uint32 Epoch, uint32 PlayerId, uint32 Revision, uint32 TitleId)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Epoch);
		return Session && Session->RequestTitle(PlayerId, Revision, TitleId);
	}

	bool RequestCharacterAdvance(UAcLobbyDomain& Lobby, const FAcNativeCharacterAdvanceRequest& Request,
		uint32& OutSequence)
	{
		FAcNativeSession* Session = Lobby.FindNativeInWorldSession(Request.SessionEpoch);
		return Session && Session->RequestCharacterAdvance(Request, OutSequence);
	}

	bool CopyCharacterAdvanceResult(const UAcLobbyDomain& Lobby, uint32& InOutSequence,
		FAcNativeCharacterAdvanceResult& Out)
	{
		const FAcNativeSession* Session = Lobby.FindNativeInWorldSession();
		return Session && Session->CopyCharacterAdvanceResult(InOutSequence, Out);
	}
}
