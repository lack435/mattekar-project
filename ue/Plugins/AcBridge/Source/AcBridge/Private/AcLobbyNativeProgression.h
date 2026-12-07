#pragma once

#include "HAL/Platform.h"

class UAcLobbyDomain;
struct FAcNativeCharacterAdvanceRequest;
struct FAcNativeCharacterAdvanceResult;
struct FAcNativeContracts;
struct FAcNativeTitleSnapshot;

/**
 * The native player's contracts, titles and character advancement, read and driven through the lobby
 * while a native character is in world. Each call is false outside that gate; a request also needs the
 * session still in the world entry its epoch named (a character advance carries it in the request).
 */
namespace AcLobbyNativeProgression
{
	/** #5403: the contract trackers (retail's Contracts tab), when they changed. */
	bool CopyContracts(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeContracts& Out);
	/** #5403: retail's Contracts tab Abandon; true when it was queued. */
	bool RequestContractAbandon(UAcLobbyDomain& Lobby, uint32 ContractId, uint32 Epoch);
	bool CopyTitles(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeTitleSnapshot& Out);
	bool RequestTitle(UAcLobbyDomain& Lobby, uint32 Epoch, uint32 PlayerId, uint32 Revision, uint32 TitleId);
	bool RequestCharacterAdvance(UAcLobbyDomain& Lobby, const FAcNativeCharacterAdvanceRequest& Request,
		uint32& OutSequence);
	bool CopyCharacterAdvanceResult(const UAcLobbyDomain& Lobby, uint32& InOutSequence,
		FAcNativeCharacterAdvanceResult& Out);
}
