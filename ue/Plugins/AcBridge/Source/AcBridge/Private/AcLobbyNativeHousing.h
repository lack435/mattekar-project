#pragma once

#include "HAL/Platform.h"

class UAcLobbyDomain;
struct FAcNativeHousingProfile;
struct FAcNativeHousingState;
struct FAcNativeHousingAccess;
struct FAcNativeHousingPayment;
struct FAcNativeHousingManagement;
struct FAcNativeHousingResult;

/**
 * The native session's housing, read and driven through the lobby while a native character is in
 * world. Each call is false (or does nothing) outside that gate; an Epoch call also needs the
 * session still in the world entry that Epoch named.
 */
namespace AcLobbyNativeHousing
{
	bool CopyProfile(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeHousingProfile& Out);
	bool CopyState(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeHousingState& Out);
	bool CopyAccess(const UAcLobbyDomain& Lobby, uint32& InOutRevision, FAcNativeHousingAccess& Out);
	void Dismiss(UAcLobbyDomain& Lobby, uint32 Epoch, uint32 MarkerId);
	bool RequestPayment(UAcLobbyDomain& Lobby, uint32 Epoch, const FAcNativeHousingPayment& Payment);
	bool RequestManagement(UAcLobbyDomain& Lobby, uint32 Epoch, const FAcNativeHousingManagement& Request);
	bool TakeResult(UAcLobbyDomain& Lobby, uint64 RequestId, FAcNativeHousingResult& Out);
}
